// Compiled-screen-control P0 host tests: state-transaction core
// (src/core/csc_state) with injected fake storage, semantic node
// serialization, toast event queue. Pure C++, no HuxerUI.
// On-device behaviour (BuildFrame/PerformSemanticAction, file
// channel latency, old dump vs new snapshot double-run) is
// covered by tools/vd-csc1222.py in the device round, not here.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../src/core/csc_state.h"

namespace csc = tiehuxer::core::csc;
namespace fs = std::filesystem;
using csc::Change;
using csc::StateEngine;
using csc::Value;
using csc::Values;

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg)                                       \
  do {                                                         \
    ++checks;                                                  \
    if (!(cond)) {                                             \
      ++failures;                                              \
      std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); \
    }                                                          \
  } while (0)

static std::string ReadFile(const std::string& path) {
  std::ifstream in(path);
  std::ostringstream out;
  out << in.rdbuf();
  return out.str();
}

static bool Contains(const std::string& text,
                     const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

// Fake settings domain mirroring the app layer's field set and
// validation ranges, with an in-memory raw settings.txt.
struct FakeSettings {
  Values values{
      {"theme_mode", Value{std::int64_t{2}}},
      {"show_line_numbers", Value{true}},
      {"symbol_bar", Value{true}},
      {"editor_font_size", Value{14.0}},
      {"terminal_font_size", Value{10.0}},
      {"editor_line_spacing", Value{1.0}},
      {"project_columns", Value{std::int64_t{2}}},
      {"build_log_level", Value{std::int64_t{1}}},
  };
  std::optional<std::string> raw =
      std::string("theme_mode=2\nshow_line_numbers=1\n");
  int persist_count = 0;

  csc::DomainDef Def() {
    csc::DomainDef def;
    def.name = "settings";
    def.writable = true;
    def.reversible = true;
    def.confirm_level = "program";
    def.hooks.read_all = [this] { return values; };
    def.hooks.apply_all = [this](const Values& next,
                                 std::string*) {
      values = next;
      return true;
    };
    def.hooks.persist = [this](std::string*) {
      ++persist_count;
      // Re-serialize like SaveSettings would (not verbatim).
      raw = "theme_mode=" +
            std::to_string(std::get<std::int64_t>(
                values.at("theme_mode"))) +
            "\n";
      return true;
    };
    def.hooks.read_raw = [this] { return raw; };
    def.hooks.write_raw =
        [this](const std::optional<std::string>& text,
               std::string*) {
          raw = text;
          return true;
        };
    def.validate = [](const std::string& field, const Value& to,
                      std::string* error) {
      auto num = [](const Value& v) {
        return std::holds_alternative<std::int64_t>(v)
                   ? static_cast<double>(
                         std::get<std::int64_t>(v))
                   : std::get<double>(v);
      };
      struct Range {
        const char* field;
        double lo, hi;
      };
      for (const Range r :
           {Range{"theme_mode", 0, 2},
            Range{"project_columns", 1, 4},
            Range{"build_log_level", 0, 3},
            Range{"editor_font_size", 8, 32},
            Range{"terminal_font_size", 8, 32},
            Range{"editor_line_spacing", 0.5, 3.0}}) {
        if (field == r.field) {
          const double v = num(to);
          if (v < r.lo || v > r.hi) {
            *error = field + " out of range";
            return false;
          }
        }
      }
      return true;
    };
    return def;
  }
};

int main(int argc, char** argv) {
  const std::string root = argc > 1 ? argv[1] : ".";
  const fs::path tmp =
      fs::temp_directory_path() / "tiehuxer-csc-tests";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp / "snapshots", ec);

  FakeSettings fake;
  StateEngine engine((tmp / "snapshots").string());
  engine.RegisterDomain(fake.Def());
  csc::DomainDef app;
  app.name = "app";
  app.writable = false;
  app.hooks.read_all = [] {
    return Values{{"page", Value{std::string("Home")}},
                  {"dark", Value{true}}};
  };
  engine.RegisterDomain(app);

  // ---- read ----
  auto read = engine.Read("settings");
  CHECK(read.ok, "read settings ok");
  CHECK(read.version == 1, "initial version 1");
  CHECK(read.values.size() == 8, "settings has 8 fields");
  CHECK(!engine.Read("nope").ok, "unknown domain rejected");
  CHECK(engine.Read("nope").error_code == "unknown_domain",
        "unknown domain named");
  CHECK(engine.Read("app").ok, "read-only domain readable");

  // ---- propose: diff only, nothing applied ----
  auto proposed = engine.Propose(
      "settings", read.version,
      {{"theme_mode", Value{std::int64_t{2}},
        Value{std::int64_t{1}}}});
  CHECK(proposed.ok, "propose theme ok");
  CHECK(proposed.proposal.diff.size() == 1, "diff has 1 change");
  CHECK(proposed.proposal.reversible, "proposal reversible");
  CHECK(proposed.proposal.confirm_level == "program",
        "confirm level program");
  CHECK(std::get<std::int64_t>(fake.values.at("theme_mode")) == 2,
        "propose does not apply");
  CHECK(fake.persist_count == 0, "propose does not persist");

  // ---- propose rejections ----
  auto from_bad = engine.Propose(
      "settings", read.version,
      {{"theme_mode", Value{std::int64_t{0}},
        Value{std::int64_t{1}}}});
  CHECK(!from_bad.ok, "from mismatch rejected");
  CHECK(from_bad.error_code == "from_mismatch",
        "from mismatch named");
  CHECK(std::get<std::int64_t>(
            from_bad.current_values.at("theme_mode")) == 2,
        "rejection returns current values");
  auto drift = engine.Propose(
      "settings", read.version + 5,
      {{"theme_mode", Value{std::int64_t{2}},
        Value{std::int64_t{1}}}});
  CHECK(!drift.ok && drift.error_code == "version_drift",
        "version drift rejected");
  CHECK(drift.current_version == read.version,
        "drift rejection returns current version");
  auto unknown_field = engine.Propose(
      "settings", read.version,
      {{"nope", Value{std::int64_t{0}}, Value{std::int64_t{1}}}});
  CHECK(!unknown_field.ok &&
            unknown_field.error_code == "unknown_field",
        "unknown field rejected");
  auto dup = engine.Propose(
      "settings", read.version,
      {{"theme_mode", Value{std::int64_t{2}},
        Value{std::int64_t{1}}},
       {"theme_mode", Value{std::int64_t{2}},
        Value{std::int64_t{0}}}});
  CHECK(!dup.ok && dup.error_code == "duplicate_field",
        "duplicate field rejected");
  auto type_bad = engine.Propose(
      "settings", read.version,
      {{"show_line_numbers", Value{true},
        Value{std::string("yes")}}});
  CHECK(!type_bad.ok && type_bad.error_code == "type_mismatch",
        "type mismatch rejected");
  auto range_bad = engine.Propose(
      "settings", read.version,
      {{"theme_mode", Value{std::int64_t{2}},
        Value{std::int64_t{9}}}});
  CHECK(!range_bad.ok && range_bad.error_code == "invalid_value",
        "out-of-range value rejected");
  auto empty = engine.Propose("settings", read.version, {});
  CHECK(!empty.ok && empty.error_code == "empty_changes",
        "empty proposal rejected");
  auto ro = engine.Propose(
      "app", engine.Read("app").version,
      {{"page", Value{std::string("Home")},
        Value{std::string("Settings")}}});
  CHECK(!ro.ok && ro.error_code == "domain_read_only",
        "read-only domain propose rejected");
  // int proposed for a double field is fine (JSON numbers).
  auto numeric = engine.Propose(
      "settings", read.version,
      {{"editor_font_size", Value{14.0},
        Value{std::int64_t{16}}}});
  CHECK(numeric.ok, "int for double field accepted");

  // ---- commit: snapshot first, apply + persist, version up ----
  const Values before = fake.values;
  const std::string raw_before = *fake.raw;
  auto committed = engine.Commit(proposed.proposal.id);
  CHECK(committed.ok, "commit ok");
  CHECK(committed.new_version == read.version + 1,
        "commit bumps version");
  CHECK(!committed.snapshot_id.empty(), "commit returns snapshot");
  CHECK(std::get<std::int64_t>(fake.values.at("theme_mode")) == 1,
        "commit applied theme");
  CHECK(fake.persist_count == 1, "commit persisted once");
  CHECK(fs::exists(tmp / "snapshots" /
                   (committed.snapshot_id + ".json")),
        "snapshot file written");
  auto recommitted = engine.Commit(proposed.proposal.id);
  CHECK(!recommitted.ok &&
            recommitted.error_code == "unknown_proposal",
        "double commit rejected");
  CHECK(!engine.Commit("p999").ok, "unknown proposal rejected");

  // ---- rollback: values and raw file byte-identical ----
  auto rolled = engine.Rollback(committed.snapshot_id);
  CHECK(rolled.ok, "rollback ok");
  CHECK(csc::ValueMapsEqual(fake.values, before),
        "rollback values逐项一致");
  CHECK(fake.raw.has_value() && *fake.raw == raw_before,
        "rollback raw file verbatim");
  CHECK(rolled.restored_version > committed.new_version,
        "rollback version monotonic");
  CHECK(rolled.snapshot_version == read.version,
        "rollback reports snapshot version");
  CHECK(!engine.Rollback("s-nope-1").ok,
        "unknown snapshot rejected");
  CHECK(engine.Rollback("../etc/passwd").error_code ==
            "invalid_snapshot_id",
        "path-like snapshot id rejected");

  // ---- snapshot file round-trip: fresh engine, same dir ----
  {
    FakeSettings fake2;
    StateEngine engine2((tmp / "snapshots").string());
    engine2.RegisterDomain(fake2.Def());
    // Diverge fake2, then roll back from the file alone.
    fake2.values["theme_mode"] = Value{std::int64_t{0}};
    fake2.raw = "theme_mode=0\n";
    auto rolled2 = engine2.Rollback(committed.snapshot_id);
    CHECK(rolled2.ok, "file snapshot rollback ok");
    CHECK(csc::ValueMapsEqual(fake2.values, before),
          "file snapshot values round-trip");
    CHECK(fake2.raw.has_value() && *fake2.raw == raw_before,
          "file snapshot raw round-trip");
  }

  // ---- external change bumps version, stale proposal dies ----
  {
    auto cur = engine.Read("settings");
    auto stale = engine.Propose(
        "settings", cur.version,
        {{"symbol_bar", Value{true}, Value{false}}});
    CHECK(stale.ok, "propose before external change ok");
    fake.values["symbol_bar"] = Value{false};  // UI toggle
    auto after = engine.Read("settings");
    CHECK(after.version == cur.version + 1,
          "external change bumps version");
    auto stale_commit = engine.Commit(stale.proposal.id);
    CHECK(!stale_commit.ok &&
              stale_commit.error_code == "version_drift",
          "stale proposal commit rejected");
    fake.values["symbol_bar"] = Value{true};  // restore
    engine.Read("settings");
  }

  // ---- snapshot size cap: commit aborts, nothing applied ----
  {
    FakeSettings big;
    big.raw = std::string(4096, 'x');
    StateEngine capped((tmp / "snapshots").string(), 1024);
    capped.RegisterDomain(big.Def());
    auto cur = capped.Read("settings");
    auto prop = capped.Propose(
        "settings", cur.version,
        {{"theme_mode", Value{std::int64_t{2}},
          Value{std::int64_t{1}}}});
    CHECK(prop.ok, "capped propose ok");
    auto commit = capped.Commit(prop.proposal.id);
    CHECK(!commit.ok &&
              commit.error_code == "snapshot_too_large",
          "oversized snapshot aborts commit");
    CHECK(std::get<std::int64_t>(big.values.at("theme_mode")) ==
              2,
          "oversized snapshot: nothing applied");
    CHECK(big.persist_count == 0,
          "oversized snapshot: nothing persisted");
  }

  // ---- node serialization ----
  {
    csc::NodeData node;
    node.id = 7;
    node.parent = 3;
    node.role = "textField";
    node.label = "提交者名称";
    node.value = "GitJudge";
    node.placeholder = "提交者名称";
    node.identifier = "csc-git-identity-name";
    node.bounds[0] = 15;
    node.bounds[1] = 100;
    node.bounds[2] = 300;
    node.bounds[3] = 40;
    node.actions = {"focus", "setText"};
    const csc::Json json = csc::NodeToJson(node);
    // Old-fail/new-pass regression (host side): the old
    // uiautomator dump never exposed placeholder text, so
    // Git identity fields were unlocatable and judging
    // cascaded (vd-git1221 set_field_below). The new protocol
    // must carry placeholder + identifier on every node.
    // Device round double-runs old dump vs new snapshot.
    CHECK(json.Find("placeholder") != nullptr,
          "node json has placeholder field (old dump: absent)");
    CHECK(json.Find("placeholder")->str == "提交者名称",
          "placeholder text exported");
    CHECK(json.Find("identifier")->str ==
              "csc-git-identity-name",
          "identifier exported");
    CHECK(json.Find("parent")->integer == 3, "parent exported");
    CHECK(json.Find("bounds")->array.size() == 4,
          "bounds exported");
    CHECK(json.Find("actions")->array.size() == 2,
          "actions exported");
    CHECK(json.Find("truncated")->boolean == false,
          "short text not truncated");
    CHECK(json.Find("selected")->IsNull(),
          "absent selected is null");

    csc::NodeData secure = node;
    secure.secure = true;
    secure.value = "hunter2";
    const csc::Json secure_json = csc::NodeToJson(secure);
    CHECK(secure_json.Find("value")->str.empty(),
          "secure value blanked");

    csc::NodeData long_node = node;
    std::string long_text;
    for (int i = 0; i < 250; ++i) long_text += "绳";
    long_node.label = long_text;
    const csc::Json long_json = csc::NodeToJson(long_node);
    CHECK(long_json.Find("truncated")->boolean,
          "long text truncated flag");
    bool cut = false;
    CHECK(csc::TruncateUtf8(long_json.Find("label")->str, 200,
                            &cut)
                  .size() == 600,
          "label capped at 200 code points");
    CHECK(!cut, "capped label is exactly 200 code points");
  }

  // ---- toast watcher + event queue ----
  {
    csc::ToastWatcher watcher;
    CHECK(watcher.Observe("", "", 1).empty(),
          "no toast, no event");
    auto events = watcher.Observe("已保存", "", 2);
    CHECK(events.size() == 1 && events[0].kind == "toast" &&
              events[0].text == "已保存" &&
              events[0].source == "notification",
          "notification toast event");
    CHECK(watcher.Observe("已保存", "", 3).empty(),
          "same toast not re-emitted");
    CHECK(watcher.Observe("", "", 4).empty(),
          "toast clear emits nothing");
    events = watcher.Observe("已保存", "捐赠需登录", 5);
    CHECK(events.size() == 2,
          "re-shown toast + status toast both emit");
    csc::EventQueue queue(2);
    queue.Push({"toast", "a", "status", 1});
    queue.Push({"toast", "b", "status", 2});
    queue.Push({"toast", "c", "status", 3});
    auto drained = queue.Drain();
    CHECK(drained.size() == 2 && drained[0].text == "b",
          "event queue bounded, oldest dropped");
    CHECK(queue.Drain().empty(), "drain clears queue");
  }

  // ---- wiring assertions (bridge stays debug-only) ----
  {
    const std::string app_cpp =
        ReadFile(root + "/src/app.cpp");
    const std::string git_cpp =
        ReadFile(root + "/src/git/git_page.cpp");
    const std::string core_cpp =
        ReadFile(root + "/src/core/csc_state.cpp");
    CHECK(Contains(app_cpp, ".csc-bridge"),
          "app.cpp has bridge channel");
    CHECK(Contains(app_cpp, "CscBridgeInstall"),
          "app.cpp registers bridge hook");
    CHECK(Contains(core_cpp, "#if !defined(NDEBUG)"),
          "csc core empty under NDEBUG");
    for (const char* id :
         {"csc-nav-features", "csc-nav-docs", "csc-nav-plugins",
          "csc-nav-settings", "csc-nav-login",
          "csc-settings-theme"}) {
      CHECK(Contains(app_cpp, id),
            "app.cpp identifier annotation present");
    }
    for (const char* id :
         {"csc-git-identity-name", "csc-git-identity-email",
          "csc-git-identity-save", "csc-git-commit-message"}) {
      CHECK(Contains(git_cpp, id),
            "git_page identifier annotation present");
    }
    // Identifier literals must go through CSC_ID so they vanish
    // from the release .so.
    CHECK(Contains(app_cpp, "CSC_ID(\"csc-nav-settings\")"),
          "identifiers guarded by CSC_ID");
    CHECK(Contains(git_cpp,
                   "CSC_ID(\"csc-git-identity-name\")"),
          "git identifiers guarded by CSC_ID");
  }

  fs::remove_all(tmp, ec);
  std::printf("csc tests: %d checks, %d failures\n", checks,
              failures);
  return failures == 0 ? 0 : 1;
}
