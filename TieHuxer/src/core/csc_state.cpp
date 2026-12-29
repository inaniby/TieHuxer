// Compiled-screen-control P0 state-transaction core. See
// csc_state.h. The whole TU is empty under NDEBUG: the bridge is
// debug-only and the formal package must carry zero bridge code
// or strings (DESIGN §11 P0 zero-injection acceptance).
#if !defined(NDEBUG)

#include "csc_state.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace tiehuxer::core::csc {
namespace fs = std::filesystem;
namespace {

bool IsNumber(const Value& v) {
  return std::holds_alternative<std::int64_t>(v) ||
         std::holds_alternative<double>(v);
}

double AsDouble(const Value& v) {
  if (const auto* i = std::get_if<std::int64_t>(&v)) {
    return static_cast<double>(*i);
  }
  return std::get<double>(v);
}

std::int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

bool ValidSnapshotId(const std::string& id) {
  if (id.empty() || id.size() > 64) return false;
  for (char c : id) {
    const bool ok = (c >= 'a' && c <= 'z') ||
                    (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '-' || c == '_';
    if (!ok) return false;
  }
  return true;
}

}  // namespace

bool ValuesEqual(const Value& a, const Value& b) {
  if (IsNumber(a) && IsNumber(b)) {
    return std::fabs(AsDouble(a) - AsDouble(b)) < 1e-9;
  }
  return a == b;
}

bool ValueMapsEqual(const Values& a, const Values& b) {
  if (a.size() != b.size()) return false;
  for (const auto& [key, value] : a) {
    const auto it = b.find(key);
    if (it == b.end() || !ValuesEqual(value, it->second)) {
      return false;
    }
  }
  return true;
}

Json ValueToJson(const Value& value) {
  if (const auto* b = std::get_if<bool>(&value)) return Json::Bool(*b);
  if (const auto* i = std::get_if<std::int64_t>(&value)) {
    return Json::Int(*i);
  }
  if (const auto* d = std::get_if<double>(&value)) {
    return Json::Double(*d);
  }
  return Json::String(std::get<std::string>(value));
}

Json ValuesToJson(const Values& values) {
  Json out = Json::Object();
  for (const auto& [key, value] : values) {
    out.Set(key, ValueToJson(value));
  }
  return out;
}

bool JsonToValue(const Json& json, Value* value, std::string* error) {
  switch (json.type) {
    case Json::Type::Bool:
      *value = json.boolean;
      return true;
    case Json::Type::Int:
      *value = json.integer;
      return true;
    case Json::Type::Double:
      *value = json.number;
      return true;
    case Json::Type::String:
      *value = json.str;
      return true;
    default:
      *error = "field value must be bool/number/string";
      return false;
  }
}

// ---- StateEngine ----

StateEngine::StateEngine(std::string snapshot_dir,
                         std::size_t max_snapshot_bytes)
    : snapshot_dir_(std::move(snapshot_dir)),
      max_snapshot_bytes_(max_snapshot_bytes) {}

void StateEngine::RegisterDomain(DomainDef def) {
  DomainState state;
  const std::string name = def.name;
  state.def = std::move(def);
  domains_[name] = std::move(state);
}

bool StateEngine::HasDomain(const std::string& name) const {
  return domains_.count(name) > 0;
}

Values StateEngine::Sync(DomainState& state) {
  Values current = state.def.hooks.read_all
                       ? state.def.hooks.read_all()
                       : Values{};
  if (!state.primed) {
    state.primed = true;
    state.last_values = current;
  } else if (!ValueMapsEqual(current, state.last_values)) {
    // External change (UI toggle, another writer): version
    // moves so proposals based on the old state are rejected.
    ++state.version;
    state.last_values = current;
  }
  return current;
}

ReadResult StateEngine::Read(const std::string& domain) {
  ReadResult result;
  const auto it = domains_.find(domain);
  if (it == domains_.end()) {
    result.error_code = "unknown_domain";
    result.error = "unknown state domain: " + domain;
    return result;
  }
  result.values = Sync(it->second);
  result.version = it->second.version;
  result.ok = true;
  return result;
}

ProposeResult StateEngine::Propose(const std::string& domain,
                                   std::uint64_t base_version,
                                   std::vector<Change> changes) {
  ProposeResult result;
  const auto it = domains_.find(domain);
  if (it == domains_.end()) {
    result.error_code = "unknown_domain";
    result.error = "unknown state domain: " + domain;
    return result;
  }
  DomainState& state = it->second;
  const Values current = Sync(state);
  result.current_version = state.version;
  result.current_values = current;
  auto reject = [&](const char* code, std::string message) {
    result.error_code = code;
    result.error = std::move(message);
    return result;
  };
  if (!state.def.writable) {
    return reject("domain_read_only",
                  "state domain is read-only: " + domain);
  }
  if (base_version != state.version) {
    return reject("version_drift",
                  "baseVersion " + std::to_string(base_version) +
                      " != current version " +
                      std::to_string(state.version));
  }
  if (changes.empty()) {
    return reject("empty_changes", "proposal has no changes");
  }
  std::map<std::string, bool> seen;
  for (const Change& change : changes) {
    if (!seen.emplace(change.field, true).second) {
      return reject("duplicate_field",
                    "duplicate field in proposal: " + change.field);
    }
    const auto field_it = current.find(change.field);
    if (field_it == current.end()) {
      return reject("unknown_field",
                    "unknown field for domain " + domain + ": " +
                        change.field);
    }
    if (!ValuesEqual(change.from, field_it->second)) {
      return reject("from_mismatch",
                    "from value does not match current value for " +
                        change.field);
    }
    // Type discipline: bool stays bool, string stays string,
    // numbers may cross int/double (JSON has one number type
    // in practice for font sizes).
    const Value& cur = field_it->second;
    const bool type_ok =
        (std::holds_alternative<bool>(cur) &&
         std::holds_alternative<bool>(change.to)) ||
        (std::holds_alternative<std::string>(cur) &&
         std::holds_alternative<std::string>(change.to)) ||
        (IsNumber(cur) && IsNumber(change.to));
    if (!type_ok) {
      return reject("type_mismatch",
                    "value type mismatch for " + change.field);
    }
    if (state.def.validate) {
      std::string error;
      if (!state.def.validate(change.field, change.to, &error)) {
        return reject("invalid_value", error);
      }
    }
  }
  Proposal proposal;
  proposal.id = "p" + std::to_string(++proposal_counter_);
  proposal.domain = domain;
  proposal.base_version = base_version;
  proposal.diff = std::move(changes);
  proposal.reversible = state.def.reversible;
  proposal.confirm_level = state.def.confirm_level;
  proposals_[proposal.id] = proposal;
  result.proposal = std::move(proposal);
  result.ok = true;
  return result;
}

CommitResult StateEngine::Commit(const std::string& proposal_id) {
  CommitResult result;
  const auto pit = proposals_.find(proposal_id);
  if (pit == proposals_.end()) {
    result.error_code = "unknown_proposal";
    result.error = "unknown or already-committed proposal: " +
                   proposal_id;
    return result;
  }
  const Proposal proposal = pit->second;
  DomainState& state = domains_.at(proposal.domain);
  const Values current = Sync(state);
  result.current_version = state.version;
  result.current_values = current;
  auto reject = [&](const char* code, std::string message) {
    result.error_code = code;
    result.error = std::move(message);
    return result;
  };
  // Re-check at commit time: the world may have moved between
  // propose and commit (UI toggle, another commit).
  if (state.version != proposal.base_version) {
    proposals_.erase(pit);
    return reject("version_drift",
                  "domain version moved since proposal: " +
                      std::to_string(proposal.base_version) + " -> " +
                      std::to_string(state.version));
  }
  for (const Change& change : proposal.diff) {
    const auto field_it = current.find(change.field);
    if (field_it == current.end() ||
        !ValuesEqual(change.from, field_it->second)) {
      proposals_.erase(pit);
      return reject("from_mismatch",
                    "current value moved since proposal for " +
                        change.field);
    }
  }
  // Snapshot first (values + raw backing file), before any
  // mutation; an oversized/failed snapshot aborts the commit.
  Snapshot snapshot;
  snapshot.id = "s" + std::to_string(NowMs()) + "-" +
                std::to_string(++snapshot_counter_);
  snapshot.domain = proposal.domain;
  snapshot.version = state.version;
  snapshot.values = current;
  if (state.def.hooks.read_raw) {
    snapshot.raw = state.def.hooks.read_raw();
  }
  if (!snapshot_dir_.empty()) {
    std::string error;
    std::string code;
    if (!WriteSnapshotFile(snapshot, &error, &code)) {
      return reject(code.c_str(), error);
    }
  } else if (snapshot.raw &&
             snapshot.raw->size() > max_snapshot_bytes_) {
    return reject("snapshot_too_large",
                  "snapshot exceeds size cap");
  }
  Values next = current;
  for (const Change& change : proposal.diff) {
    // Keep the live field's numeric flavour: an int field
    // proposed as 2.0 lands as int 2.
    const Value& cur = current.at(change.field);
    if (std::holds_alternative<std::int64_t>(cur) &&
        std::holds_alternative<double>(change.to)) {
      next[change.field] = static_cast<std::int64_t>(
          std::llround(std::get<double>(change.to)));
    } else if (std::holds_alternative<double>(cur) &&
               std::holds_alternative<std::int64_t>(change.to)) {
      next[change.field] =
          static_cast<double>(std::get<std::int64_t>(change.to));
    } else {
      next[change.field] = change.to;
    }
  }
  std::string error;
  if (state.def.hooks.apply_all &&
      !state.def.hooks.apply_all(next, &error)) {
    return reject("apply_failed", error);
  }
  if (state.def.hooks.persist &&
      !state.def.hooks.persist(&error)) {
    // Best effort: put the live values back so memory and disk
    // do not diverge silently.
    std::string ignored;
    if (state.def.hooks.apply_all) {
      state.def.hooks.apply_all(current, &ignored);
    }
    return reject("persist_failed", error);
  }
  proposals_.erase(pit);
  snapshots_[snapshot.id] = snapshot;
  ++state.version;
  state.last_values = next;
  result.ok = true;
  result.new_version = state.version;
  result.snapshot_id = snapshot.id;
  if (!snapshot_dir_.empty()) PruneSnapshots(snapshot.id);
  return result;
}

RollbackResult StateEngine::Rollback(
    const std::string& snapshot_id) {
  RollbackResult result;
  if (!ValidSnapshotId(snapshot_id)) {
    result.error_code = "invalid_snapshot_id";
    result.error = "invalid snapshot id: " + snapshot_id;
    return result;
  }
  Snapshot snapshot;
  const auto sit = snapshots_.find(snapshot_id);
  if (sit != snapshots_.end()) {
    snapshot = sit->second;
  } else {
    std::string error;
    if (snapshot_dir_.empty() ||
        !LoadSnapshotFile(snapshot_id, &snapshot, &error)) {
      result.error_code = "unknown_snapshot";
      result.error = error.empty()
                         ? "unknown snapshot: " + snapshot_id
                         : error;
      return result;
    }
  }
  const auto dit = domains_.find(snapshot.domain);
  if (dit == domains_.end()) {
    result.error_code = "unknown_domain";
    result.error = "snapshot domain not registered: " +
                   snapshot.domain;
    return result;
  }
  DomainState& state = dit->second;
  Sync(state);
  std::string error;
  if (state.def.hooks.apply_all &&
      !state.def.hooks.apply_all(snapshot.values, &error)) {
    result.error_code = "apply_failed";
    result.error = error;
    return result;
  }
  // Raw file text restored verbatim (not re-serialized), so a
  // rollback is byte-identical to the pre-commit file.
  if (state.def.hooks.write_raw &&
      !state.def.hooks.write_raw(snapshot.raw, &error)) {
    result.error_code = "restore_failed";
    result.error = error;
    return result;
  }
  ++state.version;
  state.last_values = snapshot.values;
  result.ok = true;
  result.restored_version = state.version;
  result.snapshot_version = snapshot.version;
  result.domain = snapshot.domain;
  return result;
}

bool StateEngine::WriteSnapshotFile(const Snapshot& snapshot,
                                    std::string* error,
                                    std::string* error_code) {
  *error_code = "snapshot_failed";
  Json root = Json::Object();
  root.Set("id", Json::String(snapshot.id));
  root.Set("domain", Json::String(snapshot.domain));
  root.Set("version",
           Json::Int(static_cast<std::int64_t>(snapshot.version)));
  root.Set("values", ValuesToJson(snapshot.values));
  root.Set("raw_present", Json::Bool(snapshot.raw.has_value()));
  root.Set("raw", Json::String(snapshot.raw.value_or("")));
  const std::string text = plugin::SerializeJson(root);
  if (text.size() > max_snapshot_bytes_) {
    *error_code = "snapshot_too_large";
    *error = "snapshot of " + std::to_string(text.size()) +
             " bytes exceeds cap " +
             std::to_string(max_snapshot_bytes_);
    return false;
  }
  std::error_code ec;
  fs::create_directories(snapshot_dir_, ec);
  const fs::path path =
      fs::path(snapshot_dir_) / (snapshot.id + ".json");
  const fs::path tmp = fs::path(snapshot_dir_) /
                       (snapshot.id + ".json.tmp");
  {
    std::ofstream out(tmp, std::ios::binary);
    if (!out) {
      *error = "cannot write snapshot file: " + tmp.string();
      return false;
    }
    out << text;
    if (!out) {
      *error = "snapshot write failed: " + tmp.string();
      return false;
    }
  }
  fs::rename(tmp, path, ec);
  if (ec) {
    *error = "snapshot rename failed: " + ec.message();
    return false;
  }
  return true;
}

bool StateEngine::LoadSnapshotFile(const std::string& snapshot_id,
                                   Snapshot* snapshot,
                                   std::string* error) {
  const fs::path path =
      fs::path(snapshot_dir_) / (snapshot_id + ".json");
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    *error = "unknown snapshot: " + snapshot_id;
    return false;
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  const std::string text = buffer.str();
  if (text.size() > max_snapshot_bytes_) {
    *error = "snapshot file exceeds size cap: " + snapshot_id;
    return false;
  }
  const auto parsed = plugin::ParseJson(text);
  if (!parsed.ok || !parsed.value.IsObject()) {
    *error = "snapshot file is not valid JSON: " + snapshot_id;
    return false;
  }
  const Json& root = parsed.value;
  const Json* domain = root.Find("domain");
  const Json* version = root.Find("version");
  const Json* values = root.Find("values");
  const Json* raw_present = root.Find("raw_present");
  const Json* raw = root.Find("raw");
  if (!domain || !domain->IsString() || !version ||
      !version->IsNumber() || !values || !values->IsObject() ||
      !raw_present || !raw_present->IsBool() || !raw ||
      !raw->IsString()) {
    *error = "snapshot file missing fields: " + snapshot_id;
    return false;
  }
  snapshot->id = snapshot_id;
  snapshot->domain = domain->str;
  snapshot->version =
      static_cast<std::uint64_t>(version->integer);
  snapshot->values.clear();
  for (const auto& [key, json] : values->object) {
    Value value;
    std::string value_error;
    if (!JsonToValue(json, &value, &value_error)) {
      *error = "snapshot value invalid for " + key;
      return false;
    }
    snapshot->values[key] = value;
  }
  snapshot->raw = raw_present->boolean
                      ? std::optional<std::string>(raw->str)
                      : std::nullopt;
  return true;
}

void StateEngine::PruneSnapshots(const std::string& keep_id) {
  std::error_code ec;
  struct Entry {
    fs::path path;
    std::uintmax_t size;
    fs::file_time_type mtime;
    std::string id;
  };
  std::vector<Entry> entries;
  std::uintmax_t total = 0;
  for (const auto& item :
       fs::directory_iterator(snapshot_dir_, ec)) {
    if (!item.is_regular_file(ec)) continue;
    const std::string name = item.path().filename().string();
    if (name.size() < 6 ||
        name.compare(name.size() - 5, 5, ".json") != 0) {
      continue;
    }
    Entry entry{item.path(), item.file_size(ec),
                item.last_write_time(ec),
                name.substr(0, name.size() - 5)};
    total += entry.size;
    entries.push_back(std::move(entry));
  }
  std::sort(entries.begin(), entries.end(),
            [](const Entry& a, const Entry& b) {
              return a.mtime < b.mtime;
            });
  for (const Entry& entry : entries) {
    if (total <= max_snapshot_bytes_) break;
    if (entry.id == keep_id) continue;
    if (fs::remove(entry.path, ec)) {
      total -= entry.size;
      snapshots_.erase(entry.id);
    }
  }
}

// ---- node serialization ----

std::string TruncateUtf8(const std::string& text,
                         std::size_t max_codepoints,
                         bool* truncated) {
  std::size_t count = 0;
  std::size_t i = 0;
  while (i < text.size()) {
    if (count == max_codepoints) {
      if (truncated) *truncated = true;
      return text.substr(0, i);
    }
    const unsigned char c = static_cast<unsigned char>(text[i]);
    std::size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if (i + len > text.size()) len = text.size() - i;
    i += len;
    ++count;
  }
  if (truncated) *truncated = false;
  return text;
}

Json NodeToJson(const NodeData& node) {
  bool truncated = false;
  auto text = [&](const std::string& value) {
    bool cut = false;
    std::string out = TruncateUtf8(value, 200, &cut);
    truncated = truncated || cut;
    return Json::String(std::move(out));
  };
  Json out = Json::Object();
  out.Set("id", Json::Int(static_cast<std::int64_t>(node.id)));
  out.Set("parent",
          node.parent
              ? Json::Int(static_cast<std::int64_t>(*node.parent))
              : Json::Null());
  out.Set("role", Json::String(node.role));
  out.Set("label", text(node.label));
  // Secure fields never export their value (DESIGN §5.1).
  out.Set("value", text(node.secure ? std::string{} : node.value));
  out.Set("placeholder", text(node.placeholder));
  out.Set("identifier", Json::String(node.identifier));
  out.Set("enabled", Json::Bool(node.enabled));
  out.Set("focused", Json::Bool(node.focused));
  out.Set("selected", node.selected
                          ? Json::Bool(*node.selected)
                          : Json::Null());
  out.Set("checked", node.checked ? Json::Bool(*node.checked)
                                   : Json::Null());
  out.Set("expanded", node.expanded
                          ? Json::Bool(*node.expanded)
                          : Json::Null());
  out.Set("offscreen", Json::Bool(node.offscreen));
  out.Set("secure", Json::Bool(node.secure));
  Json bounds = Json::Array();
  for (double v : node.bounds) bounds.array.push_back(Json::Double(v));
  out.Set("bounds", std::move(bounds));
  Json actions = Json::Array();
  for (const std::string& action : node.actions) {
    actions.array.push_back(Json::String(action));
  }
  out.Set("actions", std::move(actions));
  out.Set("truncated", Json::Bool(truncated));
  return out;
}

// ---- toast events ----

void EventQueue::Push(BridgeEvent event) {
  events_.push_back(std::move(event));
  while (events_.size() > capacity_) {
    events_.erase(events_.begin());
  }
}

std::vector<BridgeEvent> EventQueue::Drain() {
  std::vector<BridgeEvent> out = std::move(events_);
  events_.clear();
  return out;
}

std::vector<BridgeEvent> ToastWatcher::Observe(
    const std::string& notification, const std::string& status,
    std::int64_t at_ms) {
  std::vector<BridgeEvent> out;
  if (notification != last_notification_) {
    if (!notification.empty()) {
      out.push_back({"toast", notification, "notification", at_ms});
    }
    last_notification_ = notification;
  }
  if (status != last_status_) {
    if (!status.empty()) {
      out.push_back({"toast", status, "status", at_ms});
    }
    last_status_ = status;
  }
  return out;
}

}  // namespace tiehuxer::core::csc

#endif  // !NDEBUG
