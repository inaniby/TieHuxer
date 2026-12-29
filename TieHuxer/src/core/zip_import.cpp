#include "zip_import.h"

#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <vector>

namespace tiehuxer::core {
namespace fs = std::filesystem;
namespace {

std::uint16_t U16(const std::string& b, std::size_t at) {
  return static_cast<std::uint16_t>(
      static_cast<unsigned char>(b[at]) |
      (static_cast<unsigned char>(b[at + 1]) << 8));
}
std::uint32_t U32(const std::string& b, std::size_t at) {
  return static_cast<std::uint32_t>(static_cast<unsigned char>(b[at])) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 1])) << 8) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 2])) << 16) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 3])) << 24);
}

bool SafeEntryName(const std::string& name) {
  if (name.empty() || name.front() == '/' || name.front() == '\\') return false;
  // Backslash is a separator on some extractors; a name carrying one is
  // never produced by the original host (samples are '/'-only).
  if (name.find('\\') != std::string::npos) return false;
  std::size_t start = 0;
  while (start <= name.size()) {
    const std::size_t slash = name.find('/', start);
    const std::string part = name.substr(
        start, slash == std::string::npos ? std::string::npos : slash - start);
    if (part == "..") return false;
    if (slash == std::string::npos) break;
    start = slash + 1;
  }
  return true;
}

bool InflateRaw(const char* data, std::size_t size, std::size_t expected,
                std::string* out) {
  out->assign(expected, '\0');
  z_stream stream{};
  stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data));
  stream.avail_in = static_cast<uInt>(size);
  stream.next_out = reinterpret_cast<Bytef*>(out->data());
  stream.avail_out = static_cast<uInt>(expected);
  if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) return false;
  const int rc = inflate(&stream, Z_FINISH);
  const bool ok = (rc == Z_STREAM_END || rc == Z_OK) &&
                  stream.total_out == expected;
  inflateEnd(&stream);
  return ok;
}

std::uint32_t Crc32Of(const std::string& data) {
  std::uint32_t crc = 0xFFFFFFFFu;
  for (unsigned char byte : data) {
    crc ^= byte;
    for (int k = 0; k < 8; ++k) {
      crc = (crc & 1) ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
    }
  }
  return crc ^ 0xFFFFFFFFu;
}

struct Entry {
  std::string name;
  std::uint16_t method = 0;
  std::uint32_t crc = 0;
  std::uint32_t compressed = 0;
  std::uint32_t plain = 0;
  std::uint32_t local_offset = 0;
};

// Caps keep a hostile or corrupt archive from exhausting storage; the
// largest original 绳包 （安卓基本库） is 145 entries / 8.4 MB plain.
constexpr std::size_t kMaxEntries = 20000;
constexpr std::uint64_t kMaxPlainTotal = 512ull * 1024 * 1024;

bool ParseArchive(const std::string& zip_path, std::string* bytes,
                  std::vector<Entry>* entries, std::string* error) {
  std::ifstream in(zip_path, std::ios::binary);
  if (!in) {
    *error = "无法打开压缩包：" + zip_path;
    return false;
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  *bytes = buffer.str();
  if (bytes->size() < 22) {
    *error = "压缩包太小，不是 ZIP";
    return false;
  }
  // Find End Of Central Directory (scan back over max comment length).
  std::size_t eocd = std::string::npos;
  const std::size_t scan = bytes->size() > 65557 ? bytes->size() - 65557 : 0;
  for (std::size_t i = bytes->size() - 22 + 1; i-- > scan;) {
    if (U32(*bytes, i) == 0x06054b50u) {
      eocd = i;
      break;
    }
  }
  if (eocd == std::string::npos) {
    *error = "找不到 ZIP 中央目录";
    return false;
  }
  const std::uint16_t count = U16(*bytes, eocd + 10);
  if (count > kMaxEntries) {
    *error = "ZIP 条目过多：" + std::to_string(count);
    return false;
  }
  std::size_t at = U32(*bytes, eocd + 16);
  std::set<std::string> seen;
  std::uint64_t plain_total = 0;
  for (std::uint16_t i = 0; i < count; ++i) {
    if (at + 46 > bytes->size() || U32(*bytes, at) != 0x02014b50u) {
      *error = "ZIP 中央目录损坏";
      return false;
    }
    Entry entry;
    const std::uint16_t flags = U16(*bytes, at + 8);
    entry.method = U16(*bytes, at + 10);
    entry.crc = U32(*bytes, at + 16);
    entry.compressed = U32(*bytes, at + 20);
    entry.plain = U32(*bytes, at + 24);
    const std::uint16_t name_len = U16(*bytes, at + 28);
    const std::uint16_t extra_len = U16(*bytes, at + 30);
    const std::uint16_t comment_len = U16(*bytes, at + 32);
    const std::uint32_t external_attr = U32(*bytes, at + 38);
    entry.local_offset = U32(*bytes, at + 42);
    if (at + 46 + name_len > bytes->size()) {
      *error = "ZIP 条目名越界";
      return false;
    }
    entry.name = bytes->substr(at + 46, name_len);
    if (flags & 0x1) {
      *error = "不支持加密 ZIP";
      return false;
    }
    if (entry.compressed == 0xFFFFFFFFu || entry.plain == 0xFFFFFFFFu) {
      *error = "不支持 ZIP64";
      return false;
    }
    if (!SafeEntryName(entry.name)) {
      *error = "ZIP 条目路径不安全：" + entry.name;
      return false;
    }
    // Unix symlink entries must never materialize inside a project or
    // the 绳包 store (later writes would follow them out).
    if (((external_attr >> 16) & 0xF000u) == 0xA000u) {
      *error = "不支持符号链接条目：" + entry.name;
      return false;
    }
    if (!seen.insert(entry.name).second) {
      *error = "ZIP 条目重名：" + entry.name;
      return false;
    }
    plain_total += entry.plain;
    if (plain_total > kMaxPlainTotal) {
      *error = "ZIP 解压后过大";
      return false;
    }
    entries->push_back(std::move(entry));
    at += 46 + name_len + extra_len + comment_len;
  }
  return true;
}

bool ReadEntryBytes(const std::string& bytes, const Entry& entry,
                    std::string* content, std::string* error) {
  const std::size_t local = entry.local_offset;
  if (local + 30 > bytes.size() || U32(bytes, local) != 0x04034b50u) {
    *error = "ZIP 本地头损坏：" + entry.name;
    return false;
  }
  const std::size_t data_at =
      local + 30 + U16(bytes, local + 26) + U16(bytes, local + 28);
  if (data_at + entry.compressed > bytes.size()) {
    *error = "ZIP 数据越界：" + entry.name;
    return false;
  }
  if (entry.method == 0) {
    if (entry.compressed != entry.plain) {
      *error = "ZIP 存储条目长度不一致：" + entry.name;
      return false;
    }
    *content = bytes.substr(data_at, entry.compressed);
  } else if (entry.method == 8) {
    if (!InflateRaw(bytes.data() + data_at, entry.compressed, entry.plain,
                    content)) {
      *error = "ZIP 解压失败：" + entry.name;
      return false;
    }
  } else {
    *error = "不支持的 ZIP 压缩方法：" + std::to_string(entry.method);
    return false;
  }
  if (Crc32Of(*content) != entry.crc) {
    *error = "ZIP 条目 CRC 校验失败：" + entry.name;
    return false;
  }
  return true;
}

// Extracts entries under dest (already created), stripping strip_prefix
// from names. Returns false with error set; caller cleans dest up.
bool ExtractEntries(const std::string& bytes,
                    const std::vector<Entry>& entries,
                    const fs::path& dest, const std::string& strip_prefix,
                    int* files, std::string* error) {
  std::error_code ec;
  for (const auto& entry : entries) {
    std::string rel = entry.name.substr(strip_prefix.size());
    if (rel.empty() || rel.back() == '/') continue;  // directory entry
    std::string content;
    if (!ReadEntryBytes(bytes, entry, &content, error)) return false;
    const fs::path out_path = dest / rel;
    fs::create_directories(out_path.parent_path(), ec);
    std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
    if (!out) {
      *error = "写入失败：" + out_path.string();
      return false;
    }
    out << content;
    if (!out) {
      *error = "写入失败：" + out_path.string();
      return false;
    }
    ++*files;
  }
  return true;
}

}  // namespace

ZipImportResult ImportProjectZip(const std::string& zip_path,
                                 const std::string& projects_dir) {
  ZipImportResult result;
  std::string bytes;
  std::vector<Entry> entries;
  if (!ParseArchive(zip_path, &bytes, &entries, &result.error)) return result;

  // Strip one shared top-level folder (typical project zip shape).
  std::string strip_prefix;
  if (!entries.empty()) {
    const std::size_t slash = entries[0].name.find('/');
    if (slash != std::string::npos) {
      const std::string top = entries[0].name.substr(0, slash + 1);
      bool shared = true;
      for (const auto& e : entries) shared = shared && e.name.rfind(top, 0) == 0;
      if (shared) strip_prefix = top;
    }
  }

  const std::string stem = fs::path(zip_path).stem().string();
  const fs::path dest = fs::path(projects_dir) / stem;
  std::error_code ec;
  if (fs::exists(dest, ec)) {
    result.error = "项目已存在：" + stem;
    return result;
  }
  fs::create_directories(dest, ec);
  if (!ExtractEntries(bytes, entries, dest, strip_prefix, &result.files,
                      &result.error)) {
    fs::remove_all(dest, ec);
    return result;
  }
  result.ok = true;
  result.project_path = dest.string();
  return result;
}

bool ListZipEntries(const std::string& zip_path,
                    std::vector<ZipEntryInfo>* entries, std::string* error) {
  std::string bytes;
  std::vector<Entry> parsed;
  if (!ParseArchive(zip_path, &bytes, &parsed, error)) return false;
  entries->clear();
  for (const auto& entry : parsed) {
    entries->push_back({entry.name, entry.plain,
                        !entry.name.empty() && entry.name.back() == '/'});
  }
  return true;
}

bool ReadZipEntry(const std::string& zip_path, const std::string& entry_name,
                  std::string* content, std::string* error) {
  std::string bytes;
  std::vector<Entry> entries;
  if (!ParseArchive(zip_path, &bytes, &entries, error)) return false;
  for (const auto& entry : entries) {
    if (entry.name == entry_name) {
      return ReadEntryBytes(bytes, entry, content, error);
    }
  }
  *error = "压缩包内没有条目：" + entry_name;
  return false;
}

bool ExtractZipArchive(const std::string& zip_path,
                       const std::string& dest_dir, int* files,
                       std::string* error) {
  *files = 0;
  std::string bytes;
  std::vector<Entry> entries;
  if (!ParseArchive(zip_path, &bytes, &entries, error)) return false;
  const fs::path dest = fs::path(dest_dir);
  std::error_code ec;
  if (fs::exists(dest, ec)) {
    *error = "目标目录已存在：" + dest_dir;
    return false;
  }
  fs::create_directories(dest, ec);
  if (ec) {
    *error = "无法创建目录：" + dest_dir;
    return false;
  }
  if (!ExtractEntries(bytes, entries, dest, "", files, error)) {
    fs::remove_all(dest, ec);
    *files = 0;
    return false;
  }
  return true;
}

namespace {

std::uint32_t Crc32(const std::string& data) {
  static std::uint32_t table[256];
  static bool ready = false;
  if (!ready) {
    for (std::uint32_t i = 0; i < 256; ++i) {
      std::uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    ready = true;
  }
  std::uint32_t crc = 0xFFFFFFFFu;
  for (unsigned char byte : data) crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
  return crc ^ 0xFFFFFFFFu;
}

}  // namespace

bool WriteZipArchive(
    const std::string& zip_path,
    const std::vector<std::pair<std::string, std::string>>& entries,
    std::string* error) {
  struct Item { std::string name; std::string data; };
  std::vector<Item> items;
  std::set<std::string> seen;
  for (const auto& [name, data] : entries) {
    if (!SafeEntryName(name) || !seen.insert(name).second) {
      if (error) *error = "非法 ZIP 条目名：" + name;
      return false;
    }
    items.push_back({name, data});
  }
  std::string zip;
  std::string central;
  auto put16 = [](std::string& out, std::uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFF));
    out.push_back(static_cast<char>(v >> 8));
  };
  auto put32 = [&put16](std::string& out, std::uint32_t v) {
    put16(out, static_cast<std::uint16_t>(v & 0xFFFF));
    put16(out, static_cast<std::uint16_t>(v >> 16));
  };
  for (const auto& item : items) {
    const std::uint32_t crc = Crc32(item.data);
    const std::uint32_t size = static_cast<std::uint32_t>(item.data.size());
    const std::uint32_t offset = static_cast<std::uint32_t>(zip.size());
    put32(zip, 0x04034b50); put16(zip, 20); put16(zip, 0x0800);  // UTF-8
    put16(zip, 0); put16(zip, 0); put16(zip, 0);                  // stored
    put32(zip, crc); put32(zip, size); put32(zip, size);
    put16(zip, static_cast<std::uint16_t>(item.name.size())); put16(zip, 0);
    zip += item.name;
    zip += item.data;
    put32(central, 0x02014b50); put16(central, 20); put16(central, 20);
    put16(central, 0x0800); put16(central, 0); put16(central, 0);
    put16(central, 0); put32(central, crc); put32(central, size);
    put32(central, size);
    put16(central, static_cast<std::uint16_t>(item.name.size()));
    put16(central, 0); put16(central, 0); put16(central, 0); put16(central, 0);
    put32(central, 0); put32(central, offset);
    central += item.name;
  }
  const std::uint32_t central_at = static_cast<std::uint32_t>(zip.size());
  zip += central;
  put32(zip, 0x06054b50); put16(zip, 0); put16(zip, 0);
  put16(zip, static_cast<std::uint16_t>(items.size()));
  put16(zip, static_cast<std::uint16_t>(items.size()));
  put32(zip, static_cast<std::uint32_t>(central.size()));
  put32(zip, central_at); put16(zip, 0);
  std::error_code ec;
  if (fs::path(zip_path).has_parent_path()) {
    fs::create_directories(fs::path(zip_path).parent_path(), ec);
  }
  std::ofstream out(zip_path, std::ios::binary | std::ios::trunc);
  if (!out) {
    if (error) *error = "写入失败：" + zip_path;
    return false;
  }
  out << zip;
  const bool ok = static_cast<bool>(out);
  if (!ok && error) *error = "写入失败：" + zip_path;
  return ok;
}

ZipExportResult ExportProjectZip(const std::string& project_path,
                                 const std::string& zip_path) {
  ZipExportResult result;
  result.zip_path = zip_path;
  const fs::path root = fs::path(project_path).lexically_normal();
  std::error_code ec;
  if (!fs::is_directory(root, ec)) {
    result.error = "工程目录不存在：" + project_path;
    return result;
  }
  const std::string top = root.filename().string();
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto& entry :
       fs::recursive_directory_iterator(root, ec)) {
    const fs::path rel = fs::relative(entry.path(), root, ec);
    const std::string first = rel.begin()->string();
    if (first == ".cache" || first == "build") continue;
    if (entry.is_directory()) {
      items.push_back({top + "/" + rel.generic_string() + "/", {}});
    } else if (entry.is_regular_file()) {
      std::ifstream in(entry.path(), std::ios::binary);
      std::ostringstream buffer;
      buffer << in.rdbuf();
      items.push_back({top + "/" + rel.generic_string(), buffer.str()});
      ++result.files;
    }
  }
  result.ok = WriteZipArchive(zip_path, items, &result.error);
  return result;
}

}  // namespace tiehuxer::core
