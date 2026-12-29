#include "plugin_core.h"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "plugin_builtin.h"
#include "plugin_sha256.h"
#include "zip_import.h"

namespace tiehuxer::core::plugin {
namespace fs = std::filesystem;
namespace {


bool ReadFileBytes(const fs::path& path, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::ostringstream buffer;
  buffer << in.rdbuf();
  *out = buffer.str();
  return true;
}

bool WriteFileBytes(const fs::path& path, const std::string& content) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out << content;
  return static_cast<bool>(out);
}

bool HasZipExtension(const std::string& path) {
  const std::string ext = fs::path(path).extension().string();
  return ext == ".zip" || ext == ".hpk" || ext == ".rmx" ||
         ext == ".ZIP" || ext == ".HPK" || ext == ".RMX";
}

std::uint16_t ZipU16(const std::string& b, std::size_t at) {
  return static_cast<std::uint16_t>(
      static_cast<unsigned char>(b[at]) |
      (static_cast<unsigned char>(b[at + 1]) << 8));
}
std::uint32_t ZipU32(const std::string& b, std::size_t at) {
  return static_cast<std::uint32_t>(static_cast<unsigned char>(b[at])) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 1]))
          << 8) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 2]))
          << 16) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(b[at + 3]))
          << 24);
}

// Pre-scan a ZIP bundle's central directory for the package caps
// before anything is inflated, so a hostile bundle cannot make the
// extractor allocate unbounded memory. Extraction itself reuses the
// project ZIP importer (stored+deflate, traversal/encryption/zip64
// rejected there).
std::string PrescanZipCaps(const std::string& zip_path) {
  std::string bytes;
  if (!ReadFileBytes(zip_path, &bytes)) return "无法打开插件包：" + zip_path;
  if (bytes.size() < 22) return "插件包太小，不是 ZIP bundle";
  std::size_t eocd = std::string::npos;
  const std::size_t scan = bytes.size() > 65557 ? bytes.size() - 65557 : 0;
  for (std::size_t i = bytes.size() - 22 + 1; i-- > scan;) {
    if (ZipU32(bytes, i) == 0x06054b50u) {
      eocd = i;
      break;
    }
  }
  if (eocd == std::string::npos) return "找不到 ZIP 中央目录，不是合法插件包";
  const std::uint16_t count = ZipU16(bytes, eocd + 10);
  if (count > kMaxPackageFiles) {
    return "插件包文件数 " + std::to_string(count) + " 超过上限 " +
           std::to_string(kMaxPackageFiles);
  }
  std::size_t at = ZipU32(bytes, eocd + 16);
  std::uint64_t total_plain = 0;
  for (std::uint16_t i = 0; i < count; ++i) {
    if (at + 46 > bytes.size() || ZipU32(bytes, at) != 0x02014b50u) {
      return "ZIP 中央目录损坏";
    }
    const std::uint32_t plain = ZipU32(bytes, at + 24);
    if (plain > kMaxPackageFileBytes) {
      return "插件包内单个文件超过上限 " +
             std::to_string(kMaxPackageFileBytes / (1024 * 1024)) + " MiB";
    }
    total_plain += plain;
    if (total_plain > kMaxPackageBytes) {
      return "插件包解压后总大小超过上限 " +
             std::to_string(kMaxPackageBytes / (1024 * 1024)) + " MiB";
    }
    at += 46 + ZipU16(bytes, at + 28) + ZipU16(bytes, at + 30) +
          ZipU16(bytes, at + 32);
  }
  return "";
}

// Extracts a zip bundle into <root>/.staging/<stem> (replacing any
// previous staging of the same stem). Returns the extracted dir.
bool ExtractBundle(const std::string& root, const std::string& zip_path,
                   std::string* extracted_dir, std::string* error) {
  const std::string prescan = PrescanZipCaps(zip_path);
  if (!prescan.empty()) {
    *error = prescan;
    return false;
  }
  const fs::path staging = fs::path(root) / ".staging";
  std::error_code ec;
  fs::create_directories(staging, ec);
  const fs::path dest = staging / fs::path(zip_path).stem();
  fs::remove_all(dest, ec);
  const ZipImportResult imported =
      ImportProjectZip(zip_path, staging.string());
  if (!imported.ok) {
    *error = imported.error;
    return false;
  }
  *extracted_dir = imported.project_path;
  return true;
}

bool CopyTree(const fs::path& from, const fs::path& to, std::string* error) {
  std::error_code ec;
  fs::create_directories(to, ec);
  for (const auto& entry : fs::recursive_directory_iterator(from, ec)) {
    if (entry.is_symlink(ec)) {
      *error = "插件包含符号链接，拒绝安装：" + entry.path().string();
      return false;
    }
    const fs::path rel = fs::relative(entry.path(), from, ec);
    if (entry.is_directory(ec)) {
      fs::create_directories(to / rel, ec);
    } else if (entry.is_regular_file(ec)) {
      fs::create_directories((to / rel).parent_path(), ec);
      fs::copy_file(entry.path(), to / rel,
                    fs::copy_options::overwrite_existing, ec);
      if (ec) {
        *error = "复制插件文件失败：" + rel.generic_string();
        return false;
      }
    }
  }
  return true;
}

std::string BundleFileName(const PluginManifest& manifest) {
  std::string base = manifest.name.empty() ? manifest.id : manifest.name;
  for (char& c : base) {
    if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
        c == '"' || c == '<' || c == '>' || c == '|') {
      c = '_';
    }
  }
  if (base.empty() || base == "." || base == "..") base = manifest.id;
  return base + ".rmx";
}

// Writes Programs/<id>/program.json: manifest + file + enabled
// (only when disabled; absent = enabled, original form).
bool WriteProgramJson(const fs::path& program_dir,
                      const PluginManifest& manifest,
                      const std::string& file, bool enabled,
                      std::string* error) {
  PluginManifest out = manifest;
  out.file = file;
  out.has_enabled = !enabled;
  out.enabled = enabled;
  if (!WriteFileBytes(program_dir / "program.json",
                      SerializeJson(out.ToJson()) + "\n")) {
    *error = "写入 Programs program.json 失败：" + program_dir.string();
    return false;
  }
  return true;
}

// Synthesizes the retained .rmx bundle from an extracted snapshot
// (directory-form installs / legacy migration have no bundle).
bool WriteBundleFromSnapshot(const fs::path& snapshot,
                             const fs::path& bundle_path,
                             std::string* error) {
  std::vector<std::pair<std::string, std::string>> entries;
  std::error_code ec;
  for (const auto& entry :
       fs::recursive_directory_iterator(snapshot, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    std::string content;
    if (!ReadFileBytes(entry.path(), &content)) {
      *error = "读取插件快照失败：" + entry.path().string();
      return false;
    }
    entries.push_back(
        {fs::relative(entry.path(), snapshot, ec).generic_string(),
         std::move(content)});
  }
  std::sort(entries.begin(), entries.end());
  return WriteZipArchive(bundle_path.string(), entries, error);
}

}  // namespace

PluginManager::PluginManager(std::string root) : root_(std::move(root)) {}

std::string PluginManager::programs_dir() const {
  return (fs::path(root_) / "Programs").string();
}
std::string PluginManager::legacy_dir() const {
  return (fs::path(root_) / "plugins").string();
}
std::string PluginManager::program_dir(
    const std::string& plugin_id) const {
  return (fs::path(programs_dir()) / plugin_id).string();
}
std::string PluginManager::registry_path() const {
  return (fs::path(legacy_dir()) / "registry.json").string();
}
std::string PluginManager::package_dir(const std::string& plugin_id) const {
  if (IsBuiltinPluginId(plugin_id))
    return BuiltinPackageDir(legacy_dir(), plugin_id);
  return (fs::path(program_dir(plugin_id)) / "package").string();
}
std::string PluginManager::data_dir(const std::string& plugin_id) const {
  // Host-private form (audit A6: original data location
  // unverified); retained under plugins/ on purpose.
  return (fs::path(legacy_dir()) / "data" / plugin_id).string();
}

InspectResult PluginManager::InspectDirectory(
    const std::string& dir, const std::string& source_path,
    bool source_is_zip) const {
  InspectResult result;
  result.source_path = source_path;
  result.source_is_zip = source_is_zip;
  std::error_code ec;
  const fs::path root = fs::path(dir);
  if (!fs::is_directory(root, ec)) {
    result.errors.push_back("插件包目录不存在：" + dir);
    return result;
  }
  std::vector<std::string> files;
  for (const auto& entry : fs::recursive_directory_iterator(root, ec)) {
    if (entry.is_symlink(ec)) {
      result.errors.push_back("插件包含符号链接，拒绝：" +
                              fs::relative(entry.path(), root, ec)
                                  .generic_string());
      continue;
    }
    if (!entry.is_regular_file(ec)) continue;
    files.push_back(fs::relative(entry.path(), root, ec).generic_string());
  }
  std::sort(files.begin(), files.end());
  result.files = files;
  if (files.size() > kMaxPackageFiles) {
    result.errors.push_back("插件包文件数 " + std::to_string(files.size()) +
                            " 超过上限 " +
                            std::to_string(kMaxPackageFiles));
  }

  Sha256 digest;
  digest.Update(std::string("tiehuxer-plugin-payload\n"));
  std::string manifest_text;
  for (const std::string& rel : files) {
    std::string content;
    if (!ReadFileBytes(root / rel, &content)) {
      result.errors.push_back("读取插件文件失败：" + rel);
      continue;
    }
    if (content.size() > kMaxPackageFileBytes) {
      result.errors.push_back("插件文件 " + rel + " 超过单文件上限");
    }
    result.total_bytes += content.size();
    digest.Update(rel);
    digest.Update(std::string(1, '\0'));
    digest.Update(std::to_string(content.size()));
    digest.Update(std::string(1, '\0'));
    digest.Update(content);
    digest.Update(std::string(1, '\0'));
    if (rel == "META-INF/program.json") manifest_text = content;
  }
  if (result.total_bytes > kMaxPackageBytes) {
    result.errors.push_back("插件包总大小超过上限 " +
                            std::to_string(kMaxPackageBytes /
                                           (1024 * 1024)) +
                            " MiB");
  }
  result.payload_digest = digest.FinalHex();

  if (manifest_text.empty() &&
      std::find(files.begin(), files.end(), "META-INF/program.json") ==
          files.end()) {
    result.errors.push_back(
        "插件包缺 META-INF/program.json（实物 .rmx 清单位置）");
    return result;
  }
  if (manifest_text.size() > kMaxManifestBytes) {
    result.errors.push_back("META-INF/program.json 超过上限 " +
                            std::to_string(kMaxManifestBytes / 1024) +
                            " KiB");
    return result;
  }
  ManifestParseResult parsed = ParseManifest(manifest_text);
  result.manifest = parsed.manifest;
  result.warnings = parsed.warnings;
  for (auto& error : parsed.errors) result.errors.push_back(std::move(error));
  if (parsed.ok) {
    for (auto& error :
         ValidateManifestAgainstFiles(result.manifest, files)) {
      result.errors.push_back(std::move(error));
    }
    result.contract_fingerprint = ContractFingerprint(result.manifest);
  }
  result.ok = result.errors.empty();
  return result;
}

InspectResult PluginManager::InspectPackage(const std::string& path) const {
  std::error_code ec;
  if (fs::is_directory(path, ec)) {
    return InspectDirectory(path, path, false);
  }
  if (HasZipExtension(path)) {
    std::string extracted;
    std::string error;
    if (!ExtractBundle(legacy_dir(), path, &extracted, &error)) {
      InspectResult result;
      result.source_path = path;
      result.source_is_zip = true;
      result.errors.push_back(error);
      return result;
    }
    InspectResult result = InspectDirectory(extracted, path, true);
    fs::remove_all(extracted, ec);  // staging is scratch, not state
    return result;
  }
  InspectResult result;
  result.source_path = path;
  result.errors.push_back(
      "不支持的插件包形态：" + path +
      "（须为含 META-INF/program.json 的目录或 .rmx/.zip/.hpk bundle）");
  return result;
}

bool PluginManager::Approve(const InspectResult& inspect,
                            const std::vector<std::string>& granted_services,
                            const std::string& execution_mode,
                            Approval* approval, std::string* error) const {
  if (!inspect.ok) {
    *error = "插件包未通过 inspect，不能批准";
    return false;
  }
  const PluginManifest& m = inspect.manifest;
  const std::set<std::string> requested(m.services.begin(), m.services.end());
  std::set<std::string> granted_seen;
  for (const std::string& service : granted_services) {
    if (!requested.count(service)) {
      *error = "批准的服务「" + service + "」不在清单申请清单内";
      return false;
    }
    if (!granted_seen.insert(service).second) {
      *error = "批准的服务重复「" + service + "」";
      return false;
    }
  }
  const std::string mode =
      execution_mode.empty() ? DefaultExecutionMode(m.tier) : execution_mode;
  if (!ExecutionModeAllowed(m.tier, mode)) {
    *error = "执行模式「" + mode + "」对" + TierLabelZh(m.tier) + "档无效";
    return false;
  }
  if (!m.execution_modes.empty() &&
      std::find(m.execution_modes.begin(), m.execution_modes.end(), mode) ==
          m.execution_modes.end()) {
    *error = "执行模式「" + mode + "」未在清单 execution_modes 中声明";
    return false;
  }
  if (mode == kModeInProcess &&
      std::find(m.execution_modes.begin(), m.execution_modes.end(), mode) ==
          m.execution_modes.end()) {
    // THP-6: in-process is opt-in on both sides; a manifest that does
    // not declare it can never be approved into the host process.
    *error = "进程内模式须清单显式声明 execution_modes 含 in_process";
    return false;
  }
  approval->plugin_id = m.id;
  approval->payload_digest = inspect.payload_digest;
  approval->contract_fingerprint = inspect.contract_fingerprint;
  approval->tier = m.tier;
  approval->execution_mode = mode;
  approval->granted_services = granted_services;
  std::sort(approval->granted_services.begin(),
            approval->granted_services.end());
  return true;
}

bool PluginManager::LoadRegistry(Registry* registry,
                                 std::string* error) const {
  registry->plugins.clear();
  std::error_code ec;
  if (!fs::exists(registry_path(), ec)) return true;  // fresh install
  std::string text;
  if (!ReadFileBytes(registry_path(), &text)) {
    *error = "读取插件注册表失败：" + registry_path();
    return false;
  }
  const JsonParseResult parsed = ParseJson(text);
  if (!parsed.ok || !parsed.value.IsObject()) {
    *error = "插件注册表损坏（拒绝静默清空）：" + parsed.error;
    return false;
  }
  const Json* version = parsed.value.Find("registry_version");
  if (!version || !version->IsInt() || version->integer != 1) {
    *error = "插件注册表版本不支持";
    return false;
  }
  const Json* plugins = parsed.value.Find("plugins");
  if (!plugins || !plugins->IsArray()) {
    *error = "插件注册表缺 plugins 数组";
    return false;
  }
  for (const Json& item : plugins->array) {
    InstalledPlugin plugin;
    const Json* manifest_json = item.Find("manifest");
    if (!manifest_json) {
      *error = "插件注册表条目缺 manifest";
      return false;
    }
    ManifestParseResult manifest =
        ParseManifest(SerializeJson(*manifest_json));
    if (!manifest.ok) {
      *error = "插件注册表中的清单校验失败：" +
               (manifest.errors.empty() ? std::string("?") : manifest.errors[0]);
      return false;
    }
    plugin.manifest = manifest.manifest;
    auto read_string = [&](const char* key, std::string* out) {
      const Json* value = item.Find(key);
      if (value && value->IsString()) *out = value->str;
    };
    auto read_int = [&](const char* key, std::int64_t* out) {
      const Json* value = item.Find(key);
      if (value && value->IsInt()) *out = value->integer;
    };
    read_string("payload_digest", &plugin.payload_digest);
    read_string("contract_fingerprint", &plugin.contract_fingerprint);
    read_string("execution_mode", &plugin.execution_mode);
    if (const Json* granted = item.Find("granted_services")) {
      if (granted->IsArray()) {
        for (const Json& service : granted->array) {
          if (service.IsString()) {
            plugin.granted_services.push_back(service.str);
          }
        }
      }
    }
    if (const Json* enabled = item.Find("enabled")) {
      plugin.enabled = enabled->IsBool() && enabled->boolean;
    }
    read_int("installed_unix", &plugin.installed_unix);
    if (const Json* overrides = item.Find("settings_overrides")) {
      if (overrides->IsObject()) plugin.settings_overrides = *overrides;
    }
    read_int("settings_revision", &plugin.settings_revision);
    read_int("settings_active_revision", &plugin.settings_active_revision);
    registry->plugins.push_back(std::move(plugin));
  }
  std::sort(registry->plugins.begin(), registry->plugins.end(),
            [](const InstalledPlugin& a, const InstalledPlugin& b) {
              return a.manifest.id < b.manifest.id;
            });
  return true;
}

bool PluginManager::SaveRegistry(const Registry& registry,
                                 std::string* error) const {
  Json root = Json::Object();
  root.Set("registry_version", Json::Int(1));
  Json plugins = Json::Array();
  for (const InstalledPlugin& plugin : registry.plugins) {
    Json item = Json::Object();
    item.Set("manifest", plugin.manifest.ToJson());
    item.Set("payload_digest", Json::String(plugin.payload_digest));
    item.Set("contract_fingerprint",
             Json::String(plugin.contract_fingerprint));
    item.Set("execution_mode", Json::String(plugin.execution_mode));
    Json granted = Json::Array();
    for (const auto& service : plugin.granted_services) {
      granted.array.push_back(Json::String(service));
    }
    item.Set("granted_services", std::move(granted));
    item.Set("enabled", Json::Bool(plugin.enabled));
    item.Set("installed_unix", Json::Int(plugin.installed_unix));
    item.Set("settings_overrides", plugin.settings_overrides);
    item.Set("settings_revision", Json::Int(plugin.settings_revision));
    item.Set("settings_active_revision",
             Json::Int(plugin.settings_active_revision));
    plugins.array.push_back(std::move(item));
  }
  root.Set("plugins", std::move(plugins));
  std::error_code ec;
  fs::create_directories(legacy_dir(), ec);
  const fs::path tmp = fs::path(registry_path() + ".tmp");
  if (!WriteFileBytes(tmp, SerializeJson(root) + "\n")) {
    *error = "写入插件注册表失败";
    return false;
  }
  fs::rename(tmp, registry_path(), ec);
  if (ec) {
    *error = "插件注册表原子替换失败";
    return false;
  }
  return true;
}

bool PluginManager::InstallPackage(const InspectResult& inspect,
                                   const Approval& approval,
                                   std::string* error) {
  if (IsBuiltinPluginId(inspect.manifest.id)) {
    *error = "内置插件 id 不可被第三方包占用：" + inspect.manifest.id;
    return false;
  }
  if (!inspect.ok) {
    *error = "插件包未通过 inspect，不能安装";
    return false;
  }
  if (approval.plugin_id != inspect.manifest.id) {
    *error = "批准与插件包 id 不一致";
    return false;
  }
  // Verification point 2 of 3: re-inspect the source as it is now.
  // Bytes changed since approval => digest mismatch => re-approve.
  const InspectResult fresh = InspectPackage(inspect.source_path);
  if (!fresh.ok) {
    *error = "安装前复检失败：" +
             (fresh.errors.empty() ? std::string("?") : fresh.errors[0]);
    return false;
  }
  if (fresh.payload_digest != approval.payload_digest) {
    *error =
        "DigestMismatch：插件包字节在批准后已变化，须重新 inspect 并批准";
    return false;
  }
  if (fresh.contract_fingerprint != approval.contract_fingerprint) {
    *error =
        "ContractMismatch：契约指纹在批准后已变化，须重新 inspect 并批准";
    return false;
  }
  if (fresh.manifest.tier != approval.tier) {
    *error = "批准的档位与插件包不一致，须重新批准";
    return false;
  }
  const std::set<std::string> requested(fresh.manifest.services.begin(),
                                        fresh.manifest.services.end());
  for (const std::string& service : approval.granted_services) {
    if (!requested.count(service)) {
      *error = "批准的服务「" + service + "」不在清单申请清单内";
      return false;
    }
  }

  // Materialize the source tree (directory as-is, bundle re-extracted).
  std::string source_dir = inspect.source_path;
  std::string staged_dir;
  if (inspect.source_is_zip) {
    if (!ExtractBundle(legacy_dir(), inspect.source_path, &staged_dir, error)) {
      return false;
    }
    source_dir = staged_dir;
  }
  const fs::path dest = package_dir(fresh.manifest.id);
  const fs::path dest_tmp = fs::path(dest.string() + ".tmp");
  std::error_code ec;
  fs::remove_all(dest_tmp, ec);
  const bool copied = CopyTree(source_dir, dest_tmp, error);
  if (!staged_dir.empty()) fs::remove_all(staged_dir, ec);
  if (!copied) {
    fs::remove_all(dest_tmp, ec);
    return false;
  }
  // Verify the snapshot we are about to commit, not just the source.
  const InspectResult snapshot =
      InspectDirectory(dest_tmp.string(), dest_tmp.string(), false);
  if (!snapshot.ok || snapshot.payload_digest != approval.payload_digest ||
      snapshot.contract_fingerprint != approval.contract_fingerprint) {
    fs::remove_all(dest_tmp, ec);
    *error = "安装快照校验失败（DigestMismatch/ContractMismatch）";
    return false;
  }
  fs::create_directories(fs::path(program_dir(fresh.manifest.id)), ec);
  fs::remove_all(dest, ec);
  fs::rename(dest_tmp, dest, ec);
  if (ec) {
    *error = "插件包快照落位失败";
    return false;
  }
  fs::create_directories(data_dir(fresh.manifest.id), ec);
  // Retained bundle (original Programs form): copy the source
  // bundle verbatim, or synthesize one from the snapshot for
  // directory-form installs. Stale bundles from a previous
  // version (different display name) are removed; other files
  // in Programs/<id>/ (plugin-owned data) are untouched.
  const std::string bundle_name = BundleFileName(fresh.manifest);
  const fs::path bundle_path =
      fs::path(program_dir(fresh.manifest.id)) / bundle_name;
  bool bundle_ok = false;
  if (inspect.source_is_zip) {
    fs::copy_file(inspect.source_path, bundle_path,
                  fs::copy_options::overwrite_existing, ec);
    bundle_ok = !ec;
    ec.clear();
  }
  if (!bundle_ok &&
      !WriteBundleFromSnapshot(dest, bundle_path, error)) {
    return false;
  }
  for (const auto& entry :
       fs::directory_iterator(program_dir(fresh.manifest.id), ec)) {
    if (entry.is_regular_file(ec) &&
        entry.path().extension() == ".rmx" &&
        entry.path().filename() != bundle_name) {
      fs::remove(entry.path(), ec);
    }
  }

  Registry registry;
  if (!LoadRegistry(&registry, error)) return false;
  InstalledPlugin plugin;
  plugin.manifest = fresh.manifest;
  plugin.payload_digest = fresh.payload_digest;
  plugin.contract_fingerprint = fresh.contract_fingerprint;
  plugin.execution_mode = approval.execution_mode;
  plugin.granted_services = approval.granted_services;
  plugin.installed_unix = static_cast<std::int64_t>(std::time(nullptr));
  bool replaced = false;
  for (auto& existing : registry.plugins) {
    if (existing.manifest.id != plugin.manifest.id) continue;
    // Upgrade: keep enabled intent and still-valid settings overrides;
    // granted services come only from the new approval (DESIGN §5.2
    // 升级重新批准全量授权，不自动继承新申请的服务).
    plugin.enabled = existing.enabled;
    plugin.settings_revision = existing.settings_revision;
    plugin.settings_active_revision = existing.settings_active_revision;
    for (const auto& [key, value] : existing.settings_overrides.object) {
      for (const SettingDecl& decl : plugin.manifest.settings) {
        if (decl.key == key && ValidateSettingValue(decl, value).empty()) {
          plugin.settings_overrides.Set(key, value);
        }
      }
    }
    existing = plugin;
    replaced = true;
    break;
  }
  if (!replaced) registry.plugins.push_back(plugin);
  std::sort(registry.plugins.begin(), registry.plugins.end(),
            [](const InstalledPlugin& a, const InstalledPlugin& b) {
              return a.manifest.id < b.manifest.id;
            });
  if (!SaveRegistry(registry, error)) return false;
  return WriteProgramJson(program_dir(plugin.manifest.id),
                          plugin.manifest, bundle_name,
                          plugin.enabled, error);
}

int PluginManager::MigrateLegacyPlugins() const {
  Registry registry;
  std::string error;
  if (!LoadRegistry(&registry, &error)) return 0;
  int migrated = 0;
  std::error_code ec;
  for (const InstalledPlugin& plugin : registry.plugins) {
    if (IsBuiltinPluginId(plugin.manifest.id)) continue;
    const fs::path dir = program_dir(plugin.manifest.id);
    if (fs::is_regular_file(dir / "program.json", ec)) continue;
    const fs::path legacy_package =
        fs::path(legacy_dir()) / "packages" / plugin.manifest.id;
    const fs::path dest = package_dir(plugin.manifest.id);
    if (!fs::is_directory(dest, ec)) {
      if (!fs::is_directory(legacy_package, ec)) continue;
      std::string copy_error;
      if (!CopyTree(legacy_package, dest, &copy_error)) {
        fs::remove_all(dest, ec);
        continue;
      }
    }
    // Verify before declaring migrated: digest must match the
    // approval registry, exactly like activation.
    const InspectResult snapshot =
        InspectDirectory(dest.string(), dest.string(), false);
    if (!snapshot.ok ||
        snapshot.payload_digest != plugin.payload_digest) {
      continue;
    }
    const std::string bundle_name = BundleFileName(plugin.manifest);
    const fs::path bundle_path = dir / bundle_name;
    if (!fs::is_regular_file(bundle_path, ec)) {
      std::string bundle_error;
      if (!WriteBundleFromSnapshot(dest, bundle_path, &bundle_error)) {
        continue;
      }
    }
    std::string write_error;
    if (WriteProgramJson(dir, plugin.manifest, bundle_name,
                         plugin.enabled, &write_error)) {
      ++migrated;  // legacy tree retained for rollback
    }
  }
  return migrated;
}

std::vector<InstalledPlugin> PluginManager::ListInstalled() const {
  MigrateLegacyPlugins();
  Registry registry;
  std::string error;
  if (!LoadRegistry(&registry, &error)) return {};
  // Builtin plugins first (they win registry conflicts), then
  // third-party installs. A registry entry shadowing a builtin id
  // is dropped: builtin ids cannot be taken over by an install.
  std::vector<InstalledPlugin> out = BuiltinInstalledPlugins();
  for (const InstalledPlugin& plugin : registry.plugins) {
    if (IsBuiltinPluginId(plugin.manifest.id)) {
      // Builtin settings shadow entry (written by SetSetting): only
      // its settings overrides/revisions merge into the embedded
      // builtin; manifest/enabled/digests always come from the APK,
      // so a shadow can never take over or disable a builtin.
      // Overrides that no longer match the current schema (key gone
      // or value invalid after an app update) are dropped.
      for (InstalledPlugin& builtin : out) {
        if (builtin.manifest.id != plugin.manifest.id) continue;
        for (const SettingDecl& decl : builtin.manifest.settings) {
          const Json* override_value =
              plugin.settings_overrides.Find(decl.key);
          if (override_value &&
              ValidateSettingValue(decl, *override_value).empty()) {
            builtin.settings_overrides.Set(decl.key, *override_value);
          }
        }
        builtin.settings_revision = plugin.settings_revision;
        builtin.settings_active_revision =
            plugin.settings_active_revision;
      }
      continue;
    }
    InstalledPlugin merged = plugin;
    merged.package_dir = package_dir(plugin.manifest.id);
    // Programs/<id>/program.json is the installed-form source
    // for manifest/file/enabled (absent enabled = enabled);
    // the registry supplies approval state only.
    std::string program_text;
    if (ReadFileBytes(
            fs::path(program_dir(plugin.manifest.id)) / "program.json",
            &program_text)) {
      const ManifestParseResult parsed = ParseManifest(program_text);
      if (parsed.ok && parsed.manifest.id == plugin.manifest.id) {
        merged.manifest = parsed.manifest;
        merged.file = parsed.manifest.file;
        merged.enabled =
            parsed.manifest.has_enabled ? parsed.manifest.enabled : true;
      }
    }
    if (merged.file.empty()) {
      merged.file = BundleFileName(merged.manifest);
    }
    out.push_back(std::move(merged));
  }
  for (InstalledPlugin& builtin : out) {
    if (builtin.builtin && builtin.package_dir.empty()) {
      builtin.package_dir = package_dir(builtin.manifest.id);
    }
  }
  return out;
}

std::vector<RegisteredProjectType> PluginManager::ListProjectTypes(
    bool enabled_only) const {
  std::vector<RegisteredProjectType> types;
  for (const InstalledPlugin& plugin : ListInstalled()) {
    if (enabled_only && !plugin.enabled) continue;
    for (const ExtensionDecl& decl : plugin.manifest.extensions) {
      if (!decl.has_project_type) continue;
      RegisteredProjectType registered;
      registered.builtin = plugin.builtin;
      registered.plugin_id = plugin.manifest.id;
      registered.plugin_name = plugin.manifest.DisplayName();
      registered.plugin_enabled = plugin.enabled;
      registered.type = decl.project_type;
      registered.package_dir = package_dir(plugin.manifest.id);
      if (!decl.project_type.icon.empty() &&
          decl.project_type.icon.rfind("host:", 0) != 0) {
        registered.icon_path =
            (fs::path(package_dir(plugin.manifest.id)) /
             decl.project_type.icon)
                .string();
      }
      types.push_back(std::move(registered));
    }
  }
  return types;
}

ProjectTypeRegistry BuildProjectTypeRegistryFromInstalled(
    const std::vector<ProjectTypeDecl>& builtin_types,
    const std::vector<InstalledPlugin>& installed) {
  ProjectTypeRegistry registry;
  std::set<std::string> seen_identifiers;
  for (const ProjectTypeDecl& type : builtin_types) {
    if (!seen_identifiers.insert(type.identifier).second) {
      registry.conflicts.push_back("内置工程类型 identifier 重复：" +
                                   type.identifier);
      continue;
    }
    ProjectTypeRegistryEntry entry;
    entry.builtin = true;
    entry.type = type;
    entry.source = "builtin";
    registry.entries.push_back(std::move(entry));
  }
  for (const InstalledPlugin& plugin : installed) {
    if (!plugin.enabled) continue;
    for (const ExtensionDecl& decl : plugin.manifest.extensions) {
      if (!decl.has_project_type) continue;
      if (!seen_identifiers.insert(decl.project_type.identifier)
               .second) {
        registry.conflicts.push_back(
            "插件「" + plugin.manifest.id + "」的工程类型 " +
            decl.project_type.identifier +
            " 与已注册类型冲突，未进下拉表");
        continue;
      }
      ProjectTypeRegistryEntry entry;
      entry.builtin = plugin.builtin;
      entry.type = decl.project_type;
      entry.source = plugin.manifest.id;
      entry.plugin_name = plugin.manifest.DisplayName();
      entry.package_dir = plugin.package_dir;
      if (!decl.project_type.icon.empty() &&
          decl.project_type.icon.rfind("host:", 0) != 0 &&
          !plugin.package_dir.empty()) {
        entry.icon_path =
            (fs::path(plugin.package_dir) / decl.project_type.icon)
                .string();
      }
      registry.entries.push_back(std::move(entry));
    }
  }
  return registry;
}

ProjectTypeRegistry PluginManager::BuildProjectTypeRegistry(
    const std::vector<ProjectTypeDecl>& builtin_types) const {
  return BuildProjectTypeRegistryFromInstalled(builtin_types,
                                               ListInstalled());
}

bool PluginManager::FindInstalled(const std::string& plugin_id,
                                  InstalledPlugin* out) const {
  for (const auto& plugin : ListInstalled()) {
    if (plugin.manifest.id == plugin_id) {
      *out = plugin;
      return true;
    }
  }
  return false;
}

bool PluginManager::VerifyActivation(const std::string& plugin_id,
                                     std::string* error) const {
  InstalledPlugin plugin;
  if (!FindInstalled(plugin_id, &plugin)) {
    *error = "插件未安装：" + plugin_id;
    return false;
  }
  if (plugin.builtin) {
    // Deleted/modified builtin files restore from the APK payload
    // before verification (THP-13: 删了自动恢复).
    std::string restore_error;
    EnsureBuiltinPluginFiles(legacy_dir(), &restore_error);
  }
  // Verification point 3 of 3, against the installed snapshot bytes.
  const InspectResult current =
      InspectDirectory(package_dir(plugin_id), package_dir(plugin_id),
                       false);
  if (!current.ok) {
    *error = "激活校验失败，插件包快照已损坏或被改动：" +
             (current.errors.empty() ? std::string("?") : current.errors[0]);
    return false;
  }
  if (current.contract_fingerprint != plugin.contract_fingerprint) {
    *error =
        "ContractMismatch：已安装插件的契约指纹与批准时不一致，"
        "拒绝激活，须重新批准";
    return false;
  }
  if (current.payload_digest != plugin.payload_digest) {
    *error =
        "DigestMismatch：已安装插件字节与批准时不一致（有未批准的修改），"
        "拒绝激活，须重新批准";
    return false;
  }
  if (!plugin.builtin) {
    // The retained Programs bundle must be the approved bytes
    // too: replacing the .rmx while leaving the snapshot is
    // still an unapproved change to the installed form.
    const std::string bundle =
        (fs::path(program_dir(plugin_id)) /
         (plugin.file.empty() ? BundleFileName(plugin.manifest)
                              : plugin.file))
            .string();
    std::error_code ec;
    if (!fs::is_regular_file(bundle, ec)) {
      *error = "已安装插件本体缺失：" + bundle + "，拒绝激活，须重新安装";
      return false;
    }
    const InspectResult bundle_inspect = InspectPackage(bundle);
    if (!bundle_inspect.ok ||
        bundle_inspect.payload_digest != plugin.payload_digest) {
      *error =
          "DigestMismatch：Programs 插件本体与批准时不一致，"
          "拒绝激活，须重新批准";
      return false;
    }
  }
  return true;
}

bool PluginManager::SetEnabled(const std::string& plugin_id, bool enabled,
                               std::string* error) {
  if (IsBuiltinPluginId(plugin_id)) {
    *error = "内置插件不支持禁用：" + plugin_id;
    return false;
  }
  Registry registry;
  if (!LoadRegistry(&registry, error)) return false;
  for (auto& plugin : registry.plugins) {
    if (plugin.manifest.id != plugin_id) continue;
    if (enabled && !plugin.manifest.parent.empty()) {
      bool parent_installed = false;
      for (const auto& other : registry.plugins) {
        parent_installed = parent_installed ||
                           other.manifest.id == plugin.manifest.parent;
      }
      if (!parent_installed) {
        *error = "插件依赖 parent「" + plugin.manifest.parent +
                 "」未安装，不能启用";
        return false;
      }
    }
    if (enabled && !VerifyActivation(plugin_id, error)) return false;
    plugin.enabled = enabled;
    if (enabled) {
      plugin.settings_active_revision = plugin.settings_revision;
    }
    if (!SaveRegistry(registry, error)) return false;
    // enabled lives in Programs program.json (absent = enabled);
    // unknown fields already there are preserved.
    const fs::path program_json =
        fs::path(program_dir(plugin_id)) / "program.json";
    std::string text;
    Json root;
    bool have_root = false;
    if (ReadFileBytes(program_json, &text)) {
      const JsonParseResult parsed = ParseJson(text);
      if (parsed.ok && parsed.value.IsObject()) {
        root = parsed.value;
        have_root = true;
      }
    }
    if (!have_root) {
      PluginManifest manifest = plugin.manifest;
      manifest.file = BundleFileName(manifest);
      root = manifest.ToJson();
    }
    if (enabled) {
      root.Erase("enabled");
    } else {
      root.Set("enabled", Json::Bool(false));
    }
    if (!WriteFileBytes(program_json, SerializeJson(root) + "\n")) {
      *error = "写入 Programs program.json enabled 失败";
      return false;
    }
    return true;
  }
  *error = "插件未安装：" + plugin_id;
  return false;
}

bool PluginManager::UninstallPackage(const std::string& plugin_id,
                                     bool delete_data, std::string* error) {
  if (IsBuiltinPluginId(plugin_id)) {
    *error = "内置插件不支持卸载：" + plugin_id;
    return false;
  }
  Registry registry;
  if (!LoadRegistry(&registry, error)) return false;
  const auto before = registry.plugins.size();
  registry.plugins.erase(
      std::remove_if(registry.plugins.begin(), registry.plugins.end(),
                     [&](const InstalledPlugin& plugin) {
                       return plugin.manifest.id == plugin_id;
                     }),
      registry.plugins.end());
  if (registry.plugins.size() == before) {
    *error = "插件未安装：" + plugin_id;
    return false;
  }
  // Delete the package body first and verify it is gone before
  // dropping the registry entry: Programs/<id>/ (program.json +
  // retained .rmx + package/ snapshot) must not survive an
  // uninstall that reports success (2026-12-21 device residue:
  // remove_all errors were ignored). On failure the registry
  // entry stays, so the user can retry from the plugin page
  // instead of being left with an orphan directory. The data
  // directory is separate (plugins/data/<id>/): kept unless
  // delete_data, exactly as the confirm sheet promises.
  auto remove_tree_verified = [](const fs::path& path) {
    std::error_code ec;
    fs::remove_all(path, ec);
    if (!fs::exists(path, ec)) return true;
    // Read-only entries (extracted snapshots can carry them):
    // restore owner write once and retry.
    for (const auto& entry : fs::recursive_directory_iterator(path, ec)) {
      fs::permissions(entry.path(),
                      fs::perms::owner_all, fs::perm_options::add, ec);
    }
    fs::permissions(path, fs::perms::owner_all, fs::perm_options::add,
                    ec);
    fs::remove_all(path, ec);
    return !fs::exists(path, ec);
  };
  if (!remove_tree_verified(program_dir(plugin_id))) {
    *error = "卸载失败：Programs 插件目录未能删除（" +
             program_dir(plugin_id) + "），请重试";
    return false;
  }
  // Legacy snapshot too: uninstall is explicit, a retained
  // legacy copy would resurrect via migration.
  if (!remove_tree_verified(fs::path(legacy_dir()) / "packages" /
                            plugin_id)) {
    *error = "卸载失败：旧布局插件快照未能删除，请重试";
    return false;
  }
  if (delete_data && !remove_tree_verified(data_dir(plugin_id))) {
    *error = "卸载失败：插件数据目录未能删除，请重试";
    return false;
  }
  return SaveRegistry(registry, error);
}

bool PluginManager::RemoveConvertedLegacyNativeEntry(
    const std::string& plugin_id,
    const std::string& expected_original_digest, std::string* error) {
  auto refuse = [&](const std::string& reason) {
    *error = "旧原生插件清理拒绝（保留旧注册表与旧包可回滚）：" +
             reason;
    return false;
  };
  if (!IsValidPluginId(plugin_id)) {
    return refuse("插件 id 无效：" + plugin_id);
  }
  if (IsBuiltinPluginId(plugin_id)) {
    return refuse("内置插件不清理：" + plugin_id);
  }
  const bool digest_shape =
      expected_original_digest.size() == 64 &&
      std::all_of(expected_original_digest.begin(),
                  expected_original_digest.end(), [](char c) {
                    return (c >= '0' && c <= '9') ||
                           (c >= 'a' && c <= 'f');
                  });
  if (!digest_shape) {
    return refuse("原包 digest 无效，无法绑定清理：" + plugin_id);
  }
  Registry registry;
  if (!LoadRegistry(&registry, error)) return false;
  std::vector<InstalledPlugin> matches;
  for (const InstalledPlugin& plugin : registry.plugins) {
    if (plugin.manifest.id == plugin_id) matches.push_back(plugin);
  }
  if (matches.empty()) {
    return refuse("注册表无此条目（未装或已清理）：" + plugin_id);
  }
  if (matches.size() > 1) {
    return refuse("注册表含重复插件 id：" + plugin_id);
  }
  const InstalledPlugin& entry = matches.front();
  if (entry.manifest.tier != Tier::Native ||
      entry.manifest.sdk_version > 7) {
    return refuse("非旧原生条目（脚本/组件/sdk>7 不动）：" +
                  plugin_id);
  }
  if (entry.payload_digest != expected_original_digest) {
    return refuse("注册表 digest 与转换原包 digest 不符：" +
                  plugin_id);
  }
  // Programs program.json is the installed-form declaration
  // ListInstalled merges over the registry; if it disagrees, the
  // entry is not the legacy native package that was converted.
  const fs::path program = program_dir(plugin_id);
  const fs::path legacy_snapshot =
      fs::path(legacy_dir()) / "packages" / plugin_id;
  std::error_code ec;
  for (const fs::path& dir : {program, legacy_snapshot}) {
    if (fs::is_symlink(dir, ec)) {
      return refuse("旧包目录是符号链接，拒绝清理：" + dir.string());
    }
  }
  std::string program_text;
  if (ReadFileBytes(program / "program.json", &program_text)) {
    const ManifestParseResult parsed = ParseManifest(program_text);
    if (!parsed.ok || parsed.manifest.id != plugin_id ||
        parsed.manifest.tier != Tier::Native ||
        parsed.manifest.sdk_version > 7) {
      return refuse("Programs program.json 与注册表声明不符：" +
                    plugin_id);
    }
  }
  // Transaction: rename package dirs aside, save the registry
  // without the entry, then delete the renamed dirs. Any failure
  // before the delete completes restores registry + dirs, so the
  // legacy entry stays usable for rollback/retry. Per-plugin
  // data (plugins/data/<id>/) is never touched.
  struct Staged {
    fs::path from;
    fs::path aside;
  };
  std::vector<Staged> staged;
  auto rollback_dirs = [&]() {
    bool restored = true;
    for (const Staged& item : staged) {
      std::error_code rename_ec;
      fs::rename(item.aside, item.from, rename_ec);
      restored = restored && !rename_ec &&
                 fs::exists(item.from, rename_ec);
    }
    return restored;
  };
  for (const fs::path& dir : {program, legacy_snapshot}) {
    if (!fs::exists(dir, ec)) continue;
    fs::path aside;
    for (int n = 0; n < 100; ++n) {
      aside = dir.parent_path() /
              (".cleanup-" + plugin_id + "-" + std::to_string(n));
      if (!fs::exists(aside, ec) && !fs::is_symlink(aside, ec)) break;
      aside.clear();
    }
    if (aside.empty()) {
      rollback_dirs();
      return refuse("找不到空闲清理暂存名：" + dir.string());
    }
    fs::rename(dir, aside, ec);
    if (ec) {
      rollback_dirs();
      return refuse("旧包目录改名暂存失败：" + dir.string());
    }
    staged.push_back({dir, aside});
  }
  Registry cleaned;
  for (const InstalledPlugin& plugin : registry.plugins) {
    if (plugin.manifest.id != plugin_id) {
      cleaned.plugins.push_back(plugin);
    }
  }
  std::string save_error;
  if (!SaveRegistry(cleaned, &save_error)) {
    const bool restored = rollback_dirs();
    return refuse("注册表保存失败：" + save_error +
                  (restored ? "（旧包已改名恢复）"
                            : "（旧包改名恢复失败，暂存目录待手动恢复）"));
  }
  auto remove_tree_verified = [](const fs::path& path) {
    std::error_code remove_ec;
    fs::remove_all(path, remove_ec);
    if (!fs::exists(path, remove_ec)) return true;
    for (const auto& item :
         fs::recursive_directory_iterator(path, remove_ec)) {
      fs::permissions(item.path(), fs::perms::owner_all,
                      fs::perm_options::add, remove_ec);
    }
    fs::permissions(path, fs::perms::owner_all,
                    fs::perm_options::add, remove_ec);
    fs::remove_all(path, remove_ec);
    return !fs::exists(path, remove_ec);
  };
  for (const Staged& item : staged) {
    if (remove_tree_verified(item.aside)) continue;
    // Registry already saved without the entry: try to put both
    // back. If that fails the kit package is still the live one
    // and the aside dir is named for manual recovery; it cannot
    // resurrect (ListInstalled/migration are registry-driven).
    std::string restore_error;
    const bool registry_restored =
        SaveRegistry(registry, &restore_error);
    const bool dirs_restored = registry_restored && rollback_dirs();
    *error = "旧原生插件清理失败：暂存旧包未能删除（" +
             item.aside.string() + "）" +
             (dirs_restored
                  ? "，注册表与旧包已恢复可重试"
                  : "，注册表/旧包恢复未完成，暂存目录保留待手动恢复");
    return false;
  }
  return true;
}

PluginSettingsView PluginManager::GetSettings(
    const std::string& plugin_id) const {
  PluginSettingsView view;
  InstalledPlugin plugin;
  if (!FindInstalled(plugin_id, &plugin)) {
    view.error = "插件未安装：" + plugin_id;
    return view;
  }
  view.ok = true;
  view.schema = plugin.manifest.settings;
  view.overrides = plugin.settings_overrides;
  view.revision = plugin.settings_revision;
  view.active_revision = plugin.settings_active_revision;
  for (const SettingDecl& decl : view.schema) {
    const Json* override_value = view.overrides.Find(decl.key);
    view.effective.Set(decl.key,
                       override_value ? *override_value : decl.default_value);
  }
  return view;
}

bool PluginManager::SetSetting(const std::string& plugin_id,
                               const std::string& key, const Json& value,
                               std::string* error) {
  Registry registry;
  if (!LoadRegistry(&registry, error)) return false;
  if (IsBuiltinPluginId(plugin_id)) {
    // Builtin plugins are not registry installs, but their declared
    // settings persist as a shadow registry entry that ListInstalled
    // merges back (settings only). Builtins are always enabled, so
    // a saved setting is active immediately.
    InstalledPlugin builtin;
    bool found = false;
    for (const InstalledPlugin& candidate : BuiltinInstalledPlugins()) {
      if (candidate.manifest.id == plugin_id) {
        builtin = candidate;
        found = true;
      }
    }
    if (!found) {
      *error = "插件未安装：" + plugin_id;
      return false;
    }
    const SettingDecl* decl = nullptr;
    for (const SettingDecl& candidate : builtin.manifest.settings) {
      if (candidate.key == key) decl = &candidate;
    }
    if (!decl) {
      *error = "插件「" + plugin_id + "」没有设置项「" + key + "」";
      return false;
    }
    const std::string value_error = ValidateSettingValue(*decl, value);
    if (!value_error.empty()) {
      *error = "设置「" + key + "」" + value_error;
      return false;
    }
    for (InstalledPlugin& plugin : registry.plugins) {
      if (plugin.manifest.id != plugin_id) continue;
      plugin.manifest = builtin.manifest;
      plugin.settings_overrides.Set(key, value);
      ++plugin.settings_revision;
      plugin.settings_active_revision = plugin.settings_revision;
      return SaveRegistry(registry, error);
    }
    builtin.settings_overrides.Set(key, value);
    builtin.settings_revision = 1;
    builtin.settings_active_revision = 1;
    registry.plugins.push_back(std::move(builtin));
    return SaveRegistry(registry, error);
  }
  for (auto& plugin : registry.plugins) {
    if (plugin.manifest.id != plugin_id) continue;
    for (const SettingDecl& decl : plugin.manifest.settings) {
      if (decl.key != key) continue;
      const std::string value_error = ValidateSettingValue(decl, value);
      if (!value_error.empty()) {
        *error = "设置「" + key + "」" + value_error;
        return false;
      }
      plugin.settings_overrides.Set(key, value);
      ++plugin.settings_revision;
      return SaveRegistry(registry, error);
    }
    *error = "插件「" + plugin_id + "」没有设置项「" + key + "」";
    return false;
  }
  *error = "插件未安装：" + plugin_id;
  return false;
}

std::vector<std::string> ScanImportCandidates(const std::string& import_dir) {
  std::vector<std::string> candidates;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(import_dir, ec)) {
    if (entry.is_regular_file(ec) &&
        HasZipExtension(entry.path().string())) {
      candidates.push_back(entry.path().string());
    } else if (entry.is_directory(ec) &&
               fs::exists(entry.path() / "META-INF" / "program.json", ec)) {
      candidates.push_back(entry.path().string());
    }
  }
  std::sort(candidates.begin(), candidates.end());
  return candidates;
}

const std::vector<CommandInfo>& CommandDirectory() {
  static const std::vector<CommandInfo> kCommands = {
      {"plugin.capabilities", "宿主能力报告", R"({"type":"object"})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.list", "已安装插件列表", R"({"type":"object"})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.project_types", "插件注册的工程类型（创建工程下拉）",
       R"({"type":"object","properties":{"enabled_only":{"type":"boolean"}}})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.ui_contributions",
       "界面贡献注册表（菜单/页签/入口，含宿主内置条目）",
       R"({"type":"object","properties":{"placement":{"type":"string"},"project_type":{"type":"string"},"file_extension":{"type":"string"}}})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.run_configs", "运行配置注册表（含宿主内置配置）",
       R"({"type":"object","properties":{"project_type":{"type":"string"}}})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.inspect", "检查插件包（不安装）",
       R"({"type":"object","required":["path"],"properties":{"path":{"type":"string"}}})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.approve", "批准插件包（绑摘要/档位/授权）",
       R"({"type":"object","required":["path"],"properties":{"path":{"type":"string"},"granted_services":{"type":"array"},"execution_mode":{"type":"string"}}})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.install", "安装已批准的插件包",
       R"({"type":"object","required":["path"],"properties":{"path":{"type":"string"}}})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.set_enabled", "启用/禁用插件",
       R"({"type":"object","required":["id","enabled"],"properties":{"id":{"type":"string"},"enabled":{"type":"boolean"}}})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.uninstall", "卸载插件",
       R"({"type":"object","required":["id"],"properties":{"id":{"type":"string"},"delete_data":{"type":"boolean"}}})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.settings.get", "读插件设置（schema/effective/revision）",
       R"({"type":"object","required":["id"],"properties":{"id":{"type":"string"}}})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
      {"plugin.settings.set", "写插件设置",
       R"({"type":"object","required":["id","key","value"],"properties":{"id":{"type":"string"},"key":{"type":"string"},"value":{}}})",
       R"({"type":"object"})", "", kDefaultDeadlineMs,
       kMaxCommandParamBytes, kMaxCommandResultBytes},
  };
  return kCommands;
}

const CommandInfo* FindCommand(const std::string& name) {
  for (const auto& command : CommandDirectory()) {
    if (name == command.name) return &command;
  }
  return nullptr;
}

std::string ValidateCommandCall(const std::string& name,
                                const std::string& params_json) {
  const CommandInfo* command = FindCommand(name);
  if (!command) return "未知命令「" + name + "」（不在命令目录内）";
  if (params_json.size() > command->max_param_bytes) {
    return "命令参数超过上限 " +
           std::to_string(command->max_param_bytes / 1024) + " KiB";
  }
  const JsonParseResult params = ParseJson(params_json);
  if (!params.ok) return "命令参数不是合法 JSON：" + params.error;
  if (!params.value.IsObject()) return "命令参数必须是 JSON 对象";
  if (params.value.HasDuplicateKeys()) return "命令参数含重复字段";
  const JsonParseResult schema = ParseJson(command->params_schema);
  const Json* properties = schema.value.Find("properties");
  const Json* required = schema.value.Find("required");
  if (required && required->IsArray()) {
    for (const Json& field : required->array) {
      if (field.IsString() && !params.value.Find(field.str)) {
        return "命令 " + name + " 缺必填参数 " + field.str;
      }
    }
  }
  for (const auto& [key, value] : params.value.object) {
    const Json* property =
        properties && properties->IsObject() ? properties->Find(key) : nullptr;
    if (!property) {
      return "命令 " + name + " 不认识参数 " + key + "（目录外参数拒绝）";
    }
    const Json* type = property->Find("type");
    if (!type || !type->IsString()) continue;  // any
    const std::string& expected = type->str;
    const bool matches =
        (expected == "string" && value.IsString()) ||
        (expected == "boolean" && value.IsBool()) ||
        (expected == "integer" && value.IsInt()) ||
        (expected == "number" && value.IsNumber()) ||
        (expected == "array" && value.IsArray()) ||
        (expected == "object" && value.IsObject());
    if (!matches) {
      return "命令 " + name + " 参数 " + key + " 类型须为 " + expected;
    }
  }
  return "";
}

HostCapabilities Capabilities() {
  HostCapabilities caps;
  for (const auto& point : ExtensionPoints()) {
    caps.extension_points.push_back(point.id);
  }
  for (const auto& service : HostServices()) {
    caps.host_services.push_back(service.id);
  }
  caps.tiers = {
      {Tier::Script, true, ""},
      // Component tier is declaration-only: declared components
      // enter the unified designer registry, no plugin code runs
      // for palette/preview (2026-12-27).
      {Tier::Component, true, ""},
      {Tier::Native, true, ""},  // P5 阶段 1 worker 执行层
  };
  return caps;
}

Json HostCapabilities::ToJson() const {
  Json root = Json::Object();
  root.Set("host", Json::String(host_name));
  root.Set("minSupport", Json::Int(min_support));
  root.Set("manifest_format", Json::String(manifest_format));
  root.Set("contract_version", Json::Int(contract_version));
  root.Set("abi", Json::String(abi));
  Json points = Json::Array();
  for (const auto& point : extension_points) {
    points.array.push_back(Json::String(point));
  }
  root.Set("extension_points", std::move(points));
  Json services = Json::Array();
  for (const auto& service : host_services) {
    services.array.push_back(Json::String(service));
  }
  root.Set("host_services", std::move(services));
  Json tiers_json = Json::Array();
  for (const auto& tier : tiers) {
    Json item = Json::Object();
    item.Set("tier", Json::String(TierName(tier.tier)));
    item.Set("execution_available", Json::Bool(tier.execution_available));
    if (!tier.execution_available) {
      item.Set("unavailable_reason", Json::String(tier.unavailable_reason));
    }
    tiers_json.array.push_back(std::move(item));
  }
  root.Set("tiers", std::move(tiers_json));
  Json commands = Json::Array();
  for (const auto& command : CommandDirectory()) {
    commands.array.push_back(Json::String(command.name));
  }
  root.Set("commands", std::move(commands));
  return root;
}

}  // namespace tiehuxer::core::plugin
