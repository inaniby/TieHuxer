// ZIP-only archive reader written from the ZIP format specification
// (APPNOTE) for the PluginKit compatibility surface declared in
// <huxerui/archive.h>. No Lib-Archive code is used or copied; decompression
// is zlib's raw inflate and CRC-32.

#include <huxerui/archive.h>

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <new>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace huxerui::archive {
namespace {

namespace fs = std::filesystem;

constexpr std::uint32_t kLocalHeaderSignature = 0x04034b50;
constexpr std::uint32_t kCentralHeaderSignature = 0x02014b50;
constexpr std::uint32_t kEndOfCentralDirSignature = 0x06054b50;
constexpr std::uint32_t kZip64EndSignature = 0x06064b50;
constexpr std::uint32_t kZip64LocatorSignature = 0x07064b50;
constexpr std::size_t kEndOfCentralDirSize = 22;
constexpr std::size_t kMaxCommentSize = 0xFFFF;
constexpr std::uint16_t kMethodStored = 0;
constexpr std::uint16_t kMethodDeflate = 8;
constexpr std::uint16_t kFlagEncrypted = 1u << 0;
constexpr std::uint16_t kFlagMaskedLocalHeader = 1u << 13;

ArchiveError MakeError(ArchiveErrorCode code, std::string message) {
  return ArchiveError{code, std::move(message)};
}

template <class T> Result<T, ArchiveError> Fail(ArchiveErrorCode code, std::string message) {
  return Result<T, ArchiveError>::Failure(MakeError(code, std::move(message)));
}

std::uint16_t ReadU16(const std::byte* p) {
  return static_cast<std::uint16_t>(std::to_integer<unsigned>(p[0]) |
                                    (std::to_integer<unsigned>(p[1]) << 8));
}

std::uint32_t ReadU32(const std::byte* p) {
  return static_cast<std::uint32_t>(ReadU16(p)) | (static_cast<std::uint32_t>(ReadU16(p + 2)) << 16);
}

std::uint64_t ReadU64(const std::byte* p) {
  return static_cast<std::uint64_t>(ReadU32(p)) | (static_cast<std::uint64_t>(ReadU32(p + 4)) << 32);
}

/// Random-access reads over the archive file, reopened per operation so the
/// reader itself holds no OS handle.
struct ArchiveFile {
  std::string path;
  std::uint64_t size = 0;

  bool ReadAt(std::uint64_t offset, std::size_t length, Bytes& out) const {
    out.clear();
    if (offset > size || length > size - offset) return false;
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!input) return false;
    out.resize(length);
    if (length == 0) return true;
    input.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(length));
    return input.gcount() == static_cast<std::streamsize>(length);
  }
};

bool StatArchiveFile(const std::string& path, ArchiveFile& file, ArchiveError& error) {
  std::error_code ec;
  const auto status = fs::status(path, ec);
  if (ec || !fs::exists(status)) {
    error = MakeError(ArchiveErrorCode::Io, "Cannot open archive file: " + path);
    return false;
  }
  if (!fs::is_regular_file(status)) {
    error = MakeError(ArchiveErrorCode::Io, "Archive path is not a regular file: " + path);
    return false;
  }
  const auto size = fs::file_size(path, ec);
  if (ec) {
    error = MakeError(ArchiveErrorCode::Io, "Cannot stat archive file: " + path);
    return false;
  }
  file = ArchiveFile{path, size};
  return true;
}

/// Validates an archive-controlled entry path. On success `core_path` is the
/// path without a trailing directory slash and `is_directory` reflects that
/// slash. Entry names are treated as byte strings (UTF-8 when flag bit 11
/// is set); only structural safety is enforced here.
bool ValidateEntryPath(const std::string& path, std::string& core_path, bool& is_directory,
                       ArchiveError& error) {
  auto unsafe = [&](const char* reason) {
    error = MakeError(ArchiveErrorCode::UnsafePath,
                      std::string("Unsafe archive entry path (") + reason + "): " + path);
    return false;
  };
  if (path.empty()) return unsafe("empty");
  for (const unsigned char c : path) {
    if (c == '\0' || c == '\\' || c < 0x20 || c == 0x7F) return unsafe("control, NUL or backslash");
  }
  if (path.front() == '/') return unsafe("absolute");
  if (path.size() >= 2 && path[1] == ':' &&
      ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))) {
    return unsafe("drive-absolute");
  }
  is_directory = path.back() == '/';
  core_path = is_directory ? path.substr(0, path.size() - 1) : path;
  if (core_path.empty()) return unsafe("empty");
  std::size_t begin = 0;
  while (begin <= core_path.size()) {
    const std::size_t slash = core_path.find('/', begin);
    const std::string_view segment(core_path.data() + begin,
                                   (slash == std::string::npos ? core_path.size() : slash) - begin);
    if (segment.empty() || segment == "." || segment == "..") return unsafe("empty, . or .. segment");
    if (slash == std::string::npos) break;
    begin = slash + 1;
  }
  return true;
}

std::string CorePath(const std::string& path) {
  return (!path.empty() && path.back() == '/') ? path.substr(0, path.size() - 1) : path;
}

} // namespace

ArchiveReader::ArchiveReader(std::string archive_path, ArchiveReadOptions options,
                             std::vector<Entry> entries, std::uint64_t central_directory_offset)
    : archive_path_(std::move(archive_path)), options_(options), entries_(std::move(entries)),
      central_directory_offset_(central_directory_offset) {}

Result<ArchiveReader, ArchiveError> ArchiveReader::Open(const File& file, ArchiveReadOptions options) try {
  ArchiveFile archive;
  ArchiveError error{ArchiveErrorCode::Io, {}};
  if (!StatArchiveFile(file.Path(), archive, error)) {
    return Result<ArchiveReader, ArchiveError>::Failure(std::move(error));
  }
  if (archive.size < kEndOfCentralDirSize) {
    return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive, "File is too small to be a ZIP archive");
  }

  // Locate the End Of Central Directory record: the last signature in the
  // tail window whose comment length reaches exactly to end of file.
  const std::size_t tail_size = static_cast<std::size_t>(
      std::min<std::uint64_t>(archive.size, kEndOfCentralDirSize + kMaxCommentSize));
  Bytes tail;
  if (!archive.ReadAt(archive.size - tail_size, tail_size, tail)) {
    return Fail<ArchiveReader>(ArchiveErrorCode::Io, "Cannot read archive tail: " + archive.path);
  }
  std::size_t eocd_in_tail = tail_size; // sentinel: not found
  for (std::size_t i = tail_size - kEndOfCentralDirSize + 1; i-- > 0;) {
    if (ReadU32(tail.data() + i) != kEndOfCentralDirSignature) continue;
    const std::uint16_t comment_size = ReadU16(tail.data() + i + 20);
    if (i + kEndOfCentralDirSize + comment_size == tail_size) {
      eocd_in_tail = i;
      break;
    }
  }
  if (eocd_in_tail == tail_size) {
    return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive,
                               "No ZIP end-of-central-directory record found");
  }
  const std::byte* eocd = tail.data() + eocd_in_tail;
  const std::uint64_t eocd_offset = archive.size - tail_size + eocd_in_tail;
  const std::uint16_t disk_number = ReadU16(eocd + 4);
  const std::uint16_t central_disk = ReadU16(eocd + 6);
  std::uint64_t entries_on_disk = ReadU16(eocd + 8);
  std::uint64_t entry_count = ReadU16(eocd + 10);
  std::uint64_t central_size = ReadU32(eocd + 12);
  std::uint64_t central_offset = ReadU32(eocd + 16);
  if (disk_number != 0 || central_disk != 0) {
    return Fail<ArchiveReader>(ArchiveErrorCode::Unsupported, "Multi-disk ZIP archives are not supported");
  }

  std::uint64_t central_limit = eocd_offset; // central directory must end by here
  if (entry_count == 0xFFFF || central_size == 0xFFFFFFFFu || central_offset == 0xFFFFFFFFu) {
    // ZIP64: locator sits immediately before the EOCD record.
    if (eocd_offset < 20) {
      return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive, "Missing ZIP64 locator");
    }
    Bytes locator;
    if (!archive.ReadAt(eocd_offset - 20, 20, locator) ||
        ReadU32(locator.data()) != kZip64LocatorSignature) {
      return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive, "Missing ZIP64 locator");
    }
    if (ReadU32(locator.data() + 4) != 0 || ReadU32(locator.data() + 16) > 1) {
      return Fail<ArchiveReader>(ArchiveErrorCode::Unsupported, "Multi-disk ZIP archives are not supported");
    }
    const std::uint64_t zip64_offset = ReadU64(locator.data() + 8);
    Bytes record;
    if (!archive.ReadAt(zip64_offset, 56, record) ||
        ReadU32(record.data()) != kZip64EndSignature || ReadU64(record.data() + 4) < 44 ||
        zip64_offset + 12 + ReadU64(record.data() + 4) > eocd_offset - 20) {
      return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive, "Malformed ZIP64 end record");
    }
    if (ReadU32(record.data() + 16) != 0 || ReadU32(record.data() + 20) != 0) {
      return Fail<ArchiveReader>(ArchiveErrorCode::Unsupported, "Multi-disk ZIP archives are not supported");
    }
    entries_on_disk = ReadU64(record.data() + 24);
    entry_count = ReadU64(record.data() + 32);
    central_size = ReadU64(record.data() + 40);
    central_offset = ReadU64(record.data() + 48);
    central_limit = zip64_offset;
  }
  if (entries_on_disk != entry_count) {
    return Fail<ArchiveReader>(ArchiveErrorCode::Unsupported, "Multi-disk ZIP archives are not supported");
  }
  if (entry_count > options.max_entries) {
    return Fail<ArchiveReader>(ArchiveErrorCode::LimitExceeded,
                               "Archive entry count " + std::to_string(entry_count) +
                                   " exceeds the limit of " + std::to_string(options.max_entries));
  }
  if (central_offset > central_limit || central_size > central_limit - central_offset) {
    return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive,
                               "Central directory lies outside the archive");
  }

  Bytes central;
  if (!archive.ReadAt(central_offset, static_cast<std::size_t>(central_size), central)) {
    return Fail<ArchiveReader>(ArchiveErrorCode::Io, "Cannot read central directory: " + archive.path);
  }

  std::vector<Entry> entries;
  entries.reserve(static_cast<std::size_t>(entry_count));
  std::unordered_map<std::string, bool> seen; // core path -> is_directory
  std::size_t pos = 0;
  for (std::uint64_t index = 0; index < entry_count; ++index) {
    if (central.size() - pos < 46) {
      return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive, "Truncated central directory");
    }
    const std::byte* header = central.data() + pos;
    if (ReadU32(header) != kCentralHeaderSignature) {
      return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive, "Bad central directory signature");
    }
    const std::uint16_t version_made_by = ReadU16(header + 4);
    const std::uint16_t name_size = ReadU16(header + 28);
    const std::uint16_t extra_size = ReadU16(header + 30);
    const std::uint16_t comment_size = ReadU16(header + 32);
    const std::size_t record_size = 46u + name_size + extra_size + comment_size;
    if (record_size > central.size() - pos) {
      return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive, "Truncated central directory entry");
    }

    Entry entry;
    entry.flags = ReadU16(header + 8);
    entry.method = ReadU16(header + 10);
    entry.crc32 = ReadU32(header + 16);
    entry.compressed_size = ReadU32(header + 20);
    entry.uncompressed_size = ReadU32(header + 24);
    std::uint32_t disk_start = ReadU16(header + 34);
    const std::uint32_t external_attrs = ReadU32(header + 38);
    entry.local_header_offset = ReadU32(header + 42);
    entry.path.assign(reinterpret_cast<const char*>(header + 46), name_size);

    // ZIP64 extra field supplies the real values for sentinel fields, in
    // uncompressed / compressed / local-offset / disk-start order.
    const std::byte* extra = header + 46 + name_size;
    const std::byte* const extra_end = extra + extra_size;
    while (extra_end - extra >= 4) {
      const std::uint16_t field_id = ReadU16(extra);
      const std::uint16_t field_size = ReadU16(extra + 2);
      extra += 4;
      if (field_size > extra_end - extra) {
        return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive, "Truncated central extra field");
      }
      if (field_id == 0x0001) {
        const std::byte* value = extra;
        const std::byte* const value_end = extra + field_size;
        auto take_u64 = [&](std::uint64_t& target) {
          if (value_end - value < 8) return false;
          target = ReadU64(value);
          value += 8;
          return true;
        };
        bool ok = true;
        if (entry.uncompressed_size == 0xFFFFFFFFu) ok = take_u64(entry.uncompressed_size);
        if (ok && entry.compressed_size == 0xFFFFFFFFu) ok = take_u64(entry.compressed_size);
        if (ok && entry.local_header_offset == 0xFFFFFFFFu) ok = take_u64(entry.local_header_offset);
        if (ok && disk_start == 0xFFFF) {
          if (value_end - value < 4) {
            ok = false;
          } else {
            disk_start = ReadU32(value);
          }
        }
        if (!ok) {
          return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive, "Truncated ZIP64 extra field");
        }
      }
      extra += field_size;
    }
    if (disk_start != 0) {
      return Fail<ArchiveReader>(ArchiveErrorCode::Unsupported, "Multi-disk ZIP archives are not supported");
    }
    if (entry.local_header_offset >= central_offset && entry_count > 0 && central_offset > 0) {
      return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive,
                                 "Local header offset points into the central directory: " + entry.path);
    }

    std::string core_path;
    bool path_is_directory = false;
    if (!ValidateEntryPath(entry.path, core_path, path_is_directory, error)) {
      return Result<ArchiveReader, ArchiveError>::Failure(std::move(error));
    }
    entry.is_directory = path_is_directory;

    // Entry type from external attributes. Unix creators store the mode in
    // the high half; links and device-like entries must never materialize.
    const unsigned host_os = version_made_by >> 8;
    if (host_os == 3) { // Unix
      const std::uint32_t mode = external_attrs >> 16;
      const std::uint32_t type = mode & 0xF000;
      if (type == 0xA000) {
        return Fail<ArchiveReader>(ArchiveErrorCode::UnsafePath,
                                   "Symbolic link entries are not allowed: " + entry.path);
      }
      if (type != 0 && type != 0x8000 && type != 0x4000) {
        return Fail<ArchiveReader>(ArchiveErrorCode::UnsafePath,
                                   "Non-regular archive entry: " + entry.path);
      }
      if (type == 0x4000) entry.is_directory = true;
      if (type == 0x8000 && path_is_directory) {
        return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive,
                                   "Regular file entry with a directory path: " + entry.path);
      }
    } else if ((external_attrs & 0x10) != 0) { // DOS directory attribute
      entry.is_directory = true;
    }
    if (entry.is_directory && entry.uncompressed_size != 0) {
      return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive,
                                 "Directory entry with file data: " + entry.path);
    }
    if (!seen.emplace(core_path, entry.is_directory).second) {
      return Fail<ArchiveReader>(ArchiveErrorCode::DuplicateEntry,
                                 "Duplicate archive entry path: " + entry.path);
    }
    entries.push_back(std::move(entry));
    pos += record_size;
  }
  if (pos != central.size()) {
    return Fail<ArchiveReader>(ArchiveErrorCode::InvalidArchive,
                               "Central directory size does not match its entries");
  }
  // A file entry must not double as another entry's parent directory.
  for (const Entry& entry : entries) {
    const std::string core = CorePath(entry.path);
    for (std::size_t slash = core.find('/'); slash != std::string::npos;
         slash = core.find('/', slash + 1)) {
      const auto ancestor = seen.find(core.substr(0, slash));
      if (ancestor != seen.end() && !ancestor->second) {
        return Fail<ArchiveReader>(ArchiveErrorCode::DuplicateEntry,
                                   "Archive entry is both a file and a directory: " +
                                       core.substr(0, slash));
      }
    }
  }

  return Result<ArchiveReader, ArchiveError>::Success(
      ArchiveReader(archive.path, options, std::move(entries), central_offset));
} catch (const std::bad_alloc&) {
  return Fail<ArchiveReader>(ArchiveErrorCode::LimitExceeded, "Archive is too large to open");
}

const ArchiveReader::Entry* ArchiveReader::FindEntry(std::string_view path) const {
  // Callers name directories without the trailing slash ZIP entries carry
  // (PluginKit extracts "targets/android-arm64-v8a"); match on core path.
  std::string_view core = path;
  while (!core.empty() && core.back() == '/') core.remove_suffix(1);
  for (const Entry& entry : entries_) {
    if (CorePath(entry.path) == core) return &entry;
  }
  return nullptr;
}

Result<Bytes, ArchiveError> ArchiveReader::ReadEntryData(const Entry& entry) const {
  if (entry.is_directory) {
    return Fail<Bytes>(ArchiveErrorCode::InvalidArchive, "Entry is a directory: " + entry.path);
  }
  if ((entry.flags & kFlagEncrypted) != 0 || (entry.flags & kFlagMaskedLocalHeader) != 0) {
    return Fail<Bytes>(ArchiveErrorCode::Unsupported, "Encrypted entries are not supported: " + entry.path);
  }
  if (entry.method != kMethodStored && entry.method != kMethodDeflate) {
    return Fail<Bytes>(ArchiveErrorCode::Unsupported,
                       "Unsupported compression method " + std::to_string(entry.method) +
                           " for entry: " + entry.path);
  }
  const std::uint64_t remaining =
      options_.max_output_bytes > output_bytes_used_ ? options_.max_output_bytes - output_bytes_used_ : 0;
  if (entry.uncompressed_size > remaining) {
    return Fail<Bytes>(ArchiveErrorCode::LimitExceeded,
                       "Entry " + entry.path + " (" + std::to_string(entry.uncompressed_size) +
                           " bytes) exceeds the remaining output budget of " +
                           std::to_string(remaining) + " bytes");
  }
  if (entry.method == kMethodStored && entry.compressed_size != entry.uncompressed_size) {
    return Fail<Bytes>(ArchiveErrorCode::InvalidArchive,
                       "Stored entry size mismatch: " + entry.path);
  }

  ArchiveFile archive;
  ArchiveError error{ArchiveErrorCode::Io, {}};
  if (!StatArchiveFile(archive_path_, archive, error)) {
    return Result<Bytes, ArchiveError>::Failure(std::move(error));
  }
  Bytes local;
  if (!archive.ReadAt(entry.local_header_offset, 30, local) ||
      ReadU32(local.data()) != kLocalHeaderSignature) {
    return Fail<Bytes>(ArchiveErrorCode::InvalidArchive, "Bad local header for entry: " + entry.path);
  }
  const std::uint16_t local_name_size = ReadU16(local.data() + 26);
  const std::uint16_t local_extra_size = ReadU16(local.data() + 28);
  if (ReadU16(local.data() + 8) != entry.method) {
    return Fail<Bytes>(ArchiveErrorCode::InvalidArchive,
                       "Local and central methods differ for entry: " + entry.path);
  }
  Bytes local_name;
  if (!archive.ReadAt(entry.local_header_offset + 30, local_name_size, local_name) ||
      local_name.size() != entry.path.size() ||
      std::memcmp(local_name.data(), entry.path.data(), entry.path.size()) != 0) {
    return Fail<Bytes>(ArchiveErrorCode::InvalidArchive,
                       "Local and central names differ for entry: " + entry.path);
  }
  const std::uint64_t data_offset =
      entry.local_header_offset + 30 + local_name_size + local_extra_size;
  if (data_offset > central_directory_offset_ ||
      entry.compressed_size > central_directory_offset_ - data_offset) {
    return Fail<Bytes>(ArchiveErrorCode::InvalidArchive,
                       "Entry data lies outside the archive: " + entry.path);
  }

  std::ifstream input(archive_path_, std::ios::binary);
  if (!input) {
    return Fail<Bytes>(ArchiveErrorCode::Io, "Cannot open archive file: " + archive_path_);
  }
  input.seekg(static_cast<std::streamoff>(data_offset), std::ios::beg);
  if (!input) {
    return Fail<Bytes>(ArchiveErrorCode::Io, "Cannot seek in archive file: " + archive_path_);
  }

  // One scratch byte for empty entries so inflate always has somewhere to
  // point next_out; resized back to the declared size before the CRC check.
  Bytes output(static_cast<std::size_t>(entry.uncompressed_size == 0 ? 1 : entry.uncompressed_size));
  std::uint64_t compressed_left = entry.compressed_size;
  std::array<char, 64 * 1024> chunk{};

  if (entry.method == kMethodStored) {
    std::size_t written = 0;
    while (compressed_left > 0) {
      const std::size_t want =
          static_cast<std::size_t>(std::min<std::uint64_t>(compressed_left, chunk.size()));
      input.read(chunk.data(), static_cast<std::streamsize>(want));
      if (input.gcount() != static_cast<std::streamsize>(want)) {
        return Fail<Bytes>(ArchiveErrorCode::InvalidArchive, "Truncated entry data: " + entry.path);
      }
      std::memcpy(output.data() + written, chunk.data(), want);
      written += want;
      compressed_left -= want;
    }
  } else {
    z_stream stream{};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
      return Fail<Bytes>(ArchiveErrorCode::Io, "Cannot initialize zlib inflate");
    }
    stream.next_out = reinterpret_cast<Bytef*>(output.data());
    stream.avail_out = static_cast<uInt>(
        std::max<std::uint64_t>(1, std::min<std::uint64_t>(entry.uncompressed_size, UINT32_MAX)));
    // Feed output in slices so entries above 4 GiB still inflate through
    // zlib's 32-bit avail_out.
    std::uint64_t produced = 0;
    int status = Z_OK;
    while (status == Z_OK) {
      if (stream.avail_in == 0) {
        if (compressed_left == 0) {
          status = Z_BUF_ERROR;
          break;
        }
        const std::size_t want =
            static_cast<std::size_t>(std::min<std::uint64_t>(compressed_left, chunk.size()));
        input.read(chunk.data(), static_cast<std::streamsize>(want));
        if (input.gcount() != static_cast<std::streamsize>(want)) {
          inflateEnd(&stream);
          return Fail<Bytes>(ArchiveErrorCode::InvalidArchive, "Truncated entry data: " + entry.path);
        }
        compressed_left -= want;
        stream.next_in = reinterpret_cast<Bytef*>(chunk.data());
        stream.avail_in = static_cast<uInt>(want);
      }
      const uInt avail_out_before = stream.avail_out;
      status = inflate(&stream, Z_NO_FLUSH);
      produced += avail_out_before - stream.avail_out;
      if (status == Z_OK && stream.avail_out == 0 && produced < entry.uncompressed_size) {
        stream.next_out = reinterpret_cast<Bytef*>(output.data() + produced);
        stream.avail_out = static_cast<uInt>(
            std::min<std::uint64_t>(entry.uncompressed_size - produced, UINT32_MAX));
      } else if (status == Z_OK && stream.avail_out == 0 && stream.avail_in > 0) {
        // Output full but input remains: the entry expands past its
        // declared size (or carries trailing garbage).
        status = Z_DATA_ERROR;
      }
    }
    const std::uint64_t consumed = entry.compressed_size - compressed_left - stream.avail_in;
    inflateEnd(&stream);
    if (status != Z_STREAM_END || produced != entry.uncompressed_size ||
        consumed != entry.compressed_size) {
      return Fail<Bytes>(ArchiveErrorCode::InvalidArchive,
                         "Deflate stream does not match the entry header: " + entry.path);
    }
  }

  output.resize(static_cast<std::size_t>(entry.uncompressed_size));
  // crc32() takes a 32-bit length; fold the output in slices.
  uLong full_crc = crc32(0L, Z_NULL, 0);
  for (std::size_t offset = 0; offset < output.size();) {
    const std::size_t slice = std::min<std::size_t>(output.size() - offset, UINT32_MAX);
    full_crc = crc32(full_crc, reinterpret_cast<const Bytef*>(output.data() + offset),
                     static_cast<uInt>(slice));
    offset += slice;
  }
  if (static_cast<std::uint32_t>(full_crc) != entry.crc32) {
    return Fail<Bytes>(ArchiveErrorCode::InvalidArchive, "CRC-32 mismatch for entry: " + entry.path);
  }
  return Result<Bytes, ArchiveError>::Success(std::move(output));
}

Result<Bytes, ArchiveError> ArchiveReader::ReadEntry(std::string_view path) const try {
  const Entry* entry = FindEntry(path);
  if (entry == nullptr) {
    return Fail<Bytes>(ArchiveErrorCode::NotFound, "Entry not found in archive: " + std::string(path));
  }
  auto data = ReadEntryData(*entry);
  if (data.Succeeded()) output_bytes_used_ += entry->uncompressed_size;
  return data;
} catch (const std::bad_alloc&) {
  return Fail<Bytes>(ArchiveErrorCode::LimitExceeded, "Entry is too large to read into memory");
}

Result<void, ArchiveError> ArchiveReader::ExtractEntries(std::span<const std::string_view> paths,
                                                          const File& destination) const try {
  std::vector<const Entry*> requested;
  requested.reserve(paths.size());
  std::unordered_set<std::string_view> seen_paths;
  std::uint64_t total_output = 0;
  for (const std::string_view path : paths) {
    if (!seen_paths.insert(path).second) {
      return Fail<void>(ArchiveErrorCode::DuplicateEntry,
                        "Entry requested twice for extraction: " + std::string(path));
    }
    // A requested directory extracts its whole subtree: PluginKit asks
    // for "targets/android-arm64-v8a" and expects plugin.json/plugin.so
    // under it, with or without an explicit directory entry in the ZIP.
    std::string_view core = path;
    while (!core.empty() && core.back() == '/') core.remove_suffix(1);
    bool matched = false;
    for (const Entry& candidate : entries_) {
      const std::string candidate_core = CorePath(candidate.path);
      const bool in_subtree =
          candidate_core.size() > core.size() &&
          candidate_core.compare(0, core.size(), core) == 0 &&
          candidate_core[core.size()] == '/';
      if (candidate_core != core && !in_subtree) continue;
      matched = true;
      if (std::find(requested.begin(), requested.end(), &candidate) != requested.end()) continue;
      if (!candidate.is_directory) {
        if (candidate.uncompressed_size >
            options_.max_output_bytes - std::min(total_output, options_.max_output_bytes)) {
          return Fail<void>(ArchiveErrorCode::LimitExceeded,
                            "Extraction exceeds the output budget of " +
                                std::to_string(options_.max_output_bytes) + " bytes");
        }
        total_output += candidate.uncompressed_size;
      }
      requested.push_back(&candidate);
    }
    if (!matched) {
      return Fail<void>(ArchiveErrorCode::NotFound, "Entry not found in archive: " + std::string(path));
    }
  }
  const std::uint64_t remaining =
      options_.max_output_bytes > output_bytes_used_ ? options_.max_output_bytes - output_bytes_used_ : 0;
  if (total_output > remaining) {
    return Fail<void>(ArchiveErrorCode::LimitExceeded,
                      "Extraction (" + std::to_string(total_output) +
                          " bytes) exceeds the remaining output budget of " +
                          std::to_string(remaining) + " bytes");
  }

  const fs::path root(destination.Path());
  std::error_code ec;
  const auto root_status = fs::symlink_status(root, ec);
  if (!ec && fs::exists(root_status)) {
    if (fs::is_symlink(root_status)) {
      return Fail<void>(ArchiveErrorCode::UnsafePath,
                        "Extraction destination is a symbolic link: " + root.string());
    }
    if (!fs::is_directory(root_status)) {
      return Fail<void>(ArchiveErrorCode::Io,
                        "Extraction destination is not a directory: " + root.string());
    }
  } else if (!fs::create_directories(root, ec) && ec) {
    return Fail<void>(ArchiveErrorCode::Io, "Cannot create extraction destination: " + root.string());
  }

  auto target_path = [&](const Entry& entry) {
    fs::path target = root;
    const std::string core = CorePath(entry.path);
    std::size_t begin = 0;
    while (begin < core.size()) {
      const std::size_t slash = core.find('/', begin);
      target /= core.substr(begin, (slash == std::string::npos ? core.size() : slash) - begin);
      if (slash == std::string::npos) break;
      begin = slash + 1;
    }
    return target;
  };

  // Preflight every destination before writing anything, so a collision or
  // a planted link fails the whole extraction instead of half of it.
  for (const Entry* entry : requested) {
    const fs::path target = target_path(*entry);
    fs::path current = root;
    const fs::path relative = target.lexically_relative(root);
    for (auto it = relative.begin(); it != relative.end(); ++it) {
      current /= *it;
      const bool is_final = std::next(it) == relative.end();
      std::error_code status_ec;
      const auto status = fs::symlink_status(current, status_ec);
      if (status_ec || !fs::exists(status)) continue; // will be created
      if (fs::is_symlink(status)) {
        return Fail<void>(ArchiveErrorCode::UnsafePath,
                          "Extraction path crosses a symbolic link: " + current.string());
      }
      if (!is_final && !fs::is_directory(status)) {
        return Fail<void>(ArchiveErrorCode::AlreadyExists,
                          "Extraction path is blocked by a non-directory: " + current.string());
      }
      if (is_final && !entry->is_directory) {
        return Fail<void>(ArchiveErrorCode::AlreadyExists,
                          "Extraction would overwrite an existing entry: " + current.string());
      }
      if (is_final && entry->is_directory && !fs::is_directory(status)) {
        return Fail<void>(ArchiveErrorCode::AlreadyExists,
                          "Extraction directory is blocked by a non-directory: " + current.string());
      }
    }
  }

  for (const Entry* entry : requested) {
    const fs::path target = target_path(*entry);
    const fs::path parent = entry->is_directory ? target : target.parent_path();
    // Create intermediate directories one level at a time, re-checking each
    // level so a link planted after preflight is still refused.
    fs::path current = root;
    const fs::path relative_parent = parent.lexically_relative(root);
    for (const auto& segment : relative_parent) {
      if (segment == ".") continue;
      current /= segment;
      std::error_code status_ec;
      const auto status = fs::symlink_status(current, status_ec);
      if (!status_ec && fs::exists(status)) {
        if (fs::is_symlink(status) || !fs::is_directory(status)) {
          return Fail<void>(ArchiveErrorCode::UnsafePath,
                            "Extraction path crosses a non-directory: " + current.string());
        }
        continue;
      }
      if (!fs::create_directory(current, status_ec) && status_ec) {
        return Fail<void>(ArchiveErrorCode::Io, "Cannot create directory: " + current.string());
      }
    }
    if (entry->is_directory) continue;

    auto data = ReadEntryData(*entry);
    if (!data.Succeeded()) return Result<void, ArchiveError>::Failure(data.Error());

    const std::string target_text = target.string();
    std::FILE* output = std::fopen(target_text.c_str(), "wbx"); // exclusive create: never overwrite
    if (output == nullptr) {
      if (errno == EEXIST) {
        return Fail<void>(ArchiveErrorCode::AlreadyExists,
                          "Extraction would overwrite an existing entry: " + target_text);
      }
      return Fail<void>(ArchiveErrorCode::Io, "Cannot create extracted file: " + target_text);
    }
    bool write_ok = data.Value().empty() ||
                    std::fwrite(data.Value().data(), 1, data.Value().size(), output) ==
                        data.Value().size();
    if (std::fclose(output) != 0) write_ok = false;
    if (!write_ok) {
      std::error_code remove_ec;
      fs::remove(target, remove_ec);
      return Fail<void>(ArchiveErrorCode::Io, "Cannot write extracted file: " + target_text);
    }
    output_bytes_used_ += entry->uncompressed_size;
  }
  return Result<void, ArchiveError>::Success();
} catch (const std::bad_alloc&) {
  return Fail<void>(ArchiveErrorCode::LimitExceeded, "Extraction is too large to complete in memory");
}

} // namespace huxerui::archive
