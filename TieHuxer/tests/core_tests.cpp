// Host-side core tests: project store, settings, .t highlighting, compiler stub.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../src/core/compiler.h"
#include "../src/core/debug_log.h"
#include "../src/core/code_nav.h"
#include "../src/core/completion.h"
#include "../src/core/editor_tabs.h"
#include "../src/core/editor_theme.h"
#include "../src/core/highlight.h"
#include "../src/core/large_file.h"
#include "../src/core/pinch_routing.h"
#include "../src/core/package_picker.h"
#include "../src/core/project_store.h"
#include "../src/core/tie_lib.h"
#include "../src/core/zip_import.h"

using namespace tiehuxer::core;
namespace fs = std::filesystem;

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg)                                        \
  do {                                                          \
    ++checks;                                                   \
    if (!(cond)) {                                              \
      ++failures;                                               \
      std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg);  \
    }                                                           \
  } while (0)

int main() {
  const fs::path root = fs::temp_directory_path() / "tiehuxer-core-tests";
  std::error_code ec;
  // Document fingerprint (highlight first-frame/render fix): a
  // fresh editor session restarts generation/revision counters,
  // so the provider distinguishes documents by fingerprint.
  {
    
    const auto android = FingerprintDocument(
        8, 220, {"类 启动窗口 : 窗口", "弹出提示", "结束 事件", ""});
    const auto android_again = FingerprintDocument(
        8, 220, {"类 启动窗口 : 窗口", "弹出提示", "结束 事件", ""});
    const auto webpage = FingerprintDocument(
        15, 420, {"类 启动页 : 网页", "变量 按钮1", "结束 事件", ""});
    const auto same_shape_other_text = FingerprintDocument(
        8, 220, {"类 启动类", "控制台.输出", "结束 方法", ""});
    CHECK(android == android_again, "fingerprint stable for same document");
    CHECK(android != webpage, "fingerprint differs across templates");
    CHECK(android != same_shape_other_text,
          "fingerprint differs for same line/byte counts, other text");
  }

  fs::remove_all(root, ec);
  ProjectStore store(root.string());

  CHECK(store.ListProjects().empty(), "empty store lists no projects");
  std::string error;
  ProjectInfo created;
  CHECK(store.CreateProject("演示项目", "tieapp_new_default", &created, &error),
        "create project");
  CHECK(!store.CreateProject("演示项目", "tieapp_new_default", nullptr, &error),
        "duplicate project rejected");
  CHECK(!store.CreateProject("a/b", "tieapp_new_default", nullptr, &error),
        "path separator rejected");
  {
    // Three android templates create three different entries
    // (user 2026-12-20: MD/newbie were identical to plain).
    ProjectInfo md_created, plain_created;
    CHECK(store.CreateProject("MD演示", "tieapp_old_md", &md_created,
                              &error),
          "create MD template project");
    CHECK(store.CreateProject("普通演示", "tieapp_old_default",
                              &plain_created, &error),
          "create plain template project");
    std::string md_entry, plain_entry, new_entry;
    CHECK(store.ReadFile(md_created.path + "/源代码/初始代码.t",
                         &md_entry) &&
              store.ReadFile(plain_created.path + "/源代码/初始代码.t",
                             &plain_entry) &&
              store.ReadFile(created.path + "/源代码/初始代码.t",
                             &new_entry),
          "read three template entries");
    CHECK(md_entry != plain_entry && new_entry != plain_entry &&
              md_entry != new_entry,
          "three template entries differ");
    CHECK(md_entry.find("@全局主题") != std::string::npos &&
              md_entry.find("MD亮主题_暗色标题栏") !=
                  std::string::npos &&
              md_entry.find("主题资源") != std::string::npos,
          "MD entry carries MD theme annotations");
    CHECK(md_entry.find("#1763eb") != std::string::npos &&
              md_entry.find("#2196f3") == std::string::npos,
          "MD entry theme color is Huxer Design primary");
    CHECK(new_entry.find("如何快速上手") != std::string::npos,
          "newbie entry carries guidance comments");
  }
  CHECK(!store.CreateProject("x", "nope", nullptr, &error),
        "unknown template rejected");
  ProjectInfo web_created;
  CHECK(store.CreateProject("网页演示", "tieapp_web", &web_created,
                            &error) &&
            web_created.project_type == "tiecode.web",
        "create webpage project");
  {
    std::ifstream entry(fs::path(web_created.path) / "源代码/初始代码.t");
    std::ostringstream body;
    body << entry.rdbuf();
    CHECK(body.str().find("类 启动页 : 网页") != std::string::npos &&
              body.str().find("弹性布局") != std::string::npos,
          "webpage template entry is original form");
  }
  CHECK(store.ListProjects().size() == 4, "four projects listed");
  CHECK(created.template_id == "tieapp_new_default",
        "template id persisted");
  {
    // HUI template (user 2026-12-24): declarative HUI entry,
    // android project type, designer-editable marked form.
    ProjectInfo hui_created;
    CHECK(store.CreateProject("HUI演示", "tieapp_hui_default",
                              &hui_created, &error) &&
              hui_created.project_type == "tiecode.android",
          "create HUI template project");
    std::string hui_entry;
    CHECK(store.ReadFile(hui_created.path + "/源代码/初始代码.t",
                         &hui_entry),
          "read HUI template entry");
    CHECK(hui_entry.find("类 启动窗口 : HUI窗口") !=
                  std::string::npos &&
              hui_entry.find("根布局 = 真") != std::string::npos &&
              hui_entry.find("纵向布局") != std::string::npos &&
              hui_entry.find("按钮组件") != std::string::npos &&
              hui_entry.find("事件 点击按钮:被单击()") !=
                  std::string::npos,
          "HUI entry is declarative marked form");
    bool hui_listed = false;
    for (const auto& t : BuiltinTemplates())
      hui_listed = hui_listed || t.id == "tieapp_hui_default";
    CHECK(hui_listed, "HUI template listed in BuiltinTemplates");
    CHECK(store.DeleteProject(hui_created.path, &error),
          "HUI template project cleaned up");
  }

  const FileNode tree = store.ListFiles(created.path);
  bool saw_src = false;
  bool saw_entry = false;
  for (const auto& child : tree.children) {
    if (child.name == "源代码") {
      saw_src = true;
      for (const auto& file : child.children) {
        if (file.name == "初始代码.t") saw_entry = true;
      }
    }
  }
  CHECK(saw_src && saw_entry, "file tree contains 源代码/初始代码.t");
  {  // build/ is shown in the structure drawer like the original
     // host (UI-049 corrected 2026-12-26: the dump project had no
     // build/ on disk); only host-internal entries stay hidden.
    CHECK(!TreeEntryHidden("build"), "build dir visible in tree");
    CHECK(!TreeEntryHidden("源代码") && !TreeEntryHidden("绳包"),
          "source/lib dirs visible in tree");
    CHECK(TreeEntryHidden(".git") && TreeEntryHidden(".cache") &&
              TreeEntryHidden(".gitignore") &&
              TreeEntryHidden("project.meta"),
          "host-internal entries hidden in tree");
    std::error_code build_ec;
    fs::create_directories(fs::path(created.path) / "build/outputs",
                           build_ec);
    CHECK(store.WriteFile(created.path + "/build/outputs/app.apk",
                          "apk", &error),
          "write build fixture");
    const FileNode build_tree = store.ListFiles(created.path);
    bool saw_build = false;
    for (const auto& child : build_tree.children) {
      if (child.name == "build" && child.is_dir &&
          !TreeEntryHidden(child.name)) {
        saw_build = !child.children.empty();
      }
    }
    CHECK(saw_build, "file tree lists build/ with outputs");
  }
  {  // Lazy 绳包 library subtrees: listed, not descended, until the
     // subtree is loaded explicitly on expand.
    const fs::path lib_src =
        fs::path(created.path) / "绳包/安卓基本库/源代码/组件";
    std::error_code lib_ec;
    fs::create_directories(lib_src, lib_ec);
    CHECK(store.WriteFile((lib_src / "窗口.t").string(), "类 窗口\n", &error),
          "write lib source fixture");
    const FileNode lazy_tree = store.ListFiles(created.path);
    const FileNode* lazy_sub = nullptr;
    for (const auto& child : lazy_tree.children) {
      if (child.name != "绳包") continue;
      for (const auto& lib : child.children) {
        for (const auto& sub : lib.children) {
          if (sub.name == "源代码") lazy_sub = &sub;
        }
      }
    }
    CHECK(lazy_sub != nullptr && !lazy_sub->children_loaded &&
              lazy_sub->children.empty(),
          "lib subdir listed lazy, children not scanned");
    const FileNode loaded =
        store.ListFiles(lazy_sub->path, false);
    CHECK(loaded.children.size() == 1 &&
              loaded.children[0].name == "组件" &&
              loaded.children[0].children.size() == 1,
          "lazy subtree loads on expand");
  }

  std::string content;
  CHECK(store.ReadFile(created.path + "/" + TemplateEntryFile(created.template_id),
                       &content),
        "read entry file");
  CHECK(content.find("弹出提示") != std::string::npos, "entry has toast call");
  CHECK(content.find("[[") != std::string::npos, "entry uses [[...]] long text");
  CHECK(store.WriteFile(created.path + "/源代码/初始代码.t", content + "// 改\n", &error),
        "write back entry");

  Settings settings;
  settings.theme_mode = ThemeMode::Dark;
  settings.editor_font_size = 16.0F;
  settings.terminal_font_size = 18.0F;
  settings.welcome_seen = true;
  CHECK(SaveSettings(root.string(), settings), "save settings");
  const Settings loaded = LoadSettings(root.string());
  CHECK(loaded.theme_mode == ThemeMode::Dark &&
            loaded.editor_font_size == 16.0F &&
            loaded.terminal_font_size == 18.0F && loaded.welcome_seen,
        "settings round trip");
  CHECK(ResolveDarkTheme(ThemeMode::FollowSystem, true) &&
            !ResolveDarkTheme(ThemeMode::FollowSystem, false) &&
            ResolveDarkTheme(ThemeMode::Dark, false) &&
            !ResolveDarkTheme(ThemeMode::Light, true),
        "theme mode resolution (D-8)");
  {  // P0 legacy dark_theme=1 migrates to manual Dark.
    const fs::path legacy = root / "legacy";
    fs::create_directories(legacy);
    std::FILE* f = std::fopen((legacy / "settings.txt").string().c_str(), "w");
    std::fputs("dark_theme=1\n", f);
    std::fclose(f);
    CHECK(LoadSettings(legacy.string()).theme_mode == ThemeMode::Dark,
          "legacy dark_theme migrates");
  }

  const std::string src =
      "类 窗口 : 安卓窗口\n"
      "    // 注释 变量\n"
      "    变量 计数 : 整数型 = 42\n"
      "    弹出提示([[你好]])\n"
      "    @附加权限([[android.permission.CAMERA]])\n"
      "结束 类\n";
  const auto spans = HighlightTieSource(src);
  auto kind_at = [&](const std::string& needle) {
    const std::size_t at = src.find(needle);
    for (const auto& span : spans) {
      if (at >= span.start && at < span.end) return span.kind;
    }
    return TokenKind::Plain;
  };
  CHECK(kind_at("类") == TokenKind::Keyword, "类 is keyword");
  CHECK(kind_at("变量 计数") == TokenKind::Keyword, "变量 is keyword");
  CHECK(kind_at("注释") == TokenKind::Comment, "comment span");
  CHECK(kind_at("42") == TokenKind::Number, "number span");
  CHECK(kind_at("你好") == TokenKind::String, "[[...]] string span");
  CHECK(kind_at("@附加权限") == TokenKind::Annotation, "annotation span");
  CHECK(kind_at("弹出提示") == TokenKind::Plain, "identifier stays plain");
  bool sorted = true;
  for (std::size_t i = 1; i < spans.size(); ++i) {
    sorted = sorted && spans[i].start >= spans[i - 1].end;
  }
  CHECK(sorted, "spans sorted non-overlapping");

  StubCompiler compiler;
  const CompileResult ok = compiler.Compile({created.path, "源代码/初始代码.t", false});
  CHECK(ok.ok && ok.apk_path.empty(), "stub compile ok, no apk yet");
  const CompileResult bad = compiler.Compile({created.path, "源代码/不存在.t", false});
  CHECK(!bad.ok && !bad.diagnostics.empty(), "stub compile reports missing entry");

  // Editor completion candidates (Lib-CodeEditor provider data source).
  CHECK(!TieCompletionCandidates().empty(), "completion candidates exist");
  const auto class_items = FilterTieCompletions("类");
  bool saw_class_snippet = false;
  for (const auto& item : class_items) {
    if (item.label == "类" && item.kind == CompletionKind::Snippet) {
      saw_class_snippet = true;
    }
    CHECK(item.label.rfind("类", 0) == 0, "prefix filter keeps matches only");
  }
  CHECK(saw_class_snippet, "类 snippet candidate present");
  CHECK(FilterTieCompletions("不存在的前缀").empty(), "unknown prefix no candidates");
  CHECK(FilterTieCompletions("").size() == TieCompletionCandidates().size(),
        "empty prefix returns all candidates");
  bool saw_toast = false;
  for (const auto& item : FilterTieCompletions("弹出")) {
    if (item.label == "弹出提示") saw_toast = true;
  }
  CHECK(saw_toast, "弹出提示 candidate present");
  // Detail truncation by display width, not code points (user
  // 2026-12-19: ASCII-heavy detail cut visually short, all-CJK ran
  // long). The screenshot detail fits whole under the width budget
  // even though it exceeds the old 26-point cap.
  CHECK(TruncateCompletionDetail(
            "设置.取整数(键:文本型):整数型（插件SDK）") ==
            "设置.取整数(键:文本型):整数型（插件SDK）",
        "ascii-heavy detail not cut short");
  {
    // 229dp estimated: fits the 236dp budget whole (old cap cut it).
    CHECK(TruncateCompletionDetail(
              "类型: 弹性布局:可调整边距布局组件（安卓基本库）") ==
              "类型: 弹性布局:可调整边距布局组件（安卓基本库）",
          "cjk detail within width unchanged");
    const std::string cjk = TruncateCompletionDetail(
        "类型: 弹性布局管理器:可调整边距布局组件管理器（安卓基本库）");
    CHECK(cjk.rfind("…") == cjk.size() - 3 &&
              cjk.size() > std::string("类型: 弹性布局管理器:可调整边距布局").size(),
          "long cjk detail fills width then ellipsis");
    const std::string ascii(80, 'a');
    const std::string cut = TruncateCompletionDetail(ascii);
    // 236dp budget: (236-6)/5.6 = 41 letters + ellipsis.
    CHECK(cut.size() == 41 + 3, "ascii detail width budget");
    CHECK(TruncateCompletionDetail("短") == "短", "short detail unchanged");
  }

  // 绳包 completion association: symbols declared in enabled 绳包
  // sources feed completion (all project types); @code fragments
  // and disabled libs contribute nothing.
  {
    const auto symbols = ExtractTieSymbols(
        "包名 TieHuxer.插件\n"
        "类 宿主\n"
        "    @静态\n"
        "    方法 通知(内容 : 文本型)\n"
        "    结束 方法\n"
        "    属性 标题 : 文本型\n"
        "    常量 版本 : 整数型 = 1\n"
        "    @code\n"
        "    方法 假方法()\n"
        "    @end\n"
        "结束 类\n"
        "类 窗口 : 组件\n"
        "结束 类\n",
        "插件SDK");
    bool saw_class = false, saw_method = false, saw_prop = false,
         saw_fake = false;
    for (const auto& item : symbols) {
      if (item.label == "宿主" &&
          item.kind == CompletionKind::TypeName &&
          item.detail.find("插件SDK") != std::string::npos) {
        saw_class = true;
      }
      if (item.label == "通知" &&
          item.kind == CompletionKind::Function &&
          item.insert_text == "通知($0)" &&
          item.detail.find("宿主.通知") != std::string::npos) {
        saw_method = true;
      }
      if (item.label == "标题" &&
          item.kind == CompletionKind::Property) {
        saw_prop = true;
      }
      if (item.label == "假方法") saw_fake = true;
    }
    CHECK(saw_class && saw_method && saw_prop && !saw_fake,
          "extract rope symbols, skip @code");
    const fs::path proj = root / "rope-completion";
    auto write = [](const fs::path& path, const std::string& text) {
      std::error_code wec;
      fs::create_directories(path.parent_path(), wec);
      std::ofstream out(path, std::ios::binary);
      out << text;
    };
    write(proj / "绳包/插件SDK/源代码/宿主接口.t",
          "类 宿主\n    方法 通知(内容 : 文本型)\n    结束 方法\n"
          "结束 类\n");
    write(proj / "绳包/插件SDK/示例/main.t",
          "类 示例类\n结束 类\n");
    write(proj / "绳包/插件SDK/lib.json",
          "{\"name\":\"插件SDK\"}\n");
    write(proj / "绳包/停用库/源代码/x.t", "类 停用类\n结束 类\n");
    write(proj / "绳包/停用库/lib.json", "{\"name\":\"停用库\"}\n");
    // Reference = directory existence; disabled state in .cache.
    write(proj / ".cache/tiehuxer-libs.json",
          "{\"disabled\":[\"停用库\"]}\n");
    bool saw_notify = false, saw_example = false, saw_disabled = false;
    for (const auto& item : ProjectTieLibCompletions(proj.string())) {
      if (item.label == "通知") saw_notify = true;
      if (item.label == "示例类") saw_example = true;
      if (item.label == "停用类") saw_disabled = true;
    }
    CHECK(saw_notify && !saw_example && !saw_disabled,
          "rope completion: enabled 源代码 only, no examples");
    // 绳包 read-only file operations.
    std::string rope_error, created_path, new_path;
    CHECK(!store.CreateEntry(
              proj.string(), (proj / "绳包/插件SDK/源代码").string(),
              "新文件.t", false, &created_path, &rope_error) &&
              rope_error.find("只读") != std::string::npos,
          "create inside rope refused");
    CHECK(!store.RenameEntry(
              proj.string(),
              (proj / "绳包/插件SDK/源代码/宿主接口.t").string(),
              "改名.t", &new_path, &rope_error),
          "rename inside rope refused");
    CHECK(!store.DeleteEntry(
              proj.string(),
              (proj / "绳包/插件SDK/源代码/宿主接口.t").string(),
              &rope_error),
          "delete inside rope refused");
  }

  // Editor tabs policy (P1 multi-tab).
  EditorTabs tabs;
  CHECK(tabs.Open("/p/a.t", "a.t") == 0, "open first tab");
  CHECK(tabs.Open("/p/b.t", "b.t") == 1, "open second tab");
  CHECK(tabs.Open("/p/a.t", "a.t") == 0 && tabs.tabs().size() == 2,
        "reopen activates existing tab");
  tabs.SetDirty("/p/a.t", true);
  CHECK(tabs.AnyDirty(), "dirty tracked");
  CHECK(tabs.Close(0) == CloseTabResult::NeedsSavePrompt,
        "dirty close needs prompt");
  CHECK(tabs.tabs().size() == 2, "dirty tab kept after refused close");
  tabs.SetDirty("/p/a.t", false);
  CHECK(tabs.Close(0) == CloseTabResult::Closed &&
            tabs.active()->path == "/p/b.t",
        "close active activates neighbour");
  CHECK(tabs.Close(9) == CloseTabResult::NotFound, "close missing tab");

  // Storage migration private -> shared (D-5): copy, never delete source.
  const fs::path shared = root / "shared";
  ProjectStore shared_store(shared.string());
  CHECK(ProbeWritableDir(shared.string()), "probe writable dir");
  CHECK(shared_store.MigrateProjectsFrom(root.string(), &error) == 4,
        "migrate copies all projects");
  CHECK(shared_store.ListProjects().size() == 4, "migrated projects listed");
  CHECK(store.ListProjects().size() == 4, "source projects kept");
  CHECK(shared_store.MigrateProjectsFrom(root.string(), &error) == 0,
        "second migration copies nothing");

  // Package picker filter shape (2026-12-20): .rmx/.tlb have no
  // MIME type, so an extensions entry makes HuxerUI's Android
  // resolvedMimeTypes clear the set and fall back to */* (picker
  // shows everything). The specs must filter by content type
  // only, extensions empty; the suffix gate is case-insensitive.
  {
    const PackagePickerSpec rmx = RmxPickerSpec();
    CHECK(rmx.name == "插件包" && rmx.suffix == ".rmx",
          "rmx picker spec name/suffix");
    CHECK(rmx.extensions.empty(),
          "rmx picker extensions empty (no */* fallback)");
    CHECK((rmx.content_types ==
           std::vector<std::string>{"application/octet-stream",
                                    "application/zip"}),
          "rmx picker content types octet-stream+zip");
    const PackagePickerSpec tlb = TlbPickerSpec();
    CHECK(tlb.name == "绳包" && tlb.suffix == ".tlb",
          "tlb picker spec name/suffix");
    CHECK(tlb.extensions.empty(),
          "tlb picker extensions empty (no */* fallback)");
    CHECK(tlb.content_types == rmx.content_types,
          "tlb picker content types octet-stream+zip");
    CHECK(HasPackageSuffix("a.rmx", ".rmx") &&
              HasPackageSuffix("a.RMX", ".rmx") &&
              HasPackageSuffix("插件.RmX", ".rmx"),
          "rmx suffix accepted case-insensitively");
    CHECK(HasPackageSuffix("a.tlb", ".tlb") &&
              HasPackageSuffix("a.TLB", ".tlb"),
          "tlb suffix accepted case-insensitively");
    CHECK(!HasPackageSuffix("a.zip", ".rmx") &&
              !HasPackageSuffix("a.rmx.zip", ".rmx") &&
              !HasPackageSuffix(".rmx", ".rmx") &&
              !HasPackageSuffix("a.tlb", ".rmx") &&
              !HasPackageSuffix("a.rmx", ".tlb"),
          "wrong/empty-stem package suffix rejected");
  }

  // Projects/ capitalisation (2026-12-20): legacy projects/ is
  // copy-migrated once into Projects/, never deleted, same-name
  // never overwritten; afterwards only Projects/ counts.
  {
    CHECK(fs::path(store.projects_dir()).filename() == "Projects",
          "projects_dir is capital Projects");
    CHECK(fs::path(store.legacy_projects_dir()).filename() ==
              "projects",
          "legacy_projects_dir is lowercase projects");
    auto write_file = [](const fs::path& path,
                         const std::string& body) {
      std::error_code wec;
      fs::create_directories(path.parent_path(), wec);
      std::ofstream out(path);
      out << body;
    };
    auto read_file = [](const fs::path& path) {
      std::ifstream in(path);
      std::ostringstream body;
      body << in.rdbuf();
      return body.str();
    };

    // Legacy only, no Projects/: a scan migrates by copy.
    const fs::path case_root = root / "case-legacy-only";
    write_file(case_root / "projects/旧项目/project.meta",
               "name=旧项目\n");
    write_file(case_root / "projects/旧项目/源代码/初始代码.t",
               "旧源码\n");
    write_file(case_root / "projects/旧项目二/project.meta",
               "name=旧项目二\n");
    ProjectStore case_store(case_root.string());
    CHECK(case_store.ListProjects().size() == 2,
          "legacy-only store lists migrated projects");
    CHECK(read_file(case_root / "Projects/旧项目/源代码/初始代码.t") ==
              "旧源码\n",
          "legacy project copied into Projects");
    CHECK(fs::exists(case_root / "projects/旧项目/project.meta"),
          "legacy projects tree retained after migration");
    CHECK(fs::exists(case_root /
                     "Projects/.legacy-projects-migrated"),
          "legacy migration marker written");
    CHECK(case_store.MigrateLegacyProjectsDir(&error) == 0,
          "second legacy migration copies nothing");
    // Deleted from Projects/ must not resurrect from legacy.
    CHECK(case_store.DeleteProject(
              (case_root / "Projects/旧项目").string(), &error),
          "delete migrated project");
    CHECK(case_store.ListProjects().size() == 1 &&
              !fs::exists(case_root / "Projects/旧项目"),
          "deleted project does not resurrect from legacy");
    // New projects land in Projects/ only, never legacy.
    ProjectInfo case_created;
    CHECK(case_store.CreateProject("新项目", "tieapp_new_default",
                                   &case_created, &error) &&
              fs::path(case_created.path).parent_path() ==
                  case_root / "Projects" &&
              !fs::exists(case_root / "projects/新项目"),
          "new project created under Projects only");

    // Both trees, same name: Projects/ wins, missing copied.
    const fs::path both_root = root / "case-both";
    write_file(both_root / "projects/同名/project.meta", "legacy\n");
    write_file(both_root / "Projects/同名/project.meta", "current\n");
    write_file(both_root / "projects/独有/project.meta", "only\n");
    ProjectStore both_store(both_root.string());
    CHECK(both_store.MigrateLegacyProjectsDir(&error) == 1,
          "both-trees migration copies only the missing project");
    CHECK(read_file(both_root / "Projects/同名/project.meta") ==
              "current\n",
          "same-name project in Projects not overwritten");
    CHECK(fs::exists(both_root / "Projects/独有/project.meta") &&
              fs::exists(both_root / "projects/同名/project.meta"),
          "missing copied, legacy same-name retained");

    // No legacy tree: no marker, so a legacy tree appearing
    // later still migrates on the next scan.
    const fs::path fresh_root = root / "case-fresh";
    ProjectStore fresh_store(fresh_root.string());
    CHECK(fresh_store.EnsureRoot(&error) &&
              !fs::exists(fresh_root /
                          "Projects/.legacy-projects-migrated"),
          "no legacy tree, no migration marker");
    write_file(fresh_root / "projects/迟到项目/project.meta",
               "name=迟到项目\n");
    CHECK(fresh_store.ListProjects().size() == 1 &&
              fs::exists(fresh_root / "Projects/迟到项目/project.meta"),
          "late-appearing legacy tree still migrates");

    // Private -> shared migration from a legacy-only source root.
    const fs::path priv_root = root / "case-private-legacy";
    write_file(priv_root / "projects/私有旧项目/project.meta",
               "name=私有旧项目\n");
    const fs::path dest_root = root / "case-shared-dest";
    ProjectStore dest_store(dest_root.string());
    CHECK(dest_store.MigrateProjectsFrom(priv_root.string(),
                                         &error) == 1 &&
              fs::exists(dest_root /
                         "Projects/私有旧项目/project.meta") &&
              fs::exists(priv_root /
                         "projects/私有旧项目/project.meta"),
          "MigrateProjectsFrom reads legacy-only source, keeps it");
  }

  // CompilerService payload probe (D-2 layout, P2 packaging).
  CompilerService service(CompilerPayload{"/nonexistent/lib", root.string(),
                                          root.string()});
  CHECK(!service.CheckPayload().Ready(), "payload absent before P2");
  const CompileResult svc =
      service.Compile({created.path, "源代码/初始代码.t", false});
  CHECK(svc.ok && svc.log.find("P2") != std::string::npos,
        "service stub compile mentions P2 payload");

  // Basic-library selection by build target (任务线2, 2026-12-17):
  // 安卓 stdlib-t, Linux stdlib-t-linux, 网页 stdlib-t-webpage.
  // Linux/webpage libraries are gated on the ASTER-READY marker the
  // compiler-side adapted library will ship; the original 结绳
  // .tlb form must fail closed by name, never feed aster.
  {
    const fs::path fake_data = root / "fake-data";
    const fs::path fake_lib = root / "fake-lib";
    for (const char* sub : {"compiler/runtime", "compiler/stdlib-t",
                            "compiler/stdlib-t-linux/源代码",
                            "compiler/stdlib-t-webpage/源代码"}) {
      fs::create_directories(fake_data / sub);
    }
    std::FILE* jar = std::fopen(
        (fake_data / "compiler/android.jar").string().c_str(), "wb");
    std::fclose(jar);
    fs::create_directories(fake_lib);
    std::FILE* exe =
        std::fopen((fake_lib / "libaster.so").string().c_str(), "wb");
    std::fclose(exe);
    const CompilerPayload fake{fake_lib.string(), fake_data.string(),
                               root.string()};
    CHECK(BasicLibraryDir(fake, BuildTarget::ApkActivity) ==
              fake.StdlibDir(),
          "android target selects stdlib-t");
    CHECK(BasicLibraryDir(fake, BuildTarget::ApkNative) == fake.StdlibDir(),
          "native target selects stdlib-t");
    CHECK(BasicLibraryDir(fake, BuildTarget::LinuxElf) ==
              fake.StdlibLinuxDir(),
          "linux target selects stdlib-t-linux");
    CHECK(BasicLibraryDir(fake, BuildTarget::Webpage) ==
              fake.StdlibWebpageDir(),
          "webpage target selects stdlib-t-webpage");
    CHECK(BasicLibraryReady(fake, BuildTarget::ApkActivity),
          "android library ready without marker");
    CHECK(!BasicLibraryReady(fake, BuildTarget::LinuxElf),
          "linux library gated without ASTER-READY");
    CHECK(!BasicLibraryReady(fake, BuildTarget::Webpage),
          "webpage library gated without ASTER-READY");
    CompilerService fake_service(fake);
    const PayloadStatus fake_status = fake_service.CheckPayload();
    CHECK(fake_status.Ready() && fake_status.linux_stdlib_present &&
              fake_status.webpage_stdlib_present,
          "payload status reports linux/webpage libraries");
    CompileRequest linux_req{created.path, "源代码/初始代码.t", false};
    linux_req.target = BuildTarget::LinuxElf;
    const CompileResult linux_result = fake_service.Compile(linux_req);
    CHECK(!linux_result.ok &&
              linux_result.log.find("未就绪") != std::string::npos &&
              linux_result.log.find("ASTER-READY") != std::string::npos,
          "linux build fails closed by name without ASTER-READY");
    CompileRequest web_req{created.path, "源代码/初始代码.t", false};
    web_req.target = BuildTarget::Webpage;
    const CompileResult web_result = fake_service.Compile(web_req);
    CHECK(!web_result.ok &&
              web_result.log.find("网页") != std::string::npos &&
              web_result.log.find("ASTER-READY") != std::string::npos,
          "webpage build fails closed by name without ASTER-READY");
    std::FILE* marker = std::fopen(
        (fake_data / "compiler/stdlib-t-linux/ASTER-READY").string().c_str(),
        "wb");
    std::fclose(marker);
    CHECK(BasicLibraryReady(fake, BuildTarget::LinuxElf),
          "linux library ready once ASTER-READY marker lands");
    // Linux argv (任务线2续): build-t --linux, sources in the
    // library-first / project / entry-last order CompileReal
    // assembles, then -o <elf>. The explicit 控制台.t in the list
    // is what stops aster --linux searching cwd/exe-relative.
  {
    // 宏定义 field parsing (compiler 28d0c73 --define).
    const auto defines =
        ParseMacroDefines("名称=测试, 数量=42；调试\n 空格 = 值 ");
    CHECK(defines.size() == 4 && defines[0] == "名称=测试" &&
              defines[1] == "数量=42" && defines[2] == "调试" &&
              defines[3] == "空格 = 值",
          "macro defines split/trim");
    CHECK(ParseMacroDefines("").empty() &&
              ParseMacroDefines(" ,; ").empty(),
          "macro defines empty");
    CHECK(ParseMacroDefines("1bad=1").size() == 1,
          "macro defines invalid passes to compiler by name");
  }
  {
    // Fine-anchor stage-hook event lines (2026-12-27).
    std::string anchor;
    std::string context;
    CHECK(ParseStageHookLine(
              "aster stage-hook: {\"anchor\":\"after_dex\","
              "\"context\":{\"dex_bytes\":123,\"note\":\"a}b\"}}",
              &anchor, &context) &&
              anchor == "after_dex" &&
              context == "{\"dex_bytes\":123,\"note\":\"a}b\"}",
          "stage hook line parses anchor + context");
    CHECK(!ParseStageHookLine(
              "aster stage-hook: after_dex acknowledged", &anchor,
              &context) &&
              !ParseStageHookLine("aster timing: dex-emit 1 ms",
                                  &anchor, &context) &&
              !ParseStageHookLine(
                  "aster stage-hook: {\"anchor\":\"after_dex\"}",
                  &anchor, &context),
          "stage hook non-event lines rejected");
  }
    const std::vector<std::string> linux_argv = LinuxElfArgv(
        "libaster.so",
        {"compiler/stdlib-t-linux/控制台.t", "proj/源代码/工具.t",
         "proj/源代码/初始代码.t"},
        "proj/build/hello");
    CHECK(linux_argv.size() == 9 && linux_argv[1] == "build-t" &&
              linux_argv[2] == "--diagnostics-json" &&
              linux_argv[3] == "--linux",
          "linux argv is build-t --diagnostics-json --linux");
    CHECK(linux_argv[4].find("stdlib-t-linux") != std::string::npos &&
              linux_argv[6].find("初始代码.t") != std::string::npos,
          "linux argv library first, entry last");
    CHECK(linux_argv[7] == "-o" && linux_argv[8] == "proj/build/hello",
          "linux argv ends -o <elf>");
    // Runnable staging (2026-12-17 device: /sdcard noexec, ELF
    // exec exits 126 from the project build dir): the copy lands
    // in <data>/linux-bin/<project> with owner-exec set.
    const fs::path elf_src = root / "fake-elf";
    {
      std::FILE* elf = std::fopen(elf_src.string().c_str(), "wb");
      std::fputs("\x7f" "ELF-fake", elf);
      std::fclose(elf);
    }
    std::string runnable;
    std::string stage_error;
    CHECK(StageLinuxRunnableElf(elf_src.string(), fake_data.string(),
                                "hello", &runnable, &stage_error),
          "linux elf stages into private linux-bin");
    CHECK(runnable ==
                  (fake_data / "linux-bin/hello").string() &&
              fs::exists(runnable) &&
              (fs::status(runnable).permissions() &
               fs::perms::owner_exec) != fs::perms::none,
          "staged elf path and owner-exec permission");
    CHECK(!StageLinuxRunnableElf(elf_src.string(), "", "hello",
                                 &runnable, &stage_error) &&
              !stage_error.empty(),
          "staging without data dir fails by name");
  }

  // Minimal ZIP import: stored entry built by hand + traversal rejected.
  auto write_zip = [](const fs::path& path, const std::string& name,
                      const std::string& data) {
    std::string zip;
    auto put16 = [&](std::uint16_t v) {
      zip.push_back(static_cast<char>(v & 0xFF));
      zip.push_back(static_cast<char>(v >> 8));
    };
    auto put32 = [&](std::uint32_t v) {
      put16(static_cast<std::uint16_t>(v & 0xFFFF));
      put16(static_cast<std::uint16_t>(v >> 16));
    };
    // Real CRC: the importer verifies it (绳包 install integrity).
    std::uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char byte : data) {
      crc ^= byte;
      for (int k = 0; k < 8; ++k) {
        crc = (crc & 1) ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
      }
    }
    crc ^= 0xFFFFFFFFu;
    const std::size_t local_at = zip.size();
    put32(0x04034b50); put16(20); put16(0); put16(0); put16(0); put16(0);
    put32(crc); put32(static_cast<std::uint32_t>(data.size()));
    put32(static_cast<std::uint32_t>(data.size()));
    put16(static_cast<std::uint16_t>(name.size())); put16(0);
    zip += name; zip += data;
    const std::size_t central_at = zip.size();
    put32(0x02014b50); put16(20); put16(20); put16(0); put16(0); put16(0);
    put16(0); put32(crc); put32(static_cast<std::uint32_t>(data.size()));
    put32(static_cast<std::uint32_t>(data.size()));
    put16(static_cast<std::uint16_t>(name.size()));
    put16(0); put16(0); put16(0); put16(0); put32(0);
    put32(static_cast<std::uint32_t>(local_at));
    zip += name;
    put32(0x06054b50); put16(0); put16(0); put16(1); put16(1);
    put32(static_cast<std::uint32_t>(zip.size() - central_at));
    put32(static_cast<std::uint32_t>(central_at)); put16(0);
    std::FILE* f = std::fopen(path.string().c_str(), "wb");
    std::fwrite(zip.data(), 1, zip.size(), f);
    std::fclose(f);
  };
  const fs::path zip_path = root / "导入项目.zip";
  write_zip(zip_path, "导入项目/源代码/初始代码.t", "类 启动窗口 : 窗口\n");
  const ZipImportResult imported =
      ImportProjectZip(zip_path.string(), shared_store.projects_dir());
  CHECK(imported.ok && imported.files == 1, "zip import stored entry");
  CHECK(fs::exists(fs::path(imported.project_path) / "源代码" / "初始代码.t"),
        "zip import strips top folder");
  const fs::path evil_zip = root / "evil.zip";
  write_zip(evil_zip, "../evil.txt", "x");
  CHECK(!ImportProjectZip(evil_zip.string(), shared_store.projects_dir()).ok,
        "zip traversal rejected");

  // Project/file management (P1 完善轮): rename/delete/create/export.
  {
    ProjectInfo managed;
    CHECK(store.CreateProject("待管理", "tieapp_new_default", &managed, &error),
          "create managed project");
    std::string created_path;
    CHECK(store.CreateEntry(managed.path, managed.path + "/源代码", "新窗口.t",
                            false, &created_path, &error),
          "create .t file");
    std::string skeleton;
    CHECK(store.ReadFile(created_path, &skeleton) &&
              skeleton.find("类 新窗口") != std::string::npos,
          "new .t file has class skeleton");
    CHECK(!store.CreateEntry(managed.path, managed.path, "a/b", false,
                             nullptr, &error),
          "create entry rejects separator");
    CHECK(!store.CreateEntry(managed.path, root.string(), "x.t", false,
                             nullptr, &error),
          "create entry outside project rejected");
    CHECK(store.CreateEntry(managed.path, managed.path, "资源", true,
                            &created_path, &error),
          "create folder");
    // Tree audit 2026-12-21: named errors, guards, deep listing.
    CHECK(!store.CreateEntry(managed.path, managed.path + "/源代码",
                             "新窗口.t", false, nullptr, &error) &&
              error.find("已存在") != std::string::npos,
          "create duplicate named error");
    CHECK(!store.CreateEntry(managed.path, managed.path + "/源代码",
                             "", false, nullptr, &error) &&
              error.find("不能为空") != std::string::npos,
          "create empty name named error");
    CHECK(!store.CreateEntry(managed.path, managed.path + "/源代码",
                             "a/b.t", false, nullptr, &error) &&
              error.find("分隔符") != std::string::npos,
          "create separator named error");
    CHECK(!store.CreateEntry(managed.path, managed.path + "/源代码",
                             " 空格.t", false, nullptr, &error) &&
              error.find("首尾") != std::string::npos,
          "create leading-space named error");
    CHECK(!store.CreateEntry(managed.path,
                             managed.path + "/不存在的目录", "x.t",
                             false, nullptr, &error) &&
              error.find("不存在") != std::string::npos,
          "create missing parent named error");
    CHECK(store.CreateEntry(managed.path, managed.path + "/源代码",
                            "空目录", true, &created_path, &error),
          "create empty folder");
    CHECK(store.CreateEntry(managed.path, created_path, "中文 文件.txt",
                            false, &created_path, &error),
          "create chinese name with inner space");
    CHECK(!store.CheckImportEntry(managed.path,
                                  managed.path + "/源代码", "新窗口.t",
                                  &error) &&
              error.find("已存在") != std::string::npos,
          "import duplicate refused, no overwrite");
    CHECK(store.CheckImportEntry(managed.path,
                                 managed.path + "/源代码", "导入.txt",
                                 &error),
          "import fresh name ok");
    {
      // 绳包 read-only: create/import/rename/delete all refused.
      const std::string rope = managed.path + "/绳包/安卓基本库";
      fs::create_directories(rope + "/源代码");
      { std::ofstream(rope + "/源代码/窗口.t") << "类 窗口\n"; }
      CHECK(!store.CreateEntry(managed.path, rope + "/源代码", "x.t",
                               false, nullptr, &error) &&
                error.find("绳包只读") != std::string::npos,
            "create in rope refused");
      CHECK(!store.CheckImportEntry(managed.path, rope, "x.txt",
                                    &error) &&
                error.find("绳包只读") != std::string::npos,
            "import into rope refused");
      CHECK(!store.RenameEntry(managed.path, rope + "/源代码/窗口.t",
                               "新.t", nullptr, &error) &&
                error.find("绳包只读") != std::string::npos,
            "rename in rope refused");
      CHECK(!store.DeleteEntry(managed.path, rope + "/源代码/窗口.t",
                               &error) &&
                error.find("绳包只读") != std::string::npos,
            "delete in rope refused");
    }
    {
      // Deep tree lists fully (was depth>6 empty).
      fs::path deep = fs::path(managed.path) / "源代码";
      for (int i = 0; i < 9; ++i) deep /= "层" + std::to_string(i);
      fs::create_directories(deep);
      { std::ofstream(deep / "深层文件.t") << "类 深层\n"; }
      const FileNode tree = store.ListFiles(managed.path);
      std::function<bool(const FileNode&)> has_deep =
          [&](const FileNode& node) {
            if (node.name == "深层文件.t") return true;
            for (const auto& child : node.children)
              if (has_deep(child)) return true;
            return false;
          };
      CHECK(has_deep(tree), "deep tree (9 levels) listed");
    }
    {
      std::string same;
      CHECK(store.RenameEntry(managed.path,
                              managed.path + "/源代码/新窗口.t",
                              "新窗口.t", &same, &error),
            "rename same name is no-op success");
      CHECK(!store.RenameEntry(managed.path, managed.path, "改名",
                               nullptr, &error) &&
                error.find("根目录") != std::string::npos,
            "rename project root named error");
      CHECK(!store.DeleteEntry(managed.path, managed.path, &error) &&
                error.find("根目录") != std::string::npos,
            "delete project root named error");
    }
    std::string renamed;
    CHECK(store.RenameEntry(managed.path, managed.path + "/源代码/新窗口.t",
                            "主窗口.t", &renamed, &error),
          "rename file");
    CHECK(fs::exists(renamed), "renamed file exists");
    CHECK(!store.DeleteEntry(managed.path, managed.path, &error),
          "delete project root via entry rejected");
    CHECK(!store.DeleteEntry(managed.path, root.string(), &error),
          "delete outside project rejected");
    CHECK(store.DeleteEntry(managed.path, created_path, &error),
          "delete folder");
    // ZIP export round-trips through import.
    const fs::path export_zip = root / "export" / "待管理.zip";
    const ZipExportResult exported =
        ExportProjectZip(managed.path, export_zip.string());
    CHECK(exported.ok && exported.files >= 3, "zip export writes files");
    const fs::path reimport_root = root / "reimport";
    ProjectStore reimport_store(reimport_root.string());
    reimport_store.EnsureRoot(&error);
    const ZipImportResult round_trip =
        ImportProjectZip(export_zip.string(), reimport_store.projects_dir());
    CHECK(round_trip.ok, "exported zip reimports");
    CHECK(fs::exists(fs::path(round_trip.project_path) / "源代码" /
                     "主窗口.t"),
          "round trip keeps renamed file");
    // Rename + delete project.
    std::string new_project_path;
    CHECK(store.RenameProject(managed.path, "已改名", &new_project_path,
                              &error),
          "rename project");
    CHECK(store.ListProjects().size() == 5, "renamed project listed");
    bool saw_new_name = false;
    for (const auto& p : store.ListProjects()) {
      saw_new_name = saw_new_name || p.name == "已改名";
    }
    CHECK(saw_new_name, "project list shows new name");
    CHECK(!store.RenameProject(new_project_path, "演示项目", nullptr, &error),
          "rename to existing rejected");
    CHECK(store.DeleteProject(new_project_path, &error), "delete project");
    CHECK(store.ListProjects().size() == 4, "deleted project unlisted");
    CHECK(!store.DeleteProject(root.string(), &error),
          "delete non-project dir rejected");
  }
  {  // Tab path rewrites on rename/delete.
    EditorTabs path_tabs;
    path_tabs.Open("/p/源代码/a.t", "a.t");
    path_tabs.Open("/p/源代码/b.t", "b.t");
    path_tabs.Open("/p/c.t", "c.t");
    path_tabs.SetDirty("/p/源代码/b.t", true);
    path_tabs.RenamePathPrefix("/p/源代码", "/p/源码", "源码");
    CHECK(path_tabs.tabs()[0].path == "/p/源码/a.t", "tab path follows rename");
    CHECK(path_tabs.AnyDirtyUnder("/p/源码"), "dirty under prefix detected");
    CHECK(path_tabs.RemovePathPrefix("/p/源码") == 2 &&
              path_tabs.tabs().size() == 1,
          "remove prefix closes tabs");
  }
  {  // Editor theme settings round trip.
    Settings themed;
    themed.editor_line_spacing = 1.5F;
    themed.editor_font = 1;
    CHECK(SaveSettings(root.string(), themed), "save themed settings");
    const Settings loaded_themed = LoadSettings(root.string());
    CHECK(loaded_themed.editor_line_spacing == 1.5F &&
              loaded_themed.editor_font == 1,
          "line spacing/font round trip");
  }
  {  // UI-038/039: editor theme slots, hex + line-spacing parsing,
     // color override persistence.
    CHECK(EditorColorSlots().size() == 16, "16 editor color slots");
    // UI-037: every slot belongs to a declared .ref-section group,
    // groups in general/basic order, 8 slots each.
    CHECK(EditorColorGroups().size() == 2 &&
              std::string(EditorColorGroups()[0].id) == "general" &&
              std::string(EditorColorGroups()[1].id) == "basic",
          "editor color groups general/basic");
    int general_slots = 0;
    int basic_slots = 0;
    for (const auto& slot : EditorColorSlots()) {
      if (std::string(slot.group) == "general") ++general_slots;
      if (std::string(slot.group) == "basic") ++basic_slots;
    }
    CHECK(general_slots == 8 && basic_slots == 8,
          "editor color slots grouped 8/8");
    // UI-015: kind derives from recorded type, else template.
    CHECK(ResolveProjectKind("tiecode.linux", "tieapp_old_default") ==
                  ProjectKind::Linux &&
              ResolveProjectKind("", "tieapp_linux") ==
                  ProjectKind::Linux &&
              ResolveProjectKind("", "tieapp_web") == ProjectKind::Web &&
              ResolveProjectKind("", "tieapp_old_md") ==
                  ProjectKind::Android &&
              ResolveProjectKind("python", "") == ProjectKind::Unknown &&
              ResolveProjectKind("", "") == ProjectKind::Unknown,
          "project kind mapping");
    CHECK(ProjectTypeForTemplate("tieapp_linux") == "tiecode.linux" &&
              ProjectTypeForTemplate("nope").empty(),
          "project type for template");
    CHECK(FindEditorColorSlot("keyword") != nullptr &&
              FindEditorColorSlot("nope") == nullptr,
          "slot lookup by id");
    std::uint32_t argb = 0;
    CHECK(ParseHexColor("#569CD6", &argb) && argb == 0xFF569CD6u,
          "hex RRGGBB gains opaque alpha");
    CHECK(ParseHexColor("2d3f51b5", &argb) && argb == 0x2D3F51B5u,
          "hex AARRGGBB without hash, lowercase");
    CHECK(ParseHexColor("#F00", &argb) && argb == 0xFFFF0000u,
          "hex RGB expands");
    CHECK(!ParseHexColor("#12345", &argb) && !ParseHexColor("red", &argb) &&
              !ParseHexColor("", &argb),
          "hex rejects junk");
    CHECK(FormatHexColor(0xFF569CD6u) == "#FF569CD6", "hex format");
    std::map<std::string, std::string> overrides;
    CHECK(EditorColorHex(overrides, "keyword", true) == "#569CD6" &&
              EditorColorHex(overrides, "keyword", false) == "#DE3A49",
          "slot default per brightness");
    overrides["keyword"] = "#FF0000";
    CHECK(EditorColorHex(overrides, "keyword", true) == "#FFFF0000",
          "override wins over default");
    overrides["keyword"] = "junk";
    CHECK(EditorColorHex(overrides, "keyword", true) == "#569CD6",
          "invalid override falls back to default");
    CHECK(EditorColorHex(overrides, "nope", true).empty(),
          "unknown slot has no color");
    float spacing = 0.0F;
    CHECK(ParseLineSpacing("1", &spacing) && spacing == 1.0F,
          "line spacing integer");
    CHECK(ParseLineSpacing(" 1.25 ", &spacing) && spacing == 1.25F,
          "line spacing decimal with spaces");
    CHECK(!ParseLineSpacing("", &spacing) &&
              !ParseLineSpacing("abc", &spacing) &&
              !ParseLineSpacing("1.2x", &spacing) &&
              !ParseLineSpacing("0.2", &spacing) &&
              !ParseLineSpacing("9", &spacing),
          "line spacing rejects junk/out of range");
    CHECK(FormatLineSpacing(1.0F) == "1" &&
              FormatLineSpacing(1.2F) == "1.2",
          "line spacing row format (SD-36)");
    Settings colored;
    colored.editor_colors["keyword"] = "#FFFF0000";
    colored.editor_colors["background"] = "#FF101010";
    CHECK(SaveSettings(root.string(), colored), "save color overrides");
    const Settings loaded_colored = LoadSettings(root.string());
    CHECK(loaded_colored.editor_colors == colored.editor_colors,
          "color overrides round trip");
  }

  {  // P1 对比轮：相对时间 / 默认深色 / 新设置项 / 模板名 / 创建表单字段。
    const std::int64_t now = 1700000000;
    CHECK(RelativeModifyText(now - 5, now) == "修改:5秒前", "relative seconds");
    CHECK(RelativeModifyText(now - 180, now) == "修改:3分钟前", "relative minutes");
    CHECK(RelativeModifyText(now - 7200, now) == "修改:2小时前", "relative hours");
    CHECK(RelativeModifyText(now - 3 * 86400, now) == "修改:3天前", "relative days");
    CHECK(RelativeModifyText(now - 14 * 86400, now) == "修改:2周前", "relative weeks");
    CHECK(RelativeModifyText(now - 90LL * 86400, now) == "修改:3月前", "relative months");
    CHECK(RelativeModifyText(now - 800LL * 86400, now) == "修改:2年前", "relative years");
    CHECK(RelativeModifyText(now + 60, now) == "修改:0秒前", "relative future clamps");
    CHECK(Settings{}.terminal_font_size == 10.0F,
          "terminal font defaults to 10sp");
    CHECK(Settings{}.theme_mode == ThemeMode::Dark,
          "fresh install defaults to dark like original");
    Settings fresh;
    fresh.scheme_seen = true;
    fresh.standalone = true;
    fresh.project_columns = 3;
    fresh.build_log_level = 3;
    CHECK(SaveSettings(root.string(), fresh), "save scheme/columns settings");
    const Settings loaded_fresh = LoadSettings(root.string());
    CHECK(loaded_fresh.scheme_seen && loaded_fresh.standalone &&
              loaded_fresh.project_columns == 3 &&
              loaded_fresh.build_log_level == 3,
          "scheme/standalone/columns/log-level round trip");
    CHECK(Settings{}.build_log_level == 1,
          "log level defaults to Info 及以上 like original");
    const auto& templates = BuiltinTemplates();
    CHECK(templates.size() == 4 && templates[0].name == "空工程模板" &&
              templates[1].name == "MD主题模板" &&
              templates[2].name == "新手空工程模板" &&
              templates[3].name == "HUI模板",
          "template names/order match original page + HUI");
    ProjectInfo form_created;
    CHECK(store.CreateProject("表单项目", "tieapp_old_default", "我的应用",
                              "我的.安卓.应用", &form_created, &error),
          "create with app/package names");
    std::string meta;
    CHECK(store.ReadFile(form_created.path + "/project.meta", &meta) &&
              meta.find("app_name=我的应用") != std::string::npos &&
              meta.find("package_name=我的.安卓.应用") != std::string::npos,
          "app/package recorded in project.meta");
    // Package derivation (user 2026-12-20): Chinese -> full
    // pinyin, English as-is lowercased, digit start prefixed.
    CHECK(DerivePackageName("我的应用") == "com.inanib.app.wodeyingyong",
          "derive: chinese full pinyin");
    CHECK(DerivePackageName("测试应用") ==
              "com.inanib.app.ceshiyingyong",
          "derive: 测试应用 full pinyin");
    CHECK(DerivePackageName("MyApp") == "com.inanib.app.myapp",
          "derive: english lowercased as-is");
    CHECK(DerivePackageName("我的应用1") ==
              "com.inanib.app.wodeyingyong1",
          "derive: mixed chinese + digit");
    CHECK(DerivePackageName("123") == "com.inanib.app.app123",
          "derive: digit start prefixed");
    CHECK(IsValidPackageName(DerivePackageName("我的应用")) &&
              !IsValidPackageName("我的.安卓.应用"),
          "derive: result valid, chinese dotted form rejected");
    // 修改属性 save: upserts props, preserves unknown fields,
    // dual-writes meta.
    {
      ProjectMetaInfo props = ReadProjectMeta(form_created.path);
      props.app_name = "新名称";
      props.package_name = "com.example.newpkg";
      props.version_code = 7;
      props.version_name = "2.1";
      props.min_sdk = 26;
      props.target_sdk = 36;
      props.macros = "DEBUG=1";
      std::string save_error;
      CHECK(SaveProjectProperties(form_created.path, props, true,
                                  &save_error),
            "props: save ok");
      const ProjectMetaInfo reread = ReadProjectMeta(form_created.path);
      CHECK(reread.package_name == "com.example.newpkg" &&
                reread.app_name == "新名称" && reread.version_code == 7 &&
                reread.version_name == "2.1" && reread.min_sdk == 26 &&
                reread.target_sdk == 36 && reread.macros == "DEBUG=1",
            "props: round trip through project.json");
      std::string json;
      CHECK(store.ReadFile(form_created.path + "/project.json", &json) &&
                json.find("\"app_pkg\": \"com.example.newpkg\"") !=
                    std::string::npos &&
                json.find("\"kind\"") != std::string::npos,
            "props: app_pkg written, other fields preserved");
      std::string meta2;
      CHECK(store.ReadFile(form_created.path + "/project.meta", &meta2) &&
                meta2.find("package_name=com.example.newpkg") !=
                    std::string::npos,
            "props: meta dual-written");
    }
    // Web projects have no package name (user 2026-12-26): the
    // declared create fields are 工程名称/网页名称 only, and a
    // 修改属性 save must not inject Android-only fields
    // (app_pkg/package_name/version/sdk) into a web project.
    {
      ProjectInfo web_props;
      CHECK(store.CreateProjectDeclared(
                "网页属性", "tiecode.web", "tieapp_web",
                {{"project_name", "网页属性"},
                 {"web_name", "网页属性"}},
                &web_props, &error),
            "web props: declared web create ok");
      std::string web_meta, web_json;
      CHECK(store.ReadFile(web_props.path + "/project.meta", &web_meta) &&
                store.ReadFile(web_props.path + "/project.json", &web_json) &&
                web_meta.find("package_name") == std::string::npos &&
                web_json.find("app_pkg") == std::string::npos,
            "web props: create writes no package name");
      ProjectMetaInfo props = ReadProjectMeta(web_props.path);
      props.app_name = "新网页名";
      props.package_name = "com.example.shouldnotland";
      props.macros = "DEBUG=1";
      std::string save_error;
      CHECK(SaveProjectProperties(web_props.path, props, false,
                                  &save_error),
            "web props: save ok");
      CHECK(store.ReadFile(web_props.path + "/project.meta", &web_meta) &&
                store.ReadFile(web_props.path + "/project.json", &web_json) &&
                web_meta.find("package_name") == std::string::npos &&
                web_json.find("app_pkg") == std::string::npos &&
                web_json.find("min_sdk") == std::string::npos &&
                web_json.find("target_sdk") == std::string::npos &&
                web_json.find("\"app_name\": \"新网页名\"") !=
                    std::string::npos &&
                web_json.find("\"macros\": \"DEBUG=1\"") !=
                    std::string::npos,
            "web props: save injects no android fields");
      CHECK(store.DeleteProject(web_props.path, &error),
            "web props: cleanup");
    }
    CHECK(!store.CreateProject("", "tieapp_old_default", nullptr, &error) &&
              error == "工程名称不能为空",
          "empty project name uses original tip text");
  }
  {  // Generic declared-type creation (2026-12-19): a plugin type
     // the host has never heard of creates through fields{} --
     // arbitrary declared keys recorded in project.meta, generic
     // scaffold entry, type id recorded verbatim.
    ProjectInfo plugin_created;
    CHECK(store.CreateProjectDeclared(
              "插件工程", "example.custom", "custom_empty",
              {{"project_name", "插件工程"},
               {"author", "nanib"},
               {"version", "1.0"},
               {"template", "custom_empty"}},
              &plugin_created, &error) &&
              plugin_created.project_type == "example.custom" &&
              plugin_created.template_id == "custom_empty",
          "declared plugin type creates without host whitelist");
    std::string meta;
    CHECK(store.ReadFile(plugin_created.path + "/project.meta", &meta) &&
              meta.find("project_type=example.custom\n") !=
                  std::string::npos &&
              meta.find("author=nanib\n") != std::string::npos &&
              meta.find("version=1.0\n") != std::string::npos &&
              meta.find("project_name=") == std::string::npos,
          "declared fields{} recorded in project.meta");
    std::string entry;
    CHECK(store.ReadFile(plugin_created.path + "/源代码/初始代码.t",
                         &entry) &&
              !entry.empty(),
          "plugin template gets generic scaffold entry");
    CHECK(!store.CreateProjectDeclared(
              "坏字段工程", "example.custom", "custom_empty",
              {{"Bad Key", "x"}}, nullptr, &error) &&
              error.find("Bad Key") != std::string::npos,
          "invalid field key rejected by name");
    CHECK(!store.CreateProjectDeclared(
              "冲突工程", "example.custom", "custom_empty",
              {{"project_type", "other.type"}}, nullptr, &error),
          "reserved meta field key rejected");
    CHECK(!store.CreateProjectDeclared("无类型工程", "", "t", {},
                                       nullptr, &error),
          "empty project type rejected");
    // Rename preserves project_type + declared fields in meta.
    std::string renamed_path;
    CHECK(store.RenameProject(plugin_created.path, "插件工程改名",
                              &renamed_path, &error) &&
              store.ReadFile(renamed_path + "/project.meta", &meta) &&
              meta.find("name=插件工程改名\n") != std::string::npos &&
              meta.find("project_type=example.custom\n") !=
                  std::string::npos &&
              meta.find("author=nanib\n") != std::string::npos,
          "rename preserves type + declared fields in meta");
    // Declared build_target id <-> host target mapping.
    BuildTarget target;
    CHECK(ParseBuildTarget("apk_activity", &target) &&
              target == BuildTarget::ApkActivity &&
              ParseBuildTarget("apk_native", &target) &&
              target == BuildTarget::ApkNative &&
              ParseBuildTarget("linux_elf", &target) &&
              target == BuildTarget::LinuxElf &&
              ParseBuildTarget("webpage", &target) &&
              target == BuildTarget::Webpage &&
              !ParseBuildTarget("", &target) &&
              !ParseBuildTarget("tiecode.linux", &target) &&
              std::string(BuildTargetId(BuildTarget::LinuxElf)) ==
                  "linux_elf",
          "build_target declaration ids parse, type ids do not");
  }

  // Debug-log channel injection (core/debug_log): token form,
  // generated sources carry token/authority/permission/stopped
  // flag, replacement selection, token file round trip, invalid
  // input rejected. Product-side retention is probe-verified
  // against aster (research/DEBUG-LOG-CHANNEL.md).
  {
    const std::string token = GenerateDebugLogToken();
    CHECK(IsValidDebugLogToken(token), "generated token is 32 hex");
    CHECK(GenerateDebugLogToken() != token, "tokens rotate");
    CHECK(!IsValidDebugLogToken("xyz"), "short token rejected");
    CHECK(!IsValidDebugLogToken(std::string(32, 'g')),
          "non-hex token rejected");
    CHECK(IsDebugLogReplacedStdlibFile(
              "stdlib-t/工具类/结绳_调试工具.t"),
          "debug tools file replaced");
    CHECK(IsDebugLogReplacedStdlibFile(
              "stdlib-t/Java/JVM_控制台相关.t"),
          "console file replaced");
    CHECK(!IsDebugLogReplacedStdlibFile(
              "stdlib-t/工具类/结绳_文件操作.t"),
          "other stdlib files untouched");
    // Per-project log identity (user 2026-12-19): stable per
    // path, distinct across projects, trailing slash normalized.
    const std::string project_a =
        DebugLogProjectId("/sdcard/AsterIDE/Projects/甲");
    const std::string project_b =
        DebugLogProjectId("/sdcard/AsterIDE/Projects/乙");
    CHECK(IsValidDebugLogProjectId(project_a) &&
              project_a != project_b &&
              DebugLogProjectId("/sdcard/AsterIDE/Projects/甲/") ==
                  project_a &&
              DebugLogProjectId("").empty() &&
              !IsValidDebugLogProjectId("甲") &&
              !IsValidDebugLogProjectId("../etc"),
          "project log id stable, distinct, path-safe");
    CHECK(DebugLogLogFileName(project_a) ==
                  "app-" + project_a + ".log" &&
              DebugLogLogFileName("") == "app.log" &&
              DebugLogTokenFileName(project_a) ==
                  "token-" + project_a + ".txt" &&
              DebugLogTokenFileName("bad") == "token.txt",
          "per-project log/token file names, legacy fallback");
    DebugLogInjection injection;
    std::string inject_error;
    const fs::path inject_dir = root / "debug-log-inject";
    CHECK(PrepareDebugLogInjection(inject_dir.string(),
                                   "com.example.app", token,
                                   project_a, &injection,
                                   &inject_error) &&
              injection.project_id == project_a,
          "injection prepared with project id");
    CHECK(injection.files.size() == 3, "three generated sources");
    std::string provider;
    CHECK(store.ReadFile(injection.files[0], &provider),
          "provider source readable");
    CHECK(provider.find(token) != std::string::npos,
          "token embedded in provider");
    CHECK(provider.find(project_a) != std::string::npos &&
              provider.find("putExtra(\"project\"") !=
                  std::string::npos,
          "project id embedded, broadcast carries it");
    CHECK(provider.find("@全局类") == std::string::npos &&
              provider.find("类 调试日志声明") == std::string::npos,
          "provider plain class (compiler roots fragment refs), "
          "no prunable holder class");
    CHECK(provider.find("FLAG_INCLUDE_STOPPED_PACKAGES") !=
              std::string::npos,
          "stopped-packages flag set");
    CHECK(provider.find("AsterDebugLogProvider") !=
                  std::string::npos,
          "provider class present");
    std::string tools;
    // Cross-class refs must be #cls<调试日志注入>: the provider
    // simple/FQ Java name does not resolve in aster's @code-leaf
    // degrade pass from another 包名 and the leaf silently stays
    // an empty placeholder (device markers never arrived,
    // host-probed 2026-12-17). Guard both replacements.
    CHECK(store.ReadFile(injection.files[1], &tools) &&
              tools.find("#cls<调试日志注入>.sendObject") !=
                  std::string::npos &&
              tools.find("#cls<调试日志注入>.logLine") !=
                  std::string::npos &&
              tools.find("AsterDebugLogProvider.") ==
                  std::string::npos &&
              tools.find("TDRSender") == std::string::npos,
          "调试操作 double-writes via #cls, no placeholder sender");
    CHECK(tools.find("#cls<调试日志注入>.sendCrash") !=
                  std::string::npos &&
              tools.find("throw ex;") != std::string::npos,
          "运行报错 reports crash stack before throwing");
    std::string console;
    CHECK(store.ReadFile(injection.files[2], &console) &&
              console.find("#cls<调试日志注入>.consoleLine") !=
                  std::string::npos &&
              console.find("AsterDebugLogProvider.") ==
                  std::string::npos &&
              console.find("System.out.println") !=
                  std::string::npos &&
              console.find("com.example.app.asterdebuglog") !=
                  std::string::npos &&
              console.find("com.inanib.aster.permission.DEBUG_LOG") !=
                  std::string::npos,
          "控制台 double-writes via #cls, carries provider fragment");
    CHECK(!PrepareDebugLogInjection(inject_dir.string(),
                                    "com.example.app", "bad",
                                    project_a, &injection,
                                    &inject_error),
          "invalid token rejected");
    CHECK(!PrepareDebugLogInjection(inject_dir.string(),
                                    "bad package", token, project_a,
                                    &injection, &inject_error),
          "invalid package rejected");
    CHECK(!PrepareDebugLogInjection(inject_dir.string(),
                                    "com.example.app", token,
                                    "../evil", &injection,
                                    &inject_error),
          "invalid project id rejected");
    const fs::path log_dir = root / "debug-log";
    CHECK(WriteDebugLogTokenFile(log_dir.string(), token),
          "token file written");
    std::string persisted;
    CHECK(store.ReadFile((log_dir / "token.txt").string(),
                         &persisted) &&
              persisted == token + "\n",
          "token file round trip");
    const std::string rotated = GenerateDebugLogToken();
    CHECK(WriteDebugLogTokenFile(log_dir.string(), rotated) &&
              store.ReadFile((log_dir / "token.txt").string(),
                             &persisted) &&
              persisted == rotated + "\n",
          "token rotation overwrites");
    CHECK(!WriteDebugLogTokenFile(log_dir.string(), "bad"),
          "invalid token not persisted");
    CHECK(WriteDebugLogTokenFile(
              log_dir.string(), token,
              DebugLogTokenFileName(project_a)) &&
              store.ReadFile(
                  (log_dir / DebugLogTokenFileName(project_a))
                      .string(),
                  &persisted) &&
              persisted == token + "\n" &&
              !WriteDebugLogTokenFile(log_dir.string(), token,
                                      "../token.txt"),
          "per-project token file round trip, traversal rejected");
    std::string offender;
    CHECK(DebugLogInjectionNotDegraded(
              "aster build-t-apk: note: peer 调试操作 method "
              "调试输出 code leaf not degraded (placeholder "
              "remains)\n",
              &offender) &&
              offender.find("调试输出") != std::string::npos,
          "not-degraded 调试输出 detected");
    CHECK(DebugLogInjectionNotDegraded(
              "peer 控制台 method 输出行 code leaf not degraded "
              "(placeholder remains)",
              nullptr),
          "not-degraded 输出行 detected");
    CHECK(!DebugLogInjectionNotDegraded(
              "peer ZIP文件 method 指定编码创建 code leaf not "
              "degraded (placeholder remains)\npeer 调试操作 -> "
              "com/example/p/P0 extends java/lang/Object (0 "
              "native methods, 4 degraded leaves, 0 Java fields)",
              nullptr),
          "unrelated placeholder / degraded summary pass");
    // Provider @code members drop silently without a not-degraded
    // note; only the peer native count moves (synchronized(.class)
    // probe: enqueue/sendCrash/installCrash stayed native).
    CHECK(provider.find("synchronized (queue)") !=
                  std::string::npos &&
              provider.find("synchronized (\n") ==
                  std::string::npos &&
              provider.find("AsterDebugLogProvider.class") ==
                  std::string::npos,
          "provider locks on queue, never synchronized(.class)");
    // aster @code degrade inverts `context != null && ...`
    // (dexdump 2026-12-18: appContext assignment ran only when
    // context was null, broadcasts silently never left).
    CHECK(provider.find("context != null &&") ==
                  std::string::npos &&
              provider.find("if (appContext == null)") !=
                  std::string::npos,
          "provider init uses nested ifs, no inverted &&");
    CHECK(DebugLogInjectionNotDegraded(
              "aster build-t-apk: peer 调试日志注入 -> "
              "com/example/AsterDebugLogProvider extends "
              "android/content/ContentProvider (3 native methods "
              "incl. accessors, 17 degraded leaves, 12 Java "
              "fields)",
              &offender) &&
              offender.find("3 native") != std::string::npos,
          "provider native placeholder count detected");
    CHECK(!DebugLogInjectionNotDegraded(
              "peer 调试日志注入 -> com/example/AsterDebugLog"
              "Provider extends android/content/ContentProvider "
              "(0 native methods incl. accessors, 20 degraded "
              "leaves, 12 Java fields)",
              nullptr),
          "fully degraded provider passes");
  }

  // Large-file policy (core/large_file.h): thresholds + decoration
  // window math. The 1M-line device file must take both the mmap
  // open path and the windowed decoration path; ordinary .t files
  // take neither.
  CHECK(!IsLargeFileBytes(kLargeFileBytes - 1), "small file reads normally");
  CHECK(IsLargeFileBytes(kLargeFileBytes), "1 MiB file opens via FromFile");
  CHECK(IsLargeFileBytes(31777792), "1M-line file opens via FromFile");
  CHECK(!IsWindowedDocument(20000, 2U << 20), "at thresholds stays full");
  CHECK(IsWindowedDocument(20001, 100), "many lines windowed");
  CHECK(IsWindowedDocument(10, (2U << 20) + 1), "many bytes windowed");
  CHECK(IsWindowedDocument(1000001, 31777792), "1M-line doc windowed");
  {
    const LineWindow head = DecorationWindow(0, 240, 1000001);
    CHECK(head.start == 0 && head.end == kDecorationWindowLines,
          "window at head clamps to 0");
    CHECK(head.Contains(0, 240), "head window contains request");
    const LineWindow mid = DecorationWindow(500000, 500240, 1000001);
    CHECK(mid.size() == kDecorationWindowLines &&
              mid.Contains(500000, 500240),
          "mid window bounded and contains request");
    CHECK(mid.start < 500000 && mid.end > 500240,
          "mid window has scroll headroom both sides");
    const LineWindow tail = DecorationWindow(999900, 1000001, 1000001);
    CHECK(tail.end == 1000001 && tail.Contains(999900, 1000001),
          "tail window clamps to EOF and contains request");
    const LineWindow small = DecorationWindow(10, 50, 500);
    CHECK(small.start == 0 && small.end == 500,
          "document smaller than window is whole");
    const LineWindow huge_request = DecorationWindow(5000, 9000, 100000);
    CHECK(huge_request.start == 5000 &&
              huge_request.size() == kDecorationWindowLines,
          "oversized request windows from its head");
    const LineWindow empty = DecorationWindow(0, 0, 0);
    CHECK(empty.start == 0 && empty.end == 0, "empty document window empty");
    const LineWindow past_eof = DecorationWindow(2000000, 2000100, 1000001);
    CHECK(past_eof.end == 1000001 && past_eof.size() == kDecorationWindowLines,
          "request past EOF clamps to tail window");
  }

  // Pinch routing (core/pinch_routing.h): editor vs terminal font.
  {
    CHECK(DecidePinchTarget(true, false, false, 0.5F, 0.6F) ==
              PinchTarget::Terminal,
          "terminal page pinches terminal");
    CHECK(DecidePinchTarget(false, true, false, 0.5F, 0.6F) ==
              PinchTarget::Editor,
          "editor without panel pinches editor");
    CHECK(DecidePinchTarget(false, true, true, 0.8F, 0.6F) ==
              PinchTarget::Terminal,
          "pinch inside terminal panel pinches terminal");
    CHECK(DecidePinchTarget(false, true, true, 0.3F, 0.6F) ==
              PinchTarget::Editor,
          "pinch above terminal panel pinches editor");
    CHECK(DecidePinchTarget(false, false, true, 0.8F, 0.6F) ==
              PinchTarget::None,
          "other pages pinch nothing");
    CHECK(DecidePinchTarget(false, false, false, 0.5F, 0.6F,
                            true) == PinchTarget::Drawn,
          "drawn designer pinches canvas");
    CHECK(DecidePinchTarget(true, true, true, 0.8F, 0.6F,
                            true) == PinchTarget::Drawn,
          "drawn designer wins over editor/terminal");
    CHECK(ClampPinchFont(4.0F) == 8.0F, "pinch font floor 8");
    CHECK(ClampPinchFont(64.0F) == 32.0F, "pinch font ceiling 32");
    CHECK(ClampPinchFont(14.0F) == 14.0F, "pinch font inside range kept");
  }

  fs::remove_all(root, ec);

  // Context completion accuracy set + latency (user 2026-12-19:
  // speed/performance/accuracy, measured).
  {
    const std::string file_text =
        "类 启动窗口 : 窗口\n"
        "    变量 计数器 : 整数型 = 0\n"
        "    变量 标题文本 : 文本型\n"
        "    方法 创建完毕(发送者 : 对象, 次数 : 整数型)\n"
        "        变量 临时值 : 整数型 = 次数\n"
        "        变量 我的按钮 : 按钮 = 新建 按钮()\n"
        "    结束 方法\n"
        "    方法 刷新界面() : 文本型\n"
        "    结束 方法\n"
        "结束 类\n";
    const std::string rope_text =
        "类 窗口 : 组件\n"
        "    属性 标题 : 文本型\n"
        "    方法 显示()\n"
        "    结束 方法\n"
        "结束 类\n"
        "类 组件\n"
        "    属性 可视 : 逻辑型\n"
        "    方法 刷新()\n"
        "    结束 方法\n"
        "结束 类\n"
        "类 按钮 : 组件\n"
        "    事件 被单击()\n"
        "    结束 事件\n"
        "    方法 设置文本(内容 : 文本型) : 按钮\n"
        "    结束 方法\n"
        "结束 类\n"
        "类 控制台\n"
        "    方法 输出(内容 : 文本型)\n"
        "    结束 方法\n"
        "结束 类\n"
        "@全局类\n"
        "类 调试操作\n"
        "    @静态\n"
        "    方法 调试输出(内容 : 对象)\n"
        "    结束 方法\n"
        "结束 类\n";
    TieCompletionIndex index;
    index.Build(ExtractTieFileSymbols(file_text, "当前文件"),
                ExtractTieSymbols(rope_text, "安卓基本库"));
    auto labels = [](const TieCompletionIndex::Result& r) {
      std::string joined;
      for (const auto& item : r.items) joined += item.label + ",";
      return joined;
    };
    auto has = [&](const TieCompletionIndex::Result& r, const char* label) {
      return labels(r).find(std::string(label) + ",") !=
             std::string::npos;
    };
    using Ctx = TieCompletionIndex::Context;
    // Member: type receiver, incl. base-chain members, no others.
    auto r = index.Query("        控制台.", "", "启动窗口");
    CHECK(r.context == Ctx::Member && has(r, "输出") &&
              !has(r, "显示") && !has(r, "标题"),
          "member: type receiver exact");
    r = index.Query("        我的按钮.", "", "启动窗口");
    CHECK(has(r, "被单击") && has(r, "设置文本") && has(r, "可视") &&
              has(r, "刷新") && !has(r, "输出"),
          "member: inferred var type + base chain");
    r = index.Query("        我的按钮.设", "设", "启动窗口");
    CHECK(has(r, "设置文本") && r.items.size() == 1,
          "member: prefix narrows");
    r = index.Query("        我的按钮.设置文本().", "", "启动窗口");
    CHECK(has(r, "被单击") && has(r, "可视"),
          "member: chained return type");
    r = index.Query("        本对象.", "", "启动窗口");
    CHECK(has(r, "计数器") && has(r, "刷新界面") && has(r, "标题") &&
              has(r, "可视"),
          "member: 本对象 incl inherited");
    r = index.Query("        未知变量.", "", "启动窗口");
    CHECK(r.context == Ctx::Member && r.items.empty(),
          "member: unknown receiver stays silent");
    // General: file locals/params/methods/classes first, rope types,
    // no rope members flooding.
    r = index.Query("        临", "临", "启动窗口");
    CHECK(r.context == Ctx::General && has(r, "临时值"),
          "general: local variable");
    r = index.Query("        次", "次", "启动窗口");
    CHECK(has(r, "次数"), "general: parameter");
    r = index.Query("        刷", "刷", "启动窗口");
    CHECK(has(r, "刷新界面") && !has(r, "刷新"),
          "general: file method, rope member excluded");
    r = index.Query("        按", "按", "启动窗口");
    CHECK(has(r, "按钮"), "general: rope type");
    r = index.Query("        启", "启", "启动窗口");
    CHECK(has(r, "启动窗口"), "general: file class");
    // Type position / 新建 / 结束 contexts are exact.
    r = index.Query("    变量 名字 : ", "", "启动窗口");
    CHECK(r.context == Ctx::TypeOnly && has(r, "按钮") &&
              has(r, "整数型") && !has(r, "输出"),
          "type position: types only");
    r = index.Query("类 我的窗口 : ", "", "");
    CHECK(r.context == Ctx::TypeOnly && has(r, "窗口"),
          "type position: base class");
    r = index.Query("        变量 b = 新建 ", "", "启动窗口");
    CHECK(r.context == Ctx::TypeOnly && has(r, "按钮"),
          "type position: 新建");
    r = index.Query("    结束 ", "", "启动窗口");
    CHECK(r.context == Ctx::EndBlock && has(r, "方法") &&
              has(r, "类") && !has(r, "按钮"),
          "end block: keywords only");
    // Pinyin （首字母/全拼， user 2026-12-19): 调试输出 by tssc
    // and tiaoshishuchu, incl. polyphonic 调=tiao.
    CHECK(TiePinyinMatch("调试输出", "tssc"), "pinyin: initials tssc");
    CHECK(TiePinyinMatch("调试输出", "tiaoshishuchu"),
          "pinyin: full tiaoshishuchu");
    CHECK(TiePinyinMatch("调试输出", "tiaoshi") &&
              TiePinyinMatch("调试输出", "ts") &&
              TiePinyinMatch("调试输出", "TSSC"),
          "pinyin: partial + case-insensitive");
    CHECK(!TiePinyinMatch("调试输出", "tssx") &&
              !TiePinyinMatch("调试输出", "diaoshishuchu") == false,
          "pinyin: wrong initial rejected, diao reading kept");
    r = index.Query("        kzt", "kzt", "启动窗口");
    CHECK(has(r, "控制台"), "pinyin: general rope type by initials");
    r = index.Query("        我的按钮.sz", "sz", "启动窗口");
    CHECK(has(r, "设置文本") && r.items.size() == 1,
          "pinyin: member by initials");
    r = index.Query("        我的按钮.shezh", "shezh", "启动窗口");
    CHECK(has(r, "设置文本"), "pinyin: member by full pinyin");
    CHECK(!FilterTieCompletions("dcts").empty(),
          "pinyin: static table 弹出提示 by initials");
    // Plugin static-symbol label from the SDK v3 example: the
    // device acceptance types ASCII "shili" (shi+li full pinyin).
    CHECK(TiePinyinMatch("示例静态符号", "shili") &&
              TiePinyinMatch("示例静态符号", "sljt"),
          "pinyin: 示例静态符号 by shili/sljt");
    r = index.Query("        tssc", "tssc", "启动窗口");
    CHECK(has(r, "调试输出"), "pinyin: global rope method by tssc");
    r = index.Query("        tiaoshishuchu", "tiaoshishuchu", "启动窗口");
    CHECK(has(r, "调试输出"),
          "pinyin: global rope method by full pinyin");
    // Enclosing class spans.
    const auto spans = TieClassSpans(file_text);
    CHECK(EnclosingTieClass(spans, 4) == "启动窗口" &&
              EnclosingTieClass(spans, 10).empty(),
          "enclosing class spans");
    // Latency: 4000-symbol rope-scale index, member + general
    // queries must stay well under 1ms each (measured, printed).
    std::string big;
    for (int i = 0; i < 200; ++i) {
      big += "类 类型" + std::to_string(i) + " : 组件\n";
      for (int j = 0; j < 19; ++j) {
        big += "    方法 方法" + std::to_string(j) + "(参数 : 文本型)\n"
               "    结束 方法\n";
      }
      big += "结束 类\n";
    }
    const auto build_begin = std::chrono::steady_clock::now();
    TieCompletionIndex big_index;
    big_index.Build(ExtractTieFileSymbols(file_text, "当前文件"),
                    ExtractTieSymbols(big, "安卓基本库"));
    const double build_ms =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - build_begin)
            .count();
    const int kQueries = 20000;
    std::size_t sink = 0;
    const auto query_begin = std::chrono::steady_clock::now();
    for (int i = 0; i < kQueries; ++i) {
      sink += big_index.Query("        我的按钮.", "", "启动窗口")
                  .items.size();
      sink += big_index.Query("        临", "临", "启动窗口")
                  .items.size();
      sink += big_index.Query("        tssc", "tssc", "启动窗口")
                  .items.size();
    }
    const double query_us =
        std::chrono::duration<double, std::micro>(
            std::chrono::steady_clock::now() - query_begin)
            .count() /
        (3.0 * kQueries);
    std::printf(
        "completion bench: symbols=%zu build=%.2fms "
        "query=%.1fus avg sink=%zu\n",
        big_index.size(), build_ms, query_us, sink);
    CHECK(big_index.size() >= 4000 && query_us < 1000.0,
          "completion query under 1ms at rope scale");
  }

  // Code navigation / rename / refactor (user 2026-12-19).
  {
    const std::string src =
        "类 启动窗口 : 窗口\n"
        "    变量 计数 : 整数型 = 0\n"
        "    方法 增加(步长 : 整数型)\n"
        "        计数 = 计数 + 步长 // 计数注释\n"
        "        调试输出([[计数]])\n"
        "    结束 方法\n"
        "    事件 启动窗口:创建完毕()\n"
        "        增加(1)\n"
        "    结束 事件\n"
        "结束 类\n";
    const auto defs = ExtractNavDefs(src, "/p/初始代码.t", false);
    CHECK(defs.size() >= 5, "nav defs extracted");
    const NavDef cls = ResolveNavDef(defs, "启动窗口", "", "", "/p/初始代码.t");
    CHECK(cls.kind == "类" && cls.line == 0, "goto class def");
    const NavDef m = ResolveNavDef(defs, "增加", "", "启动窗口", "/p/初始代码.t");
    CHECK(m.kind == "方法" && m.line == 2, "goto method def");
    const NavDef ev = ResolveNavDef(defs, "创建完毕", "", "启动窗口", "/p/初始代码.t");
    CHECK(ev.kind == "事件" && ev.line == 6, "goto event def");
    const auto refs = FindNavRefsInText(src, "/p/初始代码.t", "计数");
    CHECK(refs.size() == 3, "refs skip comment and long text");
    CHECK(refs[0].is_def, "ref flags definition");
    int renamed = 0;
    const std::string out = RenameInText(src, "计数", "总数", &renamed);
    CHECK(renamed == 3 && out.find("变量 总数") != std::string::npos &&
              out.find("[[计数]]") != std::string::npos,
          "rename skips strings/comments");
    CHECK(NavReceiver("        设置.取文本", 15) == "设置", "receiver plain");
    CHECK(NavReceiver("a.取文本().长度", 14) == "取文本", "receiver call chain");
    // Long-press word selection (2026-12-21): UTF-16 range of the
    // identifier under/near the press column, so the editor menu
    // opens with a selection for requires_selection plugin items.
    {
      std::size_t b = 0, e = 0;
      std::string w;
      const std::string line =
          "        变量 目标文本 : 文本型 = [[PlugWord]]";
      CHECK(WordRangeAtUtf16(line, 30, &b, &e, &w) && w == "PlugWord" &&
                b == 26 && e == 34,
            "word range: ASCII word inside long text");
      CHECK(WordRangeAtUtf16(line, 12, &b, &e, &w) && w == "目标文本" &&
                b == 11 && e == 15,
            "word range: Chinese identifier");
      CHECK(WordRangeAtUtf16(line, 16, &b, &e, &w) && w == "目标文本",
            "word range: punctuation press takes nearest word");
      CHECK(!WordRangeAtUtf16("    = + ", 4, &b, &e, &w),
            "word range: no identifier on line");
    }
    std::string err;
    CHECK(!IsValidNavName("类", &err) && !IsValidNavName("1x", &err) &&
              IsValidNavName("新名字", &err),
          "rename name validation");
    std::string decl;
    CHECK(ExtractVariableEdit("        调试输出(1 + 2)", "1 + 2", false,
                              "结果", &decl) &&
              decl == "        变量 结果 = 1 + 2",
          "extract variable decl");
    CHECK(ExtractMethodBlock("        调试输出(1)", "打招呼", "    ")
                  .find("方法 打招呼()") != std::string::npos,
          "extract method block");
    // Project rename never touches 绳包.
    const fs::path proj = root / "nav-proj";
    fs::create_directories(proj / "源代码", ec);
    fs::create_directories(proj / "绳包" / "安卓基本库" / "源代码", ec);
    { std::ofstream(proj / "源代码" / "初始代码.t") << src; }
    { std::ofstream(proj / "绳包" / "安卓基本库" / "源代码" / "库.t")
          << "类 计数\n结束 类\n"; }
    const auto results = ProjectRename(proj.string(), "计数", "总数", {});
    CHECK(results.size() == 1 && results[0].count == 3,
          "project rename excludes rope");
    const auto prefs = ProjectNavRefs(proj.string(), "增加", {});
    CHECK(prefs.size() == 2, "project refs across files");
    // Same-name parameter must not shadow the base class
    // (user 2026-12-20: goto 窗口 landed on a method parameter).
    const std::string rope_src =
        "类 工具\n"
        "    方法 取宽(窗口 : 安卓环境) : 整数\n"
        "    结束 方法\n"
        "结束 类\n"
        "类 窗口 : 安卓窗口\n"
        "结束 类\n";
    auto all_defs = defs;
    const auto rope_defs =
        ExtractNavDefs(rope_src, "/p/绳包/安卓基本库/源代码/库.t", true);
    all_defs.insert(all_defs.begin(), rope_defs.begin(), rope_defs.end());
    CHECK(IsNavTypePosition("类 启动窗口 : 窗口", 19),
          "base class is type position");
    CHECK(IsNavTypePosition("    变量 计数 : 整数型 = 0", 20),
          "declared type is type position");
    CHECK(IsNavTypePosition("    方法 增加(步长 : 整数型)", 27),
          "parameter type is type position");
    CHECK(!IsNavTypePosition("    事件 启动窗口:创建完毕()", 24),
          "event name is not type position");
    CHECK(IsNavTypePosition("        变量 w = 新建 窗口()", 26),
          "new expression is type position");
    const NavDef base = ResolveNavDef(all_defs, "窗口", "", "启动窗口",
                                      "/p/初始代码.t", true, -1);
    CHECK(base.kind == "类" && base.rope && base.line == 4,
          "goto base class resolves to class, not parameter");
    const NavDef base2 = ResolveNavDef(all_defs, "窗口", "", "启动窗口",
                                       "/p/初始代码.t", false, 6);
    CHECK(base2.kind == "类", "class beats same-named parameter");
    // Parameter resolves only inside its own scope.
    const NavDef param = ResolveNavDef(defs, "步长", "", "启动窗口",
                                       "/p/初始代码.t", false, 2);
    CHECK(param.kind == "参数" && param.line == 2,
          "parameter resolves in scope");
    const NavDef param_out = ResolveNavDef(defs, "步长", "", "启动窗口",
                                           "/p/初始代码.t", false, 6);
    CHECK(param_out.name.empty(),
          "parameter does not resolve out of scope");
    CHECK(EnclosingNavScopeLine(src, 3) == 2 &&
              EnclosingNavScopeLine(src, 7) == 6 &&
              EnclosingNavScopeLine(src, 1) == -1,
          "enclosing scope line");
    // Known receiver class without the member: no cross-class jump.
    const NavDef cross = ResolveNavDef(all_defs, "增加", "窗口", "",
                                       "/p/初始代码.t", false, -1);
    CHECK(cross.name.empty(), "receiver class member miss stays put");
  }


  {  // Structure alignment (2026-12-20): project.json dual
     // read/write, .cache/.git skeleton, artifact paths.
    std::string error;
    ProjectInfo created;
    CHECK(store.CreateProject("结构项目", "tieapp_old_md", "结构应用",
                              "com.example.structure", &created, &error),
          "create for structure checks");
    std::string json;
    CHECK(store.ReadFile(created.path + "/project.json", &json) &&
              json.find("\"typeId\": \"cn.tiecode.android\"") !=
                  std::string::npos &&
              json.find("\"type\": \"结绳安卓工程\"") != std::string::npos &&
              json.find("\"kind\": 0") != std::string::npos &&
              json.find("\"app_name\": \"结构应用\"") != std::string::npos &&
              json.find("\"app_pkg\": \"com.example.structure\"") !=
                  std::string::npos &&
              json.find("\"project_version\": 2") != std::string::npos &&
              json.find("\"source_version\": 47") != std::string::npos &&
              json.find("template") == std::string::npos,
          "project.json interop fields only, sample form");
    CHECK(fs::is_regular_file(fs::path(created.path) / ".cache" /
                              "windows.json") &&
              fs::is_regular_file(fs::path(created.path) / ".cache" /
                                  "workspace.json") &&
              fs::is_regular_file(fs::path(created.path) / ".git" /
                                  "HEAD") &&
              fs::is_directory(fs::path(created.path) / ".git" /
                               "objects") &&
              fs::is_directory(fs::path(created.path) / ".git" / "refs"),
          "new project .cache + .git skeleton");
    std::string gitignore;
    CHECK(store.ReadFile(created.path + "/.gitignore", &gitignore) &&
              gitignore ==
                  ".cache\n.tiecode\n/build\n/绳包/安卓基本库\n",
          "gitignore four sample lines");
    const ProjectMetaInfo merged = ReadProjectMeta(created.path);
    CHECK(merged.has_project_json && merged.has_project_meta &&
              merged.project_type == "tiecode.android" &&
              merged.app_name == "结构应用" &&
              merged.package_name == "com.example.structure" &&
              merged.template_id == "tieapp_old_md",
          "merged read: json wins, meta fills template");
    CHECK(ApkOutputPath(created.path, false) ==
                  created.path +
                      "/build/outputs/generateApk/debug/结构项目.apk" &&
              ApkOutputPath(created.path, true) ==
                  created.path +
                      "/build/outputs/generateApk/release/结构项目.apk" &&
              LegacyApkOutputPath(created.path) ==
                  created.path + "/build/结构项目.apk" &&
              PluginRmxOutputPath(created.path) ==
                  created.path +
                      "/build/outputs/generateTiePlugins/undefined/"
                      "结构项目.rmx",
          "artifact paths original form");
    CHECK(FindApkOutput(created.path, false).empty(),
          "no artifact yet finds nothing");
    {
      std::error_code wec;
      const fs::path legacy = LegacyApkOutputPath(created.path);
      fs::create_directories(legacy.parent_path(), wec);
      std::ofstream(legacy) << "apk";
      CHECK(FindApkOutput(created.path, false) == legacy.string(),
            "legacy artifact compat lookup");
      const fs::path current = ApkOutputPath(created.path, false);
      fs::create_directories(current.parent_path(), wec);
      std::ofstream(current) << "apk2";
      CHECK(FindApkOutput(created.path, false) == current.string(),
            "new artifact path preferred over legacy");
    }
    // Linux/web typeId mapping + kind.
    ProjectInfo linux_created, web_created;
    CHECK(store.CreateProject("结构Linux", "tieapp_linux", "", "",
                              &linux_created, &error) &&
              store.ReadFile(linux_created.path + "/project.json",
                             &json) &&
              json.find("\"typeId\": \"cn.tiecode.linux\"") !=
                  std::string::npos &&
              json.find("\"kind\": 1") != std::string::npos &&
              json.find("project_version") == std::string::npos,
          "linux project.json typeId/kind, no version fields");
    CHECK(store.CreateProject("结构网页", "tieapp_web", "", "",
                              &web_created, &error) &&
              store.ReadFile(web_created.path + "/project.json", &json) &&
              json.find("\"typeId\": \"cn.tiecode.html\"") !=
                  std::string::npos,
          "web project.json typeId cn.tiecode.html");
    // Original-host project import: legacy field names, no meta.
    const fs::path legacy_proj =
        fs::path(store.projects_dir()) / "原版旧项目";
    {
      std::error_code wec;
      fs::create_directories(legacy_proj / "源代码", wec);
      std::ofstream(legacy_proj / "project.json")
          << "{\"project_name\":\"原版旧项目\",\"project_kind\":0,"
             "\"classification\":\"结绳安卓工程\","
             "\"classification_id\":\"cn.tiecode.android\","
             "\"app_name\":\"旧应用\",\"package\":\"com.old.app\","
             "\"min_sdk\":21}";
    }
    const ProjectMetaInfo legacy = ReadProjectMeta(legacy_proj.string());
    CHECK(legacy.project_type == "tiecode.android" &&
              legacy.app_name == "旧应用" &&
              legacy.package_name == "com.old.app" &&
              !legacy.has_project_meta,
          "legacy project.json field names dual-read");
    bool listed_legacy = false;
    for (const ProjectInfo& info : store.ListProjects()) {
      if (info.name == "原版旧项目") {
        listed_legacy = info.project_type == "tiecode.android" &&
                        info.app_name == "旧应用";
      }
    }
    CHECK(listed_legacy, "original-host project lists with type/app");
    // Rename preserves unknown project.json fields (min_sdk).
    std::string renamed;
    CHECK(store.RenameProject(legacy_proj.string(), "原版旧项目改名",
                              &renamed, &error) &&
              store.ReadFile(renamed + "/project.json", &json) &&
              json.find("\"project_name\":\"原版旧项目改名\"") !=
                  std::string::npos &&
              json.find("\"min_sdk\":21") != std::string::npos,
          "rename updates json name, preserves unknown fields");
    // Broken project.json falls back to meta, project not hidden.
    const fs::path broken = fs::path(store.projects_dir()) / "坏json项目";
    {
      std::error_code wec;
      fs::create_directories(broken, wec);
      std::ofstream(broken / "project.json") << "{broken";
      std::ofstream(broken / "project.meta")
          << "name=坏json项目\ntemplate=tieapp_linux\n"
             "project_type=tiecode.linux\n";
    }
    const ProjectMetaInfo broken_info =
        ReadProjectMeta(broken.string());
    CHECK(broken_info.project_type == "tiecode.linux" &&
              broken_info.template_id == "tieapp_linux",
          "broken project.json falls back to project.meta");
    // Skeleton never overwrites an existing .git.
    {
      const fs::path dir = root / "skeleton-existing";
      std::error_code wec;
      fs::create_directories(dir / ".git", wec);
      std::ofstream(dir / ".git" / "HEAD") << "ref: refs/heads/main\n";
      std::string note;
      EnsureProjectSkeleton(dir.string(), &note);
      std::string head;
      CHECK(store.ReadFile((dir / ".git" / "HEAD").string(), &head) &&
                head == "ref: refs/heads/main\n",
            "existing .git never overwritten");
    }
  }

  // ---- editor selection-bar wiring (user video 2026-12-23:
  // 退出布局设计后选择文字工具栏残留).  Leaving the editor page
  // destroys the CodeEditor session and returning builds a fresh
  // controller with no selection, but Model::selection_mode (the
  // 选择文字 top bar) was never reset and the fresh session emits
  // no SelectionChanged, so the bar lingered.  app.cpp needs
  // HuxerUI and cannot link here; pin the wiring like the git/csc
  // suites do.  Old app.cpp fails every clear check below.
  {
    std::string app;
    const fs::path derived =
        fs::path(__FILE__).parent_path().parent_path() / "src/app.cpp";
    for (const fs::path& candidate :
         {derived, fs::path("src/app.cpp"),
          fs::path("TieHuxer/src/app.cpp")}) {
      std::ifstream in(candidate);
      if (in) {
        std::ostringstream buffer;
        buffer << in.rdbuf();
        app = buffer.str();
        break;
      }
    }
    CHECK(!app.empty(), "app.cpp readable for selection wiring");
    auto contains = [&app](const std::string& needle) {
      return app.find(needle) != std::string::npos;
    };
    CHECK(contains("void ClearEditorSelectionState(Model& m)"),
          "selection clear helper defined");
    CHECK(contains("m.selection_mode = false;"),
          "helper clears selection_mode (选择文字 bar)");
    CHECK(contains("m.editor_long_menu = false;"),
          "helper clears editor long-press menu");
    CHECK(contains("m.editor_controller.SetCursorPosition(*pos)"),
          "helper collapses live selection to caret");
    CHECK(contains("ClearEditorSelectionState(m);\n"
                   "  m.page = Page::Designer;"),
          "designer open success clears selection before switch");
    CHECK(contains("ClearEditorSelectionState(*model);\n"
                   "    model->page = model->designer_return_page;"),
          "designer back clears selection before returning");
    CHECK(contains(
              "if (m.page != Page::Editor) ClearEditorSelectionState(m);"),
          "non-editor page invariant clears selection state");
    CHECK(contains("model->selection_mode = e.has_selection;"),
          "SelectionChanged still drives selection bar");
  }

  std::printf("core_tests: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
