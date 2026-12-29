#pragma once

// Compiled-screen-control P0 (DESIGN.md §5/§11 P0/§13.1): pure C++
// state-transaction core + semantic-node serialization helpers.
// No HuxerUI dependency; host-tested by tests/csc_tests.cpp.
//
// Zero-injection rule: the implementation TU (csc_state.cpp) is
// empty under NDEBUG, and every bridge call site in app.cpp is
// guarded by __ANDROID__ && !NDEBUG, so the formal (noribbon)
// package carries no bridge code or bridge strings. Identifier
// annotations use CSC_ID below so their literals also vanish in
// release builds.

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "plugin_json.h"

// Semantic identifier literal that exists only in debug Android
// builds (where the bridge runs); expands to "" elsewhere so the
// literal never reaches the release .so.
#if defined(__ANDROID__) && !defined(NDEBUG)
#define CSC_ID(x) (x)
#else
#define CSC_ID(x) ""
#endif

namespace tiehuxer::core::csc {

using Json = plugin::Json;

// One state-domain field value. Ints and doubles compare across
// types (a JSON 14 for a 14.0 font size is the same value).
using Value = std::variant<bool, std::int64_t, double, std::string>;
using Values = std::map<std::string, Value>;

bool ValuesEqual(const Value& a, const Value& b);
bool ValueMapsEqual(const Values& a, const Values& b);
Json ValueToJson(const Value& value);
Json ValuesToJson(const Values& values);
// False (with named error) for null/array/object field values.
bool JsonToValue(const Json& json, Value* value, std::string* error);

struct Change {
  std::string field;
  Value from;
  Value to;
};

struct Proposal {
  std::string id;
  std::string domain;
  std::uint64_t base_version = 0;
  std::vector<Change> diff;
  bool reversible = true;
  std::string confirm_level = "program";
};

// Domain storage injected by the host (app layer): the engine
// never touches Model/settings files directly.
struct DomainHooks {
  // Current field values (all declared fields).
  std::function<Values()> read_all;
  // Apply a full value map to the live state (no persistence).
  std::function<bool(const Values&, std::string* error)> apply_all;
  // Persist the live state after apply_all (commit path).
  std::function<bool(std::string* error)> persist;
  // Raw backing-file text, nullopt when the file is absent.
  std::function<std::optional<std::string>()> read_raw;
  // Restore raw backing-file text verbatim (rollback path);
  // nullopt removes the file (it was absent at snapshot time).
  std::function<bool(const std::optional<std::string>&,
                     std::string* error)>
      write_raw;
};

struct DomainDef {
  std::string name;
  bool writable = false;
  bool reversible = true;
  std::string confirm_level = "program";
  DomainHooks hooks;
  // Optional per-field value validation (range/enum); return
  // false with a named error to reject the whole proposal.
  std::function<bool(const std::string& field, const Value& to,
                     std::string* error)>
      validate;
};

struct ReadResult {
  bool ok = false;
  std::string error_code;
  std::string error;
  std::uint64_t version = 0;
  Values values;
};

struct ProposeResult {
  bool ok = false;
  std::string error_code;  // version_drift / from_mismatch / ...
  std::string error;
  Proposal proposal;
  // Current domain state, filled on rejection so the caller can
  // rebase without another round trip.
  std::uint64_t current_version = 0;
  Values current_values;
};

struct CommitResult {
  bool ok = false;
  std::string error_code;
  std::string error;
  std::uint64_t new_version = 0;
  std::string snapshot_id;
  std::uint64_t current_version = 0;
  Values current_values;
};

struct RollbackResult {
  bool ok = false;
  std::string error_code;
  std::string error;
  std::uint64_t restored_version = 0;  // new monotonic version
  std::uint64_t snapshot_version = 0;  // version at snapshot time
  std::string domain;
};

// State-domain registry + optimistic-concurrency transactions
// (DESIGN §13.1): read -> propose (diff only, no write) ->
// commit (snapshot first, then apply+persist) -> rollback
// (restore values and raw file text verbatim). Versions are
// per-domain monotonic; an external change observed through
// read_all (e.g. the user toggling a setting in the UI) bumps
// the version so stale proposals are rejected, never merged.
class StateEngine {
 public:
  // snapshot_dir: where commit snapshots are written as
  // <snapshot-id>.json (bridge directory snapshots/). Empty
  // keeps snapshots in memory only (host tests use a temp dir
  // to prove the file round-trip). max_snapshot_bytes caps one
  // snapshot and the retained total (oldest pruned first).
  explicit StateEngine(std::string snapshot_dir = {},
                       std::size_t max_snapshot_bytes = 5u << 20);

  void RegisterDomain(DomainDef def);
  bool HasDomain(const std::string& name) const;

  ReadResult Read(const std::string& domain);
  ProposeResult Propose(const std::string& domain,
                        std::uint64_t base_version,
                        std::vector<Change> changes);
  CommitResult Commit(const std::string& proposal_id);
  RollbackResult Rollback(const std::string& snapshot_id);

 private:
  struct DomainState {
    DomainDef def;
    std::uint64_t version = 1;
    Values last_values;
    bool primed = false;
  };
  struct Snapshot {
    std::string id;
    std::string domain;
    std::uint64_t version = 0;
    Values values;
    std::optional<std::string> raw;
  };

  // Refresh last_values from the hooks; bumps version when the
  // live values moved since the engine last observed them.
  Values Sync(DomainState& state);
  bool WriteSnapshotFile(const Snapshot& snapshot,
                         std::string* error,
                         std::string* error_code);
  bool LoadSnapshotFile(const std::string& snapshot_id,
                        Snapshot* snapshot, std::string* error);
  void PruneSnapshots(const std::string& keep_id);

  std::string snapshot_dir_;
  std::size_t max_snapshot_bytes_;
  std::map<std::string, DomainState> domains_;
  std::map<std::string, Proposal> proposals_;
  std::map<std::string, Snapshot> snapshots_;
  std::uint64_t proposal_counter_ = 0;
  std::uint64_t snapshot_counter_ = 0;
};

// ---- semantic node serialization (DESIGN §5.1) ----

// Plain node record the app layer fills from a SemanticFrame;
// serialization (truncation, secure redaction) lives here so it
// is host-testable without the SDK.
struct NodeData {
  std::uint64_t id = 0;
  std::optional<std::uint64_t> parent;
  std::string role;
  std::string label;
  std::string value;
  std::string placeholder;
  std::string identifier;
  bool enabled = true;
  bool focused = false;
  std::optional<bool> selected;
  std::optional<bool> checked;
  std::optional<bool> expanded;
  bool offscreen = false;
  bool secure = false;
  double bounds[4] = {0, 0, 0, 0};  // x, y, w, h
  std::vector<std::string> actions;
};

// Truncate to at most max_codepoints UTF-8 code points (never
// splitting a sequence); sets *truncated when text was cut.
std::string TruncateUtf8(const std::string& text,
                         std::size_t max_codepoints,
                         bool* truncated);

// Node JSON per the P0 protocol: text fields capped at 200 code
// points with a "truncated" marker, secure values blanked.
// "placeholder" is always present -- the old uiautomator dump
// path never exposed it, which cascaded Git-page judging
// (vd-git1221); the protocol-level assertion in csc_tests is
// the host-side old-fail/new-pass regression for that.
Json NodeToJson(const NodeData& node);

// ---- toast event queue (DESIGN §5.3) ----

struct BridgeEvent {
  std::string kind;    // "toast"
  std::string text;
  std::string source;  // "notification" / "status"
  std::int64_t at_ms = 0;
};

// Bounded FIFO; Drain returns and clears (snapshot responses
// carry the increment, read-once).
class EventQueue {
 public:
  explicit EventQueue(std::size_t capacity = 64)
      : capacity_(capacity) {}
  void Push(BridgeEvent event);
  std::vector<BridgeEvent> Drain();
  std::size_t size() const { return events_.size(); }

 private:
  std::size_t capacity_;
  std::vector<BridgeEvent> events_;
};

// Watches the two toast strings: emits an event when one changes
// to a new non-empty text; clearing re-arms it so the same text
// shown again emits again. This is what makes Toast capture
// independent of the dump timing window.
class ToastWatcher {
 public:
  std::vector<BridgeEvent> Observe(const std::string& notification,
                                   const std::string& status,
                                   std::int64_t at_ms);

 private:
  std::string last_notification_;
  std::string last_status_;
};

}  // namespace tiehuxer::core::csc
