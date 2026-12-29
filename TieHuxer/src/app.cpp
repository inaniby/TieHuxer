// TieHuxer P1: HuxerUI re-implementation of the 结绳 host IDE shell.
// Pages: Splash -> 使用须知 -> Welcome (first run) -> Home (project
// grid, bottom bar 功能/文档/插件/设置/登录, FAB 选择方式, center menu
// overlay) -> Search / Docs(browser form) / Plugins -> Create/Templates
// -> Editor (full-height drawer + multi-tab Lib-CodeEditor + find bar
// + symbol bar overlays) -> Settings (+编辑器/软件相关 sub-pages).
// Visual constants live in Palette, calibrated against
// reference/INVENTORY.md + research/STATIC-DIFF.md (SD-01..54) +
// research/ORIGINAL-PAGES.md (device-measured, wins on conflict).
// Original interface assets are used directly under the author's grant
// (DECISIONS D-3, 2026-12-17); see research/ORIGINAL-ASSETS.md.
// No original code/DEX/.so.
#include <huxerui/codeeditor.h>
#include <huxerui/git.h>  // Git G1: Lib-Git service
#include <huxerui/securestorage.h>  // Git G2: token vault (None tier)
#include <huxerui/huxerui.h>
#include <huxerui/lottie.h>
#include <huxerui/webview.h>

#include <app_resources.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "core/compiler.h"
#include "core/debug_log.h"
#include "core/code_nav.h"
#include "core/completion.h"
#include "core/editor_tabs.h"
#include "core/editor_theme.h"
#include "core/log_event.h"
#include "core/package_picker.h"
#include "core/large_file.h"
#include "core/pinch_routing.h"
#include "core/plugin_builtin.h"
#include "core/plugin_core.h"
#include "core/plugin_script.h"
#include "core/plugin_extension.h"
#include "core/plugin_exec.h"
#include "core/plugin_native_contract.h"  // 原生档词表/解析（执行走 PluginKit）
#include "pluginkit_host.h"  // PluginKit 原生档分发（迁移二期）
#include "core/plugin_build_task.h"  // SDK v7 构建任务图
#include "core/plugin_project.h"
#include "core/csc_state.h"  // 编译式控屏 P0 状态事务核心 (debug-only)
#include "core/plugin_json.h"
#include "core/project_store.h"
#include "core/tie_lib.h"
#include "core/zip_import.h"
#include "editor/completion_provider.h"
#include "editor/sweetline_provider.h"
#include "build_log_page.h"  // 构建页 (src/build_log_page.*)
#include "designer/designer_page.h"  // 设计器 (src/designer/designer_page.*)
#include "git/git_page.h"  // Git G1 (src/git/git_page.*)
#include "designer/designer_ui_core.h"
#include "plugin_page.h"
#include "terminal/terminal_page.h"
#include "tie_lib_page.h"  // 绳包管理 page (src/tie_lib_page.*)

#if defined(__ANDROID__)
#include <android/log.h>
#include <jni.h>
namespace {
JavaVM* g_java_vm = nullptr;
}  // namespace
extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
  g_java_vm = vm;
  return JNI_VERSION_1_6;
}
#endif

using namespace huxerui;
namespace core = tiehuxer::core;
namespace plugin = tiehuxer::core::plugin;
namespace plugin_page = tiehuxer::plugin_page;
namespace build_log_page = tiehuxer::build_log_page;  // 构建页
namespace tie_lib_page = tiehuxer::tie_lib_page;  // 绳包管理
namespace terminal = tiehuxer::terminal;
namespace designer_page = tiehuxer::designer_page;  // 设计器
namespace git_page = tiehuxer::git_page;  // Git G1
namespace git = huxerui::git;
namespace securestorage = huxerui::securestorage;  // Git G2
namespace editor = tiehuxer::editor;
namespace ce = huxerui::codeeditor;
namespace lottie = huxerui::lottie;

namespace {

// Debug probe log (logcat tag TieHuxerProbe): page/tab/theme/drawer/find
// state transitions, for device verification without coordinate guessing.
// Compiled out in release (NDEBUG) builds.
void ProbeLog(const std::string& event) {
#if defined(__ANDROID__) && !defined(NDEBUG)
  __android_log_print(ANDROID_LOG_INFO, "TieHuxerProbe", "%s", event.c_str());
#else
  (void)event;
#endif
}

// 编译式控屏 P0 identifier annotation: call sites pass
// CSC_ID("csc-...") so the literal exists only in debug builds
// (formal package zero injection); "" means no identifier.
std::optional<std::string> CscIdentifier(const char* identifier) {
  if (!identifier || !identifier[0]) return std::nullopt;
  return std::string(identifier);
}

// Rough 15sp label width (CJK/fullwidth 15, ASCII 8): floating
// menu cards widen past their calibrated builtin width only when
// a plugin title needs it, so plugin items are not clipped to
// ellipsis (选中加引号（插件） in the 156dp editor card).
float MenuLabelWidth(const std::string& label) {
  float width = 0.0F;
  for (std::size_t i = 0; i < label.size();) {
    const unsigned char c = static_cast<unsigned char>(label[i]);
    const std::size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    width += len == 1 ? 8.0F : 15.0F;
    i += len;
  }
  return width;
}

// Opens the system all-files-access page via the Java shell (D-5).
void RequestStorageAccess() {
#if defined(__ANDROID__)
  if (!g_java_vm) return;
  JNIEnv* env = nullptr;
  if (g_java_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) !=
          JNI_OK ||
      !env) {
    return;
  }
  jclass cls = env->FindClass("com/inanib/aster/MainActivity");
  if (!cls) {
    env->ExceptionClear();
    return;
  }
  jmethodID method =
      env->GetStaticMethodID(cls, "requestStorageAccess", "()V");
  if (method) env->CallStaticVoidMethod(cls, method);
  env->ExceptionClear();
  env->DeleteLocalRef(cls);
#endif
}

// Immersive system bars (user 2026-12-18: create/editor pages were
// not immersive): each bar takes the color of the page surface it
// touches -- status = top bar, navigation = bottom bar/content --
// computed per page in RootScreen and applied opaque via the Java
// shell. The previous form (transparent bars over the root
// background) left a windowBackground band above every surface top
// bar (create/editor/settings, light #F7F8F9 over white) and below
// the editor symbol bar. Original home values match INVENTORY
// §3.3 (status windowBackground, navigation colorButtonNormal).
void SetSystemBars(std::uint32_t status_argb, std::uint32_t nav_argb,
                   bool light_status_icons, bool light_nav_icons) {
#if defined(__ANDROID__)
  if (!g_java_vm) return;
  JNIEnv* env = nullptr;
  if (g_java_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) !=
          JNI_OK ||
      !env) {
    return;
  }
  jclass cls = env->FindClass("com/inanib/aster/MainActivity");
  if (!cls) {
    env->ExceptionClear();
    return;
  }
  jmethodID method =
      env->GetStaticMethodID(cls, "setSystemBars", "(IIZZ)V");
  if (method) {
    env->CallStaticVoidMethod(
        cls, method, static_cast<jint>(status_argb),
        static_cast<jint>(nav_argb),
        light_status_icons ? JNI_TRUE : JNI_FALSE,
        light_nav_icons ? JNI_TRUE : JNI_FALSE);
  }
  env->ExceptionClear();
  env->DeleteLocalRef(cls);
#else
  (void)status_argb;
  (void)nav_argb;
  (void)light_status_icons;
  (void)light_nav_icons;
#endif
}

std::uint32_t ToArgb32(Color color) {
  auto channel = [](float v) {
    return static_cast<std::uint32_t>(
        std::clamp(v, 0.0F, 1.0F) * 255.0F + 0.5F);
  };
  return (channel(color.alpha) << 24) | (channel(color.red) << 16) |
         (channel(color.green) << 8) | channel(color.blue);
}

// P2 compiler bridge to the Java shell (InstallService): payload
// extraction, nativeLibraryDir, PackageInstaller install. The class
// global ref is cached on first (UI-thread) call so worker threads can
// call through it after AttachCurrentThread; FindClass on a bare
// attached thread would use the system classloader and miss app classes.
#if defined(__ANDROID__)
jclass g_install_service_cls = nullptr;
#endif
std::string CallInstallService(const char* method,
                               const std::vector<std::string>& args) {
#if defined(__ANDROID__)
  if (!g_java_vm) return {};
  JNIEnv* env = nullptr;
  bool attached = false;
  if (g_java_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) !=
          JNI_OK ||
      !env) {
    if (g_java_vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) {
      return {};
    }
    attached = true;
  }
  std::string result;
  if (!g_install_service_cls) {
    jclass cls = env->FindClass("com/inanib/aster/InstallService");
    if (cls) {
      g_install_service_cls =
          static_cast<jclass>(env->NewGlobalRef(cls));
      env->DeleteLocalRef(cls);
    }
    env->ExceptionClear();
  }
  if (g_install_service_cls) {
    std::string signature = "(";
    for (std::size_t i = 0; i < args.size(); ++i) {
      signature += "Ljava/lang/String;";
    }
    signature += ")Ljava/lang/String;";
    jmethodID mid = env->GetStaticMethodID(g_install_service_cls, method,
                                           signature.c_str());
    if (mid) {
      std::vector<jstring> jargs;
      for (const auto& arg : args) jargs.push_back(env->NewStringUTF(arg.c_str()));
      jobject value = nullptr;
      if (jargs.empty()) {
        value = env->CallStaticObjectMethod(g_install_service_cls, mid);
      } else if (jargs.size() == 2) {
        value = env->CallStaticObjectMethod(g_install_service_cls, mid,
                                            jargs[0], jargs[1]);
      }
      if (value) {
        const char* chars =
            env->GetStringUTFChars(static_cast<jstring>(value), nullptr);
        if (chars) {
          result = chars;
          env->ReleaseStringUTFChars(static_cast<jstring>(value), chars);
        }
        env->DeleteLocalRef(value);
      }
      for (jstring jarg : jargs) env->DeleteLocalRef(jarg);
    }
    env->ExceptionClear();
  }
  if (attached) g_java_vm->DetachCurrentThread();
  return result;
#else
  (void)method;
  (void)args;
  return {};
#endif
}

// Calibrated from reference/INVENTORY.md §5 + STATIC-DIFF SD-03
// (TransMain series for the center-menu translucent cards).
struct Palette {
  Color primary = Color::Rgb(255, 0, 11);          // colorPrimary #FFFF000B
  Color primary_dark = Color::Rgb(211, 47, 47);    // colorPrimaryDark
  Color on_primary = Color::Rgb(255, 255, 255);
  Color background = Color::Rgb(247, 248, 249);    // windowBackground
  Color surface = Color::Rgb(255, 255, 255);       // colorButtonNormal
  Color main = Color::Rgb(251, 251, 251);          // mainColor
  Color text = Color::Rgb(33, 33, 33);             // textColorPrimary
  Color text_secondary = Color::Rgb(117, 117, 117);
  Color divider = Color::Rgb(232, 232, 232);       // colorForeground
  Color muted = Color::Rgb(145, 145, 145);         // mainDividerColor
  Color touch = Color::Rgb(211, 211, 211);         // mainTouchColor
  Color negative = Color::Rgb(240, 240, 240);      // mainNegativeColor
  Color negative_text = Color::Rgb(53, 53, 53);
  Color splash = Color::Rgb(33, 33, 33);           // splashColor
  Color designer_red = Color::Rgb(230, 70, 70);    // light_red
  Color light_red_bright = Color::Rgb(255, 230, 230);  // #FFFFE6E6
  Color success = Color::Rgb(76, 175, 80);
  Color fail = Color::Rgb(230, 70, 70);
  Color warning = Color::Rgb(255, 193, 7);
  Color accent_blue = Color::Rgb(70, 116, 231);    // Blue / ICP link
  Color accent_green = Color::Rgb(11, 166, 44);
  Color accent_orange = Color::Rgb(231, 89, 70);
  Color accent_yellow = Color::Rgb(244, 210, 39);
  Color accent = Color::Rgb(139, 195, 74);
  // TransMain* (bac_card_trans): translucent center-menu cards.
  Color trans_main = Color::Argb32(0xB8E8E8E8);  // card ~237 over blurred 247 (orig r4)
  Color trans_border = Color::Argb32(0x99D9D9D9);
  Color trans_divider = Color::Argb32(0x70E8E8E8);
  Color trans_text = Color::Rgb(164, 163, 164);    // #FFA4A3A4
  Color trans_touch = Color::Argb32(0x99D3D3D3);
  bool dark = false;
};

Palette LightPalette() { return {}; }

Palette DarkPalette() {
  Palette p;
  p.dark = true;
  p.background = Color::Rgb(0, 0, 0);           // night windowBackground
  p.surface = Color::Rgb(17, 17, 17);           // night colorButtonNormal
  p.main = Color::Rgb(34, 34, 34);              // night mainColor
  p.text = Color::Rgb(255, 255, 255);
  p.text_secondary = Color::Rgb(224, 224, 224);
  p.divider = Color::Rgb(28, 28, 28);
  p.muted = Color::Rgb(62, 62, 62);
  p.touch = Color::Rgb(33, 33, 33);
  p.negative = Color::Rgb(34, 34, 34);
  p.negative_text = Color::Rgb(224, 224, 224);
  p.trans_main = Color::Argb32(0xE6222222);  // card ~32 (orig r2), was 15
  p.trans_border = Color::Argb32(0x703E3E3E);
  p.trans_divider = Color::Argb32(0x703E3E3E);
  p.trans_text = Color::Rgb(224, 224, 224);     // #FFE0E0E0
  p.trans_touch = Color::Argb32(0x70212121);
  return p;
}

enum class Page {
  Splash, Scheme, Welcome, Home, Search, Docs, Plugins,
  Create, Templates, Editor, Settings, EditorSettings, AboutSettings,
  EditorTheme, Terminal, TieLibs,  // TieLibs: 绳包管理 page
  PluginSettings,  // one plugin's declared settings (settings page)
  PluginFilePicker,  // 安装插件 file browser (.rmx selection)
  ProjectProps,  // 修改属性 (original project properties page)
  Designer  // 布局设计器 (P4b/P4c, src/designer/designer_page.*)
};

const char* PageName(Page page) {
  switch (page) {
    case Page::Splash: return "Splash";
    case Page::Scheme: return "Scheme";
    case Page::Welcome: return "Welcome";
    case Page::Home: return "Home";
    case Page::Search: return "Search";
    case Page::Docs: return "Docs";
    case Page::Plugins: return "Plugins";
    case Page::Create: return "Create";
    case Page::Templates: return "Templates";
    case Page::Editor: return "Editor";
    case Page::Settings: return "Settings";
    case Page::EditorSettings: return "EditorSettings";
    case Page::AboutSettings: return "AboutSettings";
    case Page::EditorTheme: return "EditorTheme";
    case Page::Terminal: return "Terminal";
    case Page::TieLibs: return "TieLibs";  // 绳包管理
    case Page::PluginSettings: return "PluginSettings";
    case Page::ProjectProps: return "ProjectProps";
    case Page::PluginFilePicker: return "PluginFilePicker";
    case Page::Designer: return "Designer";  // 设计器
  }
  return "?";
}

// Shared script-sandbox state: menu actions and dynamic
// completion sources (held by the completion registry, which
// outlives any single render) load/invoke through the same slots
// and source stamps. Weakly captured by dynamic sources so the
// registry never keeps the Model alive.
struct ScriptHostState {
  plugin::script::ScriptRuntime runtime;
  std::map<std::string, std::string> source_stamp;
  std::timed_mutex mutex;  // load+invoke one critical section
};

// Build cancel/interrupt state (SDK v7): the 取消构建 button sets
// cancelled, cancels the compiler service and cancels the build
// Task itself -- cancelling the managed PluginKit call retires
// the running build task's worker exchange (interrupt), and a
// guard in the build coroutine resets the building state.
struct BuildCancelState {
  std::mutex mutex;
  bool cancelled = false;
  std::string running_plugin;
  TaskHandle build_handle;
};

struct Model {
  bool initialized = false;
  std::string data_dir;
  std::string storage_root;
  bool shared_storage = false;
  core::Settings settings;
  bool dark = false;
  Page page = Page::Splash;
  int welcome_page = 0;
  bool scheme_agree = false;    // 使用须知勾选：用户协议
  bool scheme_privacy = false;  // 使用须知勾选：隐私政策
  std::vector<core::ProjectInfo> projects;
  std::string search_query;
  // Create-page selection: empty until RefreshPluginRegistries
  // fills it from the registry's first entry (2026-12-19: the
  // default type is whatever the registry lists first, never a
  // hard-coded type name/id in the host).
  std::string selected_template;
  std::string selected_project_type;
  std::string selected_project_type_id;
  // Create-form field states keyed by declared field key: any
  // key a project-type plugin declares gets its own input state
  // (no fixed app_name/package_name/... slots).
  std::map<std::string, State<TextEditingValue>> create_field_states;
  // Create page package_name auto-derives from the project name
  // (Chinese full pinyin) until the user edits it by hand.
  bool create_package_manual = false;
  // 修改属性 page field states + which project they were loaded for.
  std::map<std::string, State<TextEditingValue>> props_field_states;
  std::string props_loaded_for;
  // Plugin system (THP-P0 + PLUGIN-INTERFACES §15): plugin page
  // state plus registry snapshots rebuilt whenever the on-disk
  // plugin registry changes (enable/disable/install/uninstall move
  // entries in and out of every table immediately).
  std::shared_ptr<plugin_page::PluginPageState> plugin_page;
  // Settings page: plugin whose declared settings are open
  // (Page::PluginSettings); 安装插件 file browser directory
  // (Page::PluginFilePicker).
  std::string plugin_settings_id;
  std::string plugin_picker_dir;
  plugin::UiContributionRegistry ui_registry;
  plugin::RunConfigRegistry run_registry;
  plugin::DesignerSurfaceRegistry designer_surface_registry;
  plugin::DesignerComponentRegistry designer_component_registry;
  plugin::ProjectTypeRegistry project_type_registry;
  std::shared_ptr<const plugin::CompletionRegistry> completion_registry;
  std::string plugin_registry_stamp;  // registry.json mtime+size
  // P3 script sandbox: one runtime, slots per plugin; stamp =
  // source identity last loaded (payload digest, or dev-mode source
  // text) so hot reload only swaps on change and globals persist
  // across callbacks of the same version.
  std::shared_ptr<ScriptHostState> script_host =
      std::make_shared<ScriptHostState>();
  // PluginKit native tier: the PluginManager lives lazily in
  // pluginkit_host (profile under data_dir); no host-side pool.
  // Plugin 工作区.请求删除 effects awaiting host confirmation,
  // one confirm dialog at a time (absolute targets, planned and
  // validated by plugin::PlanDeleteEffect at request time).
  std::vector<std::string> pending_plugin_deletes;
  // Terminal full page returns to wherever it was opened from
  // (editor dots menu / long-press menu), sessions keep running.
  Page terminal_return_page = Page::Home;
  // 绳包管理 page state + return target (editor dots menu opens it).
  std::shared_ptr<tie_lib_page::TieLibPageState> tie_lib_page;
  Page lib_return_page = Page::Home;
  // 设计器 page state + return target (editor long-press / run
  // configuration 更新到设计器 both land here).
  std::shared_ptr<designer_page::DesignerState> designer;
  Page designer_return_page = Page::Editor;
  // Browser （文档/预览） return target: webpage run preview comes
  // from the project editor and must return there, not Home
  // (user 2026-12-20); docs entries from Home keep Home.
  Page docs_return_page = Page::Home;
  bool create_prefilled = false;
  std::string create_fields_type;  // type id defaults applied for
  std::string status;  // toast-like floating message, "" hidden
  // UI-018 hideOnScroll: home list controller + bottom-bar state.
  ScrollController home_scroll;
  bool bottom_bar_hidden = false;
  float home_scroll_prev = 0.0F;
  bool show_center_menu = false;   // 功能键中央菜单 overlay
  bool show_create_sheet = false;  // FAB「选择方式」底部表
  // Bottom sheet: theme/columns/font/spacing/color (settings) etc.
  std::string sheet;
  // UI-040: 项目展示列数 keeps the original「下次启动生效」wording, so
  // the home grid uses the value loaded at startup; changing the
  // setting only persists it for the next launch.
  int applied_project_columns = 2;
  // UI-039: slot being edited in the 取色弹窗 (core/editor_theme id).
  std::string color_slot;
  // UI-037: expanded editor-theme color groups (.ref sections);
  // both start expanded (original default state not captured).
  std::set<std::string> color_groups_open{"general", "basic"};
  // Window logical size (UseWindow().ClientSize, refreshed every
  // composition): anchors/card width/landscape derive from the
  // actual display instead of the 411.4dp reference (UI-003/016/
  // 020/055). Zero until the first composition reads it.
  float window_w = 0.0F;
  float window_h = 0.0F;
  // Embedded browser （文档/官方网站/打开网址， UI-022/042): the
  // controlled URL plus the latest navigation snapshot for the
  // 前进/后退 buttons and system-back handling.
  std::string browser_url = "https://tiecode.qiplat.com/";
  // Webpage preview HTML (LoadHtml; file:// is denied by the
  // WebView on device, /sdcard and private dir alike).
  std::string browser_html;
  int browser_html_seq = 0;
  int browser_html_loaded = 0;
  bool browser_can_back = false;
  bool browser_can_forward = false;
  // Dots-menu second level (UI-058): "" / "project" / "tools".
  std::string editor_submenu;
  // Project long-press floating menu + rename/delete confirmation.
  std::string menu_project_path;
  float menu_x = 0.0F;
  float menu_y = 0.0F;
  std::string confirm_action;  // "delete_project" / "delete_entry"
  std::string confirm_target;
  std::string rename_target;
  bool rename_is_project = false;
  // Editor state.
  core::ProjectInfo current_project;
  core::FileNode file_tree;
  bool drawer_open = false;
  // UI-050 right drawer (gravity end): Git/AI tool pages, content
  // registered; skeleton = title bar 45 + tool page + bottom bar 50.
  bool right_drawer_open = false;
  int right_tool_tab = 0;  // 0 Git / 1 AI
  // Git G1: right-drawer Git page state (Lib-Git local).
  std::shared_ptr<git_page::GitPageState> git_page;
  std::set<std::string> collapsed_dirs;
  std::string tree_menu_path;
  float tree_menu_x = 0.0F;  // long-press anchor for the floating menu
  float tree_menu_y = 0.0F;
  // When the tree menu opened (steady ms). The menu + full-screen
  // close scrim render while the long-press finger is still down;
  // the release then hit-tests against the NEW tree and lands on
  // the scrim, closing the menu instantly (device 2026-12-21:
  // menu never seen in dumps). Scrim clicks inside the guard
  // window are that same release, not a dismissal tap.
  long long tree_menu_opened_ms = 0;
  std::string tree_create_parent;
  bool tree_create_is_dir = false;
  // Tree-dialog state (2026-12-21 audit): inline errors live in
  // the dialog itself -- the toast sat under drawer+dialog and a
  // failed create read as "no reaction". Opening a tree dialog
  // closes the drawer (its modal scope rejects focus for layers
  // outside it: the filename field never took focus / keyboard);
  // return_drawer reopens it on cancel / folder / rename / delete.
  std::string tree_create_error;
  std::string rename_error;
  std::string confirm_error;
  bool tree_dialog_return_drawer = false;
  core::EditorTabs tabs;
  std::map<std::string, ce::Document> documents;
  int pending_close = -1;
  // Selection top bar （选择文字）; driven by SelectionChanged,
  // cleared on every editor leave (ClearEditorSelectionState).
  bool selection_mode = false;
  bool editor_long_menu = false;
  // Code navigation (user 2026-12-19): refs/symbols/rename/refactor
  // bottom sheets over the editor.
  std::string nav_sheet;  // ""/refs/symbols/rename/refactor/extract_*
  std::string nav_word;
  std::vector<core::NavRef> nav_refs;
  std::vector<core::NavDef> nav_defs;
  float editor_menu_x = 0.0F;
  float editor_menu_y = 0.0F;
  int editor_press_line = -1;  // LongPressEvent cursor_position
  int editor_press_col = 0;
  int tab_menu_index = -1;
  float tab_menu_x = 0.0F;
  bool show_find = false;
  bool find_ignore_case = false;
  bool find_regex = false;
  std::string editor_menu;  // "" / "edit" / "dots"
  bool show_log_sheet = false;
  // Log panel (original draggable 构建/日志/终端 sheet): height is
  // drag-adjusted; tabs come from the BottomPanelTab registry and
  // the selected tab is its qualified contribution id (builtin
  // 构建/日志/终端, plugin tabs append by order).
  float log_panel_height = 300.0F;
  std::string log_tab_id = "tiehuxer.builtin/log";
  std::string notification;
  std::string probe_signature;
  std::shared_ptr<editor::SweetLineDecorationProvider> decoration_provider;
  std::shared_ptr<editor::TieCompletionProvider> completion_provider;
  ce::EditorController editor_controller;
  bool editor_attached = false;
  std::string compile_log;
  // Bottom-panel division (user 2026-12-17): 构建页 carries build
  // information only; 日志页 carries the debug-packaged app's
  // runtime log output; 终端页 is the terminal. app_log is the
  // 日志页 buffer, separate from compile_log.
  std::string app_log;
  // Structured plugin diagnostic events （诊断.上报*): rendered by
  // the plugin panel tab with the same event model as 构建/日志
  // (highlight + clickable locations). app_log keeps the plain
  // text mirror for copy/compat.
  std::vector<core::LogEvent> plugin_log_events;
  // Last finished build outcome for the 构建页 summary row.
  int last_build_ok = -1;
  long long last_build_ms = 0;
  // P2 build state: async aster subprocess behind CompilerService.
  bool building = false;
  std::shared_ptr<BuildCancelState> build_cancel =
      std::make_shared<BuildCancelState>();
  // Async basic-library materialization in flight (project paths):
  // opening must not block on copying 绳包 to shared storage.
  std::set<std::string> materializing_libs;
  bool payload_prewarm_started = false;
  // Current run configuration per project type (original 运行配置
  // sheet): project_type -> qualified registry id, persisted in
  // <data_dir>/run-config.txt. Configurations themselves are
  // declared by the project-manager plugin (builtin 中文系列 or
  // third-party run_configs); the host only queries the registry
  // for the current project's type and dispatches decl.action.
  std::map<std::string, std::string> run_config_ids;
  std::shared_ptr<core::CompilerService> compiler_service;
  // Stable language configuration handle: Lib-CodeEditor compares
  // options.language_configuration by pointer, so rebuilding it on
  // every composition made SyncOptions re-run SetLanguage ->
  // RequestDecorations on every bump (see HUXERUI-ISSUES.md,
  // horizontal-scroll snap-back). Create once, reuse forever.
  std::shared_ptr<const ce::LanguageConfiguration> editor_language;
  // Editor-perf audit P2 (host recomposition convergence): the
  // editor theme is a pure function of (dark, editor_colors
  // overrides), so cache the built EditorTheme here and rebuild
  // only when either input changes -- every bump used to re-run
  // TieEditorTheme (preset + 12 DefineTextStyle + override hex
  // parsing). options.theme stays a value copy; the library
  // compares it by value and only re-applies on change.
  std::optional<ce::EditorTheme> editor_theme_cache;
  bool editor_theme_dark = false;
  std::map<std::string, std::string> editor_theme_overrides;
  // Last completion registry snapshot pushed into
  // completion_provider; SetRegistry runs only when the snapshot
  // pointer actually swaps (plugin enable/install), not on every
  // editor render. Reset when the provider is (re)created so a
  // fresh provider always receives the current snapshot.
  std::shared_ptr<const plugin::CompletionRegistry>
      completion_registry_pushed;
  // Horizontal-scroll snap-back guard (workaround for the same
  // library bug): last reported scroll offsets for the active
  // document plus a generation counter bumped on every scroll
  // event / tab switch, so a deferred restore can tell whether
  // the user has scrolled since the snap.
  std::string editor_scroll_path;
  double editor_scroll_x = 0.0;
  double editor_scroll_y = 0.0;
  std::uint64_t editor_scroll_generation = 0;
};

using ModelPtr = std::shared_ptr<Model>;
bool g_editor_dark = false;  // refreshed per render (UI-053)

// Pinch font zoom (Java bridge, see MainActivity.dispatchTouchEvent):
// RootScreen registers the live model + version state here so the JNI
// entry at the bottom of this file can route editor vs terminal.
std::weak_ptr<Model> g_pinch_model;
std::optional<State<int>> g_pinch_version;
core::PinchTarget g_pinch_target = core::PinchTarget::None;
bool g_pinch_active = false;

void ApplyPinch(float scale, bool ended, float center_x_fraction,
                float center_y_fraction, float delta_x_fraction,
                float delta_y_fraction) {
  ModelPtr model = g_pinch_model.lock();
  if (!model) return;
  if (!g_pinch_active) {
    // Decide once at pinch start; crossing the panel boundary
    // mid-gesture must not switch fonts.
    const float panel_top =
        model->window_h > 0.0F
            ? 1.0F - (model->log_panel_height + 90.0F) / model->window_h
            : 0.6F;
    g_pinch_target = core::DecidePinchTarget(
        model->page == Page::Terminal, model->page == Page::Editor,
        model->show_log_sheet &&
            model->log_tab_id == "tiehuxer.builtin/terminal",
        center_y_fraction, panel_top,
        model->page == Page::Designer && model->designer &&
            model->designer->drawn_mode);
    if (g_pinch_target == core::PinchTarget::Drawn) {
      ProbeLog("drawn_pinch start");
    }
    g_pinch_active = true;
    if (g_pinch_target == core::PinchTarget::Editor) {
      ProbeLog("editor_pinch start");
    }
  }
  if (g_pinch_target == core::PinchTarget::Drawn) {
    const int pct = designer_page::ApplyDrawnPinch(
        model->designer, scale, ended, center_x_fraction,
        center_y_fraction, delta_x_fraction, delta_y_fraction,
        model->window_w, model->window_h);
    if (pct >= 0) {
      ProbeLog("drawn_pinch scale=" + std::to_string(pct) + "%");
      if (g_pinch_version) {
        g_pinch_version->Update([](int& v) { ++v; });
      }
    }
  } else if (g_pinch_target == core::PinchTarget::Terminal) {
    terminal::ApplyTerminalPinch(scale, ended);
  } else if (g_pinch_target == core::PinchTarget::Editor) {
    if (scale > 0.0F && scale != 1.0F) {
      model->settings.editor_font_size = core::ClampPinchFont(
          model->settings.editor_font_size * scale);
      if (g_pinch_version) {
        g_pinch_version->Update([](int& v) { ++v; });
      }
    }
    if (ended) {
      core::SaveSettings(model->data_dir, model->settings);
      ProbeLog("editor_font size=" +
               std::to_string(static_cast<int>(
                   model->settings.editor_font_size + 0.5F)));
    }
  }
  if (ended) {
    g_pinch_active = false;
    g_pinch_target = core::PinchTarget::None;
  }
}

core::ProjectStore Store(const Model& m) {
  return core::ProjectStore(m.storage_root);
}

void RefreshProjects(Model& m) { m.projects = Store(m).ListProjects(); }

// Project types are declared by the builtin 中文系列项目管理器
// plugin package (plugin_builtin.cpp) and third-party plugins;
// the host hardcodes none of them (P3-A, THP-13).

std::string PluginRegistryStamp(const Model& m) {
  if (m.storage_root.empty()) return {};
  namespace fs = std::filesystem;
  std::error_code ec;
  std::string stamp;
  auto add_file = [&](const fs::path& path) {
    if (!fs::exists(path, ec)) {
      stamp += "|none";
      return;
    }
    stamp += "|" + std::to_string(fs::file_size(path, ec)) + ":" +
             std::to_string(static_cast<long long>(
                 fs::last_write_time(path, ec)
                     .time_since_epoch()
                     .count()));
  };
  add_file(fs::path(m.storage_root) / "plugins" / "registry.json");
  // Stage-4: kit declaration snapshots + host mutation stamp
  // (install/uninstall/enable/settings) refresh registries too;
  // catalog itself is not read on the render path.
  if (!m.data_dir.empty()) {
    const fs::path decl_dir =
        fs::path(m.data_dir) / "pluginkit-declarations";
    add_file(decl_dir / ".stamp");
    for (const auto& entry : fs::directory_iterator(decl_dir, ec)) {
      if (entry.is_regular_file(ec)) add_file(entry.path());
    }
  }
  // Programs/<id>/program.json carries enabled/file: an external
  // edit there must refresh registries too.
  const fs::path programs = fs::path(m.storage_root) / "Programs";
  for (const auto& entry : fs::directory_iterator(programs, ec)) {
    if (entry.is_directory(ec)) add_file(entry.path() / "program.json");
  }
  return stamp;
}

// Snapshot a dynamic completion source captures at registry build
// (SDK v3): everything the sandbox invoker needs without touching
// the Model on the typing path. Settings are the effective values
// at build time; a settings save rewrites registry.json, which
// rebuilds registries and refreshes this snapshot.
struct DynamicPluginSnapshot {
  std::string storage_root;
  std::string plugin_id;
  std::string class_name;
  std::string main;
  std::string payload_digest;
  std::string package_dir;
  std::vector<std::string> granted_services;
  plugin::Json settings = plugin::Json::Object();
  // Native tier: same snapshot, PluginKit managed-call execution
  // instead of the script sandbox (async completion source).
  // Approval bytes are verified once per payload digest (cached
  // in the shared stamp) so the typing path never re-hashes the
  // package per keystroke.
  bool native = false;
  bool kit_sourced = false;
  std::string data_dir;
  struct NativeState {
    std::mutex mutex;
    std::string verified_digest;
  };
  std::shared_ptr<NativeState> native_state =
      std::make_shared<NativeState>();
};
plugin::DynamicCompletionOutcome InvokeDynamicCompletion(
    const std::weak_ptr<ScriptHostState>& host,
    const DynamicPluginSnapshot& snapshot,
    const plugin::CompletionQuery& query);
void InvokeNativeCompletion(
    const DynamicPluginSnapshot& snapshot,
    const plugin::CompletionQuery& query,
    std::function<void(plugin::DynamicCompletionOutcome)> deliver);

// Stage-4 effective installed list: registry merged with the
// PluginKit catalog (declaration/settings/grants/enabled from
// the kit for native plugins; kit-only declarations appear after
// legacy registry cleanup). Problems are probe-logged by name.
std::vector<plugin::InstalledPlugin> EffectiveInstalledPlugins(
    Model& m, std::vector<std::string>* problems = nullptr) {
  return tiehuxer::pluginkit_host::EffectiveInstalled(
      m.data_dir, m.storage_root, problems);
}

bool FindEffectivePlugin(Model& m, const std::string& plugin_id,
                         plugin::InstalledPlugin* out) {
  return tiehuxer::pluginkit_host::FindEffectiveInstalled(
      m.data_dir, m.storage_root, plugin_id, out);
}

// Effective settings for call params: kit overrides for
// kit-sourced entries, registry settings otherwise.
plugin::Json EffectivePluginSettings(
    Model& m, const plugin::InstalledPlugin& installed) {
  if (installed.kit_sourced) {
    return plugin::EffectiveSettingsJson(installed);
  }
  plugin::PluginManager manager(m.storage_root);
  return manager.GetSettings(installed.manifest.id).effective;
}

// Activation verification by source: kit-sourced entries verify
// against the live catalog (digest-bound declaration snapshot);
// registry entries keep the approval-bytes verification. After
// legacy cleanup there is no registry snapshot to verify, and
// PluginKit itself refuses a tampered package at activation.
bool VerifyPluginActivation(Model& m,
                            const plugin::InstalledPlugin& installed,
                            std::string* error) {
  if (!installed.kit_sourced) {
    plugin::PluginManager manager(m.storage_root);
    return manager.VerifyActivation(installed.manifest.id, error);
  }
  std::string catalog_error;
  for (const auto& row : tiehuxer::pluginkit_host::Catalog(
           m.data_dir, &catalog_error)) {
    if (row.id != installed.manifest.id) continue;
    if (row.digest != installed.kit_digest) {
      *error = "PluginKit 包摘要已变化，声明快照失效，须重装： " +
               installed.manifest.id;
      return false;
    }
    if (!row.enabled) {
      *error = "插件未启用：" + installed.manifest.id;
      return false;
    }
    return true;
  }
  *error = catalog_error.empty()
               ? "PluginKit 目录无此插件：" + installed.manifest.id
               : catalog_error;
  return false;
}

// Rebuilds every plugin registry snapshot from the installed-plugin
// list: UI contributions (menus/tabs/entries), run configurations,
// project types, and completion sources (builtin .t table first,
// then enabled plugins' static symbols). Conflicts are named in the
// probe log, never silently dropped (PLUGIN-INTERFACES §1.4).
void RefreshPluginRegistries(Model& m) {
  if (m.storage_root.empty()) return;
  // Builtin plugin files restore from the APK payload if deleted
  // (THP-13); registries then read the same declarations a
  // third-party plugin would provide.
  std::string ensure_error;
  if (plugin::EnsureBuiltinPluginFiles(m.storage_root + "/plugins",
                                       &ensure_error)) {
    ProbeLog("builtin_plugin_restored");
  }
  plugin::PluginManager manager(m.storage_root);
  std::vector<std::string> merge_problems;
  const std::vector<plugin::InstalledPlugin> installed =
      EffectiveInstalledPlugins(m, &merge_problems);
  for (const std::string& problem : merge_problems) {
    ProbeLog("plugin_kit_declaration " + problem);
  }
  m.ui_registry = plugin::BuildUiContributionRegistry(
      plugin::BuiltinUiContributions(), installed);
  m.run_registry = plugin::BuildRunConfigRegistry({}, installed);
  m.designer_surface_registry =
      plugin::BuildDesignerSurfaceRegistry(installed);
  m.designer_component_registry =
      plugin::BuildDesignerComponentRegistry(installed);
  m.project_type_registry =
      plugin::BuildProjectTypeRegistryFromInstalled({}, installed);
  auto completion = std::make_shared<plugin::CompletionRegistry>();
  {
    std::vector<plugin::CompletionItem> items;
    const auto& candidates = core::TieCompletionCandidates();
    for (std::size_t i = 0; i < candidates.size(); ++i) {
      const core::CompletionCandidate& candidate = candidates[i];
      plugin::CompletionItem item;
      item.label = candidate.label;
      // Original sub-lines: 类型: X / 关键字: X; the rest carry
      // their detail (method signature, [读]/[成员] lines).
      item.detail = candidate.kind == core::CompletionKind::TypeName
                        ? "类型: " + candidate.label
                    : candidate.kind == core::CompletionKind::Keyword
                        ? "关键字: " + candidate.label
                        : candidate.detail;
      item.insert_text = candidate.insert_text;
      item.kind = candidate.kind == core::CompletionKind::Keyword    ? "keyword"
                  : candidate.kind == core::CompletionKind::Snippet  ? "snippet"
                  : candidate.kind == core::CompletionKind::TypeName ? "type"
                  : candidate.kind == core::CompletionKind::Function ? "function"
                  : candidate.kind == core::CompletionKind::Property ? "property"
                                                                     : "member";
      item.sort_order = static_cast<int>(i);  // keep builtin table order
      items.push_back(std::move(item));
    }
    completion->RegisterSource(plugin::MakeStaticCompletionSource(
        plugin::kBuiltinPluginId, std::vector<std::string>{"tiecode"},
        std::move(items)));
  }
  for (const plugin::InstalledPlugin& entry : installed) {
    if (!entry.enabled) continue;
    for (const plugin::ExtensionDecl& decl : entry.manifest.extensions) {
      if (!decl.has_language) continue;
      if (!decl.language.symbols.empty()) {
        std::vector<plugin::CompletionItem> items;
        for (std::size_t i = 0; i < decl.language.symbols.size(); ++i) {
          const plugin::CompletionSymbolDecl& symbol =
              decl.language.symbols[i];
          plugin::CompletionItem item;
          item.label = symbol.label;
          item.detail = symbol.detail;
          item.insert_text =
              symbol.insert_text.empty() ? symbol.label : symbol.insert_text;
          item.kind = symbol.kind;
          item.sort_order = 10000 + static_cast<int>(i);  // after builtin
          items.push_back(std::move(item));
        }
        completion->RegisterSource(plugin::MakeStaticCompletionSource(
            entry.manifest.id,
            std::vector<std::string>{decl.language.id}, std::move(items)));
        ProbeLog("static_completion registered id=" +
                 entry.manifest.id + " symbols=" +
                 std::to_string(decl.language.symbols.size()));
      }
      // Dynamic completion (SDK v3 script tier; SDK v6 stage 3
      // native tier): declared via language.dynamic +
      // capabilities completion, same 300ms abstention discipline.
      const bool dynamic =
          decl.language.dynamic &&
          std::find(decl.language.capabilities.begin(),
                    decl.language.capabilities.end(), "completion") !=
              decl.language.capabilities.end() &&
          (entry.manifest.tier == plugin::Tier::Script ||
           entry.manifest.tier == plugin::Tier::Native);
      if (dynamic) {
        DynamicPluginSnapshot snapshot;
        snapshot.storage_root = m.storage_root;
        snapshot.plugin_id = entry.manifest.id;
        snapshot.class_name = decl.class_name;
        snapshot.main = entry.manifest.main;
        snapshot.payload_digest = entry.payload_digest;
        snapshot.package_dir = entry.package_dir.empty()
                                   ? manager.package_dir(entry.manifest.id)
                                   : entry.package_dir;
        snapshot.granted_services = entry.granted_services;
        snapshot.settings = EffectivePluginSettings(m, entry);
        snapshot.kit_sourced = entry.kit_sourced;
        snapshot.native = entry.manifest.tier == plugin::Tier::Native;
        snapshot.data_dir = m.data_dir;
        const std::weak_ptr<ScriptHostState> host = m.script_host;
        if (snapshot.native) {
          completion->RegisterSource(
              plugin::MakeAsyncDynamicCompletionSource(
                  entry.manifest.id, decl.language.id,
                  decl.language.file_extensions,
                  [snapshot](
                      const plugin::CompletionQuery& query,
                      std::function<void(
                          plugin::DynamicCompletionOutcome)>
                          deliver) {
                    InvokeNativeCompletion(snapshot, query,
                                           std::move(deliver));
                  }));
        } else {
          completion->RegisterSource(
              plugin::MakeDynamicCompletionSource(
                  entry.manifest.id, decl.language.id,
                  decl.language.file_extensions,
                  [host, snapshot](
                      const plugin::CompletionQuery& query) {
                    return InvokeDynamicCompletion(host, snapshot,
                                                   query);
                  }));
        }
        ProbeLog("dynamic_completion registered id=" + entry.manifest.id +
                 " class=" + decl.class_name +
                 (snapshot.native ? " tier=native" : " tier=script"));
      }
    }
  }
  m.completion_registry = std::move(completion);
  // Push the fresh snapshot into a live provider immediately;
  // relying on the next editor render left a window where typing
  // queried the pre-install registry (no plugin sources).
  if (m.completion_provider) {
    m.completion_provider->SetRegistry(m.completion_registry);
    m.completion_registry_pushed = m.completion_registry;
  }
  m.plugin_registry_stamp = PluginRegistryStamp(m);
  for (const std::string& conflict : m.ui_registry.conflicts) {
    ProbeLog("plugin_conflict " + conflict);
  }
  for (const std::string& conflict : m.run_registry.conflicts) {
    ProbeLog("plugin_conflict " + conflict);
  }
  for (const std::string& conflict :
       m.designer_surface_registry.conflicts) {
    ProbeLog("plugin_conflict " + conflict);
  }
  for (const std::string& conflict :
       m.designer_component_registry.conflicts) {
    ProbeLog("plugin_conflict " + conflict);
  }
  for (const std::string& conflict : m.project_type_registry.conflicts) {
    ProbeLog("plugin_conflict " + conflict);
  }
  if (!m.project_type_registry.entries.empty() &&
      !plugin::FindProjectTypeEntry(m.project_type_registry,
                                    m.selected_project_type_id)) {
    const plugin::ProjectTypeDecl& first =
        m.project_type_registry.entries.front().type;
    m.selected_project_type = first.name;
    m.selected_project_type_id = first.identifier;
    m.selected_template =
        first.templates.empty() ? "" : first.templates.front().id;
  }
  ProbeLog("plugin_registries installed=" +
           std::to_string(installed.size()) +
           " ui=" + std::to_string(m.ui_registry.entries.size()) +
           " run=" + std::to_string(m.run_registry.entries.size()) +
           " surfaces=" +
           std::to_string(m.designer_surface_registry.entries.size()) +
           " components=" +
           std::to_string(m.designer_component_registry.entries.size()) +
           " types=" +
           std::to_string(m.project_type_registry.entries.size()));
}

// Cheap per-render check: one stat of registry.json; rebuild only
// when a plugin was installed/enabled/disabled/uninstalled.
void MaybeRefreshPluginRegistries(Model& m) {
  if (m.storage_root.empty()) return;
  if (PluginRegistryStamp(m) != m.plugin_registry_stamp) {
    RefreshPluginRegistries(m);
  }
}

std::string CurrentProjectType(const Model& m);

// ---- P3 script plugin execution (THP-P1) ----
// Menu/tab/run-config taps from script plugins run here: load (or
// hot-swap on change) the plugin's .t entry into its sandbox slot,
// then invoke the entry class's 菜单动作 (fallback 执行). Host
// calls are the whitelist in plugin_script.h; this handler is the
// host side. Installed plugins are approval-bound: changed bytes
// refuse activation (有未批准的修改). Development mode (local
// opt-in file <storage>/plugins/dev-mode, toggled from the
// builtin manager's declared setting on the settings page) reads <storage>/plugins/dev/<id>/main.t instead and hot
// reloads on every save -- sandbox rules identical (THP-10).
std::string ReadWholeFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

// Loads (or hot-swaps) a script plugin into its sandbox slot.
// Caller holds host.mutex. verify_always (menu taps) re-verifies
// approval bytes on every call, as before; dynamic completion
// verifies at first load per payload stamp only -- hashing the
// whole package per keystroke would stall the typing path, and
// the loaded program is already the approved bytes.
bool EnsureScriptLoaded(ScriptHostState& host,
                        const std::string& storage_root,
                        const plugin::InstalledPlugin& installed,
                        bool verify_always, std::string* error) {
  namespace script = plugin::script;
  const std::string& plugin_id = installed.manifest.id;
  plugin::PluginManager manager(storage_root);
  bool dev_mode = false;
  {
    std::ifstream in(storage_root + "/plugins/dev-mode");
    std::string value;
    dev_mode = static_cast<bool>(in >> value) && value == "1";
  }
  std::string source;
  std::string stamp;
  const std::string dev_source_path =
      storage_root + "/plugins/dev/" + plugin_id + "/main.t";
  if (dev_mode && std::filesystem::exists(dev_source_path)) {
    source = ReadWholeFile(dev_source_path);
    stamp = "dev:" + source;
  } else {
    stamp = installed.payload_digest;
    const bool loaded = host.source_stamp[plugin_id] == stamp &&
                        host.runtime.HasSlot(plugin_id);
    if (loaded && !verify_always) return true;
    if (!manager.VerifyActivation(plugin_id, error)) return false;
    source = ReadWholeFile(manager.package_dir(plugin_id) + "/" +
                           installed.manifest.main);
  }
  if (source.empty()) {
    *error = "插件入口源码缺失（" + installed.manifest.main + "）";
    return false;
  }
  if (host.source_stamp[plugin_id] != stamp ||
      !host.runtime.HasSlot(plugin_id)) {
    const script::CompileResult compiled = host.runtime.LoadOrReplace(
        plugin_id, source, installed.granted_services);
    if (!compiled.ok) {
      // Compile error: old version keeps running (shadow swap).
      *error = "脚本编译失败 " +
               (compiled.errors.empty() ? std::string("?")
                                        : compiled.errors[0]) +
               "（旧版继续运行）";
      return false;
    }
    host.source_stamp[plugin_id] = stamp;
    ProbeLog("script_plugin loaded id=" + plugin_id +
             (dev_mode ? " dev=1" : " dev=0"));
  }
  return true;
}

// Native dynamic completion invoker (PluginKit phase 2): op
// "completion" as a managed PluginKit call within the query
// deadline (300ms), awaited on the application task scope --
// TaskScope has no sync pump and blocking the UI thread would
// deadlock the host-service callbacks, so completion is async
// end to end (provider co_awaits QueryAllAsync). complete.context
// answers the live query during the call; diagnostics are dropped
// and write/editor ops refuse by name, mirroring the script
// tier's typing-path discipline. Any failure is a named outcome
// error -- the source abstains and static/builtin completion
// still shows.
void InvokeNativeCompletion(
    const DynamicPluginSnapshot& snapshot,
    const plugin::CompletionQuery& query,
    std::function<void(plugin::DynamicCompletionOutcome)> deliver) {
  const int deadline_ms = query.deadline_ms > 0
                              ? query.deadline_ms
                              : plugin::kNativeCompletionDeadlineMs;
  {
    std::lock_guard<std::mutex> lock(snapshot.native_state->mutex);
    if (snapshot.native_state->verified_digest !=
        snapshot.payload_digest) {
      plugin::PluginManager manager(snapshot.storage_root);
      std::string error;
      if (!snapshot.kit_sourced &&
          !manager.VerifyActivation(snapshot.plugin_id, &error)) {
        plugin::DynamicCompletionOutcome outcome;
        outcome.error = error;
        deliver(std::move(outcome));
        return;
      }
      snapshot.native_state->verified_digest = snapshot.payload_digest;
    }
  }
  plugin::Json params = plugin::Json::Object();
  params.Set("class_name", plugin::Json::String(snapshot.class_name));
  params.Set("prefix", plugin::Json::String(query.prefix));
  params.Set("file_path", plugin::Json::String(query.file_path));
  params.Set("language_id", plugin::Json::String(query.language_id));
  params.Set("line", plugin::Json::Int(query.line));
  params.Set("column", plugin::Json::Int(query.column));
  params.Set("settings", snapshot.settings);
  // Handler captures snapshot/query by value: it is invoked on
  // the application task scope during the call, after this
  // function returns.
  plugin::NativeHostCallHandler handler =
      [snapshot, query](const std::string& op, const plugin::Json&,
                        plugin::Json* result,
                        std::string* host_error) -> bool {
    *result = plugin::Json::Object();
    const std::string refusal = plugin::CheckNativeHostCallGrant(
        op, snapshot.granted_services);
    if (!refusal.empty()) {
      *host_error = refusal;
      return false;
    }
    if (op == "complete.context") {
      result->Set("prefix", plugin::Json::String(query.prefix));
      result->Set("file_path", plugin::Json::String(query.file_path));
      result->Set("language_id",
                  plugin::Json::String(query.language_id));
      result->Set("line", plugin::Json::Int(query.line));
      result->Set("column", plugin::Json::Int(query.column));
      result->Set("class_name",
                  plugin::Json::String(snapshot.class_name));
      ProbeLog("native_host_call ok=1 op=complete.context id=" +
               snapshot.plugin_id);
      return true;
    }
    if (op == "diagnostics.report" || op == "diagnostics.notify" ||
        op == "progress.report") {
      return true;  // dropped on the typing path, as script tier
    }
    *host_error = "补全回调中不可用：" + op;
    return false;
  };
  try {
    UseApplicationTaskScope().Launch(
        [snapshot, params, deadline_ms, handler, deliver]()
            -> Task<void> {
          const auto started = std::chrono::steady_clock::now();
          const plugin::NativeCallResult called =
              co_await tiehuxer::pluginkit_host::CallFamily(
                  snapshot.data_dir,
                  tiehuxer::pluginkit_host::Family::Language,
                  snapshot.plugin_id, "completion", params,
                  deadline_ms, handler);
          const long long elapsed_ms =
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now() - started)
                  .count();
          ProbeLog("native_completion invoke id=" +
                   snapshot.plugin_id +
                   " ok=" + (called.ok ? "1" : "0") +
                   " elapsed_ms=" + std::to_string(elapsed_ms));
          plugin::DynamicCompletionOutcome outcome;
          if (!called.ok) {
            outcome.error = called.error;
            deliver(std::move(outcome));
            co_return;
          }
          std::vector<plugin::NativeCompletionCandidate> candidates;
          const std::string parse_error =
              plugin::ParseNativeCompletionResult(called.result,
                                                  &candidates);
          if (!parse_error.empty()) {
            outcome.error = parse_error;
            deliver(std::move(outcome));
            co_return;
          }
          for (std::size_t i = 0; i < candidates.size(); ++i) {
            plugin::CompletionItem item;
            item.label = candidates[i].label;
            item.detail = candidates[i].detail;
            item.insert_text = candidates[i].insert_text.empty()
                                   ? candidates[i].label
                                   : candidates[i].insert_text;
            item.kind = candidates[i].kind.empty() ? "snippet"
                                                   : candidates[i].kind;
            item.source_plugin_id = snapshot.plugin_id;
            // After builtin table and static symbols (10000+),
            // same band as script dynamic completion.
            item.sort_order = 20000 + static_cast<int>(i);
            outcome.items.push_back(std::move(item));
          }
          outcome.ok = true;
          deliver(std::move(outcome));
        });
  } catch (const std::exception& e) {
    plugin::DynamicCompletionOutcome outcome;
    outcome.error = std::string("原生补全不可用：") + e.what();
    deliver(std::move(outcome));
  }
}

// Dynamic completion invoker (SDK v3): runs the entry class's
// 补全 method (fallback 提供补全） with the query deadline and the
// typing-path step budget; 补全.添加候选 collects items. Any
// failure is a named outcome error -- the source abstains and
// static/builtin completion still shows. Diagnostics and editor
// writes are not available in this callback (dropped/refused by
// name); settings read the registry-build snapshot.
plugin::DynamicCompletionOutcome InvokeDynamicCompletion(
    const std::weak_ptr<ScriptHostState>& host_weak,
    const DynamicPluginSnapshot& snapshot,
    const plugin::CompletionQuery& query) {
  namespace script = plugin::script;
  plugin::DynamicCompletionOutcome outcome;
  const std::shared_ptr<ScriptHostState> host = host_weak.lock();
  if (!host) {
    outcome.error = "宿主已退出";
    return outcome;
  }
  // Bounded lock wait: a menu action holding the sandbox must
  // not stall the typing path past the query deadline.
  std::unique_lock<std::timed_mutex> lock(host->mutex,
                                          std::defer_lock);
  if (!lock.try_lock_for(std::chrono::milliseconds(
          query.deadline_ms > 0 ? query.deadline_ms : 300))) {
    outcome.error = "沙箱忙（菜单动作执行中）";
    return outcome;
  }
  plugin::InstalledPlugin installed;
  installed.manifest.id = snapshot.plugin_id;
  installed.manifest.main = snapshot.main;
  installed.manifest.tier = plugin::Tier::Script;
  installed.payload_digest = snapshot.payload_digest;
  installed.granted_services = snapshot.granted_services;
  installed.enabled = true;
  std::string error;
  if (!EnsureScriptLoaded(*host, snapshot.storage_root, installed,
                          /*verify_always=*/false, &error)) {
    outcome.error = error;
    return outcome;
  }
  const auto program = host->runtime.Snapshot(snapshot.plugin_id);
  std::string method;
  for (const char* candidate : {"补全", "提供补全"}) {
    if (program && program->FindMethod(snapshot.class_name, candidate)) {
      method = candidate;
      break;
    }
  }
  if (method.empty()) {
    outcome.error = "入口类「" + snapshot.class_name +
                    "」没有 补全 方法";
    return outcome;
  }
  std::vector<plugin::CompletionItem> collected;
  script::HostCallHandler handler =
      [&](int fn_id, const std::vector<script::Value>& args,
          script::Value* result, std::string* host_error) -> bool {
    *result = script::Value::Int(0);
    switch (fn_id) {
      case 1: case 2: case 3: case 14:
      case 18: case 19: case 20:
        return true;  // diagnostics dropped on the typing path
      case 4: case 5: case 6: {
        const plugin::Json* value = snapshot.settings.Find(args[0].text);
        if (!value) {
          *host_error = "设置不存在：" + args[0].text;
          return false;
        }
        if (fn_id == 4)
          *result = script::Value::Text(
              value->type == plugin::Json::Type::String
                  ? value->str
                  : std::to_string(value->integer));
        else if (fn_id == 5)
          *result = script::Value::Int(value->integer);
        else
          *result = script::Value::Logic(value->boolean);
        return true;
      }
      case 24:  // 补全.取前缀
        *result = script::Value::Text(query.prefix);
        return true;
      case 27:  // 补全.取文件路径
        *result = script::Value::Text(query.file_path);
        return true;
      case 25: {  // 补全.添加候选（标签，详情[,插入文本[,种类]]）
        if (collected.size() >= plugin::kMaxCompletionItemsPerSource) {
          return true;  // over the per-source cap: drop silently
        }
        plugin::CompletionItem item;
        item.label = args[0].Describe();
        item.detail = args.size() > 1 ? args[1].Describe() : "";
        item.insert_text =
            args.size() > 2 && !args[2].Describe().empty()
                ? args[2].Describe()
                : item.label;
        item.kind = args.size() > 3 && !args[3].Describe().empty()
                        ? args[3].Describe()
                        : "snippet";
        item.source_plugin_id = snapshot.plugin_id;
        // After builtin table and static symbols (10000+).
        item.sort_order = 20000 + static_cast<int>(collected.size());
        if (!item.label.empty()) collected.push_back(std::move(item));
        return true;
      }
      case 26:  // 宿主.取动作标识
        *result = script::Value::Text(snapshot.plugin_id + "/completion");
        return true;
      case 7: case 8:  // editor snapshot not on the typing path
        *result = script::Value::Text("");
        return true;
      default:
        *host_error = "补全回调中不可用：宿主调用编号 " +
                      std::to_string(fn_id);
        return false;
    }
  };
  const script::InvokeResult invoked = host->runtime.Invoke(
      snapshot.plugin_id, snapshot.class_name, method, {}, handler,
      plugin::kDynamicCompletionStepLimit,
      query.deadline_ms > 0 ? query.deadline_ms : 300);
  ProbeLog("dynamic_completion invoke id=" + snapshot.plugin_id +
           " ok=" + (invoked.ok ? "1" : "0") +
           " fault=" + script::FaultName(invoked.fault) +
           " steps=" + std::to_string(invoked.steps) +
           " items=" + std::to_string(collected.size()));
  if (!invoked.ok) {
    outcome.error = std::string(script::FaultName(invoked.fault)) +
                    "：" + invoked.message;
    return outcome;
  }
  outcome.ok = true;
  outcome.items = std::move(collected);
  return outcome;
}

// Tap-time context snapshot for a menu contribution: selection +
// document version (replace-effect validation), file extension
// and project type (when filtering already happened at render;
// the plugin can still read them back via host calls).
plugin::MenuActionContext CaptureMenuContext(
    Model& m, const plugin::UiContribution& item) {
  plugin::MenuActionContext context;
  context.qualified_id = item.QualifiedId();
  context.placement = item.placement;
  context.project_type =
      m.current_project.path.empty() ? "" : CurrentProjectType(m);
  const core::EditorTab* tab = m.tabs.active();
  const std::string active = tab ? tab->path : std::string{};
  const std::size_t dot = active.find_last_of('.');
  if (dot != std::string::npos) {
    context.file_extension = active.substr(dot);
  }
  context.selected_text = m.editor_controller.GetSelectedText();
  context.has_selection = !context.selected_text.empty();
  if (tab) {
    const auto it = m.documents.find(tab->path);
    if (it != m.documents.end()) {
      context.document_version = plugin::DocumentVersionToken(
          it->second.GetText(), context.selected_text);
    }
  }
  return context;
}


// Native menu action (PluginKit phase 2): verify approval
// bytes, then op "menu_action" as a managed PluginKit call
// (deadline 5s) awaited on the application task scope; the UI
// thread never blocks. During the call the plugin may invoke
// the seven-service vocabulary; each op is checked against the
// approval's granted subset and landed with the script tier's
// discipline (replace = document-version check, delete = host
// confirmation queue, workspace write = safe path + atomic
// rename). Result {"message"} becomes the notification and
// result.effects[] land the same way. Failures are named; crash
// isolation is PluginKit's shared-slot worker contract (a crash
// also reports WorkerExited for slot-mates, approval card says
// so). Authorization is UX/misuse protection only -- native
// code can bypass it (same UID), as the approval card states.
// Frame locals (context/notified/delete_effects, handler and
// land_effect captures) live across the co_await; host-service
// callbacks run on the same application scope.
Task<void> RunNativePluginActionTask(
    ModelPtr model, plugin::InstalledPlugin installed,
    std::string class_name, std::string title,
    plugin::MenuActionContext context,
    std::function<void()> bump) {
  Model& m = *model;
  const std::string plugin_id = installed.manifest.id;
  std::string error;
  if (!VerifyPluginActivation(m, installed, &error)) {
    m.notification = title + "：" + error;
    ProbeLog("native_plugin verify_fail id=" + plugin_id);
    bump();
    co_return;
  }
  plugin::Json params = plugin::Json::Object();
  params.Set("qualified_id", plugin::Json::String(context.qualified_id));
  params.Set("class_name", plugin::Json::String(class_name));
  params.Set("project_type", plugin::Json::String(context.project_type));
  params.Set("file_extension",
             plugin::Json::String(context.file_extension));
  params.Set("selected_text",
             plugin::Json::String(context.selected_text));
  params.Set("target_rel_path",
             plugin::Json::String(context.target_rel_path));
  params.Set("target_kind", plugin::Json::String(context.target_kind));
  const plugin::Json settings = EffectivePluginSettings(m, installed);
  params.Set("settings", settings);

  bool notified = false;
  std::vector<std::string> delete_effects;  // planned abs targets
  auto json_string = [](const plugin::Json& params, const char* key) {
    const plugin::Json* value = params.Find(key);
    return value && value->IsString() ? value->str : std::string{};
  };
  // Shared effect landing for host_call ops and result.effects[].
  std::function<std::string(const plugin::NativeEffect&)> land_effect =
      [&](const plugin::NativeEffect& effect) -> std::string {
    if (effect.type == "notify") {
      m.notification = effect.text;
      notified = true;
      return {};
    }
    if (effect.type == "replace_selection") {
      const core::EditorTab* tab = m.tabs.active();
      if (tab && core::IsTieLibPath(m.current_project.path, tab->path)) {
        return "绳包只读，不能替换选中文本";
      }
      std::string current_text;
      if (tab) {
        const auto it = m.documents.find(tab->path);
        if (it != m.documents.end()) current_text = it->second.GetText();
      }
      const std::string refusal = plugin::ValidateReplaceSelection(
          context, current_text, m.editor_controller.GetSelectedText());
      if (!refusal.empty()) return refusal;
      m.editor_controller.InsertText(effect.text);
      if (tab) {  // re-snapshot for a second replace in this call
        const auto it = m.documents.find(tab->path);
        if (it != m.documents.end()) {
          context.selected_text = m.editor_controller.GetSelectedText();
          context.document_version = plugin::DocumentVersionToken(
              it->second.GetText(), context.selected_text);
        }
      }
      return {};
    }
    if (effect.type == "request_delete") {
      std::string abs_target;
      const std::string refusal = plugin::PlanDeleteEffect(
          m.current_project.path, effect.path, &abs_target);
      if (!refusal.empty()) return refusal;
      delete_effects.push_back(abs_target);
      return {};
    }
    if (effect.type == "write_text") {
      if (m.current_project.path.empty() ||
          !plugin::IsSafeWorkspaceRelPath(effect.path)) {
        return "工作区路径不合法（限工程目录内相对路径）：" +
               effect.path;
      }
      const std::string path = m.current_project.path + "/" + effect.path;
      std::error_code ec;
      std::filesystem::create_directories(
          std::filesystem::path(path).parent_path(), ec);
      const std::string tmp = path + ".tmp-plugin";
      {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << effect.content;
        if (!out) return "写入失败：" + effect.path;
      }
      std::filesystem::rename(tmp, path, ec);
      if (ec) return "写入失败：" + effect.path;
      return {};
    }
    return "未知原生 effect 类型：" + effect.type;
  };

  plugin::NativeHostCallHandler handler =
      [&](const std::string& op, const plugin::Json& host_params,
          plugin::Json* result, std::string* host_error) -> bool {
    *result = plugin::Json::Object();
    const std::string refusal = plugin::CheckNativeHostCallGrant(
        op, installed.granted_services);
    if (!refusal.empty()) {
      ProbeLog("native_host_call refused op=" + op + " id=" + plugin_id);
      *host_error = refusal;
      return false;
    }
    auto fail = [&](const std::string& message) {
      ProbeLog("native_host_call fail op=" + op + " id=" + plugin_id);
      *host_error = message;
      return false;
    };
    bool ok = true;
    if (op == "diagnostics.report" || op == "diagnostics.notify") {
      const std::string message = json_string(host_params, "message");
      if (message.empty()) return fail(op + " 缺 message");
      core::LogSeverity severity = core::LogSeverity::Info;
      const std::string level = json_string(host_params, "level");
      if (!level.empty() &&
          !core::ParseLogSeverity(level, &severity)) {
        return fail("未知诊断级别：" + level +
                    "（信息/警告/错误/成功/调试/提示）");
      }
      const plugin::Json* line = host_params.Find("line");
      const plugin::Json* column = host_params.Find("column");
      core::LogEvent event = core::MakePluginLogEvent(
          severity, plugin_id, message,
          json_string(host_params, "file"),
          line && line->IsInt() ? static_cast<int>(line->integer) : 0,
          column && column->IsInt()
              ? static_cast<int>(column->integer)
              : 0,
          json_string(host_params, "url"));
      m.app_log += event.raw + "\n";
      m.plugin_log_events.push_back(std::move(event));
      if (m.plugin_log_events.size() > 5000) {
        m.plugin_log_events.erase(m.plugin_log_events.begin());
      }
      if (op == "diagnostics.notify") {
        m.notification = message;
        notified = true;
      }
    } else if (op == "progress.report") {
      const std::string message = json_string(host_params, "message");
      const plugin::Json* percent = host_params.Find("percent");
      std::string text = message;
      if (percent && percent->IsInt()) {
        const long long clamped =
            percent->integer < 0 ? 0
                                 : percent->integer > 100
                                       ? 100
                                       : percent->integer;
        text = (text.empty() ? title : text) + "（" +
               std::to_string(clamped) + "%）";
      }
      if (text.empty()) return fail("progress.report 缺 message/percent");
      m.status = text;
      result->Set("shown", plugin::Json::Bool(true));
    } else if (op == "workspace.read_text") {
      const std::string rel = json_string(host_params, "path");
      if (m.current_project.path.empty() ||
          !plugin::IsSafeWorkspaceRelPath(rel)) {
        return fail("工作区路径不合法（限工程目录内相对路径）：" + rel);
      }
      std::string content;
      if (!Store(m).ReadFile(m.current_project.path + "/" + rel,
                             &content)) {
        return fail("读取失败：" + rel);
      }
      const bool truncated = content.size() > 16 * 1024;
      if (truncated) content.resize(16 * 1024);
      result->Set("content", plugin::Json::String(content));
      result->Set("truncated", plugin::Json::Bool(truncated));
    } else if (op == "workspace.write_text" ||
               op == "workspace.request_delete" ||
               op == "editor.replace_selection") {
      plugin::NativeEffect effect;
      effect.type = op == "workspace.write_text"    ? "write_text"
                    : op == "workspace.request_delete"
                        ? "request_delete"
                        : "replace_selection";
      effect.path = json_string(host_params, "path");
      effect.content = json_string(host_params, "content");
      effect.text = json_string(host_params, "text");
      const std::string landed = land_effect(effect);
      if (!landed.empty()) return fail(landed);
      result->Set("queued", plugin::Json::Bool(
                                effect.type == "request_delete"));
    } else if (op == "workspace.target") {
      result->Set("path",
                  plugin::Json::String(context.target_rel_path));
      result->Set("kind", plugin::Json::String(context.target_kind));
    } else if (op == "complete.context") {
      return fail("补全上下文只能在补全回调中使用（菜单动作无补全查询）");
    } else if (op == "editor.selected_text") {
      result->Set("text", plugin::Json::String(
                              m.editor_controller.GetSelectedText()));
    } else if (op == "editor.document_text") {
      std::string text;
      const core::EditorTab* tab = m.tabs.active();
      if (tab) {
        const auto it = m.documents.find(tab->path);
        if (it != m.documents.end()) text = it->second.GetText();
        result->Set("path", plugin::Json::String(tab->path));
      }
      const bool truncated = text.size() > 16 * 1024;
      if (truncated) text.resize(16 * 1024);
      result->Set("text", plugin::Json::String(text));
      result->Set("truncated", plugin::Json::Bool(truncated));
    } else if (op == "designer.snapshot") {
      const bool loaded = m.designer && m.designer->loaded;
      result->Set("loaded", plugin::Json::Bool(loaded));
      if (loaded) {
        result->Set("file_name",
                    plugin::Json::String(m.designer->file_name));
        result->Set("class_name",
                    plugin::Json::String(m.designer->doc.class_name()));
        result->Set("node_count", plugin::Json::Int(static_cast<long long>(
                                      m.designer->doc.nodes().size())));
        result->Set("selected_id",
                    plugin::Json::String(m.designer->selected_id));
      }
    } else if (op == "project.info") {
      result->Set("name", plugin::Json::String(m.current_project.name));
      result->Set("type", plugin::Json::String(context.project_type));
      result->Set("path", plugin::Json::String(m.current_project.path));
    } else if (op == "project.settings") {
      result->Set("settings", settings);
    } else {
      return fail("宿主未实现服务调用：" + op);
    }
    if (ok) {
      ProbeLog("native_host_call ok=1 op=" + op + " id=" + plugin_id);
    }
    return ok;
  };

  const plugin::NativeCallResult called =
      co_await tiehuxer::pluginkit_host::CallFamily(
          m.data_dir, tiehuxer::pluginkit_host::Family::MenuAction,
          plugin_id, "menu_action", params,
          plugin::kDefaultDeadlineMs, handler);
  ProbeLog("native_plugin invoke id=" + plugin_id +
           " ok=" + (called.ok ? "1" : "0"));
  if (!called.ok) {
    m.notification = title + "：" + called.error;
    m.app_log += "[原生插件错误] " + plugin_id + " " + called.error +
                 "\n";
    bump();
    co_return;  // queued delete effects of a failed call do not land
  }
  std::vector<plugin::NativeEffect> effects;
  const std::string effects_error =
      plugin::ParseNativeEffects(called.result, &effects);
  if (!effects_error.empty()) {
    m.notification = title + "：" + effects_error;
    ProbeLog("native_effect parse_fail id=" + plugin_id);
    bump();
    co_return;
  }
  for (const plugin::NativeEffect& effect : effects) {
    const std::string landed = land_effect(effect);
    ProbeLog("native_effect type=" + effect.type +
             (landed.empty() ? " ok=1" : " refused") + " id=" + plugin_id);
    if (!landed.empty()) {
      m.notification = title + "：" + landed;
      bump();
      co_return;
    }
  }
  if (!delete_effects.empty()) {
    // Same host confirmation queue as script delete effects.
    m.pending_plugin_deletes.insert(m.pending_plugin_deletes.end(),
                                    delete_effects.begin(),
                                    delete_effects.end());
    if (m.confirm_action.empty()) {
      m.confirm_action = "delete_entry";
      m.confirm_target = m.pending_plugin_deletes.front();
      m.pending_plugin_deletes.erase(m.pending_plugin_deletes.begin());
      m.confirm_error.clear();
      m.tree_dialog_return_drawer =
          context.placement == plugin::UiPlacement::FileTreeContext;
      if (m.tree_dialog_return_drawer) m.drawer_open = false;
    }
    ProbeLog("plugin_delete_effect queued=" +
             std::to_string(delete_effects.size()) +
             " id=" + plugin_id + " native=1");
    bump();
    co_return;
  }
  const plugin::Json* message = called.result.Find("message");
  if (message && message->IsString() && !message->str.empty()) {
    m.notification = message->str;
  } else if (!notified) {
    m.notification = title + "：完成";
  }
  bump();
}

void RunNativePluginAction(ModelPtr model,
                           const plugin::InstalledPlugin& installed,
                           const std::string& class_name,
                           const std::string& title,
                           plugin::MenuActionContext context,
                           std::function<void()> bump) {
  try {
    UseApplicationTaskScope().Launch(
        [model, installed, class_name, title, context, bump]()
            -> Task<void> {
          co_await RunNativePluginActionTask(model, installed,
                                             class_name, title,
                                             context, bump);
        });
  } catch (const std::exception& e) {
    model->notification =
        title + "：原生插件不可用：" + e.what();
    bump();
  }
}

std::string ShellQuote(const std::string& value);

// ---- SDK v7 build tasks （方案 A 构建任务扩展点） ----
// Declared project.buildTask tasks from enabled native plugins run
// serially at the two real anchors around the single aster
// invocation: 准备工程（保存/物化）-> before_compile tasks ->
// 编译打包（aster 一次调用）-> after_package tasks -> 安装/预览/
// 终端执行. Planning (depends_on topo, cycle/unknown/cross-anchor
// and workspace+progress grant refusals) is pure core
// (plugin_build_task); this layer collects refs, verifies
// activation, dispatches op "build_task" as a managed PluginKit
// call with the compiler-fixed params, confines writes to
// declared outputs, and lands result effects under the same
// guard. Failure stops the chain by name (warn_only excepted);
// 取消构建 cancels the build Task, retiring the running task's
// worker exchange.
struct BuildTaskPluginRuntime {
  plugin::Json settings = plugin::Json::Object();
};
struct BuildTaskPlan {
  // Ordered tasks per anchor (plugin::BuildTaskAnchors order).
  std::map<std::string, std::vector<plugin::BuildTaskRef>> by_anchor;
  std::map<std::string, BuildTaskPluginRuntime> runtimes;
  std::string data_dir;  // PluginKit profile root for CallFamily
  const std::vector<plugin::BuildTaskRef>& At(
      const std::string& anchor) const {
    static const std::vector<plugin::BuildTaskRef> kEmpty;
    const auto it = by_anchor.find(anchor);
    return it == by_anchor.end() ? kEmpty : it->second;
  }
  bool empty() const {
    for (const auto& [anchor, tasks] : by_anchor) {
      if (!tasks.empty()) return false;
    }
    return true;
  }
  // Fine anchors with tasks, pipeline order (--stage-hooks list).
  std::vector<std::string> FineAnchors() const {
    std::vector<std::string> out;
    for (const std::string& anchor : plugin::BuildTaskAnchors()) {
      if (plugin::IsFineBuildTaskAnchor(anchor) &&
          !At(anchor).empty()) {
        out.push_back(anchor);
      }
    }
    return out;
  }
};

// Collects + plans every anchor on the UI thread before the build
// starts. Returns "" on success (plan may be empty), else a named
// refusal the caller shows instead of starting the build. Fine
// anchors need the aster APK pipeline: on a non-APK target they
// refuse by name here, never silently skip.
std::string PrepareBuildTaskPlan(Model& m, BuildTaskPlan* plan,
                                 bool is_apk_target) {
  std::vector<plugin::BuildTaskRef> refs;
  std::map<std::string, plugin::InstalledPlugin> owners;
  for (const plugin::InstalledPlugin& entry :
       EffectiveInstalledPlugins(m)) {
    for (const plugin::ExtensionDecl& decl : entry.manifest.extensions) {
      if (decl.point != "project.buildTask" || !decl.has_build_task) {
        continue;
      }
      plugin::BuildTaskRef ref;
      ref.plugin_id = entry.manifest.id;
      ref.class_name = decl.class_name;
      ref.decl = decl.build_task;
      ref.native_tier = entry.manifest.tier == plugin::Tier::Native;
      ref.enabled = entry.enabled;
      ref.granted_services = entry.granted_services;
      refs.push_back(ref);
      owners[entry.manifest.id] = entry;
    }
  }
  if (refs.empty()) return "";
  for (const std::string& anchor : plugin::BuildTaskAnchors()) {
    std::vector<plugin::BuildTaskRef> ordered;
    const std::string refusal =
        plugin::PlanBuildTasks(refs, anchor, &ordered);
    if (!refusal.empty()) return refusal;
    if (!ordered.empty()) plan->by_anchor[anchor] = std::move(ordered);
  }
  if (plan->empty()) return "";
  if (!is_apk_target) {
    for (const std::string& anchor : plan->FineAnchors()) {
      const auto& task = plan->At(anchor).front();
      return "构建任务「" + task.decl.title + "」（" +
             task.QualifiedId() + "）锚点 " + anchor +
             " 是 aster APK 管线细锚点，本次构建目标不是 APK"
             "（Linux/网页管线无此阶段），构建具名拒绝";
    }
  }
  plan->data_dir = m.data_dir;
  std::set<std::string> needed;
  for (const auto& [anchor, tasks] : plan->by_anchor) {
    for (const auto& task : tasks) needed.insert(task.plugin_id);
  }
  for (const std::string& plugin_id : needed) {
    std::string error;
    if (!VerifyPluginActivation(m, owners[plugin_id], &error)) {
      return "构建任务插件「" + plugin_id + "」激活校验失败：" + error;
    }
    BuildTaskPluginRuntime runtime;
    runtime.settings = EffectivePluginSettings(m, owners[plugin_id]);
    plan->runtimes[plugin_id] = runtime;
  }
  return "";
}

struct BuildTaskRunContext {
  std::string project_name;
  std::string project_type;
  std::string project_path;
  std::string package_name;
  std::string config_id;
  std::string config_title;
  bool release = false;
  std::shared_ptr<BuildCancelState> cancel;
};

// Runs one anchor's ordered tasks serially, awaiting each
// managed PluginKit call on the application task scope (the
// aster compile itself still runs on a worker between anchors).
// Returns "" when the chain may continue, else the named
// failure that stops the build (task title + reason).
Task<std::string> RunBuildTaskAnchor(
    const BuildTaskPlan& plan,
    const std::vector<plugin::BuildTaskRef>& tasks,
    const BuildTaskRunContext& context,
    const std::function<void(const std::string&)>& on_log,
    const plugin::Json& stage_context = plugin::Json::Object()) {
  auto json_string = [](const plugin::Json& obj, const char* key) {
    const plugin::Json* value = obj.Find(key);
    return value && value->IsString() ? value->str : std::string{};
  };
  for (const plugin::BuildTaskRef& task : tasks) {
    {
      std::lock_guard<std::mutex> lock(context.cancel->mutex);
      if (context.cancel->cancelled) {
        co_return "构建已取消（任务「" + task.decl.title + "」未执行）";
      }
    }
    const std::string inputs_hash =
        plugin::BuildTaskInputsHash(context.project_path, task.decl);
    if (plugin::BuildTaskShouldSkip(context.project_path, task,
                                    inputs_hash)) {
      on_log(plugin::BuildTaskLogLine(context.project_name, task.decl,
                                      /*skipped=*/true, 0));
      ProbeLog("build_task skip id=" + task.QualifiedId() +
               " anchor=" + task.decl.anchor);
      continue;
    }
    const BuildTaskPluginRuntime& runtime =
        plan.runtimes.at(task.plugin_id);
    plugin::Json params = plugin::Json::Object();
    params.Set("task_id", plugin::Json::String(task.decl.id));
    params.Set("class_name", plugin::Json::String(task.class_name));
    params.Set("title", plugin::Json::String(task.decl.title));
    params.Set("anchor", plugin::Json::String(task.decl.anchor));
    params.Set("config_id", plugin::Json::String(context.config_id));
    params.Set("config_title",
               plugin::Json::String(context.config_title));
    params.Set("release", plugin::Json::Bool(context.release));
    plugin::Json project = plugin::Json::Object();
    project.Set("name", plugin::Json::String(context.project_name));
    project.Set("type", plugin::Json::String(context.project_type));
    project.Set("path", plugin::Json::String(context.project_path));
    project.Set("package_name",
                plugin::Json::String(context.package_name));
    params.Set("project", project);
    plugin::Json inputs = plugin::Json::Array();
    for (const std::string& input : task.decl.inputs) {
      inputs.array.push_back(plugin::Json::String(input));
    }
    params.Set("inputs", inputs);
    plugin::Json outputs = plugin::Json::Array();
    for (const std::string& output : task.decl.outputs) {
      outputs.array.push_back(plugin::Json::String(output));
    }
    params.Set("outputs", outputs);
    params.Set("settings", runtime.settings);
    if (stage_context.IsObject() &&
        !stage_context.object.empty()) {
      params.Set("stage", stage_context);
    }

    const std::vector<std::string> granted = task.granted_services;
    const std::string project_path = context.project_path;
    plugin::NativeHostCallHandler handler =
        [&](const std::string& op, const plugin::Json& host_params,
            plugin::Json* result, std::string* host_error) -> bool {
      *result = plugin::Json::Object();
      const std::string refusal =
          plugin::CheckNativeHostCallGrant(op, granted);
      if (!refusal.empty()) {
        *host_error = refusal;
        return false;
      }
      if (op == "diagnostics.report" || op == "diagnostics.notify") {
        const std::string message = json_string(host_params, "message");
        if (message.empty()) {
          *host_error = op + " 缺 message";
          return false;
        }
        const std::string level = json_string(host_params, "level");
        on_log("[" + (level.empty() ? "信息" : level) + "] " + message);
        return true;
      }
      if (op == "progress.report") {
        const std::string message = json_string(host_params, "message");
        const plugin::Json* percent = host_params.Find("percent");
        std::string text = message;
        if (percent && percent->IsInt()) {
          const long long clamped =
              percent->integer < 0 ? 0
                                   : percent->integer > 100
                                         ? 100
                                         : percent->integer;
          text = (text.empty() ? task.decl.title : text) + "（" +
                 std::to_string(clamped) + "%）";
        }
        if (text.empty()) {
          *host_error = "progress.report 缺 message/percent";
          return false;
        }
        on_log(text);
        result->Set("shown", plugin::Json::Bool(true));
        return true;
      }
      if (op == "workspace.read_text") {
        const std::string rel = json_string(host_params, "path");
        if (!plugin::IsSafeWorkspaceRelPath(rel)) {
          *host_error = "工作区路径不合法（限工程目录内相对路径）：" + rel;
          return false;
        }
        std::ifstream in(project_path + "/" + rel, std::ios::binary);
        if (!in) {
          *host_error = "读取失败：" + rel;
          return false;
        }
        std::ostringstream body;
        body << in.rdbuf();
        std::string content = body.str();
        const bool truncated = content.size() > 16 * 1024;
        if (truncated) content.resize(16 * 1024);
        result->Set("content", plugin::Json::String(content));
        result->Set("truncated", plugin::Json::Bool(truncated));
        return true;
      }
      if (op == "workspace.write_text" ||
          op == "workspace.request_delete") {
        const std::string rel = json_string(host_params, "path");
        if (!plugin::IsSafeWorkspaceRelPath(rel) ||
            !plugin::IsBuildTaskOutputAllowed(task.decl, rel)) {
          *host_error = "构建任务「" + task.decl.title +
                        "」越界写拒绝：" + rel +
                        "（写文件限清单声明 outputs）";
          ProbeLog("build_task write_refused id=" +
                   task.QualifiedId() + " path=" + rel);
          return false;
        }
        const std::string path = project_path + "/" + rel;
        std::error_code fec;
        if (op == "workspace.request_delete") {
          std::filesystem::remove(path, fec);
          result->Set("queued", plugin::Json::Bool(false));
          return true;
        }
        std::filesystem::create_directories(
            std::filesystem::path(path).parent_path(), fec);
        const std::string tmp = path + ".tmp-plugin";
        {
          std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
          out << json_string(host_params, "content");
          if (!out) {
            *host_error = "写入失败：" + rel;
            return false;
          }
        }
        std::filesystem::rename(tmp, path, fec);
        if (fec) {
          *host_error = "写入失败：" + rel;
          return false;
        }
        return true;
      }
      if (op == "workspace.target") {
        result->Set("path", plugin::Json::String(""));
        result->Set("kind", plugin::Json::String(""));
        return true;
      }
      if (op == "project.info") {
        const plugin::Json* proj = params.Find("project");
        if (proj) *result = *proj;
        return true;
      }
      if (op == "project.settings") {
        result->Set("settings", runtime.settings);
        return true;
      }
      *host_error = "构建任务回调中不可用：" + op;
      return false;
    };

    {
      std::lock_guard<std::mutex> lock(context.cancel->mutex);
      context.cancel->running_plugin = task.plugin_id;
    }
    const auto started = std::chrono::steady_clock::now();
    const plugin::NativeCallResult called =
        co_await tiehuxer::pluginkit_host::CallFamily(
            plan.data_dir,
            tiehuxer::pluginkit_host::Family::BuildTask,
            task.plugin_id, "build_task", params,
            plugin::kNativeBuildTaskDeadlineMs, handler);
    const long long elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started)
            .count();
    bool cancelled = false;
    {
      std::lock_guard<std::mutex> lock(context.cancel->mutex);
      cancelled = context.cancel->cancelled;
      context.cancel->running_plugin.clear();
    }
    on_log(plugin::BuildTaskLogLine(context.project_name, task.decl,
                                    /*skipped=*/false, elapsed_ms));
    plugin::NativeToolchainResult built;
    std::string failure;
    if (cancelled) {
      failure = "构建已取消（任务「" + task.decl.title +
                "」已 interrupt）";
    } else if (!called.ok) {
      failure = called.error;
    } else {
      failure = plugin::ParseNativeToolchainResult(called.result, &built);
      if (failure.empty() && !built.ok) {
        failure = built.message.empty() ? "构建任务报告失败"
                                        : built.message;
      }
    }
    for (const std::string& line : built.log_lines) on_log(line);
    for (const plugin::NativeToolchainDiagnostic& diag :
         built.diagnostics) {
      on_log("[" + (diag.severity.empty() ? "信息" : diag.severity) +
             "] " + diag.message +
             (diag.file.empty()
                  ? ""
                  : "（" + diag.file + ":" +
                        std::to_string(diag.line) + "）"));
    }
    if (failure.empty() && called.ok) {
      // Result effects land under the same outputs guard.
      std::vector<plugin::NativeEffect> effects;
      const std::string effects_error =
          plugin::ParseNativeEffects(called.result, &effects);
      if (!effects_error.empty()) {
        failure = effects_error;
      }
      for (const plugin::NativeEffect& effect : effects) {
        if (!failure.empty()) break;
        if (effect.type == "notify") {
          on_log(effect.text);
        } else if (effect.type == "write_text" ||
                   effect.type == "request_delete") {
          if (!plugin::IsSafeWorkspaceRelPath(effect.path) ||
              !plugin::IsBuildTaskOutputAllowed(task.decl,
                                                effect.path)) {
            failure = "构建任务「" + task.decl.title +
                      "」越界写拒绝（effects）：" + effect.path +
                      "（写文件限清单声明 outputs）";
            break;
          }
          const std::string path =
              context.project_path + "/" + effect.path;
          std::error_code fec;
          if (effect.type == "request_delete") {
            std::filesystem::remove(path, fec);
          } else {
            std::filesystem::create_directories(
                std::filesystem::path(path).parent_path(), fec);
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out << effect.content;
            if (!out) failure = "写入失败：" + effect.path;
          }
        } else {
          failure = "构建任务回调中不可用 effect：" + effect.type;
        }
      }
    }
    ProbeLog("build_task done id=" + task.QualifiedId() +
             " anchor=" + task.decl.anchor +
             " ok=" + (failure.empty() ? "1" : "0") +
             " ms=" + std::to_string(elapsed_ms) +
             (failure.empty() ? "" : " error=" + failure));
    if (!failure.empty()) {
      if (task.decl.on_failure == "warn_only" && !cancelled) {
        on_log("[警告] 构建任务「" + task.decl.title +
               "」失败（on_failure=warn_only，继续构建）：" + failure);
        continue;
      }
      co_return "构建任务「" + task.decl.title + "」（" +
             task.QualifiedId() + "）失败，停链：" + failure;
    }
    if (!built.message.empty()) on_log(built.message);
    plugin::RecordBuildTaskRun(context.project_path, task, inputs_hash);
  }
  co_return "";
}

// Fine-anchor stage pump (2026-12-27): aster pauses at each
// declared stage anchor and blocks on stdin; the compiler worker
// thread parks the request in this channel and waits, the pump
// task (application task scope) runs that anchor's plugin tasks
// and posts the decision back. before_package acks carry the
// stage-assets dir so declared outputs under build/stage-assets/
// enter the APK assets/. Failure (fail_build) acks "fail", aster
// aborts by name and no package is produced; warn_only tasks
// already continued inside RunBuildTaskAnchor.
struct BuildStageChannel {
  std::mutex mutex;
  std::condition_variable cv;
  bool has_request = false;
  bool has_decision = false;
  bool done = false;
  std::string anchor;
  std::string context_json;
  core::StageDecision decision;
};

Task<void> RunBuildStagePump(
    std::shared_ptr<BuildStageChannel> channel,
    std::shared_ptr<BuildTaskPlan> plan,
    BuildTaskRunContext context,
    std::function<void(const std::string&)> on_log) {
  while (true) {
    std::string anchor;
    std::string context_json;
    {
      std::lock_guard<std::mutex> lock(channel->mutex);
      if (channel->done) co_return;
      if (channel->has_request) {
        anchor = channel->anchor;
        context_json = channel->context_json;
      }
    }
    {
      std::lock_guard<std::mutex> lock(context.cancel->mutex);
      if (context.cancel->cancelled) co_return;
    }
    if (anchor.empty()) {
      co_await Delay(std::chrono::milliseconds(20));
      continue;
    }
    const auto& tasks = plan->At(anchor);
    on_log("任务: " + context.project_name + " ==> 阶段锚点 " +
           anchor + "（插件任务 " + std::to_string(tasks.size()) +
           " 个）");
    plugin::Json stage_context = plugin::Json::Object();
    const plugin::JsonParseResult parsed =
        plugin::ParseJson(context_json);
    if (parsed.ok && parsed.value.IsObject()) {
      stage_context = parsed.value;
    }
    const std::string failure = co_await RunBuildTaskAnchor(
        *plan, tasks, context, on_log, stage_context);
    core::StageDecision decision;
    if (!failure.empty()) {
      decision.proceed = false;
      decision.message = failure;
      on_log(failure);
    } else if (anchor == "before_package") {
      decision.assets_dir =
          context.project_path + "/" + plugin::kStageAssetsDir;
    }
    {
      std::lock_guard<std::mutex> lock(channel->mutex);
      channel->decision = decision;
      channel->has_decision = true;
      channel->has_request = false;
    }
    channel->cv.notify_all();
    ProbeLog("build_stage anchor=" + anchor + " tasks=" +
             std::to_string(tasks.size()) +
             " ok=" + (failure.empty() ? "1" : "0"));
  }
}

// Compiler-worker side of the channel: park the request, wait
// for the pump's decision (cancel-aware).
core::StageDecision AwaitBuildStageDecision(
    const std::shared_ptr<BuildStageChannel>& channel,
    const std::shared_ptr<BuildCancelState>& cancel,
    const std::string& anchor, const std::string& context_json) {
  {
    std::lock_guard<std::mutex> lock(channel->mutex);
    channel->anchor = anchor;
    channel->context_json = context_json;
    channel->has_request = true;
    channel->has_decision = false;
  }
  std::unique_lock<std::mutex> lock(channel->mutex);
  while (!channel->has_decision) {
    if (channel->cv.wait_for(lock, std::chrono::milliseconds(100)) ==
        std::cv_status::timeout) {
      bool cancelled = false;
      {
        std::lock_guard<std::mutex> cancel_lock(cancel->mutex);
        cancelled = cancel->cancelled;
      }
      if (cancelled) {
        channel->has_request = false;
        core::StageDecision decision;
        decision.proceed = false;
        decision.message = "构建已取消（阶段锚点 " + anchor + "）";
        return decision;
      }
    }
  }
  return channel->decision;
}

// Toolchain contract: a run config declaring
// toolchain="<id>" (not aster) dispatches to the enabled native
// plugin declaring project.toolchain tool="<id>" -- op
// "toolchain_build" as a managed PluginKit call, async like the
// aster build
// (log streaming throttled, diagnostics/progress host ops feed
// the build page). No provider / duplicate / disabled provider
// refuses by name; never falls back to aster. Result paths are
// project-relative; install/preview/terminal actions only act on
// validated in-project products, same surfaces as aster builds.
void RunNativeToolchainBuild(
    ModelPtr model, TaskScope tasks, State<int> version,
    std::function<void()> bump, plugin::RunConfigEntry config,
    plugin::BuildDispatch dispatch, std::string action) {
  Model& m = *model;
  std::vector<plugin::NativeToolchainDeclRef> refs;
  for (const plugin::InstalledPlugin& entry :
       EffectiveInstalledPlugins(m)) {
    for (const plugin::ExtensionDecl& decl : entry.manifest.extensions) {
      if (decl.point != "project.toolchain") continue;
      refs.push_back({entry.manifest.id, decl.class_name, decl.tool,
                      entry.manifest.tier == plugin::Tier::Native,
                      entry.enabled});
    }
  }
  plugin::NativeToolchainDeclRef provider;
  const std::string refusal = plugin::ResolveNativeToolchain(
      refs, dispatch.toolchain, &provider);
  if (!refusal.empty()) {
    m.notification = config.decl.title + "：" + refusal;
    ProbeLog("toolchain_build refused tool=" + dispatch.toolchain +
             " config=" + config.QualifiedId());
    bump();
    return;
  }
  plugin::InstalledPlugin installed;
  std::string error;
  if (!FindEffectivePlugin(m, provider.plugin_id, &installed) ||
      !VerifyPluginActivation(m, installed, &error)) {
    m.notification = config.decl.title + "：" +
                     (error.empty() ? "工具链插件不可用" : error);
    ProbeLog("toolchain_build verify_fail id=" + provider.plugin_id);
    bump();
    return;
  }
  const std::string data_dir = m.data_dir;
  const std::string project_path = m.current_project.path;
  const std::string output_rel = "build/toolchain-" + dispatch.toolchain;
  std::error_code ec;
  std::filesystem::create_directories(
      std::filesystem::path(project_path) / output_rel, ec);
  plugin::Json params = plugin::Json::Object();
  params.Set("tool", plugin::Json::String(dispatch.toolchain));
  params.Set("class_name", plugin::Json::String(provider.class_name));
  params.Set("build_target", plugin::Json::String(dispatch.build_target));
  params.Set("action", plugin::Json::String(action));
  params.Set("kind", plugin::Json::String(config.decl.kind));
  params.Set("release",
             plugin::Json::Bool(config.decl.kind == "release"));
  params.Set("config_id", plugin::Json::String(config.QualifiedId()));
  params.Set("config_title", plugin::Json::String(config.decl.title));
  plugin::Json project = plugin::Json::Object();
  project.Set("name", plugin::Json::String(m.current_project.name));
  project.Set("type", plugin::Json::String(CurrentProjectType(m)));
  project.Set("path", plugin::Json::String(project_path));
  project.Set("package_name",
              plugin::Json::String(m.current_project.package_name));
  params.Set("project", project);
  params.Set("output_dir",
             plugin::Json::String(project_path + "/" + output_rel));
  params.Set("output_rel_path", plugin::Json::String(output_rel));
  params.Set("entry_file",
             plugin::Json::String(core::TemplateEntryFile(
                 m.current_project.template_id)));
  {
    // Bounded source inventory (relative paths, build/.git/绳包
    // excluded) so toolchains need not walk the tree blind.
    plugin::Json sources = plugin::Json::Array();
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             project_path, ec)) {
      if (sources.array.size() >= 512) break;
      const std::string rel =
          std::filesystem::relative(entry.path(), project_path, ec)
              .generic_string();
      if (rel.rfind("build/", 0) == 0 || rel.rfind(".git/", 0) == 0 ||
          rel.rfind("绳包/", 0) == 0) {
        continue;
      }
      if (entry.is_regular_file(ec)) {
        sources.array.push_back(plugin::Json::String(rel));
      }
    }
    params.Set("sources", sources);
  }
  const plugin::Json settings = EffectivePluginSettings(m, installed);
  params.Set("settings", settings);

  m.building = true;
  m.last_build_ok = -1;
  m.last_build_ms = 0;
  m.compile_log = "开始构建（工具链 " + dispatch.toolchain + "，插件 " +
                  provider.plugin_id + "）…\n";
  m.show_log_sheet = true;
  m.log_tab_id = "tiehuxer.builtin/build";
  ProbeLog("toolchain_build start tool=" + dispatch.toolchain +
           " provider=" + provider.plugin_id +
           " target=" + dispatch.build_target + " action=" + action +
           " config=" + config.QualifiedId());
  bump();

  const std::vector<std::string> granted = installed.granted_services;
  const std::string provider_id = provider.plugin_id;
  const std::string title = config.decl.title;
  tasks.Launch([model, bump, tasks, version, data_dir, provider_id,
                params, granted, settings, project_path, action,
                title, dispatch]() -> Task<void> {
    struct LogSink {
      std::mutex mutex;
      std::string pending;
      std::chrono::steady_clock::time_point last_flush =
          std::chrono::steady_clock::now();
    };
    auto sink = std::make_shared<LogSink>();
    auto flush = [model, version, sink] {
      std::string chunk;
      {
        std::lock_guard<std::mutex> lock(sink->mutex);
        chunk.swap(sink->pending);
        sink->last_flush = std::chrono::steady_clock::now();
      }
      if (!chunk.empty()) {
        model->compile_log += chunk;
        version.Update([](int& v) { ++v; });
      }
    };
    auto on_log = [tasks, sink, flush](const std::string& line) {
      bool due = false;
      {
        std::lock_guard<std::mutex> lock(sink->mutex);
        sink->pending += line;
        sink->pending += '\n';
        due = std::chrono::steady_clock::now() - sink->last_flush >
              std::chrono::milliseconds(150);
      }
      if (due) tasks.Post(flush);
    };
    auto json_string = [](const plugin::Json& obj, const char* key) {
      const plugin::Json* value = obj.Find(key);
      return value && value->IsString() ? value->str : std::string{};
    };
    // Host ops on the build path: diagnostics/progress stream to
    // the build page, workspace/project read/write as stage 2;
    // editor/designer/complete have no snapshot here and refuse
    // by name. Runs on the application task scope during the
    // managed call; only the log sink and the filesystem are
    // touched, never Model UI state.
    plugin::NativeHostCallHandler handler =
        [&](const std::string& op, const plugin::Json& host_params,
            plugin::Json* result, std::string* host_error) -> bool {
      *result = plugin::Json::Object();
      const std::string refusal =
          plugin::CheckNativeHostCallGrant(op, granted);
      if (!refusal.empty()) {
        *host_error = refusal;
        return false;
      }
      if (op == "diagnostics.report" || op == "diagnostics.notify") {
        const std::string message = json_string(host_params, "message");
        if (message.empty()) {
          *host_error = op + " 缺 message";
          return false;
        }
        const std::string level = json_string(host_params, "level");
        on_log("[" + (level.empty() ? "信息" : level) + "] " + message);
        ProbeLog("native_host_call ok=1 op=" + op + " id=" + provider_id);
        return true;
      }
      if (op == "progress.report") {
        const std::string message = json_string(host_params, "message");
        const plugin::Json* percent = host_params.Find("percent");
        std::string text = message;
        if (percent && percent->IsInt()) {
          const long long clamped =
              percent->integer < 0 ? 0
                                   : percent->integer > 100
                                         ? 100
                                         : percent->integer;
          text = (text.empty() ? title : text) + "（" +
                 std::to_string(clamped) + "%）";
        }
        if (text.empty()) {
          *host_error = "progress.report 缺 message/percent";
          return false;
        }
        on_log(text);
        result->Set("shown", plugin::Json::Bool(true));
        return true;
      }
      if (op == "workspace.read_text") {
        const std::string rel = json_string(host_params, "path");
        if (!plugin::IsSafeWorkspaceRelPath(rel)) {
          *host_error = "工作区路径不合法（限工程目录内相对路径）：" + rel;
          return false;
        }
        std::ifstream in(project_path + "/" + rel, std::ios::binary);
        if (!in) {
          *host_error = "读取失败：" + rel;
          return false;
        }
        std::ostringstream body;
        body << in.rdbuf();
        std::string content = body.str();
        const bool truncated = content.size() > 16 * 1024;
        if (truncated) content.resize(16 * 1024);
        result->Set("content", plugin::Json::String(content));
        result->Set("truncated", plugin::Json::Bool(truncated));
        return true;
      }
      if (op == "workspace.write_text") {
        const std::string rel = json_string(host_params, "path");
        if (!plugin::IsSafeWorkspaceRelPath(rel)) {
          *host_error = "工作区路径不合法（限工程目录内相对路径）：" + rel;
          return false;
        }
        const std::string path = project_path + "/" + rel;
        std::error_code fec;
        std::filesystem::create_directories(
            std::filesystem::path(path).parent_path(), fec);
        const std::string tmp = path + ".tmp-plugin";
        {
          std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
          out << json_string(host_params, "content");
          if (!out) {
            *host_error = "写入失败：" + rel;
            return false;
          }
        }
        std::filesystem::rename(tmp, path, fec);
        if (fec) {
          *host_error = "写入失败：" + rel;
          return false;
        }
        return true;
      }
      if (op == "workspace.target") {
        result->Set("path", plugin::Json::String(""));
        result->Set("kind", plugin::Json::String(""));
        return true;
      }
      if (op == "project.info") {
        const plugin::Json* proj = params.Find("project");
        if (proj) *result = *proj;
        return true;
      }
      if (op == "project.settings") {
        result->Set("settings", settings);
        return true;
      }
      *host_error = "工具链构建回调中不可用：" + op;
      return false;
    };
    const auto started = std::chrono::steady_clock::now();
    const plugin::NativeCallResult called =
        co_await tiehuxer::pluginkit_host::CallFamily(
            data_dir, tiehuxer::pluginkit_host::Family::Toolchain,
            provider_id, "toolchain_build", params,
            plugin::kNativeToolchainDeadlineMs, handler);
    const long long elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started)
            .count();
    flush();
    model->building = false;
    model->last_build_ms = elapsed_ms;
    plugin::NativeToolchainResult built;
    std::string failure;
    if (!called.ok) {
      failure = called.error;
    } else {
      failure = plugin::ParseNativeToolchainResult(called.result, &built);
    }
    for (const std::string& line : built.log_lines) {
      model->compile_log += line + "\n";
    }
    for (const plugin::NativeToolchainDiagnostic& diag :
         built.diagnostics) {
      core::LogSeverity severity = core::LogSeverity::Info;
      if (!diag.severity.empty()) {
        core::ParseLogSeverity(diag.severity, &severity);
      }
      core::LogEvent event = core::MakePluginLogEvent(
          severity, provider_id, diag.message, diag.file, diag.line,
          diag.column, "");
      model->compile_log += event.raw + "\n";
      model->plugin_log_events.push_back(std::move(event));
    }
    if (model->plugin_log_events.size() > 5000) {
      model->plugin_log_events.erase(model->plugin_log_events.begin());
    }
    const bool ok = failure.empty() && built.ok;
    model->last_build_ok = ok ? 1 : 0;
    ProbeLog("toolchain_build done tool=" + dispatch.toolchain +
             " provider=" + provider_id +
             " ok=" + (ok ? "1" : "0") +
             " ms=" + std::to_string(elapsed_ms) +
             " diag=" + std::to_string(built.diagnostics.size()) +
             " output=" + built.output_path);
    if (!ok) {
      const std::string why = !failure.empty()
                                  ? failure
                                  : built.message.empty()
                                        ? "工具链报告构建失败"
                                        : built.message;
      model->compile_log += title + "失败：" + why + "\n";
      model->notification = title + "失败：" + why;
      bump();
      co_return;
    }
    if (!built.message.empty()) {
      model->compile_log += built.message + "\n";
    }
    auto in_project = [&](const std::string& rel) {
      return !rel.empty() && plugin::IsSafeWorkspaceRelPath(rel) &&
             std::filesystem::exists(
                 std::filesystem::path(project_path) / rel);
    };
    if (action == "build_install" && !built.artifact_path.empty()) {
      if (!in_project(built.artifact_path)) {
        model->compile_log +=
            "产物路径不合法或不存在（限工程内相对路径）：" +
            built.artifact_path + "\n";
        model->notification = title + "：产物路径不合法";
        bump();
        co_return;
      }
      const std::string pkg = built.package_name.empty()
                                  ? model->current_project.package_name
                                  : built.package_name;
      model->compile_log += "正在触发安装…\n";
      bump();
      const std::string install = CallInstallService(
          "installApk", {project_path + "/" + built.artifact_path, pkg});
      model->compile_log += install == "ok"
                                ? "已提交系统安装，确认后自动启动 " + pkg + "\n"
                                : "安装触发失败：" + install + "\n";
      ProbeLog("toolchain_install result=" + install + " pkg=" + pkg);
    } else if (action == "build_preview" &&
               !built.output_path.empty()) {
      if (!in_project(built.output_path)) {
        model->compile_log += "预览产物不合法或不存在：" +
                              built.output_path + "\n";
        bump();
        co_return;
      }
      std::ifstream in(project_path + "/" + built.output_path,
                       std::ios::binary);
      std::ostringstream body;
      body << in.rdbuf();
      model->browser_html = body.str();
      ++model->browser_html_seq;
      model->browser_url = "about:blank";
      model->docs_return_page = Page::Editor;
      model->page = Page::Docs;
      model->show_log_sheet = false;
    } else if (action == "build_terminal" &&
               !built.runnable_path.empty()) {
      if (!in_project(built.runnable_path)) {
        model->compile_log += "可执行产物不合法或不存在：" +
                              built.runnable_path + "\n";
        bump();
        co_return;
      }
      // /sdcard is noexec: stage into the private linux-bin like
      // the aster linux build, then run via runelf in terminal.
      const std::string elf_name =
          built.runnable_path.substr(
              built.runnable_path.find_last_of('/') + 1);
      const std::filesystem::path staged =
          std::filesystem::path(model->data_dir) / "linux-bin" / elf_name;
      std::error_code fec;
      std::filesystem::create_directories(staged.parent_path(), fec);
      std::filesystem::copy_file(
          std::filesystem::path(project_path) / built.runnable_path,
          staged, std::filesystem::copy_options::overwrite_existing,
          fec);
      if (fec) {
        model->compile_log += "产物拷入私有目录失败，终端无法运行\n";
        bump();
        co_return;
      }
      std::filesystem::permissions(
          staged,
          std::filesystem::perms::owner_all |
              std::filesystem::perms::group_read |
              std::filesystem::perms::others_read,
          fec);
      const std::string command = "runelf " + ShellQuote(elf_name);
      model->compile_log += "正在底部面板终端执行…\n";
      terminal::QueueTerminalCommandInNewSession(command);
      model->log_tab_id = "tiehuxer.builtin/terminal";
      model->show_log_sheet = true;
      ProbeLog("toolchain_terminal_exec " + command);
    } else if (!built.output_path.empty()) {
      model->compile_log += "产物已产出：" + built.output_path + "\n";
    }
    model->notification = title + "完成";
    bump();
  });
}

void RunScriptPluginAction(ModelPtr model,
                           const std::string& plugin_id,
                           const std::string& class_name,
                           const std::string& title,
                           plugin::MenuActionContext context,
                           std::function<void()> bump) {
  Model& m = *model;
  namespace script = plugin::script;
  plugin::PluginManager manager(m.storage_root);
  plugin::InstalledPlugin installed;
  if (!FindEffectivePlugin(m, plugin_id, &installed) ||
      !installed.enabled) {
    m.notification = title + "：插件未启用";
    return;
  }
  if (installed.manifest.tier == plugin::Tier::Native) {
    RunNativePluginAction(model, installed, class_name, title,
                          context, bump);
    return;
  }
  if (installed.manifest.tier != plugin::Tier::Script) {
    m.notification = title + "：" +
        std::string(plugin::TierLabelZh(installed.manifest.tier)) +
        "档为声明式设计器组件，无菜单动作执行";
    ProbeLog("script_plugin tier_unavailable id=" + plugin_id);
    return;
  }
  std::lock_guard<std::timed_mutex> host_lock(
      m.script_host->mutex);
  {
    std::string error;
    if (!EnsureScriptLoaded(*m.script_host, m.storage_root, installed,
                            /*verify_always=*/true, &error)) {
      m.notification = title + "：" + error;
      ProbeLog("script_plugin load_fail id=" + plugin_id);
      return;
    }
  }
  const auto program = m.script_host->runtime.Snapshot(plugin_id);
  std::string method;
  for (const char* candidate : {"菜单动作", "执行", "自定义动作"}) {
    if (program && program->FindMethod(class_name, candidate)) {
      method = candidate;
      break;
    }
  }
  if (method.empty()) {
    m.notification = title + "：入口类「" + class_name +
                     "」没有 菜单动作/执行 方法";
    return;
  }
  const plugin::PluginSettingsView settings =
      manager.GetSettings(plugin_id);
  bool notified = false;
  std::vector<std::string> delete_effects;  // planned abs targets
  script::HostCallHandler handler =
      [&](int fn_id, const std::vector<script::Value>& args,
          script::Value* result, std::string* error) -> bool {
    *result = script::Value::Int(0);
    switch (fn_id) {
      case 1: case 2: case 3: case 14: {  // 诊断上报 / 宿主.通知
        const std::string prefix = fn_id == 2   ? "[插件警告] "
                                   : fn_id == 3 ? "[插件错误] "
                                                : "[插件] ";
        m.app_log += prefix + args[0].Describe() + "\n";
        const core::LogSeverity severity =
            fn_id == 2   ? core::LogSeverity::Warning
            : fn_id == 3 ? core::LogSeverity::Error
                         : core::LogSeverity::Info;
        m.plugin_log_events.push_back(core::MakePluginLogEvent(
            severity, plugin_id, args[0].Describe(), "", 0, 0, ""));
        if (m.plugin_log_events.size() > 5000) {
          m.plugin_log_events.erase(m.plugin_log_events.begin());
        }
        m.notification = args[0].Describe();
        notified = true;
        return true;
      }
      case 18: case 19: case 20: {
        // 诊断.上报位置（级别，内容，文件，行，列）/ 上报链接（级别，
        // 内容，地址）/ 上报事件（级别，阶段，内容）-- SDK v2
        // structured events, same rendering as build diagnostics.
        core::LogSeverity severity;
        if (!core::ParseLogSeverity(args[0].text, &severity)) {
          *error = "未知诊断级别：" + args[0].text +
                   "（信息/警告/错误/成功/调试/提示）";
          return false;
        }
        core::LogEvent event =
            fn_id == 18
                ? core::MakePluginLogEvent(
                      severity, plugin_id, args[1].Describe(),
                      args[2].text,
                      static_cast<int>(args[3].integer),
                      static_cast<int>(args[4].integer), "")
            : fn_id == 19
                ? core::MakePluginLogEvent(severity, plugin_id,
                                           args[1].Describe(), "", 0,
                                           0, args[2].text)
                : core::MakePluginLogEvent(severity, args[1].text,
                                           args[2].Describe(), "", 0,
                                           0, "");
        m.app_log += event.raw + "\n";
        m.plugin_log_events.push_back(std::move(event));
        if (m.plugin_log_events.size() > 5000) {
          m.plugin_log_events.erase(m.plugin_log_events.begin());
        }
        notified = true;
        return true;
      }
      case 4: case 5: case 6: {  // 设置.取文本/取整数/取逻辑
        const plugin::Json* value =
            settings.effective.Find(args[0].text);
        if (!value) {
          *error = "设置不存在：" + args[0].text;
          return false;
        }
        if (fn_id == 4)
          *result = script::Value::Text(
              value->type == plugin::Json::Type::String
                  ? value->str
                  : std::to_string(value->integer));
        else if (fn_id == 5)
          *result = script::Value::Int(value->integer);
        else
          *result = script::Value::Logic(value->boolean);
        return true;
      }
      case 7:  // 编辑器.取选中文本
        *result = script::Value::Text(
            m.editor_controller.GetSelectedText());
        return true;
      case 8: {  // 编辑器.取文档文本 (bounded snapshot)
        const core::EditorTab* tab = m.tabs.active();
        std::string text;
        if (tab) {
          const auto it = m.documents.find(tab->path);
          if (it != m.documents.end()) text = it->second.GetText();
        }
        if (text.size() > 16 * 1024) text.resize(16 * 1024);
        *result = script::Value::Text(text);
        return true;
      }
      case 9: {  // 编辑器.替换选中文本 (effect, version-checked)
        const core::EditorTab* tab = m.tabs.active();
        if (tab && core::IsTieLibPath(m.current_project.path,
                                      tab->path)) {
          *error = "绳包只读，不能替换选中文本";
          return false;
        }
        std::string current_text;
        if (tab) {
          const auto it = m.documents.find(tab->path);
          if (it != m.documents.end()) current_text = it->second.GetText();
        }
        const std::string refusal = plugin::ValidateReplaceSelection(
            context, current_text,
            m.editor_controller.GetSelectedText());
        if (!refusal.empty()) {
          ProbeLog("editor_replace_effect refused id=" +
                   context.qualified_id);
          *error = refusal;
          return false;
        }
        m.editor_controller.InsertText(args[0].Describe());
        ProbeLog("editor_replace_effect ok=1 id=" +
                 context.qualified_id);
        // Re-snapshot so a second replace in the same callback
        // validates against the post-edit document.
        if (tab) {
          const auto it = m.documents.find(tab->path);
          if (it != m.documents.end()) {
            context.selected_text =
                m.editor_controller.GetSelectedText();
            context.document_version = plugin::DocumentVersionToken(
                it->second.GetText(), context.selected_text);
          }
        }
        return true;
      }
      case 10:
        *result = script::Value::Text(m.current_project.name);
        return true;
      case 11:
        *result = script::Value::Text(CurrentProjectType(m));
        return true;
      case 15: case 16: {  // 工作区.读取文本/写入文本 (project-scoped)
        const std::string rel = args[0].text;
        if (m.current_project.path.empty() ||
            !plugin::IsSafeWorkspaceRelPath(rel)) {
          *error = "工作区路径不合法（限工程目录内相对路径）：" + rel;
          return false;
        }
        const std::string path = m.current_project.path + "/" + rel;
        if (fn_id == 15) {
          std::string content;
          if (!Store(m).ReadFile(path, &content)) {
            *error = "读取失败：" + rel;
            return false;
          }
          if (content.size() > 16 * 1024) content.resize(16 * 1024);
          *result = script::Value::Text(content);
          return true;
        }
        std::error_code ec;
        std::filesystem::create_directories(
            std::filesystem::path(path).parent_path(), ec);
        const std::string tmp = path + ".tmp-plugin";
        {
          std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
          out << args[1].Describe();
          if (!out) {
            *error = "写入失败：" + rel;
            return false;
          }
        }
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
          *error = "写入失败：" + rel;
          return false;
        }
        return true;
      }
      case 21:  // 文件树.取目标路径 (project-relative)
        *result = script::Value::Text(context.target_rel_path);
        return true;
      case 22:  // 文件树.取目标类型 file / directory / ""
        *result = script::Value::Text(context.target_kind);
        return true;
      case 23: {  // 工作区.请求删除 (effect: host confirms)
        std::string abs_target;
        const std::string refusal = plugin::PlanDeleteEffect(
            m.current_project.path, args[0].text, &abs_target);
        if (!refusal.empty()) {
          *error = refusal;
          return false;
        }
        delete_effects.push_back(abs_target);
        return true;
      }
      case 26:  // 宿主.取动作标识 (qualified contribution id)
        *result = script::Value::Text(context.qualified_id);
        return true;
      case 24: case 25: case 27:
        *error = "补全调用只能在补全回调中使用";
        return false;
      default:
        *error = "宿主未实现调用编号 " + std::to_string(fn_id);
        return false;
    }
  };
  const script::InvokeResult invoked = m.script_host->runtime.Invoke(
      plugin_id, class_name, method, {}, handler);
  ProbeLog("script_plugin invoke id=" + plugin_id + " class=" + class_name +
           " method=" + method +
           " ok=" + (invoked.ok ? "1" : "0") +
           " fault=" + script::FaultName(invoked.fault) +
           " steps=" + std::to_string(invoked.steps));
  if (!invoked.ok) {
    m.notification = title + "：插件运行故障（" +
                     script::FaultName(invoked.fault) + "）" +
                     invoked.message;
    return;  // effects of a faulted callback do not land
  }
  if (!delete_effects.empty()) {
    // Delete effects land only through the host confirmation
    // dialog (same 确定删除？ sheet as the builtin 删除文件）,
    // one at a time; the plugin cannot bypass it.
    m.pending_plugin_deletes.insert(m.pending_plugin_deletes.end(),
                                    delete_effects.begin(),
                                    delete_effects.end());
    if (m.confirm_action.empty()) {
      m.confirm_action = "delete_entry";
      m.confirm_target = m.pending_plugin_deletes.front();
      m.pending_plugin_deletes.erase(m.pending_plugin_deletes.begin());
      m.confirm_error.clear();
      m.tree_dialog_return_drawer =
          context.placement == plugin::UiPlacement::FileTreeContext;
      if (m.tree_dialog_return_drawer) m.drawer_open = false;
    }
    ProbeLog("plugin_delete_effect queued=" +
             std::to_string(delete_effects.size()) +
             " id=" + plugin_id);
    return;
  }
  if (!notified) {
    m.notification = title + "：完成";
  }
}

// D-5: prefer shared /sdcard/AsterIDE, migrate private projects by copy,
// fall back to the private directory when permission is not granted.
void ResolveStorage(Model& m) {
  const std::string shared = "/sdcard/AsterIDE";
  if (core::ProbeWritableDir(shared)) {
    m.storage_root = shared;
    m.shared_storage = true;
    std::string error;
    Store(m).EnsureRoot(&error);
    const int copied = Store(m).MigrateProjectsFrom(m.data_dir, &error);
    if (copied > 0) {
      m.status = "已迁移 " + std::to_string(copied) +
                 " 个项目到 /sdcard/AsterIDE（原私有目录保留）";
    }
  } else {
    m.storage_root = m.data_dir;
    m.shared_storage = false;
    std::string error;
    Store(m).EnsureRoot(&error);
  }
  m.plugin_page = plugin_page::MakePluginPageState(m.storage_root, m.data_dir);
  m.tie_lib_page =  // 绳包管理
      tie_lib_page::MakeTieLibPageState(m.storage_root);
  m.tie_lib_page->payload_root = m.data_dir + "/compiler";
  RefreshPluginRegistries(m);
  RefreshProjects(m);
}

std::string ActivePath(const Model& m) {
  const core::EditorTab* tab = m.tabs.active();
  return tab ? tab->path : std::string{};
}

std::string TrimEntryName(const std::string& name) {
  const std::size_t begin = name.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) return {};
  const std::size_t end = name.find_last_not_of(" \t\r\n");
  return name.substr(begin, end - begin + 1);
}

// Binary entries must not open as editable text (saving would
// corrupt them); project.json and other text open normally.
bool IsBinaryEntryName(const std::string& name) {
  const std::size_t dot = name.find_last_of('.');
  if (dot == std::string::npos) return false;
  std::string ext = name.substr(dot);
  for (char& c : ext)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  static const char* kBinary[] = {
      ".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".ico",
      ".zip", ".apk", ".aar", ".jar", ".so", ".a", ".o", ".class",
      ".dex", ".tlb", ".rmx", ".mp3", ".mp4", ".wav", ".ttf",
      ".otf", ".woff", ".woff2", ".pdf", ".bin", ".elf"};
  for (const char* item : kBinary)
    if (ext == item) return true;
  return false;
}

void OpenFile(Model& m, const std::string& path, const std::string& name) {
  if (!m.documents.count(path)) {
    // Large files open through the mmap-backed FromFile document:
    // no ReadFile and no full-text copies on the UI thread (the old
    // path cost ~1.2 s host -O2 for a 1M-line file, and timed out
    // at 180 s on device in the Debug build; see core/large_file.h).
    // FromFile still scans the mapping once to build its line
    // index. Fall back to the read path when the file is missing,
    // small, not a plain local path, or the mapping came up empty
    // (byte length mismatch) -- semantics stay "open what is on
    // disk, empty document when unreadable".
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    bool opened = false;
    if (!ec && core::IsLargeFileBytes(static_cast<std::size_t>(size))) {
      try {
        ce::Document document = ce::Document::FromFile(File(path));
        if (document.GetByteLength() == static_cast<std::size_t>(size)) {
          m.documents.emplace(path, std::move(document));
          opened = true;
          ProbeLog("open_file_large name=" + name +
                   " bytes=" + std::to_string(size));
        }
      } catch (const std::exception&) {
        opened = false;
      }
    }
    if (!opened) {
      std::string content;
      Store(m).ReadFile(path, &content);
      m.documents.emplace(path, ce::Document(std::move(content)));
    }
  }
  m.tabs.Open(path, name);
  // 绳包 read-only rule (user 2026-12-19): rope sources open
  // read-only; editing them would define symbols only this
  // project environment can resolve.
  if (core::IsTieLibPath(m.current_project.path, path)) {
    m.status = "绳包只读，不能修改";
    ProbeLog("open_file_readonly path=" + path);
  }
}


// ---- Code navigation helpers (转到定义/引用/重命名/重构) ----
std::vector<std::pair<std::string, std::string>> NavOverrides(Model& m) {
  std::vector<std::pair<std::string, std::string>> out;
  for (auto& [path, doc] : m.documents) out.push_back({path, doc.GetText()});
  return out;
}
std::size_t Utf16ColOf(const std::string& line, std::size_t byte_col) {
  std::size_t col = 0;
  for (std::size_t i = 0; i < byte_col && i < line.size();) {
    const auto b = static_cast<unsigned char>(line[i]);
    const std::size_t len = b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
    col += len == 4 ? 2 : 1;
    i += len;
  }
  return col;
}
std::size_t ByteColOf(const std::string& line, std::size_t utf16_col) {
  std::size_t col = 0;
  for (std::size_t i = 0; i < line.size();) {
    if (col >= utf16_col) return i;
    const auto b = static_cast<unsigned char>(line[i]);
    const std::size_t len = b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
    col += len == 4 ? 2 : 1;
    i += len;
  }
  return line.size();
}
struct NavWord {
  std::string word;
  std::string receiver;
  std::string enclosing;
  std::string file;
  int line = 0;
  bool type_position = false;
  int scope_line = -1;
};
NavWord CurrentNavWord(Model& m) {
  NavWord out;
  out.file = ActivePath(m);
  std::string word = m.editor_controller.GetWordAtCursor();
  std::optional<ce::TextPosition> pos =
      m.editor_controller.GetCursorPosition();
  if (m.editor_press_line >= 0) {
    pos = ce::TextPosition{
        static_cast<std::size_t>(m.editor_press_line),
        static_cast<std::size_t>(std::max(m.editor_press_col, 0))};
  }
  auto it = m.documents.find(out.file);
  if (pos && it != m.documents.end()) {
    out.line = static_cast<int>(pos->line);
    const std::string line = it->second.GetLineText(pos->line);
    const std::size_t byte_col = ByteColOf(line, pos->column);
    // Expand to the identifier around the caret (GetWordAtCursor
    // may stop at Chinese boundaries differently).
    auto ident = [](unsigned char c) {
      return c >= 0x80 || (c >= 'a' && c <= 'z') ||
             (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    };
    std::size_t b = std::min(byte_col, line.size());
    while (b > 0 && ident(static_cast<unsigned char>(line[b - 1]))) --b;
    std::size_t e = b;
    while (e < line.size() && ident(static_cast<unsigned char>(line[e])))
      ++e;
    if (e > b) {
      word = line.substr(b, e - b);
    } else {
      // Approximate press column missed: take nearest identifier.
      std::size_t best = std::string::npos;
      std::size_t best_dist = std::string::npos;
      for (std::size_t i = 0; i < line.size();) {
        if (!ident(static_cast<unsigned char>(line[i]))) { ++i; continue; }
        std::size_t j = i;
        while (j < line.size() &&
               ident(static_cast<unsigned char>(line[j]))) ++j;
        const std::size_t dist =
            byte_col < i ? i - byte_col
                         : (byte_col > j ? byte_col - j : 0);
        if (dist < best_dist) { best_dist = dist; best = i; e = j; }
        i = j;
      }
      if (best != std::string::npos) {
        b = best;
        word = line.substr(b, e - b);
      }
    }
    out.receiver = core::NavReceiver(line, b);
    out.type_position = core::IsNavTypePosition(line, b);
    out.scope_line =
        core::EnclosingNavScopeLine(it->second.GetText(), out.line);
    out.enclosing = core::EnclosingTieClass(
        core::TieClassSpans(it->second.GetText()), out.line);
  }
  out.word = word;
  return out;
}
void NavJump(ModelPtr model, TaskScope tasks, State<int> version,
             const std::string& file, int line, int byte_col,
             const std::string& word) {
  Model& m = *model;
  const std::string name =
      std::filesystem::path(file).filename().string();
  OpenFile(m, file, name);
  m.nav_sheet.clear();
  version.Update([](int& v) { ++v; });
  ProbeLog("nav_jump file=" + name + " line=" + std::to_string(line + 1) +
           " word=" + word);
  tasks.Launch([model, file, line, byte_col, word]() -> Task<void> {
    co_await Delay(std::chrono::milliseconds(350));
    auto it = model->documents.find(file);
    if (it == model->documents.end()) co_return;
    const std::string text = it->second.GetLineText(
        static_cast<std::size_t>(std::max(line, 0)));
    const std::size_t start = Utf16ColOf(
        text, static_cast<std::size_t>(std::max(byte_col, 0)));
    const std::size_t end = start + Utf16ColOf(word, word.size());
    model->editor_controller.GotoPosition(
        {static_cast<std::size_t>(std::max(line, 0)), start});
    model->editor_controller.SetSelection(
        {{static_cast<std::size_t>(std::max(line, 0)), start},
         {static_cast<std::size_t>(std::max(line, 0)), end}});
  });
}

// Project type id of a project: recorded project_type, else
// derived from its template (projects created before the field).
std::string ProjectTypeIdOf(const core::ProjectInfo& project) {
  if (!project.project_type.empty()) return project.project_type;
  return core::ProjectTypeForTemplate(project.template_id);
}

// Declared type for a project, or nullptr when its manager is not
// registered (plugin disabled/uninstalled, legacy project).
const plugin::ProjectTypeDecl* DeclForProject(
    const Model& m, const core::ProjectInfo& project) {
  const plugin::ProjectTypeRegistryEntry* entry =
      plugin::FindProjectTypeEntry(m.project_type_registry,
                                   ProjectTypeIdOf(project));
  return entry ? &entry->type : nullptr;
}

void OpenProject(ModelPtr model_ptr, const core::ProjectInfo& project,
                 TaskScope tasks, State<int> version) {
  Model& m = *model_ptr;
  // Stage timing (user 2026-12-18: opening a project after 绳包
  // import is very slow): materialize / tree scan / entry open are
  // logged separately so the slow stage is named, not guessed.
  const auto open_started = std::chrono::steady_clock::now();
  auto stage_ms = [&open_started] {
    return std::to_string(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - open_started)
            .count());
  };
  m.current_project = project;
  // Plugin project SDK 绳包 (user 2026-12-19): materialize/update
  // 绳包/插件SDK synchronously (embedded ~30 KB, no payload wait)
  // before the tree scan, so a fresh plugin project opens with the
  // host interface declarations + docs visible in the structure
  // tree, and an old project picks up the iterated SDK contents.
  if (project.template_id == "tieapp_plugin" ||
      project.project_type == "tiehuxer.plugin") {
    // Old-layout plugin projects (root main.t) migrate to
    // 源代码/初始代码.t on open, before the tree scan / entry open.
    std::vector<std::string> migrate_notes;
    std::string migrate_error;
    const bool migrate_ok = plugin::MigratePluginProjectLayout(
        project.path, &migrate_notes, &migrate_error);
    ProbeLog("plugin_layout_migrate ok=" +
             std::string(migrate_ok ? "1" : "0") +
             (migrate_notes.empty() ? "" : " migrated=1") +
             (migrate_ok ? "" : " error=" + migrate_error));
    if (!migrate_ok) m.status = migrate_error;
    else if (!migrate_notes.empty()) m.status = migrate_notes[0];
    std::string sdk_error;
    const bool sdk_ok =
        core::EnsurePluginSdkLib(project.path, &sdk_error);
    ProbeLog("plugin_sdk_lib ok=" + std::string(sdk_ok ? "1" : "0") +
             (sdk_ok ? "" : " error=" + sdk_error));
    if (!sdk_ok) m.status = "插件SDK绳包加载失败：" + sdk_error;
  }
  // Default basic-library load (user 2026-12-18): builtin 绳包
  // materializes under the project 绳包/ directory, but copying
  // 79 .t + extra_java + 依赖库 aars to FUSE shared storage (plus
  // first-run payload extraction) took seconds on the UI thread
  // and blocked opening (user video 2026-12-18 20:49). Open the
  // editor immediately; materialize on a worker and refresh the
  // tree when done. Builds fall back to the payload copy until
  // the project copy lands (compiler.cpp), so nothing waits.
  {
    // Which builtin basic library loads follows the type's
    // declared build_target; ProjectKind is only the legacy
    // fallback for projects whose manager is not registered.
    // A type declaring no host build target loads none (never
    // guess 安卓基本库 for an unknown type).
    const plugin::ProjectTypeDecl* decl = DeclForProject(m, project);
    const std::string build_target =
        decl ? decl->build_target : std::string{};
    const core::ProjectKind kind = core::ResolveProjectKind(
        project.project_type, project.template_id);
    const bool linux = build_target == "linux_elf" ||
                       (build_target.empty() && !decl &&
                        kind == core::ProjectKind::Linux);
    const bool web = build_target == "webpage" ||
                     (build_target.empty() && !decl &&
                      kind == core::ProjectKind::Web);
    const bool android =
        build_target == "apk_activity" ||
        build_target == "apk_native" ||
        (build_target.empty() && !decl &&
         kind == core::ProjectKind::Android);
    const std::string lib_name =
        linux ? "Linux基本库" : web ? "网页基本库" : "安卓基本库";
    // Always verify in the background, not only when missing:
    // 绳包 read-only rule -- a copy edited outside the editor is
    // restored from the official payload (editor still opens
    // immediately; the tree refreshes only when something was
    // materialized/restored).
    if ((linux || web || android) &&
        !m.materializing_libs.count(project.path)) {
      m.materializing_libs.insert(project.path);
      const std::string project_path = project.path;
      const std::string fallback_dir = m.data_dir;
      // HUI template projects reference HuxerUI基本库 from
      // creation (user 2026-12-24): materialize it in the same
      // async pass so designer palette (48) and --hui build work
      // without a manual 引用 step. Other projects stay opt-in.
      const bool hui_template =
          project.template_id == "tieapp_hui_default";
      // Same UI-thread class priming as payload prewarm: the
      // materialize worker calls ensurePayload through JNI.
      (void)CallInstallService("nativeLibraryDir", {});
      ProbeLog("builtin_lib_async_start name=" + lib_name);
      tasks.Launch([model_ptr, tasks, version, project_path, lib_name,
                    linux, web, fallback_dir,
                    hui_template]() -> Task<void> {
        const auto started = std::chrono::steady_clock::now();
        struct Outcome {
          bool ok;
          bool restored;
          std::string error;
        };
        const Outcome outcome = co_await RunWorker(
            [project_path, linux, web, fallback_dir,
             hui_template]() -> Outcome {
              std::string files_dir = fallback_dir;
              // First launch after an upgrade (device 2026-12-24
              // payload1224): ensurePayload can fail/return empty
              // while the old extracted tree is still in place;
              // silently materializing from it copied the stale
              // HUI rope (20 .t, no 桥传输.t) into a fresh project.
              // Retry once, then fail by name instead of copying
              // a stale official tree.
              std::string payload;
              std::string status, ms, version_stamp, dir;
              for (int attempt = 0; attempt < 2; ++attempt) {
                payload = CallInstallService("ensurePayload", {});
                std::istringstream fields(payload);
                status.clear();
                dir.clear();
                fields >> status >> ms >> version_stamp >> dir;
                if ((status == "ok" || status == "cached") &&
                    !dir.empty()) {
                  break;
                }
              }
              if ((status == "ok" || status == "cached") &&
                  !dir.empty()) {
                files_dir = dir;
              } else {
                return {false, false,
                        "载荷解压未就绪（拒绝用旧载荷物化）：" +
                            (payload.empty() ? std::string("无返回")
                                             : payload)};
              }
              std::string error;
              bool restored = false;
              bool ok = core::EnsureBuiltinBasicLib(
                  project_path, files_dir + "/compiler",
                  linux ? core::BasicLibKind::Linux
                        : web ? core::BasicLibKind::Webpage
                              : core::BasicLibKind::Android,
                  &error, &restored);
              if (ok && hui_template) {
                bool hui_restored = false;
                ok = core::EnsureHuiLib(project_path,
                                        files_dir + "/compiler",
                                        &error, &hui_restored);
                restored = restored || hui_restored;
              }
              return {ok, restored, error};
            });
        const auto ms = std::chrono::duration_cast<
                            std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - started)
                            .count();
        ProbeLog("builtin_lib_async_done name=" + lib_name +
                 " ok=" + (outcome.ok ? "1" : "0") +
                 " restored=" + (outcome.restored ? "1" : "0") +
                 " ms=" + std::to_string(ms) +
                 (outcome.ok ? "" : " error=" + outcome.error));
        model_ptr->materializing_libs.erase(project_path);
        if (!outcome.ok) {
          model_ptr->status = "基本库加载失败：" + outcome.error;
        } else if (outcome.restored &&
                   model_ptr->current_project.path == project_path &&
                   model_ptr->page == Page::Editor) {
          // Refresh tree so 绳包/安卓基本库 appears; keep the
          // user's collapse state, add lib subdirs collapsed.
          model_ptr->file_tree =
              Store(*model_ptr).ListFiles(project_path);
          for (const auto& child : model_ptr->file_tree.children) {
            if (!child.is_dir || child.name != "绳包") continue;
            for (const auto& lib : child.children) {
              if (!lib.is_dir) continue;
              for (const auto& sub : lib.children) {
                if (sub.is_dir)
                  model_ptr->collapsed_dirs.insert(sub.path);
              }
            }
          }
        }
        version.Update([](int& v) { ++v; });
      });
    }
  }
  ProbeLog("open_stage materialize_ms=" + stage_ms() +
           " async=1");
  m.file_tree = Store(m).ListFiles(project.path);
  ProbeLog("open_stage listfiles_ms=" + stage_ms());
  m.tabs.Clear();
  m.documents.clear();
  m.pending_close = -1;
  m.show_find = false;
  m.drawer_open = false;
  // Original structure drawer: root + 源代码 + 绳包 expanded
  // (dump drawer_left2); build/ shown but starts collapsed
  // (pre-seeded even before it exists, so a first build does
  // not flood the drawer on refresh). Lib dirs under
  // 绳包/ stay expanded but their children （源代码/依赖库/
  // extra_java/extra_xml) start collapsed, as in the original
  // frames -- otherwise the 79-file basic library floods the tree.
  m.collapsed_dirs = {project.path + "/build"};
  for (const auto& child : m.file_tree.children) {
    if (!child.is_dir || child.name != "绳包") continue;
    for (const auto& lib : child.children) {
      if (!lib.is_dir) continue;
      for (const auto& sub : lib.children) {
        if (sub.is_dir) m.collapsed_dirs.insert(sub.path);
      }
    }
  }
  m.tree_menu_path.clear();
  m.tree_create_parent.clear();
  m.tree_create_error.clear();
  m.rename_error.clear();
  m.confirm_error.clear();
  m.tree_dialog_return_drawer = false;
  m.editor_menu.clear();
  m.show_log_sheet = false;
  m.notification.clear();
  ProbeLog("open_project name=" + project.name);
  {
    const std::string entry = core::TemplateEntryFile(project.template_id);
    OpenFile(m, project.path + "/" + entry,
             entry.substr(entry.find_last_of('/') + 1));
  }
  m.compile_log.clear();
  // Build target is resolved at build time from the run
  // configuration / project type declaration (ResolveBuildDispatch).
  m.page = Page::Editor;
  ProbeLog("open_stage total_ms=" + stage_ms() +
           " name=" + project.name);
}

// Run configuration persistence: one line per project type,
// "<project_type>\t<qualified registry id>". Legacy single-value
// files (debug/release or a qualified android id) map to
// tiecode.android. The current configuration is resolved inside
// the current project type's declared configs only -- a persisted
// android config never leaks into a Linux/web project (user
// screenshots 2026-12-19: Linux/web showed the android sheet).
std::map<std::string, std::string> LoadRunConfigIds(
    const std::string& data_dir) {
  std::map<std::string, std::string> ids;
  std::ifstream in(data_dir + "/run-config.txt");
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    const std::size_t tab = line.find('\t');
    if (tab != std::string::npos) {
      std::string value = line.substr(tab + 1);
      if (value.rfind("tiehuxer.builtin/", 0) == 0)
        value = "tiehuxer.builtin.cn-manager/" + value.substr(17);
      ids[line.substr(0, tab)] = value;
    } else if (line == "release") {
      ids["tiecode.android"] = "tiehuxer.builtin.cn-manager/release";
    } else if (line == "debug") {
      ids["tiecode.android"] = "tiehuxer.builtin.cn-manager/debug";
    } else if (line.rfind("tiehuxer.builtin/", 0) == 0) {
      // Pre-P3 qualified ids named the host builtin table; the same
      // configs now live in the builtin manager package.
      ids["tiecode.android"] =
          "tiehuxer.builtin.cn-manager/" + line.substr(17);
    } else {
      ids["tiecode.android"] = line;
    }
  }
  return ids;
}
void SaveRunConfigIds(
    const std::string& data_dir,
    const std::map<std::string, std::string>& ids) {
  std::ofstream out(data_dir + "/run-config.txt", std::ios::trunc);
  for (const auto& [type, id] : ids) out << type << '\t' << id << '\n';
}

// Current project's type id: recorded project_type, else derived
// from its template (projects created before the field existed).
std::string CurrentProjectType(const Model& m) {
  return ProjectTypeIdOf(m.current_project);
}

// Declared run configurations for the current project type.
std::vector<plugin::RunConfigEntry> CurrentRunConfigs(const Model& m) {
  return plugin::QueryRunConfigs(m.run_registry,
                                 CurrentProjectType(m));
}

// Resolved current configuration: the persisted selection for this
// project type when it is still declared, else the type's first
// declared configuration (sheet order). Nullopt when the type's
// manager declares none.
std::optional<plugin::RunConfigEntry> ResolveCurrentRunConfig(
    const Model& m) {
  const auto configs = CurrentRunConfigs(m);
  const auto it = m.run_config_ids.find(CurrentProjectType(m));
  if (it != m.run_config_ids.end()) {
    for (const auto& entry : configs) {
      if (entry.QualifiedId() == it->second) return entry;
    }
  }
  if (!configs.empty()) return configs.front();
  return std::nullopt;
}

// 还原异常信息: retained sheet item, not wired yet, says so
// plainly （更新到设计器 is wired in run_compile, P4b). Build actions trigger the
// build directly in the sheet handler and also become the current
// configuration; plugin run configs wait for the execution layer.
void RunConfigAction(Model& m, const std::string& action) {
  ProbeLog("run_config action=" + action);
  m.notification = action + "暂未接入";
}

// Top-bar run-configuration title: the resolved current config of
// the current project type, straight from its declaration.
std::string CurrentRunConfigTitle(const Model& m) {
  if (const auto entry = ResolveCurrentRunConfig(m)) {
    return entry->decl.title;
  }
  return "运行配置";
}

std::string ShellQuote(const std::string& value) {
  std::string quoted = "'";
  for (const char c : value) {
    if (c == '\'') {
      quoted += "'\\''";
    } else {
      quoted += c;
    }
  }
  quoted += "'";
  return quoted;
}

// Terminal full page (src/terminal/terminal_page.h): the editor
// dots-menu 终端 item and the long-press 在终端运行 item land here;
// the log panel 终端 tab embeds TerminalPanel instead. Sessions
// live in the terminal model, so leaving keeps shells running.
void OpenTerminalPage(Model& m) {
  ProbeLog("open_terminal from=" + std::string(PageName(m.page)));
  if (m.page != Page::Terminal) m.terminal_return_page = m.page;
  m.editor_menu.clear();
  m.page = Page::Terminal;
}

// 绳包管理 page (src/tie_lib_page.*): editor dots menu 安装绳包 opens
// it in install mode, 管理绳包 in list mode; both return to the editor
// with the file tree refreshed (link/unlink change 绳包/).
void OpenTieLibPage(Model& m, bool install_mode) {
  if (!m.tie_lib_page) {
    m.tie_lib_page = tie_lib_page::MakeTieLibPageState(m.storage_root);
  }
  m.tie_lib_page->project_path = m.current_project.path;
  m.tie_lib_page->project_name = m.current_project.name;
  m.tie_lib_page->payload_root = m.data_dir + "/compiler";
  m.tie_lib_page->show_install = install_mode;
  if (install_mode) {
    // Legacy import/ candidates only (compat read, not created).
    m.tie_lib_page->candidates =
        m.tie_lib_page->manager().ScanImportCandidates();
  }
  if (m.page != Page::TieLibs) m.lib_return_page = m.page;
  m.editor_menu.clear();
  m.page = Page::TieLibs;
  ProbeLog(std::string("open_tie_libs install=") +
           (install_mode ? "1" : "0"));
}

bool SaveTab(Model& m, std::size_t index, std::string* error) {
  if (index >= m.tabs.tabs().size()) return false;
  const core::EditorTab tab = m.tabs.tabs()[index];
  // 绳包 read-only rule: never write into a 绳包 copy, even if a
  // document somehow became dirty (read-only editor is the first
  // line; this is the guarantee).
  if (core::IsTieLibPath(m.current_project.path, tab.path)) {
    if (error) *error = "绳包只读，不能修改";
    m.tabs.SetDirty(tab.path, false);
    return false;
  }
  auto it = m.documents.find(tab.path);
  if (it == m.documents.end()) return false;
  // Write to a sibling temp file and rename over the target. A
  // large file's document is mmap-backed (OpenFile/FromFile):
  // truncating the target in place under the live mapping would
  // SIGBUS on the next access past the new EOF, and the mapping
  // would silently track later writes. Rename swaps in a new
  // inode; the mapping keeps the old contents, which is exactly
  // the pre-save text the piece tree references. It also makes
  // every save crash-atomic. (A symlinked target is replaced
  // itself rather than followed; project files are plain files.)
  const std::filesystem::path target(tab.path);
  const std::filesystem::path temp =
      target.parent_path() /
      ("." + target.filename().string() + ".tiehuxer-save-tmp");
  if (!Store(m).WriteFile(temp.string(), it->second.GetText(), error)) {
    return false;
  }
  std::error_code ec;
  std::filesystem::rename(temp, target, ec);
  if (ec) {
    std::error_code remove_ec;
    std::filesystem::remove(temp, remove_ec);
    if (error) *error = "写入失败：" + tab.path;
    return false;
  }
  m.tabs.SetDirty(tab.path, false);
  return true;
}

bool SaveActive(Model& m, std::string* error) {
  return SaveTab(m, m.tabs.active_index(), error);
}

// ---- 设计器 wiring (P4b/P4c, src/designer/designer_page.*) ----
// First-run 约束须知 seen flag lives in the data dir (same flag-file
// form as open-log-page); the designer page owns everything else.
bool DesignerNoticeSeen(Model& m) {
  std::error_code ec;
  return std::filesystem::exists(
      std::filesystem::path(m.data_dir) / "designer-notice-seen", ec);
}

// Clear editor selection + its toolbar state (user video
// 2026-12-23: 退出布局设计后选择文字工具栏残留).  Long-press
// 设计布局 first selects the word (SelectionChanged sets
// selection_mode, the 选择文字 top bar); opening the designer
// unmounts CodeEditor and returning builds a fresh controller
// (editor_attached reset in RootScreen) with no selection, but
// selection_mode lived on in Model and the fresh session emits
// no SelectionChanged to reset it, so the bar reappeared over
// an unselected document.  Collapse the live selection while
// the session is still mounted (same form as the 退出选择
// button; a detached controller no-ops) and reset the model
// flags the bar / long-press menu render from.
void ClearEditorSelectionState(Model& m) {
  if (m.selection_mode || m.editor_long_menu) {
    ProbeLog("editor_selection_clear");
  }
  if (const auto pos = m.editor_controller.GetCursorPosition()) {
    m.editor_controller.SetCursorPosition(*pos);
  }
  m.selection_mode = false;
  m.editor_long_menu = false;
}

designer_page::DesignerCallbacks MakeDesignerCallbacks(
    ModelPtr model, TaskScope tasks, State<int> version) {
  designer_page::DesignerCallbacks callbacks;
  callbacks.on_back = [model, version] {
    ClearEditorSelectionState(*model);
    model->page = model->designer_return_page;
    ProbeLog("designer_back page=" +
             std::string(PageName(model->page)));
    // Page mutation must recompose on its own (run8/run9: clean
    // ‹ 返回 exit changed the model but not the screen).
    version.Update([](int& v) { ++v; });
  };
  // Designer writes sync the editor document so a later editor
  // save cannot overwrite the layout with stale text.
  callbacks.on_saved = [model](const std::string& path,
                               const std::string& text) {
    if (model->documents.count(path)) {
      model->documents[path] = ce::Document(text);
      model->tabs.SetDirty(path, false);
    }
  };
  callbacks.on_jump_event = [model, tasks, version](
                                const std::string& path,
                                std::size_t byte_pos) {
    std::string text;
    Store(*model).ReadFile(path, &text);
    int line = 0;
    std::size_t line_start = 0;
    for (std::size_t i = 0; i < byte_pos && i < text.size(); ++i) {
      if (text[i] == '\n') {
        ++line;
        line_start = i + 1;
      }
    }
    model->page = Page::Editor;
    NavJump(model, tasks, version, path, line,
            static_cast<int>(byte_pos - line_start), "事件");
  };
  callbacks.on_custom_devices = [model](const std::string& text) {
    std::ofstream out(std::filesystem::path(model->data_dir) /
                          "designer-devices.txt",
                      std::ios::binary | std::ios::trunc);
    out << text;
  };
  callbacks.on_notice_seen = [model] {
    std::ofstream out(std::filesystem::path(model->data_dir) /
                      "designer-notice-seen");
    out << "1\n";
  };
  callbacks.on_probe = [](const std::string& event) { ProbeLog(event); };
  return callbacks;
}


// Component-tier plugin declarations -> designer-neutral source
// decls (unified registry): the host is the only place that sees
// both plugin manifest types and designer core types.
std::vector<designer_page::PluginComponentInput>
PluginComponentInputs(Model& m) {
  namespace designer = tiehuxer::designer;
  MaybeRefreshPluginRegistries(m);
  std::vector<designer_page::PluginComponentInput> inputs;
  for (const plugin::DesignerComponentEntry& entry :
       m.designer_component_registry.entries) {
    designer_page::PluginComponentInput* input = nullptr;
    for (auto& existing : inputs)
      if (existing.plugin_id == entry.plugin_id) input = &existing;
    if (!input) {
      inputs.push_back({entry.plugin_id, {}});
      input = &inputs.back();
    }
    const plugin::DesignerComponentDecl& decl = entry.decl;
    designer::ComponentSourceDecl out;
    out.kind = decl.name;
    out.title = decl.title;
    out.category = decl.category;
    out.container = decl.container;
    out.draggable = decl.draggable;
    out.layout_mode = decl.layout_mode;
    out.preview_shape = decl.preview_shape;
    out.preview_corner = decl.preview_corner;
    out.preview_tokens.primary = designer::HexToArgb(decl.preview_primary);
    out.preview_tokens.on_primary =
        designer::HexToArgb(decl.preview_on_primary);
    out.preview_tokens.text = designer::HexToArgb(decl.preview_text);
    for (const plugin::ComponentPropertyDecl& property :
         decl.properties) {
      designer::PropSchema schema;
      schema.name = property.name;
      schema.group = property.group.empty() ? "其他" : property.group;
      schema.owner = decl.name;
      if (property.type == "boolean") {
        schema.type = "逻辑型";
        schema.editor = designer::EditorKind::Boolean;
        schema.default_value =
            designer::Value::Bool(property.default_value.boolean);
      } else if (property.type == "integer") {
        schema.type = "整数";
        schema.editor = designer::EditorKind::Integer;
        schema.default_value =
            designer::Value::Int(property.default_value.integer);
      } else if (property.type == "number") {
        schema.type = "小数";
        schema.editor = designer::EditorKind::Decimal;
        schema.default_value =
            designer::Value::Dec(property.default_value.number);
      } else if (property.type == "enum") {
        schema.type = "枚举";
        schema.editor = designer::EditorKind::Enum;
        schema.enum_options = property.options;
        schema.enum_labels = property.options;
        schema.default_value =
            designer::Value::TextOf(property.default_value.str);
      } else {
        schema.type = "文本";
        schema.editor = designer::EditorKind::Text;
        schema.default_value =
            designer::Value::TextOf(property.default_value.str);
      }
      out.props.push_back(std::move(schema));
    }
    for (const plugin::ComponentEventDecl& event : decl.events) {
      designer::EventSchema schema;
      schema.name = event.name;
      schema.owner = decl.name;
      schema.params = event.params;
      schema.return_type = event.return_type;
      out.events.push_back(std::move(schema));
    }
    input->components.push_back(std::move(out));
  }
  return inputs;
}

bool OpenDesignerFile(Model& m, const std::string& path) {
  if (core::IsTieLibPath(m.current_project.path, path)) {
    m.notification = "绳包只读，不能设计布局";
    return false;
  }
  // Save a dirty editor tab for the same file first: the designer
  // parses what is on disk and its fingerprint must match it.
  for (std::size_t i = 0; i < m.tabs.tabs().size(); ++i) {
    if (m.tabs.tabs()[i].path == path && m.tabs.tabs()[i].dirty) {
      std::string error;
      if (!SaveTab(m, i, &error)) {
        m.notification = "打开设计器前保存失败：" + error;
        return false;
      }
    }
  }
  std::string text;
  if (!Store(m).ReadFile(path, &text)) {
    m.notification = "打开设计器失败：无法读取文件";
    return false;
  }
  if (!m.designer) m.designer = designer_page::MakeDesignerState();
  {
    std::string devices_text;
    std::ifstream in(std::filesystem::path(m.data_dir) /
                     "designer-devices.txt");
    if (in) {
      std::ostringstream buffer;
      buffer << in.rdbuf();
      devices_text = buffer.str();
    }
    m.designer->custom_devices =
        tiehuxer::designer::ui::ParseCustomDevices(devices_text);
  }
  // Generic designer discovery (user 2026-12-24): every enabled
  // rope package carrying 组件元数据.json contributes its
  // components; no library name is hardcoded (HUI included).
  std::vector<designer_page::MetadataLibInput> metadata_libs;
  for (const core::ProjectTieLibRef& ref :
       core::ListProjectTieLibs(m.current_project.path)) {
    if (!ref.enabled || !ref.present) continue;
    const std::string lib_dir =
        m.current_project.path + "/绳包/" + ref.name;
    std::string json;
    if (!Store(m).ReadFile(lib_dir + "/组件元数据.json", &json) ||
        json.empty())
      continue;
    // Slim preview layers reference vertices in the sibling
    // 源代码/组件.t instead of copying points into metadata;
    // pass it along when present (absent = old/inline metadata,
    // or a named load failure if references dangle).
    std::string component_source;
    Store(m).ReadFile(lib_dir + "/源代码/组件.t", &component_source);
    metadata_libs.push_back(
        {ref.name, std::move(json), std::move(component_source)});
  }
  std::string error;
  std::vector<std::string> component_conflicts;
  if (!designer_page::OpenDesigner(m.designer, path, text,
                                   DesignerNoticeSeen(m), &error,
                                   metadata_libs,
                                   PluginComponentInputs(m),
                                   &component_conflicts)) {
    m.notification = error;
    ProbeLog("designer_open_fail path=" + path);
    return false;
  }
  if (m.page != Page::Designer) m.designer_return_page = Page::Editor;
  ClearEditorSelectionState(m);
  m.page = Page::Designer;
  ProbeLog("designer_open file=" + m.designer->file_name +
           " class=" + m.designer->doc.class_name() +
           " nodes=" + std::to_string(m.designer->doc.nodes().size()) +
           " registries=" +
           std::to_string(m.designer->doc.active_registries().size()) +
           " plugin_components=" +
           std::to_string(m.designer->doc.plugin_registries().size()) +
           " component_conflicts=" +
           std::to_string(component_conflicts.size()));
  for (const std::string& conflict : component_conflicts)
    ProbeLog("designer_component_conflict " + conflict);
  return true;
}

bool IsDesignerSourceName(const std::string& path) {
  return path.size() > 2 &&
         path.compare(path.size() - 2, 2, ".t") == 0;
}

// Editor long-press 设计布局： the active file must be a .t source.
void OpenDesignerForActiveFile(Model& m) {
  const std::string path = ActivePath(m);
  if (path.empty() || !IsDesignerSourceName(path)) {
    m.notification = "设计布局只能打开 .t 窗口文件";
    return;
  }
  OpenDesignerFile(m, path);
}

// 添加事件/方法： opens the designer on the 事件 section of the
// right drawer (same stub generator, research §5.5).
void OpenDesignerForEvents(Model& m) {
  const std::string path = ActivePath(m);
  if (path.empty() || !IsDesignerSourceName(path)) {
    m.notification = "添加事件只能在 .t 窗口文件中使用";
    return;
  }
  if (OpenDesignerFile(m, path)) {
    m.designer->right_open = true;
    m.designer->SetMessage("选中组件后在「事件」区添加事件");
  }
}

// Run-config 更新到设计器： pick the project window file (first
// with a 根布局 declaration), re-parsing from disk.
void OpenDesignerForProject(Model& m) {
  if (m.current_project.path.empty()) {
    m.notification = "尚未打开工程";
    return;
  }
  std::vector<std::pair<std::string, std::string>> candidates;
  const std::filesystem::path source_dir =
      std::filesystem::path(m.current_project.path) / "源代码";
  std::error_code ec;
  for (const auto& entry :
       std::filesystem::recursive_directory_iterator(source_dir, ec)) {
    if (candidates.size() >= 200) break;
    if (!entry.is_regular_file(ec)) continue;
    const std::string path = entry.path().string();
    if (!IsDesignerSourceName(path)) continue;
    std::string text;
    if (Store(m).ReadFile(path, &text))
      candidates.push_back({path, std::move(text)});
  }
  const int picked =
      tiehuxer::designer::ui::PickDesignerFileIndex(candidates);
  if (picked >= 0) {
    OpenDesignerFile(m, candidates[static_cast<std::size_t>(picked)].first);
    return;
  }
  const std::string entry = m.current_project.path + "/" +
                            core::TemplateEntryFile(
                                m.current_project.template_id);
  if (std::filesystem::exists(entry, ec)) {
    OpenDesignerFile(m, entry);
    return;
  }
  m.notification = "未找到窗口文件，无法打开设计器";
}

// Plugin-declared designer surface (designer_surface kind=drawlib):
// open the host drawn designer standalone on <project>/<model_dir>.
// The declaration names kind/title/model_dir only; which project
// types get this surface is the plugin's declaration, never a
// hardcoded type in the host.
void OpenDrawnDesignerSurface(
    Model& m, const plugin::DesignerSurfaceEntry& surface,
    const std::string& fallback_title) {
  if (m.current_project.path.empty()) {
    m.notification = "尚未打开工程";
    return;
  }
  if (!m.designer) m.designer = designer_page::MakeDesignerState();
  const std::string model_dir =
      m.current_project.path + "/" + surface.decl.model_dir;
  const std::string title = surface.decl.title.empty()
                                ? fallback_title
                                : surface.decl.title;
  std::string error;
  if (!designer_page::OpenDrawnDesigner(m.designer, model_dir, title,
                                        &error)) {
    m.notification = title + "失败：" + error;
    ProbeLog("designer_surface_open_fail plugin=" + surface.plugin_id +
             " dir=" + model_dir);
    return;
  }
  if (m.page != Page::Designer) m.designer_return_page = Page::Editor;
  ClearEditorSelectionState(m);
  m.page = Page::Designer;
  ProbeLog("designer_surface_open plugin=" + surface.plugin_id +
           " type=" + CurrentProjectType(m) + " dir=" + model_dir +
           " component=" + m.designer->drawn_editor.component_id);
}

TextStyle Style(float size, Color color, bool bold = false) {
  TextStyle style;
  style.font = Font::System(size);
  style.foreground = color;
  if (bold) style.font = Font::System(size).WithWeight(FontWeight::Bold);
  return style;
}

// Original interface icons (D-3 grant): vector drawables converted to
// SVG (theme fills become currentColor, tinted here per theme/state),
// raster assets used as-is. See research/ORIGINAL-ASSETS.md.
View OrigIcon(ImageResource resource, float size,
              std::optional<Color> tint = std::nullopt) {
  Image image(resource);
  image = std::move(image).Fit(ImageFit::Contain);
  if (tint) image = std::move(image).Tint(*tint);
  return std::move(image).With(Frame{.width = size, .height = size});
}

template <typename F>
View TapOrigIcon(ImageResource resource, const std::string& label, F on_click,
                 float size = 24.0F, std::optional<Color> tint = std::nullopt,
                 float frame_width = 0.0F, float frame_height = 0.0F) {
  Row row{OrigIcon(resource, size, tint)};
  row = std::move(row).With(
      CrossAlign(CrossAxisAlignment::Center),
      MainAlign(MainAxisAlignment::Center), Semantics{.label = label});
  if (frame_width > 0.0F || frame_height > 0.0F) {
    Frame frame;
    if (frame_width > 0.0F) frame.width = frame_width;
    if (frame_height > 0.0F) frame.height = frame_height;
    row = std::move(row).With(frame);
  }
  return std::move(row).OnClick(std::move(on_click));
}

// File-type icon by extension (original set: .t source blue </>,
// 绳包 red box, .bak grey cloud via ic_file_unknown, .tly layout).
ImageResource FileIconResource(const core::FileNode& node) {
  if (node.is_dir) {
    if (node.name == "绳包") return app::images::ic_tiecode_lib_dir;
    // A lib directory directly under 绳包/ is the yellow cube in
    // the original tree （安卓基本库/WebSocket通讯库 frames).
    if (std::filesystem::path(node.path).parent_path().filename() ==
        "绳包") {
      return app::images::ic_project_framework_lib;
    }
    return app::images::ic_directory;
  }
  const std::string name = node.name;
  auto ends = [&name](const char* suffix) {
    const std::string s = suffix;
    return name.size() >= s.size() &&
           name.compare(name.size() - s.size(), s.size(), s) == 0;
  };
  if (name == ".gitignore") return app::images::ic_file_gitignore;
  if (ends(".tly")) return app::images::ic_file_layout;
  if (ends(".json")) return app::images::ic_file_json;
  if (ends(".xml")) return app::images::ic_file_xml;
  if (ends(".zip") || ends(".jar") || ends(".apk"))
    return app::images::ic_file_zip;
  if (ends(".png") || ends(".jpg") || ends(".jpeg") || ends(".gif"))
    return app::images::ic_file_png;
  if (ends(".md")) return app::images::ic_file_markdown;
  if (ends(".java") || ends(".kt")) return app::images::ic_file_java;
  if (ends(".t")) return app::images::ic_tiecode_file_source;
  if (ends(".txt") || ends(".properties") || ends(".meta"))
    return app::images::ic_file_text;
  return app::images::ic_file_unknown;
}

// Secondary-page top bar (local_top_back_bar + device-measured forms):
// 45dp surface, back label「‹项目」etc. 16sp secondary at left 8, 2dp
// divider with side margins 8, title 16sp bold (left after the divider
// on measured pages; centered where titleCentered applies), 1px line
// + 5dp header below.
View BackBar(const Palette& p, const std::string& back_text,
             const std::string& title, bool centered,
             std::function<void()> on_back) {
  View title_view =
      Text(title).Style(Style(16.0F, p.text, true)).With(Grow());
  // UI-001: original back mark is the icon_back font glyph U+E679
  // (ink 7x12.5, left bearing 4.25), extracted as ic_back.svg; the
  // callers' leading text chevron is dropped. Back slot [8,56],
  // divider 2 with 8 margins, title x=73.9 (dumps/search_page).
  const std::string back_label =
      back_text.rfind("\u2039", 0) == 0 ? back_text.substr(3) : back_text;
  Image back_mark(app::images::ic_back);
  back_mark = std::move(back_mark).Fit(ImageFit::Contain);
  back_mark = std::move(back_mark).Tint(p.text_secondary);
  Row bar{
      Row{Row{}.With(Frame{.width = 4.25F}),
          std::move(back_mark).With(Frame{.width = 7.0F, .height = 12.5F}),
          Row{}.With(Frame{.width = 4.75F}),
          Text(back_label).Style(Style(16.0F, p.text_secondary))}
          // Left pad 10.65 puts the glyph ink (bearing 4.25) on
          // the 14.9 page margin; at 8 it read as贴边 (user frames
          // 1000554801-4804).
          .With(Padding(EdgeInsets{8.0F, 0.0F, 8.0F, 10.65F}),
                CrossAlign(CrossAxisAlignment::Center),
                Semantics{.label = "返回"})
          .OnClick(std::move(on_back)),
      // Divider 2 with 8 margins as explicit spacers: padding on
      // the 2-wide frame was swallowed, title sat at x~64 instead
      // of the original 73.9.
      Row{Row{}.With(Frame{.width = 8.0F}),
          Row{}.With(Frame{.width = 2.0F, .height = 11.0F},
                     Background{p.divider}),
          Row{}.With(Frame{.width = 8.0F})}
          .With(CrossAlign(CrossAxisAlignment::Center)),
      std::move(title_view),
  };
  if (centered) {
    // True centering: overlay the title over the whole bar width.
    return Column{
        Stack{
            std::move(bar).With(Frame{.height = 45.0F},
                                CrossAlign(CrossAxisAlignment::Center),
                                Background{p.surface}),
            Row{Text(title).Style(Style(16.0F, p.text, true))}
                .With(Frame{.height = 45.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center)),
        }
            .With(Align(HorizontalAlignment::Stretch,
                        VerticalAlignment::Stretch)),
        Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
        Row{}.With(Frame{.height = 5.0F}, Background{p.background}),
    }
        .With(CrossAlign(CrossAxisAlignment::Stretch));
  }
  return Column{
      std::move(bar).With(Frame{.height = 45.0F},
                          CrossAlign(CrossAxisAlignment::Center),
                          Background{p.surface}),
      Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
      Row{}.With(Frame{.height = 5.0F}, Background{p.background}),
  }
      .With(CrossAlign(CrossAxisAlignment::Stretch));
}

// QiUI.ButtonPrimary: full-round primary, white 16sp text.
template <typename F>
View PrimaryButton(const Palette& p, const std::string& label, float height,
                   F on_click) {
  // UI-006: callers add side Padding as the button margin; Padding
  // on the painted view itself is covered by its Background (the
  // pill went full-width flush, user frame 1000553720). The outer
  // unpainted Column carries caller padding and stretches the
  // painted inner Row full width. No Grow: a Grow inside a
  // single-child wrapper leaks to the vertical parent Column and
  // the pill expands to fill the sheet (2026-12-18 regression,
  // research/UI-REGRESSION-AUDIT-STATIC.md B1).
  return Column{Row{Text(label).Style(Style(16.0F, p.on_primary))}
                    .With(Frame{.height = height},
                          CrossAlign(CrossAxisAlignment::Center),
                          MainAlign(MainAxisAlignment::Center),
                          Background{p.primary},
                          CornerRadius(height / 2.0F),
                          Semantics{.label = label})
                    .OnClick(std::move(on_click))}
      .With(CrossAlign(CrossAxisAlignment::Stretch));
}

// QiSwitchButton (original settings 夜间模式）: outlined pill
// 54.8x32, white track + light border when off with a small ring
// at the right end, primary track when on; white thumb with shadow.
template <typename F>
View SwitchView(const Palette& p, bool on, const std::string& label,
                F on_toggle, const char* identifier = "") {
  View thumb =
      Row{}.With(Frame{.width = 26.0F, .height = 26.0F},
                 Background{Color::Rgb(255, 255, 255)},
                 Border{.color = p.divider, .width = 1.0F},
                 CornerRadius(13.0F),
                 Shadow{.color = Color::Rgb(0, 0, 0, 0.18F),
                        .offset = {0.0F, 1.0F},
                        .blur_radius = 3.0F});
  View ring = Row{}.With(
      Frame{.width = 10.0F, .height = 10.0F},
      Border{.color = p.dark ? p.muted : Color::Rgb(200, 200, 200),
             .width = 1.5F},
      CornerRadius(5.0F));
  // Fixed spacers, never Spacer(): a Grow inside the switch leaks
  // through the Row to the parent row's main axis and the switch
  // expands to fill it (plugin page switch overflowed the card,
  // user 2026-12-20). Track inner width = 54.8 - 2*2 padding.
  std::vector<View> cells;
  if (on) {
    cells.push_back(Row{}.With(Frame{.width = 24.8F}));
    cells.push_back(std::move(thumb));
  } else {
    cells.push_back(std::move(thumb));
    cells.push_back(Row{}.With(Frame{.width = 10.8F}));
    cells.push_back(std::move(ring));
    cells.push_back(Row{}.With(Frame{.width = 4.0F}));
  }
  return Row(std::move(cells))
      .With(Frame{.width = 54.8F, .height = 35.0F},
            Padding(EdgeInsets{0.0F, 2.0F, 0.0F, 2.0F}),
            CrossAlign(CrossAxisAlignment::Center),
            Background{on ? p.primary : p.surface},
            Border{.color = on ? p.primary : p.divider, .width = 1.0F},
            CornerRadius(17.5F),
            Semantics{.label = label,
                      .identifier = CscIdentifier(identifier)})
      .OnClick(std::move(on_toggle));
}

// File tree rows (original structure drawer: root project folder,
// build/源代码/绳包 children, .t blue </> with disclosure arrow,
// row 42, indent ~15/level; .gitignore/project.meta/.git hidden,
// build/ shown collapsed like the original).
// Long-press opens the entry menu (新建文件/文件夹/重命名/删除).

// Loads a lazy 绳包 library subtree (children_loaded=false) into
// the tree on first expand; no-op for already-scanned nodes.
bool EnsureTreeChildren(Model& m, const std::string& path) {
  std::function<bool(core::FileNode&)> visit =
      [&](core::FileNode& node) -> bool {
    if (node.path == path) {
      if (node.is_dir && !node.children_loaded) {
        const auto started = std::chrono::steady_clock::now();
        node.children = Store(m).ListFiles(path, false).children;
        node.children_loaded = true;
        ProbeLog("tree_lazy_load path=" + path + " ms=" +
                 std::to_string(
                     std::chrono::duration_cast<
                         std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - started)
                         .count()));
      }
      return true;
    }
    for (auto& child : node.children) {
      if (visit(child)) return true;
    }
    return false;
  };
  return visit(m.file_tree);
}

void AppendFileRows(std::vector<View>& rows, const core::FileNode& node,
                    int depth, ModelPtr model, State<int> version,
                    const Palette& p) {
  if (depth > 0 && core::TreeEntryHidden(node.name)) return;
  const core::FileNode snapshot = node;
  const bool collapsed = model->collapsed_dirs.count(node.path) > 0;
  const bool is_t_file =
      !node.is_dir && node.name.size() > 2 &&
      node.name.compare(node.name.size() - 2, 2, ".t") == 0;
  std::vector<View> cells;
  cells.push_back(
      Row{}.With(Frame{.width = static_cast<float>(depth) * 13.0F}));
  if (node.is_dir || is_t_file) {
    cells.push_back(
        Row{OrigIcon(node.is_dir && !collapsed
                         ? app::images::ic_arrow_down
                         : app::images::ic_arrow_right,
                     18.0F, p.text_secondary)}
            .With(Frame{.width = 28.0F, .height = 28.0F},
                  CrossAlign(CrossAxisAlignment::Center),
                  MainAlign(MainAxisAlignment::Center),
                  Semantics{.label = collapsed ? "展开" : "收起"})
            .OnClick([model, version, snapshot] {
              if (snapshot.is_dir) {
                if (model->collapsed_dirs.count(snapshot.path)) {
                  EnsureTreeChildren(*model, snapshot.path);
                  model->collapsed_dirs.erase(snapshot.path);
                } else {
                  model->collapsed_dirs.insert(snapshot.path);
                }
              } else if (IsBinaryEntryName(snapshot.name)) {
                model->notification =
                    "不支持打开此文件类型：" + snapshot.name;
              } else {
                OpenFile(*model, snapshot.path, snapshot.name);
                model->drawer_open = false;
              }
              version.Update([](int& v) { ++v; });
            }));
  } else {
    cells.push_back(Row{}.With(Frame{.width = 28.0F}));
  }
  cells.push_back(
      Row{OrigIcon(FileIconResource(node), 22.0F)}
          .With(Frame{.width = 32.0F, .height = 32.0F},
                CrossAlign(CrossAxisAlignment::Center),
                MainAlign(MainAxisAlignment::Center)));
  cells.push_back(Text(node.name)
                      .Style(Style(13.0F, p.text))
                      .With(Grow(),
                            Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 2.0F})));
  rows.push_back(
      Row(std::move(cells))
          .With(Frame{.height = 32.0F},
                CrossAlign(CrossAxisAlignment::Center),
                Semantics{.label = node.name})
          .OnClick([model, version, snapshot] {
            if (!snapshot.is_dir) {
              if (IsBinaryEntryName(snapshot.name)) {
                model->notification =
                    "不支持打开此文件类型：" + snapshot.name;
                ProbeLog("tree_open_binary_refused file=" +
                         snapshot.name);
              } else {
                OpenFile(*model, snapshot.path, snapshot.name);
                model->drawer_open = false;
                ProbeLog("tree_open file=" + snapshot.name);
              }
            } else if (model->collapsed_dirs.count(snapshot.path)) {
              EnsureTreeChildren(*model, snapshot.path);
              model->collapsed_dirs.erase(snapshot.path);
            } else {
              model->collapsed_dirs.insert(snapshot.path);
            }
            version.Update([](int& v) { ++v; });
          })
          .With(LongPressGesture{})
          .On<LongPressEvents::Started>(
              [model, version, snapshot](const LongPressEvent& event) {
                model->tree_menu_path = snapshot.path;
                model->tree_menu_x = event.window_position.x;
                model->tree_menu_y = event.window_position.y;
                model->tree_menu_opened_ms =
                    std::chrono::duration_cast<
                        std::chrono::milliseconds>(
                        std::chrono::steady_clock::now()
                            .time_since_epoch())
                        .count();
                ProbeLog("tree_menu path=" + snapshot.path);
                version.Update([](int& v) { ++v; });
              })
          // Restart the scrim guard at finger release: a hold
          // longer than the guard would otherwise let the
          // release click close the menu it just opened.
          .On<LongPressEvents::Ended>(
              [model](const LongPressEvent&) {
                model->tree_menu_opened_ms =
                    std::chrono::duration_cast<
                        std::chrono::milliseconds>(
                        std::chrono::steady_clock::now()
                            .time_since_epoch())
                        .count();
                ProbeLog("tree_menu_release");
              })
          .On<LongPressEvents::Canceled>(
              [model](const LongPressEvent&) {
                model->tree_menu_opened_ms =
                    std::chrono::duration_cast<
                        std::chrono::milliseconds>(
                        std::chrono::steady_clock::now()
                            .time_since_epoch())
                        .count();
              })
          .Key(node.path));
  if (node.is_dir && !collapsed) {
    for (const auto& child : node.children) {
      AppendFileRows(rows, child, depth + 1, model, version, p);
    }
  }
}

// Bundled Consolas (original assets/fonts/consolas.ttf, UI-002):
// the editor's 默认字体. Loaded once through the resource service;
// any failure falls back to the platform monospace rather than
// breaking the editor.
FontFamily ConsolasFamily() {
  static std::optional<FontFamily> cached;
  static bool tried = false;
  if (!tried) {
    tried = true;
    try {
      cached = FontFamily::FromResources(
          {app::raw::fonts_consolas_ttf});
    } catch (const std::exception& error) {
      ProbeLog(std::string("consolas_load_fail ") + error.what());
    }
  }
  // Not value_or: its argument would construct Monospace() on
  // every call even when the cached Consolas is present.
  if (cached) return *cached;
  return FontFamily::Monospace();
}

// Editor theme from the original editor-light/dark.ref files (now in
// resources/raw/themes/, D-3 grant); values below are the .ref ARGB
// ints decoded. Style indices 1-12 are Lib-CodeEditor/SweetLine slots.
// UI-039: user color overrides (取色弹窗， Settings::editor_colors)
// replace the .ref defaults slot by slot.
ce::EditorTheme TieEditorTheme(
    bool dark,
    const std::map<std::string, std::string>& overrides = {}) {
  ce::EditorTheme theme =
      dark ? ce::EditorTheme::Dark() : ce::EditorTheme::Light();
  auto rgb = [](int r, int g, int b) { return Color::Rgb(r, g, b); };
  if (!dark) {
    theme.background_color = rgb(255, 255, 255);
    theme.gutter_background = rgb(255, 255, 255);
    theme.text_color = rgb(36, 41, 46);
    theme.line_number_color = rgb(190, 192, 193);
    theme.current_line_number_color = rgb(190, 192, 193);
    theme.split_line_color = rgb(221, 221, 221);
    theme.separator_line_color = rgb(221, 221, 221);
    theme.guide_color = rgb(221, 221, 221);
    theme.selection_color = Color::Argb32(0x2D3F51B5);
    theme.cursor_color = rgb(122, 199, 130);
    theme.completion_bg_color = rgb(255, 255, 255);
    theme.completion_border_color = rgb(120, 120, 120);
    theme.completion_selected_bg_color = rgb(238, 238, 238);
    theme.completion_label_color = rgb(0, 0, 0);
    theme.completion_detail_color = rgb(0, 0, 0);
    theme.diagnostic_error_color = rgb(253, 1, 0);
    theme.diagnostic_warning_color = rgb(255, 179, 6);
    theme.DefineTextStyle(1, {rgb(222, 58, 73)});
    theme.DefineTextStyle(2, {rgb(51, 102, 153)});
    theme.DefineTextStyle(3, {rgb(63, 127, 95)});
    theme.DefineTextStyle(4, {rgb(51, 102, 153)});
    theme.DefineTextStyle(5, {rgb(0, 92, 197)});
    theme.DefineTextStyle(6, {rgb(0, 92, 197)});
    theme.DefineTextStyle(7, {rgb(0, 92, 197)});
    theme.DefineTextStyle(8, {rgb(111, 66, 193)});
    theme.DefineTextStyle(9, {rgb(36, 41, 46)});
    theme.DefineTextStyle(10, {rgb(36, 41, 46)});
    theme.DefineTextStyle(11, {rgb(0, 92, 197)});
    theme.DefineTextStyle(12, {rgb(222, 58, 73)});
  } else {
    theme.background_color = rgb(38, 38, 38);
    theme.gutter_background = rgb(38, 38, 38);
    theme.text_color = rgb(200, 200, 200);
    theme.line_number_color = rgb(83, 83, 83);
    theme.current_line_number_color = rgb(83, 83, 83);
    theme.split_line_color = rgb(83, 83, 83);
    theme.separator_line_color = rgb(83, 83, 83);
    theme.guide_color = rgb(83, 83, 83);
    theme.selection_color = rgb(33, 150, 243);
    theme.completion_bg_color = rgb(34, 34, 34);
    theme.diagnostic_error_color = rgb(253, 1, 0);
    theme.diagnostic_warning_color = rgb(255, 197, 97);
    theme.DefineTextStyle(1, {rgb(86, 156, 214)});
    theme.DefineTextStyle(2, {rgb(189, 99, 197)});
    theme.DefineTextStyle(3, {rgb(96, 174, 111)});
    theme.DefineTextStyle(4, {rgb(217, 217, 217)});
    theme.DefineTextStyle(5, {rgb(78, 201, 176)});
    theme.DefineTextStyle(6, {rgb(78, 201, 176)});
    theme.DefineTextStyle(7, {rgb(78, 201, 176)});
    theme.DefineTextStyle(8, {rgb(156, 220, 254)});
    theme.DefineTextStyle(9, {rgb(155, 155, 200)});
    theme.DefineTextStyle(10, {rgb(214, 157, 133)});
    theme.DefineTextStyle(11, {rgb(78, 201, 176)});
    theme.DefineTextStyle(12, {rgb(86, 156, 214)});
  }
  // UI-039 overrides: slot -> editor fields/styles. Invalid or
  // unknown entries are ignored (core/editor_theme judges validity).
  auto slot_color = [&overrides](const char* id,
                                 std::optional<Color>* out) {
    const auto it = overrides.find(id);
    std::uint32_t argb = 0;
    if (it != overrides.end() && core::ParseHexColor(it->second, &argb)) {
      *out = Color::Argb32(argb);
    }
  };
  std::optional<Color> c;
  slot_color("background", &c);
  if (c) theme.background_color = theme.gutter_background = *c;
  c.reset(); slot_color("text", &c);
  if (c) theme.text_color = *c;
  c.reset(); slot_color("line_number", &c);
  if (c) theme.line_number_color = theme.current_line_number_color = *c;
  c.reset(); slot_color("divider", &c);
  if (c) {
    theme.split_line_color = theme.separator_line_color =
        theme.guide_color = *c;
  }
  c.reset(); slot_color("selection", &c);
  if (c) theme.selection_color = *c;
  c.reset(); slot_color("completion", &c);
  if (c) theme.completion_bg_color = *c;
  c.reset(); slot_color("error", &c);
  if (c) theme.diagnostic_error_color = *c;
  c.reset(); slot_color("warning", &c);
  if (c) theme.diagnostic_warning_color = *c;
  auto style_slots = [&](const char* id, std::vector<int> indices) {
    std::optional<Color> value;
    slot_color(id, &value);
    if (value) {
      for (int index : indices) theme.DefineTextStyle(index, {*value});
    }
  };
  style_slots("keyword", {1, 12});
  style_slots("string", {2});
  style_slots("comment", {3});
  style_slots("literal", {4});
  style_slots("class", {5, 6, 7, 11});
  style_slots("function", {8});
  style_slots("variable", {9});
  style_slots("operator", {10});
  return theme;
}

// Cached TieEditorTheme for the editor page (audit P2): rebuilds
// only when (dark, editor_colors) changed since the last build.
// The caller copies the result into options.theme (value type).
const ce::EditorTheme& CachedTieEditorTheme(Model& m) {
  if (!m.editor_theme_cache || m.editor_theme_dark != m.dark ||
      m.editor_theme_overrides != m.settings.editor_colors) {
    m.editor_theme_cache =
        TieEditorTheme(m.dark, m.settings.editor_colors);
    m.editor_theme_dark = m.dark;
    m.editor_theme_overrides = m.settings.editor_colors;
  }
  return *m.editor_theme_cache;
}

// Bottom bar (device-measured ORIGINAL-PAGES H): five icon-only
// destinations left-aligned, widths 48.4 (登录 56.4), height 48,
// red icons; FAB 56 at the right end with cradle notch. Container
// 90 (fragment_main_bottom_bar minHeight), bar 58.
View BottomBar(const Palette& p, ModelPtr model, State<int> version) {
  auto bump = [version] { version.Update([](int& v) { ++v; }); };
  const bool landscape =
      model->window_w > model->window_h && model->window_h > 0.0F;
  struct Dest {
    ImageResource icon;
    const char* label;
    float width;
    float icon_size;  // optical size: disc glyphs 24, bare gear smaller
    bool tint = true;  // gear/avatar carry baked red; Tint flattens
                       // the gear's inner ring/spokes to a solid disc
    const char* identifier = "";  // CSC_ID, debug-only
  };
  const Dest dests[] = {
      {app::images::ic_main_bottom_menu_compass, "功能", 48.4F, 24.0F, true,
       CSC_ID("csc-nav-features")},
      {app::images::ic_main_bottom_menu_help, "文档", 48.4F, 24.0F, true,
       CSC_ID("csc-nav-docs")},
      {app::images::ic_main_bottom_menu_plugin, "插件", 48.4F, 24.0F, true,
       CSC_ID("csc-nav-plugins")},
      // Pixel-measured on the original frame (r1_home): rendered
      // diameters func/docs/plug 22.3-24, gear 22.3, avatar 25.7x24.
      // Gear at 20.5 rendered only 20.2 (user: too small); 22.6
      // renders ~22.3. User glyph fills only 78% of its viewBox
      // (compass 97%), so a 32 box renders ~25dp like the original.
      {app::images::ic_main_bottom_menu_setting, "设置", 48.4F, 22.6F, false,
       CSC_ID("csc-nav-settings")},
      {app::images::ic_main_bottom_menu_user, "登录", 56.4F, 32.0F, false,
       CSC_ID("csc-nav-login")},
  };
  auto dest_click = [model, bump](const std::string& label) {
    return [model, bump, label] {
              ProbeLog("dest " + label);
              if (label == "功能") {
                model->show_center_menu = !model->show_center_menu;
                model->show_create_sheet = false;
              } else if (label == "文档") {
                model->browser_url = "https://tiecode.qiplat.com/";
                model->browser_html_loaded = model->browser_html_seq;
                model->page = Page::Docs;
                model->show_center_menu = false;
              } else if (label == "插件") {
                model->page = Page::Plugins;
                model->show_center_menu = false;
              } else if (label == "设置") {
                model->page = Page::Settings;
                model->show_center_menu = false;
              } else {
                // 登录： original tap produced no page change on the
                // virtual display (ORIGINAL-PAGES); keep no-op.
              }
              bump();
    };
  };
  if (landscape) {
    // Land menu (menu_main_bottom_bar land): five text-only items
    // in a 35dp bar, FAB gone (SD-54).
    std::vector<View> items;
    for (const auto& dest : dests) {
      const std::string label = dest.label;
      items.push_back(
          Row{Text(label).Style(Style(14.0F, p.text))}
              .With(Grow(), Frame{.height = 35.0F},
                    CrossAlign(CrossAxisAlignment::Center),
                    MainAlign(MainAxisAlignment::Center),
                    Semantics{.label = label,
                              .identifier =
                                  CscIdentifier(dest.identifier)})
              .OnClick(dest_click(label))
              .Key(label));
    }
    return Row(std::move(items))
        .With(Frame{.height = 35.0F},
              CrossAlign(CrossAxisAlignment::Center),
              Background{p.background});
  }
  std::vector<View> items;
  for (const auto& dest : dests) {
    const std::string label = dest.label;
    items.push_back(
        Column{OrigIcon(dest.icon, dest.icon_size,
                            dest.tint ? std::optional<Color>(p.primary)
                                      : std::nullopt)}
            .With(Frame{.width = dest.width, .height = 48.0F},
                  CrossAlign(CrossAxisAlignment::Center),
                  MainAlign(MainAxisAlignment::Center),
                  Semantics{.label = label,
                            .identifier =
                                CscIdentifier(dest.identifier)})
            .OnClick(dest_click(label))
            .Key(label));
  }
  const Color surface = p.surface;
  const bool dark = p.dark;
  return Stack{
      Canvas([surface, dark](PaintContext& paint, Size size) {
        // FAB center matches the original dump (351.8,838.3 on a
        // 411.4-wide display): cx = width - 59.6, center y = top.
        const float cx = size.width - 59.6F;
        const float top = 32.0F;
        // Cradle gap measured on the user's original screenshot
        // (1000553373_46_1otk.jpg, FAB 139px = 56dp, center
        // (777,1859.5)px): the wave edge's shadow line sits at
        // radius 32.6-32.8dp from the FAB center at every angle
        // 20-160 degrees below horizontal (gap 4.6-4.8dp over the
        // 28dp FAB radius), 33.8dp at 10/170 degrees. Dip below
        // the flat edge at |dx| 40/35/33/30/28dp: 0.9/3.7/6.1/
        // 13.0/17.0dp, flat again beyond ~45dp. That is the
        // Material QiBottomAppBar shape (STATIC-DIFF SD-17,
        // fabCradleRoundedCornerRadius 15): a concentric cradle
        // arc of radius 32.7 (uniform 4.7dp gap) joined to the
        // flat edge by 15dp fillet arcs tangent to both. Fillet
        // tangent point on the flat edge is
        // sqrt((32.7+15)^2-15^2) = 45.28dp from center; fillet/
        // cradle tangency at (+-31.04, top+10.28), 18.3 degrees
        // below horizontal. This curve: dip 0.96/4.08/6.39/
        // 13.01/16.89 at the |dx| above, radial gap 4.70dp at
        // 20-160 degrees and 5.89dp at 10/170 (original 5.84).
        // The previous cubic S-curve cut inside the arc (min
        // radial gap 2.58dp near 30 degrees, arc gap 4.0dp),
        // which read as the button sitting too close to the wave.
        Path bar;
        bar.MoveTo({0.0F, top})
            .LineTo({cx - 45.28F, top})
            .ArcTo({15.0F, 15.0F}, 0.0F, ArcSize::Small,
                   ArcDirection::Clockwise,
                   {cx - 31.04F, top + 10.28F})
            .ArcTo({32.7F, 32.7F}, 0.0F, ArcSize::Small,
                   ArcDirection::CounterClockwise,
                   {cx + 31.04F, top + 10.28F})
            .ArcTo({15.0F, 15.0F}, 0.0F, ArcSize::Small,
                   ArcDirection::Clockwise, {cx + 45.28F, top})
            .LineTo({size.width, top})
            .LineTo({size.width, size.height})
            .LineTo({0.0F, size.height})
            .Close();
        // Dark: no path shadow (black on the black window bg is
        // invisible anyway) and stroke the wave edge in surface
        // color over the fill: the shadow/AA fringe read as a
        // white line along the cradle in dark mode (user frame
        // 1000554796, edge lum ~33 vs surface 17).
        if (!dark) {
          paint.DrawPathShadow(bar, Color::Rgb(0, 0, 0, 0.18F),
                               {0.0F, -2.0F}, 8.0F);
        }
        paint.FillPath(bar, surface);
        if (dark) {
          paint.StrokePath(bar, surface, StrokeStyle{.width = 1.5F});
        }
      })
          .With(Frame{.height = 90.0F}),
      Column{
          Spacer(),
          Row(std::move(items))
              .With(Frame{.height = 58.0F},
                    Padding(EdgeInsets{0.0F, 0.0F, 10.0F, 3.8F}),
                    CrossAlign(CrossAxisAlignment::Start)),
      }
          .With(CrossAlign(CrossAxisAlignment::Stretch)),
      Column{
          // FAB disc drawn on Canvas, not Background+CornerRadius+
          // Shadow: in dark mode the shadow halo rendered as a gray
          // ring 1-4px outside the disc (ring G up to 62, lum up to
          // 88 vs surface 17) and the rounded background left a
          // 1px gray top arc (49,52,51) even with the shadow off
          // (user 2026-12-18, vd-fab-edge ring scan). Light keeps
          // the soft shadow; dark draws the bare disc.
          Stack{
              Canvas([primary = p.primary, dark](PaintContext& paint,
                                                  Size) {
                if (!dark) {
                  paint.DrawShadow({0.0F, 0.0F, 56.0F, 56.0F},
                                   Color::Rgb(0, 0, 0, 0.18F),
                                   {0.0F, 1.0F}, 3.0F, 0.0F,
                                   CornerRadii(28.0F));
                }
                if (dark) {
                  // Opaque black underlay: shape AA fringe over a
                  // transparent layer renders gray (49,52,51 top
                  // arc) in dark mode; over opaque black it blends
                  // to dark red. The 0.7dp black ring merges with
                  // the black window bg / cradle gap.
                  paint.DrawCircle({28.0F, 28.0F}, 28.7F,
                                   Color::Rgb(0, 0, 0));
                }
                paint.DrawCircle({28.0F, 28.0F}, 28.0F, primary);
              })
                  .With(Frame{.width = 56.0F, .height = 56.0F}),
              Row{OrigIcon(app::images::ic_main_bottom_menu_add, 36.0F)}
                  .With(Frame{.width = 56.0F, .height = 56.0F},
                        CrossAlign(CrossAxisAlignment::Center),
                        MainAlign(MainAxisAlignment::Center)),
          }
              .With(Frame{.width = 56.0F, .height = 56.0F},
                    Semantics{.label = "点击创建项目",
                        .identifier =
                            CscIdentifier(CSC_ID("csc-nav-create"))})
              .OnClick([model, bump] {
                model->show_create_sheet = !model->show_create_sheet;
                model->show_center_menu = false;
                bump();
              }),
          Spacer(),
      }
          .With(Padding(EdgeInsets{4.0F, 31.6F, 0.0F, 0.0F}),
                CrossAlign(CrossAxisAlignment::End)),
  }
      .With(Frame{.height = 90.0F},
            Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch));
}

// Bottom-sheet overlay (dialog_bottom / dialog_bottom_list): dimmed
// backdrop, bottom card top-radius 15, title 20sp centered, content
// rows, optional cancel area (negative button 50, margins 15/10).
View BottomSheetOverlay(const Palette& p, const std::string& title,
                        std::vector<View> rows, bool with_cancel,
                        std::function<void()> on_close,
                        std::optional<Color> sheet_bg = std::nullopt) {
  std::vector<View> card;
  if (!title.empty()) {
    // dialog_bottom title: 20sp centered (SD-52).
    card.push_back(
        Row{Text(title).Style(Style(20.0F, p.text))}
            .With(Padding(EdgeInsets{12.0F, 12.0F, 5.0F, 12.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  MainAlign(MainAxisAlignment::Center),
                  Semantics{.label = title}));
  }
  for (auto& row : rows) card.push_back(std::move(row));
  if (with_cancel) {
    card.push_back(Row{}.With(Frame{.height = 10.0F}));
    // Margin wraps the pill: Padding+Background on one view paints
    // the background over the padding box (full-width pill).
    // Column Stretch wrapper, no Grow (B2: leaked Grow made the
    // cancel area fill half the screen, user frame 2026-12-18).
    card.push_back(
        Column{Row{Text("取消").Style(Style(16.0F, p.negative_text))}
                   .With(Frame{.height = 50.0F},
                         CrossAlign(CrossAxisAlignment::Center),
                         MainAlign(MainAxisAlignment::Center),
                         Background{p.negative}, CornerRadius(25.0F),
                         Semantics{.label = "取消"})
                   .OnClick(on_close)}
            .With(Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Stretch)));
    card.push_back(Row{}.With(Frame{.height = 10.0F}));
  }
  return Stack{
      Row{}
          .With(Background{Color::Rgb(0, 0, 0, 0.45F)},
                Semantics{.label = "关闭弹窗"})
          .OnClick(on_close),
      Column{
          Spacer(),
          // UI-006/060: card children stretch full width; Center
          // left inputs narrow-centered and the cancel area grew
          // into a huge blank block (user frame 1000553720).
          Column(std::move(card))
              .With(CrossAlign(CrossAxisAlignment::Stretch),
                    Background{sheet_bg.value_or(p.surface)},
                    CornerRadius(CornerRadii::Top(15.0F)))
              .OnClick([] {}),
      }
          .With(CrossAlign(CrossAxisAlignment::Stretch)),
  }
      .With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch));
}

// dialog_bottom_list row: 48dp full-width centered text. Original
// 选择方式 items are centered too: frame r1_fab_menu text centers
// measure ~205dp on the 411.4dp display (UI-019's x~91 left-align
// was a misread of the scaled frame; user frame 1000554797).
template <typename F>
View SheetRow(const Palette& p, const std::string& label, F on_click) {
  return Row{Text(label).Style(Style(16.0F, p.text))}
      .With(Frame{.height = 48.0F},
            CrossAlign(CrossAxisAlignment::Center),
            MainAlign(MainAxisAlignment::Center),
            Semantics{.label = label})
      .OnClick(std::move(on_click))
      .Key(label);
}

// Center menu (功能键, local_main_bar_menu_popup): full-screen overlay,
// blurred backdrop, translucent TransMain cards, icon 45 tinted
// primary red baked into the SVGs (Tint would flatten the
// multi-tone glyphs; ticket keeps own palette), title 14sp bold TransMainTextColor, no subtitles, three
// title placements (Center/Start/End), compass close at bottom-left.
View CenterMenuOverlay(const Palette& p, ModelPtr model, State<int> version,
                       std::shared_ptr<FilePicker> picker, TaskScope tasks) {
  auto bump = [version] { version.Update([](int& v) { ++v; }); };
  auto close = [model, bump] {
    model->show_center_menu = false;
    bump();
  };
  auto card_base = [&p](View inner, const std::string& label) {
    return std::move(inner)
        .With(Background{p.trans_main},
              Border{.color = p.trans_border, .width = 1.0F},
              CornerRadius(15.0F), Semantics{.label = label});
  };
  // Center type: icon above title, bottom-centered (icon marginBottom
  // 6, title paddingBottom 20).
  auto center_card = [&](ImageResource icon, const std::string& label,
                         float height, auto on_click) {
    return card_base(
               Column{OrigIcon(icon, 45.0F),
                      Row{}.With(Frame{.height = 6.0F}),
                      Text(label)
                          .Style(Style(14.0F, p.trans_text, true))
                          .With(Padding(EdgeInsets{0.0F, 0.0F, 20.0F, 0.0F}))}
                   .With(Frame{.height = height},
                         CrossAlign(CrossAxisAlignment::Center),
                         MainAlign(MainAxisAlignment::End)),
               label)
        .OnClick(std::move(on_click))
        .Key(label);
  };
  // 导入工程 (UI-022): system file picker for a project .zip,
  // imported through the same zip importer; the import-directory
  // drop remains as fallback when no picker is available.
  auto import_click = [model, bump, picker, tasks] {
    model->show_center_menu = false;
    auto do_import = [model, bump](const std::string& zip) {
      const auto result =
          core::ImportProjectZip(zip, Store(*model).projects_dir());
      model->status = result.ok ? "导入工程成功，文件 " +
                                      std::to_string(result.files) + " 个"
                                : "导入工程失败：" + result.error;
      ProbeLog(std::string("import_project ") +
               (result.ok ? "ok" : "fail"));
      RefreshProjects(*model);
      bump();
    };
    if (picker && picker->CanOpenFiles()) {
      tasks.Launch([model, bump, picker, do_import]() -> Task<void> {
        FilePickerFilter filter{.name = "工程压缩包",
                                .extensions = {"zip"},
                                .content_types = {}};
        auto selected = co_await picker->OpenFileAsync(filter);
        if (!selected) co_return;  // user dismissed
        std::error_code ec;
        const std::string staging_dir =
            model->storage_root + "/Cache/import-staging";
        std::filesystem::create_directories(staging_dir, ec);
        const std::string dest = staging_dir + "/" + selected->Name();
        if (!co_await selected->ImportToAsync(File(dest), true)) {
          model->status = "导入工程失败：无法读取所选文件";
          bump();
          co_return;
        }
        do_import(dest);
      });
      bump();
      return;
    }
    namespace fs = std::filesystem;
    std::error_code ec;
    // Legacy import/ candidates: compat read only, never created.
    const fs::path import_dir = fs::path(model->storage_root) / "import";
    std::string zip;
    for (const auto& entry : fs::directory_iterator(import_dir, ec)) {
      if (entry.path().extension() == ".zip") {
        zip = entry.path().string();
        break;
      }
    }
    if (zip.empty()) {
      model->status = "当前环境不支持文件选择，无法导入工程";
      bump();
    } else {
      do_import(zip);
    }
  };
  // Landscape (UI-003, SD-54): popup 450x260 right-aligned;
  // card heights compress to fit, portrait keeps measured sizes.
  const bool landscape =
      model->window_w > model->window_h && model->window_h > 0.0F;
  const float web_h = landscape ? 70.0F : 140.0F;
  const float mid_h = landscape ? 70.0F : 125.0F;
  const float donate_h = landscape ? 40.0F : 80.0F;
  return Stack{
      Row{}
          .With(Backdrop(BackdropFilter::GaussianBlur(18.0F)),
                // Light: no black dim (orig backdrop ~249; dimming
                // made cards match the bg, user frame 1000554800).
                Background{p.dark ? Color::Rgb(0, 0, 0, 0.08F)
                                  : Color::Rgb(255, 255, 255, 0.08F)},
                Semantics{.label = "关闭菜单"})
          .OnClick(close),
      Column{
          Spacer(),
          Column{
              Row{}.With(Frame{.height = 15.0F}),
              center_card(app::images::ic_main_bottom_menu_web, "官方网站",
                          web_h, [model, bump] {
                            // 书契官网 www.qiplat.com (tip_browser)
                            // in the embedded browser (UI-022).
                            model->show_center_menu = false;
                            model->browser_url =
                                "https://www.qiplat.com/";
                            model->page = Page::Docs;
                            ProbeLog("browser_open official");
                            bump();
                          }),
              Row{}.With(Frame{.height = 15.0F}),
              Row{
                  // 安装插件: HuxerUI core FilePicker (no separate
                  // file-picker lib exists; the core service is
                  // the picker, already wired for 导入工程/绳包/
                  // 插件页导入). Selection runs inspect -> approval
                  // on the plugin page; the in-app browser page is
                  // the fallback when no picker is available.
                  center_card(
                      app::images::ic_main_bottom_menu_plugin_install,
                      "安装插件", mid_h, [model, bump, picker, tasks] {
                        ProbeLog("plugin_picker card tap");
                        model->show_center_menu = false;
                        if (picker && picker->CanOpenFiles()) {
                          tasks.Launch([model, bump, picker,
                                        tasks]() -> Task<void> {
                            // .rmx has no MIME type: an extensions
                            // entry makes Android fall back to */*
                            // (core/package_picker.h). Filter by
                            // content type, gate the suffix below.
                            const core::PackagePickerSpec spec =
                                core::RmxPickerSpec();
                            FilePickerFilter filter{
                                .name = spec.name,
                                .extensions = spec.extensions,
                                .content_types = spec.content_types};
                            ProbeLog("plugin_picker open rmx");
                            auto selected =
                                co_await picker->OpenFileAsync(filter);
                            if (!selected) {
                              ProbeLog("plugin_picker empty");
                              bump();
                              co_return;
                            }
                            {
                              const std::string name =
                                  selected->Name();
                              const bool is_rmx =
                                  core::HasPackageSuffix(name,
                                                         spec.suffix);
                              if (!is_rmx) {
                                model->status =
                                    "安装插件失败：只接受 .rmx "
                                    "插件包（所选 " +
                                    name + "）";
                                bump();
                                co_return;
                              }
                            }
                            if (!model->plugin_page) {
                              model->plugin_page =
                                  plugin_page::MakePluginPageState(
                                      model->storage_root, model->data_dir);
                            }
                            std::error_code ec;
                            std::filesystem::create_directories(
                                model->plugin_page->staging_dir(), ec);
                            const std::string dest =
                                model->plugin_page->staging_dir() + "/" +
                                selected->Name();
                            if (!co_await selected->ImportToAsync(
                                    File(dest), true)) {
                              model->status =
                                  "安装插件失败：无法读取所选文件";
                              bump();
                              co_return;
                            }
                            model->plugin_page->show_import = false;
                            plugin_page::RoutePluginImport(
                                model->plugin_page, bump, tasks, dest);
                            ProbeLog("plugin_picker core selected");
                            model->page = Page::Plugins;
                            bump();
                          });
                          bump();
                          return;
                        }
                        std::error_code ec;
                        model->plugin_picker_dir =
                            std::filesystem::is_directory("/sdcard", ec)
                                ? "/sdcard"
                                : model->storage_root;
                        model->page = Page::PluginFilePicker;
                        bump();
                      })
                      .With(Frame{.width = 120.0F}),
                  // Start type: title top-left (marginStart 10, height
                  // 35), icon centered.
                  card_base(
                      Stack{
                          Column{OrigIcon(
                                     app::images::ic_main_bottom_menu_ticket,
                                     45.0F)}
                              .With(Frame{.height = mid_h},
                                    CrossAlign(CrossAxisAlignment::Center),
                                    MainAlign(MainAxisAlignment::Center)),
                          Row{Text("导入工程")
                                  .Style(Style(14.0F, p.trans_text, true))}
                              .With(Frame{.height = 35.0F},
                                    Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 10.0F}),
                                    CrossAlign(CrossAxisAlignment::Center)),
                      }
                          .With(Align(HorizontalAlignment::Stretch,
                                      VerticalAlignment::Start)),
                      "导入工程")
                      .With(Grow())
                      .OnClick(import_click),
              }
                  .With(Spacing(10.0F),
                        CrossAlign(CrossAxisAlignment::Stretch)),
              Row{}.With(Frame{.height = 15.0F}),
              // End type: title bottom-right (paddingEnd 20,
              // paddingBottom 10), icon centered.
              card_base(
                  Stack{
                      Column{OrigIcon(app::images::ic_main_bottom_menu_donate,
                                      45.0F)}
                          .With(Frame{.height = donate_h},
                                CrossAlign(CrossAxisAlignment::Center),
                                MainAlign(MainAxisAlignment::Center)),
                      Column{
                          Spacer(),
                          Row{Spacer(),
                              Text("捐赠通道")
                                  .Style(Style(14.0F, p.trans_text, true))}
                              .With(Padding(
                                  EdgeInsets{0.0F, 20.0F, 10.0F, 0.0F})),
                      }
                          .With(CrossAlign(CrossAxisAlignment::Stretch)),
                  }
                      .With(Align(HorizontalAlignment::Stretch,
                                  VerticalAlignment::Stretch)),
                  "捐赠通道")
                  .With(Frame{.height = donate_h})
                  .OnClick([model, bump] {
                    // Original 捐赠 is the cloud account sponsor
                    // flow (userSponsor); without the account
                    // backend (UI-041) it cannot complete here.
                    model->show_center_menu = false;
                    model->status = "捐赠需登录结绳账号，暂未接入";
                    bump();
                  }),
              Row{}.With(Frame{.height = 10.0F}),
          }
              .With(Frame{.width = (landscape ? 450.0F
                                              : (model->window_w > 0.0F
                                                     ? model->window_w
                                                     : 411.4F)) -
                                     40.0F},
                    Align(HorizontalAlignment::End,
                          VerticalAlignment::Start),
                    Padding(EdgeInsets{0.0F, 20.0F, 0.0F, 20.0F}),
                    CrossAlign(CrossAxisAlignment::Stretch)),
          // Close area 56: 50x55 touch target at left, compass 24.
          Row{
              Row{OrigIcon(app::images::ic_main_bottom_menu_compass, 24.0F,
                           p.primary)}
                  .With(Frame{.width = 50.0F, .height = 55.0F},
                        CrossAlign(CrossAxisAlignment::Center),
                        MainAlign(MainAxisAlignment::Center),
                        Semantics{.label = "关闭菜单"})
                  .OnClick(close),
          }
              .With(Frame{.height = 56.0F},
                    CrossAlign(CrossAxisAlignment::Center)),
      }
          .With(CrossAlign(CrossAxisAlignment::Stretch)),
  }
      .With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch));
}

// FAB「选择方式」bottom sheet (device-measured): title 44.2, rows 48,
// cancel 49.9 gray rounded with side margins ~15, sheet dark #0C0C0C.
View CreateSheetOverlay(const Palette& p, ModelPtr model, State<int> version) {
  auto bump = [version] { version.Update([](int& v) { ++v; }); };
  auto close = [model, bump] {
    model->show_create_sheet = false;
    bump();
  };
  std::vector<View> rows;
  rows.push_back(SheetRow(p, "创建工程", [model, bump] {
    model->show_create_sheet = false;
    model->page = Page::Create;
    bump();
  }));
  rows.push_back(SheetRow(p, "打开文件夹", [model, bump] {
    model->show_create_sheet = false;
    model->status = "打开文件夹暂未开放";
    bump();
  }));
  rows.push_back(SheetRow(p, "克隆Git项目", [model, bump] {
    model->show_create_sheet = false;
    model->status = "克隆Git项目暂未开放";
    bump();
  }));
  rows.push_back(Row{}.With(Frame{.height = 50.0F}));
  // Cancel button replaces the generic one (measured 49.9, gray).
  rows.push_back(
      Column{Row{Text("取消").Style(Style(16.0F, p.text))}
                 .With(Frame{.height = 49.9F},
                       CrossAlign(CrossAxisAlignment::Center),
                       MainAlign(MainAxisAlignment::Center),
                       Background{p.dark ? Color::Rgb(32, 32, 32)
                                         : p.negative},
                       CornerRadius(12.0F), Semantics{.label = "取消"})
                 .OnClick(close)}
          .With(Padding(EdgeInsets{0.0F, 14.9F, 0.0F, 14.9F}),
                CrossAlign(CrossAxisAlignment::Stretch)));
  rows.push_back(Row{}.With(Frame{.height = 10.0F}));
  // Sheet background #0C0C0C in dark (frame r1_fab_menu, UI-019);
  // light form not captured, keep surface there.
  return BottomSheetOverlay(
      p, "选择方式", std::move(rows), false, close,
      p.dark ? std::optional<Color>(Color::Rgb(12, 12, 12)) : std::nullopt);
}

// Toast-like floating status (tap to dismiss), above the bottom bar.
View StatusToast(const Palette& p, ModelPtr model, State<int> version) {
  if (model->status.empty()) return Row{};
  auto bump = [version] { version.Update([](int& v) { ++v; }); };
  return Column{
      Spacer(),
      Row{Text(model->status).Style(Style(13.0F, Color::Rgb(255, 255, 255)))}
          .With(Padding(EdgeInsets{10.0F, 16.0F, 10.0F, 16.0F}),
                Background{p.dark ? Color::Rgb(48, 48, 48)
                                  : Color::Rgb(33, 33, 33)},
                CornerRadius(8.0F), Semantics{.label = model->status})
          .OnClick([model, bump] {
            model->status.clear();
            bump();
          }),
      Row{}.With(Frame{.height = 110.0F}),
  }
      .With(CrossAlign(CrossAxisAlignment::Center));
}

// Confirmation / rename as dialog_bottom bottom dialog: title 20sp
// centered, primary button 50 (margins 15/10), cancel area below.
View ConfirmSheet(const Palette& p, ModelPtr model, State<int> version,
                  State<TextEditingValue> rename_value,
                  ViewHandle rename_focus) {
  auto bump = [version] { version.Update([](int& v) { ++v; }); };
  if (!model->confirm_action.empty()) {
    const bool is_project = model->confirm_action == "delete_project";
    const std::string target = model->confirm_target;
    const std::string name =
        std::filesystem::path(target).filename().string();
    std::vector<View> rows;
    rows.push_back(
        Text(name)
            .Style(Style(14.0F, p.text_secondary))
            .With(Padding(EdgeInsets{5.0F, 20.0F, 15.0F, 20.0F})));
    if (!model->confirm_error.empty()) {
      rows.push_back(
          Text(model->confirm_error)
              .Style(Style(13.0F, p.primary))
              .With(Padding(EdgeInsets{0.0F, 20.0F, 10.0F, 20.0F}),
                    Semantics{.label = "删除错误：" +
                                       model->confirm_error}));
    }
    rows.push_back(
        PrimaryButton(p, "删除", 50.0F, [model, bump, is_project, target] {
          std::string error;
          bool ok = false;
          if (is_project) {
            ok = Store(*model).DeleteProject(target, &error);
            if (ok) RefreshProjects(*model);
          } else {
            ok = Store(*model).DeleteEntry(model->current_project.path,
                                           target, &error);
            if (ok) {
              for (auto it = model->collapsed_dirs.begin();
                   it != model->collapsed_dirs.end();) {
                if (*it == target ||
                    it->rfind(target + "/", 0) == 0) {
                  it = model->collapsed_dirs.erase(it);
                } else {
                  ++it;
                }
              }
              model->tabs.RemovePathPrefix(target);
              for (auto it = model->documents.begin();
                   it != model->documents.end();) {
                if (it->first == target ||
                    it->first.rfind(target + "/", 0) == 0) {
                  it = model->documents.erase(it);
                } else {
                  ++it;
                }
              }
              model->file_tree =
                  Store(*model).ListFiles(model->current_project.path);
            }
          }
          model->status = ok ? "已删除" : error;
          model->notification = model->status;
          ProbeLog(std::string("delete ") + (ok ? "ok" : "fail") +
                   " target=" + target);
          if (ok) {
            model->confirm_action.clear();
            model->confirm_target.clear();
            model->confirm_error.clear();
            if (!model->pending_plugin_deletes.empty()) {
              model->confirm_action = "delete_entry";
              model->confirm_target =
                  model->pending_plugin_deletes.front();
              model->pending_plugin_deletes.erase(
                  model->pending_plugin_deletes.begin());
            } else if (model->tree_dialog_return_drawer) {
              model->tree_dialog_return_drawer = false;
              model->drawer_open = true;
            }
          } else {
            // Stay open with the reason inside the dialog.
            model->confirm_error = error;
          }
          bump();
        })
            .With(Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F})));
    return BottomSheetOverlay(p, "确定删除？", std::move(rows), true,
                              [model, bump] {
                                model->confirm_action.clear();
                                model->confirm_target.clear();
                                model->confirm_error.clear();
                                if (!model->pending_plugin_deletes
                                         .empty()) {
                                  model->confirm_action =
                                      "delete_entry";
                                  model->confirm_target =
                                      model->pending_plugin_deletes
                                          .front();
                                  model->pending_plugin_deletes.erase(
                                      model->pending_plugin_deletes
                                          .begin());
                                } else if (
                                    model->tree_dialog_return_drawer) {
                                  model->tree_dialog_return_drawer =
                                      false;
                                  model->drawer_open = true;
                                }
                                bump();
                              });
  }
  if (!model->rename_target.empty()) {
    const bool is_project = model->rename_is_project;
    const std::string target = model->rename_target;
    std::vector<View> rows;
    rows.push_back(Column{
        TextField(rename_value)
            .Label("新名称")
            .Placeholder(is_project ? "请输入新的项目名称" : "新名称")
            .Variant(TextFieldVariant::Outlined)
            .OnChanged([rename_value](const TextEditingValue& value) {
              rename_value = value;
            })
            .With(Frame{.height = 40.0F}, rename_focus,
                  PreventFocusChange(false))}
                        .With(Padding(
                            EdgeInsets{5.0F, 15.0F, 5.0F, 15.0F}),
                              CrossAlign(CrossAxisAlignment::Stretch)));
    if (!model->rename_error.empty()) {
      rows.push_back(
          Text(model->rename_error)
              .Style(Style(13.0F, p.primary))
              .With(Padding(EdgeInsets{0.0F, 20.0F, 10.0F, 20.0F}),
                    Semantics{.label = "重命名错误：" +
                                       model->rename_error}));
    }
    rows.push_back(PrimaryButton(
                       p, "确定", 50.0F,
                       [model, bump, is_project, target, rename_value] {
                         std::string error;
                         std::string new_path;
                         bool ok = false;
                         const std::string new_name =
                             TrimEntryName(rename_value->text);
                         if (is_project) {
                           ok = Store(*model).RenameProject(
                               target, new_name, &new_path, &error);
                           if (ok) RefreshProjects(*model);
                         } else {
                           ok = Store(*model).RenameEntry(
                               model->current_project.path, target,
                               new_name, &new_path, &error);
                           if (ok) {
                             model->tabs.RenamePathPrefix(
                                 target, new_path, new_name);
                             std::set<std::string> collapsed;
                             for (const std::string& dir :
                                  model->collapsed_dirs) {
                               if (dir == target ||
                                   dir.rfind(target + "/", 0) == 0) {
                                 collapsed.insert(
                                     new_path +
                                     dir.substr(target.size()));
                               } else {
                                 collapsed.insert(dir);
                               }
                             }
                             model->collapsed_dirs =
                                 std::move(collapsed);
                             std::map<std::string, ce::Document> moved;
                             for (auto& [path, doc] : model->documents) {
                               if (path == target ||
                                   path.rfind(target + "/", 0) == 0) {
                                 moved[new_path + path.substr(target.size())] =
                                     doc;
                               } else {
                                 moved[path] = doc;
                               }
                             }
                             model->documents = std::move(moved);
                             model->file_tree = Store(*model).ListFiles(
                                 model->current_project.path);
                           }
                         }
                         model->status = ok ? "已重命名" : error;
                         model->notification = model->status;
                         ProbeLog(std::string("rename ") +
                                  (ok ? "ok" : "fail") + " target=" + target);
                         if (ok) {
                           model->rename_target.clear();
                           model->rename_error.clear();
                           if (model->tree_dialog_return_drawer) {
                             model->tree_dialog_return_drawer = false;
                             model->drawer_open = true;
                           }
                         } else {
                           model->rename_error = error;
                         }
                         bump();
                       })
                       .With(Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F})));
    return BottomSheetOverlay(
        p, is_project ? "重命名工程" : "重命名", std::move(rows), true,
        [model, bump] {
          model->rename_target.clear();
          model->rename_error.clear();
          if (model->tree_dialog_return_drawer) {
            model->tree_dialog_return_drawer = false;
            model->drawer_open = true;
          }
          bump();
        });
  }
  return Row{};
}

// Project long-press floating menu (device frame: white rounded card,
// 4 icon rows 备份/分享/删除/重命名， row ~36, anchored at the card).
View ProjectMenuOverlay(const Palette& p, ModelPtr model, State<int> version,
                        State<TextEditingValue> rename_value) {
  if (model->menu_project_path.empty()) return Row{};
  auto bump = [version] { version.Update([](int& v) { ++v; }); };
  const std::string target = model->menu_project_path;
  const std::string name = std::filesystem::path(target).filename().string();
  auto menu_row = [&](ImageResource icon, const std::string& label,
                      auto on_click) {
    return Row{OrigIcon(icon, 20.0F, Color::Rgb(33, 33, 33)),
               Text(label).Style(Style(14.0F, Color::Rgb(33, 33, 33)))}
        .With(Spacing(8.0F), Frame{.height = 36.0F},
              Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
              CrossAlign(CrossAxisAlignment::Center),
              Semantics{.label = label})
        .OnClick(std::move(on_click))
        .Key(label);
  };
  const float win_w = model->window_w > 0.0F ? model->window_w : 411.4F;
  const float win_h = model->window_h > 0.0F ? model->window_h : 910.0F;
  const float x =
      std::clamp(model->menu_x, 8.0F, std::max(8.0F, win_w - 148.0F));
  const float y =
      std::clamp(model->menu_y, 8.0F, std::max(8.0F, win_h - 160.0F));
  return Stack{
      Row{}
          .With(Semantics{.label = "关闭菜单"})
          .OnClick([model, bump] {
            model->menu_project_path.clear();
            bump();
          }),
      Column{
          Row{}.With(Frame{.height = y}),
          Row{
              Row{}.With(Frame{.width = x}),
              Column{
                  menu_row(app::images::ic_domain_menu_backup, "备份项目",
                           [model, bump, target, name] {
                             model->menu_project_path.clear();
                             const std::string dest =
                                 model->storage_root + "/Backups/" + name +
                                 ".zip";
                             const auto result =
                                 core::ExportProjectZip(target, dest);
                             model->status =
                                 result.ok
                                     ? "已备份 " + dest + "（" +
                                           std::to_string(result.files) +
                                           " 个文件）"
                                     : result.error;
                             ProbeLog(std::string("backup_zip ") +
                                      (result.ok ? "ok" : "fail") +
                                      " name=" + name);
                             bump();
                           }),
                  menu_row(app::images::ic_domain_menu_share, "分享项目",
                           [model, bump] {
                             model->menu_project_path.clear();
                             model->status = "分享项目暂未开放";
                             bump();
                           }),
                  menu_row(app::images::ic_domain_menu_delete, "删除项目",
                           [model, bump, target] {
                             model->menu_project_path.clear();
                             model->confirm_action = "delete_project";
                             model->confirm_target = target;
                             bump();
                           }),
                  menu_row(app::images::ic_editor_action_rename, "重命名项目",
                           [model, bump, target, name, rename_value] {
                             model->menu_project_path.clear();
                             model->rename_target = target;
                             model->rename_is_project = true;
                             rename_value = TextEditingValue::FromText(name);
                             bump();
                           }),
              }
                  .With(Frame{.width = 140.0F},
                        CrossAlign(CrossAxisAlignment::Stretch),
                        Background{Color::Rgb(255, 255, 255)},
                        CornerRadius(8.0F),
                        Shadow{.color = Color::Rgb(0, 0, 0, 0.25F),
                               .offset = {0.0F, 2.0F},
                               .blur_radius = 10.0F}),
          },
      }
          .With(CrossAlign(CrossAxisAlignment::Start)),
  }
      .With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch));
}

}  // namespace

// Project card name: single line, original ellipsizes at the start
// ("...安卓工程示例") keeping the tail. Width estimate at 15sp:
// CJK ~15dp, ASCII ~8dp.
std::string TruncateProjectName(const std::string& name, float budget) {
  auto char_width = [](unsigned char lead) {
    return lead < 0x80 ? 8.0F : 15.0F;
  };
  float total = 0.0F;
  for (std::size_t i = 0; i < name.size();) {
    const unsigned char lead = static_cast<unsigned char>(name[i]);
    total += char_width(lead);
    i += lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
  }
  if (total <= budget) return name;
  float kept = 0.0F;
  std::size_t start = name.size();
  while (start > 0) {
    std::size_t prev = start - 1;
    while (prev > 0 &&
           (static_cast<unsigned char>(name[prev]) & 0xC0) == 0x80) {
      --prev;
    }
    const float w = char_width(static_cast<unsigned char>(name[prev]));
    if (kept + w > budget - 14.0F) break;
    kept += w;
    start = prev;
  }
  return "..." + name.substr(start);
}

// Create-page project types come from the plugin registry
// (BuildProjectTypeRegistry over the builtin manager package + enabled
// plugins' project.manager declarations, PLUGIN-INTERFACES §2):
// JS/Python/Aster-manager types appear only when such a plugin is
// installed and enabled, exactly like the original host. The icon
// is the type's declared icon ("host:<resource>" for the builtin
// manager); plugin package icons are not rendered yet (host
// default icon, the original TypeDescription null-icon fallback).
std::optional<ImageResource> HostContributionIcon(
    const std::string& icon);
ImageResource ProjectTypeIcon(const plugin::ProjectTypeDecl* decl) {
  if (decl) {
    if (const auto icon = HostContributionIcon(decl->icon)) {
      return *icon;
    }
  }
  return app::images::ic_project_type_default;
}

// Builtin UI contributions name host icons as "host:<resource>"
// (PLUGIN-INTERFACES §1.1); plugin package icons (icon_path) are
// not rendered yet and fall back to the empty icon slot, the same
// form the original plugin menu items used.
std::optional<ImageResource> HostContributionIcon(const std::string& icon) {
  if (icon == "host:ic_domain_switch_to_nav") {
    return app::images::ic_domain_switch_to_nav;
  }
  if (icon == "host:ic_domain_menu_save") {
    return app::images::ic_domain_menu_save;
  }
  if (icon == "host:ic_domain_menu_logcat") {
    return app::images::ic_domain_menu_logcat;
  }
  if (icon == "host:ic_domain_menu_build_log") {
    return app::images::ic_domain_menu_build_log;
  }
  if (icon == "host:ic_domain_menu_git") {
    return app::images::ic_domain_menu_git;
  }
  if (icon == "host:ic_domain_menu_pctrl") {
    return app::images::ic_domain_menu_pctrl;
  }
  if (icon == "host:ic_domain_menu_toolbox") {
    return app::images::ic_domain_menu_toolbox;
  }
  if (icon == "host:ic_project_framework_lib") {
    return app::images::ic_project_framework_lib;
  }
  if (icon == "host:ic_menu_tiecode_lib_gen") {
    return app::images::ic_menu_tiecode_lib_gen;
  }
  if (icon == "host:ic_project_framework_console") {
    return app::images::ic_project_framework_console;
  }
  if (icon == "host:ic_main_bottom_menu_plugin_install") {
    return app::images::ic_main_bottom_menu_plugin_install;
  }
  if (icon == "host:ic_project_type_default") {
    return app::images::ic_project_type_default;
  }
  if (icon == "host:ic_project_framework_app") {
    return app::images::ic_project_framework_app;
  }
  if (icon == "host:ic_box_blue") {
    return app::images::ic_box_blue;
  }
  return std::nullopt;
}

// Completion renderer + context/selection suppression. Must be
// (re)applied after the CodeEditor session is Active: Lib-CodeEditor
// drops controller calls made before attach (UI-053 root cause).
void ApplyEditorProviders(Model& m) {
  m.editor_controller.SetContextMenuItemProvider(
      [](const ce::ContextMenuRequest&) {
        return std::vector<ce::ContextMenuSection>{};
      });
  m.editor_controller.SetSelectionMenuItemProvider(
      [](const ce::TextRange&) {
        return std::vector<ce::SelectionMenuItem>{};
      });
  // The renderer captures only the dark flag via a weak model
  // reference stored in a thread_local slot set by RootScreen;
  // simpler: capture nothing and read the palette from the flag
  // below, refreshed every render.
  m.editor_controller.SetCompletionItemRenderer(
      [](const ce::CompletionItem& item, bool selected) {
        const Palette p =
            g_editor_dark ? DarkPalette() : LightPalette();
        // 12sp label / 10sp detail (user 2026-12-19): the library
        // row slot is 32dp, so the old 19/15 two-line form in a
        // 62dp frame overflowed into the next row and overlapped.
        View icon = Row{}.With(Frame{.width = 20.0F});
        switch (item.kind) {
          case ce::CompletionItemKind::Class:
          case ce::CompletionItemKind::Interface:
            icon = OrigIcon(app::images::ic_class_symbol, 20.0F);
            break;
          case ce::CompletionItemKind::Function:
            icon = OrigIcon(app::images::ic_box_light_blue, 20.0F);
            break;
          case ce::CompletionItemKind::Property:
            icon = OrigIcon(app::images::ic_box_pink, 20.0F);
            break;
          case ce::CompletionItemKind::Variable:
            icon = OrigIcon(app::images::ic_box_green, 20.0F);
            break;
          default:
            break;  // keyword/snippet: no icon (original form)
        }
        // Keep the detail on one line within the panel width:
        // truncate by estimated display width, not code points --
        // ASCII-heavy details were cut visually short while all-CJK
        // details ran long (user 2026-12-19).
        const std::string detail =
            core::TruncateCompletionDetail(item.detail);
        return Row{
            std::move(icon),
            Column{
                Text(item.label).Style(Style(12.0F, p.text)),
                Text(detail).Style(Style(10.0F, p.text_secondary)),
            }
                .With(CrossAlign(CrossAxisAlignment::Start),
                      Spacing(0.0F), Grow()),
        }
            .With(Frame{.height = 32.0F}, Spacing(8.0F),
                  Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{selected ? p.divider
                                      : Color::Transparent()});
      });
}

// ---- 编译式控屏 P0 语义/状态桥 (DESIGN.md §5/§11 P0/§13.1) ----
// Debug-only file channel: the judge script writes
// <storage_root>/.csc-bridge/req-<id>.json, this bridge polls
// every 50 ms from a RootScreen task, writes resp-<id>.json and
// deletes the request. Everything below is compiled out of the
// formal package (__ANDROID__ && !NDEBUG), including the
// application hook registration and the identifier literals
// (CSC_ID). Transaction logic lives in core/csc_state (pure,
// host-tested); this section is only transport + domain wiring
// + SemanticFrame/PerformSemanticAction forwarding.
#if defined(__ANDROID__) && !defined(NDEBUG)
namespace csc = tiehuxer::core::csc;
using CscJson = plugin::Json;

struct CscWindowModule {
  UiWindow* window = nullptr;
};

struct CscBridgeState {
  UiWindow* window = nullptr;
  std::unique_ptr<csc::StateEngine> engine;
  std::string engine_storage_root;
  std::string bridge_dir_ready_for;
  csc::EventQueue events;
  csc::ToastWatcher toasts;
  std::uint64_t last_revision = 0;
};

CscBridgeState& CscBridge() {
  static CscBridgeState state;
  return state;
}

// application_hook: registering a platform module whose factory
// receives the live UiWindow& is the only app-layer route to
// BuildFrame()/PerformSemanticAction() (SDK app.h:253-256).
// The factory runs when RootScreen opens the module from a
// committed Lifecycle setup (never during composition).
void CscBridgeInstall(ApplicationContext& context) {
  context.RegisterPlatformModule<std::shared_ptr<CscWindowModule>>(
      "tiehuxer/csc-bridge", [](UiWindow& window) {
        CscBridge().window = &window;
        ProbeLog("csc_bridge window captured");
        return std::make_shared<CscWindowModule>(
            CscWindowModule{&window});
      });
}

std::int64_t CscNowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

csc::Values CscSettingsValues(const core::Settings& s) {
  return {
      {"theme_mode",
       csc::Value{static_cast<std::int64_t>(s.theme_mode)}},
      {"show_line_numbers", csc::Value{s.show_line_numbers}},
      {"symbol_bar", csc::Value{s.symbol_bar}},
      {"editor_font_size",
       csc::Value{static_cast<double>(s.editor_font_size)}},
      {"terminal_font_size",
       csc::Value{static_cast<double>(s.terminal_font_size)}},
      {"editor_line_spacing",
       csc::Value{static_cast<double>(s.editor_line_spacing)}},
      {"project_columns",
       csc::Value{static_cast<std::int64_t>(s.project_columns)}},
      {"build_log_level",
       csc::Value{static_cast<std::int64_t>(s.build_log_level)}},
  };
}

bool CscValidateSettingsField(const std::string& field,
                              const csc::Value& to,
                              std::string* error) {
  const double v = std::holds_alternative<std::int64_t>(to)
                       ? static_cast<double>(
                             std::get<std::int64_t>(to))
                       : std::holds_alternative<double>(to)
                             ? std::get<double>(to)
                             : 0.0;
  struct Range {
    const char* field;
    double lo, hi;
  };
  for (const Range r : {Range{"theme_mode", 0, 2},
                        Range{"project_columns", 1, 4},
                        Range{"build_log_level", 0, 3},
                        Range{"editor_font_size", 8, 32},
                        Range{"terminal_font_size", 8, 32},
                        Range{"editor_line_spacing", 0.5, 3.0}}) {
    if (field == r.field && (v < r.lo || v > r.hi)) {
      *error = field + " value " + std::to_string(v) +
               " outside [" + std::to_string(r.lo) + ", " +
               std::to_string(r.hi) + "]";
      return false;
    }
  }
  return true;
}

// (Re)build the state engine when the storage root changes
// (shared-storage permission granted after launch). Domain
// hooks capture the model weakly; settings persist to
// data_dir/settings.txt exactly like the UI path.
csc::StateEngine& CscEnsureEngine(ModelPtr model) {
  CscBridgeState& bridge = CscBridge();
  if (bridge.engine &&
      bridge.engine_storage_root == model->storage_root) {
    return *bridge.engine;
  }
  bridge.engine = std::make_unique<csc::StateEngine>(
      (std::filesystem::path(model->storage_root) / ".csc-bridge" /
       "snapshots")
          .string());
  bridge.engine_storage_root = model->storage_root;
  const std::weak_ptr<Model> weak = model;

  csc::DomainDef settings;
  settings.name = "settings";
  settings.writable = true;
  settings.reversible = true;
  settings.confirm_level = "program";
  settings.validate = CscValidateSettingsField;
  settings.hooks.read_all = [weak] {
    const ModelPtr m = weak.lock();
    return m ? CscSettingsValues(m->settings) : csc::Values{};
  };
  settings.hooks.apply_all = [weak](const csc::Values& values,
                                    std::string* error) {
    const ModelPtr m = weak.lock();
    if (!m) {
      *error = "model gone";
      return false;
    }
    auto get_int = [&](const char* field, std::int64_t fallback) {
      const auto it = values.find(field);
      if (it == values.end()) return fallback;
      if (const auto* i = std::get_if<std::int64_t>(&it->second)) {
        return *i;
      }
      return static_cast<std::int64_t>(
          std::get<double>(it->second));
    };
    auto get_double = [&](const char* field, double fallback) {
      const auto it = values.find(field);
      if (it == values.end()) return fallback;
      if (const auto* d = std::get_if<double>(&it->second)) {
        return *d;
      }
      return static_cast<double>(
          std::get<std::int64_t>(it->second));
    };
    auto get_bool = [&](const char* field, bool fallback) {
      const auto it = values.find(field);
      return it == values.end()
                 ? fallback
                 : std::get<bool>(it->second);
    };
    core::Settings& s = m->settings;
    s.theme_mode = static_cast<core::ThemeMode>(get_int(
        "theme_mode", static_cast<std::int64_t>(s.theme_mode)));
    s.show_line_numbers =
        get_bool("show_line_numbers", s.show_line_numbers);
    s.symbol_bar = get_bool("symbol_bar", s.symbol_bar);
    s.editor_font_size = static_cast<float>(
        get_double("editor_font_size", s.editor_font_size));
    s.terminal_font_size = static_cast<float>(
        get_double("terminal_font_size", s.terminal_font_size));
    s.editor_line_spacing = static_cast<float>(
        get_double("editor_line_spacing", s.editor_line_spacing));
    s.project_columns = static_cast<int>(
        get_int("project_columns", s.project_columns));
    s.build_log_level = static_cast<int>(
        get_int("build_log_level", s.build_log_level));
    return true;
  };
  settings.hooks.persist = [weak](std::string* error) {
    const ModelPtr m = weak.lock();
    if (!m) {
      *error = "model gone";
      return false;
    }
    if (!core::SaveSettings(m->data_dir, m->settings)) {
      *error = "SaveSettings failed";
      return false;
    }
    return true;
  };
  settings.hooks.read_raw =
      [weak]() -> std::optional<std::string> {
    const ModelPtr m = weak.lock();
    if (!m) return std::nullopt;
    const std::filesystem::path path =
        std::filesystem::path(m->data_dir) / "settings.txt";
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
  };
  settings.hooks.write_raw =
      [weak](const std::optional<std::string>& text,
             std::string* error) {
        const ModelPtr m = weak.lock();
        if (!m) {
          *error = "model gone";
          return false;
        }
        const std::filesystem::path path =
            std::filesystem::path(m->data_dir) / "settings.txt";
        std::error_code ec;
        if (!text) {
          std::filesystem::remove(path, ec);
          return !ec;
        }
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) {
          *error = "cannot write settings.txt";
          return false;
        }
        out << *text;
        return static_cast<bool>(out);
      };
  bridge.engine->RegisterDomain(std::move(settings));

  csc::DomainDef app;
  app.name = "app";
  app.writable = false;
  app.hooks.read_all = [weak] {
    const ModelPtr m = weak.lock();
    if (!m) return csc::Values{};
    return csc::Values{
        {"page", csc::Value{std::string(PageName(m->page))}},
        {"dark", csc::Value{m->dark}},
        {"drawer_open", csc::Value{m->drawer_open}},
        {"notification", csc::Value{m->notification}},
        {"status", csc::Value{m->status}},
        {"current_project", csc::Value{m->current_project.name}},
    };
  };
  bridge.engine->RegisterDomain(std::move(app));

  csc::DomainDef project;
  project.name = "project";
  project.writable = false;
  project.hooks.read_all = [weak] {
    const ModelPtr m = weak.lock();
    if (!m) return csc::Values{};
    const core::ProjectInfo& p = m->current_project;
    return csc::Values{
        {"name", csc::Value{p.name}},
        {"path", csc::Value{p.path}},
        {"template_id", csc::Value{p.template_id}},
        {"project_type", csc::Value{p.project_type}},
        {"app_name", csc::Value{p.app_name}},
        {"package_name", csc::Value{p.package_name}},
    };
  };
  bridge.engine->RegisterDomain(std::move(project));
  return *bridge.engine;
}

const char* CscRoleName(SemanticRole role) {
  switch (role) {
    case SemanticRole::Generic: return "generic";
    case SemanticRole::Text: return "text";
    case SemanticRole::Heading: return "heading";
    case SemanticRole::Image: return "image";
    case SemanticRole::Button: return "button";
    case SemanticRole::Link: return "link";
    case SemanticRole::Checkbox: return "checkbox";
    case SemanticRole::RadioButton: return "radioButton";
    case SemanticRole::Switch: return "switch";
    case SemanticRole::Slider: return "slider";
    case SemanticRole::ProgressIndicator:
      return "progressIndicator";
    case SemanticRole::ComboBox: return "comboBox";
    case SemanticRole::TextField: return "textField";
    case SemanticRole::SearchField: return "searchField";
    case SemanticRole::Tab: return "tab";
    case SemanticRole::TabList: return "tabList";
    case SemanticRole::Menu: return "menu";
    case SemanticRole::MenuItem: return "menuItem";
    case SemanticRole::Dialog: return "dialog";
    case SemanticRole::Navigation: return "navigation";
    case SemanticRole::List: return "list";
    case SemanticRole::ListItem: return "listItem";
    case SemanticRole::Grid: return "grid";
    case SemanticRole::GridCell: return "gridCell";
    case SemanticRole::ScrollView: return "scrollView";
    case SemanticRole::Tree: return "tree";
    case SemanticRole::TreeItem: return "treeItem";
    case SemanticRole::Separator: return "separator";
  }
  return "generic";
}

struct CscActionName {
  SemanticActionKind kind;
  const char* name;
};
constexpr CscActionName kCscActions[] = {
    {SemanticActionKind::Activate, "activate"},
    {SemanticActionKind::Focus, "focus"},
    {SemanticActionKind::SetText, "setText"},
    {SemanticActionKind::SetSelection, "setSelection"},
    {SemanticActionKind::SetValue, "setValue"},
    {SemanticActionKind::Increment, "increment"},
    {SemanticActionKind::Decrement, "decrement"},
    {SemanticActionKind::Scroll, "scroll"},
    {SemanticActionKind::ShowOnScreen, "showOnScreen"},
    {SemanticActionKind::Expand, "expand"},
    {SemanticActionKind::Collapse, "collapse"},
    {SemanticActionKind::Dismiss, "dismiss"},
    {SemanticActionKind::SetSelected, "setSelected"},
    {SemanticActionKind::Custom, "custom"},
};

// Current semantic frame via an extra BuildFrame() on the UI
// thread. RISK (device round must verify): BuildFrame outside
// the host frame loop may interact with pending composition /
// presentation; revision+node count are ProbeLogged around the
// call so a crash/re-entry leaves evidence in logcat.
std::shared_ptr<const SemanticFrame> CscCurrentFrame(
    std::string* error_code, std::string* error) {
  CscBridgeState& bridge = CscBridge();
  if (!bridge.window) {
    *error_code = "window_not_captured";
    *error = "UiWindow not captured yet (platform module "
             "factory has not run)";
    return nullptr;
  }
  ProbeLog("csc_bridge BuildFrame begin last_revision=" +
           std::to_string(bridge.last_revision));
  try {
    const FrameCommit& commit = bridge.window->BuildFrame();
    std::shared_ptr<const SemanticFrame> frame =
        commit.semantic_frame;
    if (!frame) {
      *error_code = "no_semantic_frame";
      *error = "FrameCommit carries no semantic_frame";
      return nullptr;
    }
    bridge.last_revision = frame->revision;
    ProbeLog("csc_bridge BuildFrame end revision=" +
             std::to_string(frame->revision) +
             " nodes=" + std::to_string(frame->nodes.size()));
    return frame;
  } catch (const std::exception& e) {
    *error_code = "build_frame_failed";
    *error = e.what();
    ProbeLog(std::string("csc_bridge BuildFrame exception ") +
             e.what());
    return nullptr;
  }
}

std::string CscArgString(const CscJson& args, const char* key) {
  const CscJson* value = args.Find(key);
  return value && value->IsString() ? value->str : std::string{};
}

// One command. On failure returns false with named
// error_code/error; *result may still carry diagnostic payload
// (e.g. current values on a rejected proposal).
bool CscHandleCommand(ModelPtr model,
                      const std::function<void()>& bump,
                      const std::string& cmd, const CscJson& args,
                      CscJson* result, std::string* error_code,
                      std::string* error) {
  CscBridgeState& bridge = CscBridge();
  auto fail = [&](const char* code, std::string message) {
    *error_code = code;
    *error = std::move(message);
    return false;
  };

  if (cmd == "bridge.ping") {
    *result = CscJson::Object();
    result->Set("version", CscJson::Int(1));
    result->Set("revision",
                CscJson::Int(static_cast<std::int64_t>(
                    bridge.last_revision)));
    result->Set("page",
                CscJson::String(PageName(model->page)));
    result->Set("windowCaptured",
                CscJson::Bool(bridge.window != nullptr));
    return true;
  }

  if (cmd == "screen.snapshot") {
    const auto frame = CscCurrentFrame(error_code, error);
    if (!frame) return false;
    CscJson nodes = CscJson::Array();
    for (const SemanticNode& node : frame->nodes) {
      csc::NodeData data;
      data.id = node.id;
      data.parent = node.parent;
      data.role = CscRoleName(node.role);
      data.label = node.label;
      data.value = node.value;
      data.placeholder = node.placeholder;
      data.identifier = node.identifier;
      data.enabled = node.enabled;
      data.focused = node.focused;
      data.selected = node.selected;
      if (node.checked) {
        data.checked =
            *node.checked != SemanticCheckedState::Unchecked;
      }
      data.expanded = node.expanded;
      data.offscreen = node.offscreen;
      data.secure = node.secure;
      data.bounds[0] = node.bounds.x;
      data.bounds[1] = node.bounds.y;
      data.bounds[2] = node.bounds.width;
      data.bounds[3] = node.bounds.height;
      for (const CscActionName& action : kCscActions) {
        if (node.actions & SemanticActionMask(action.kind)) {
          data.actions.push_back(action.name);
        }
      }
      nodes.array.push_back(csc::NodeToJson(data));
    }
    CscJson events = CscJson::Array();
    for (const csc::BridgeEvent& event : bridge.events.Drain()) {
      CscJson item = CscJson::Object();
      item.Set("kind", CscJson::String(event.kind));
      item.Set("text", CscJson::String(event.text));
      item.Set("source", CscJson::String(event.source));
      item.Set("at", CscJson::Int(event.at_ms));
      events.array.push_back(std::move(item));
    }
    *result = CscJson::Object();
    result->Set("revision", CscJson::Int(static_cast<std::int64_t>(
                                frame->revision)));
    result->Set("root", CscJson::Int(
                            static_cast<std::int64_t>(frame->root)));
    result->Set("nodes", std::move(nodes));
    result->Set("events", std::move(events));
    return true;
  }

  if (cmd == "screen.action") {
    const std::string identifier =
        CscArgString(args, "identifier");
    const std::string label = CscArgString(args, "label");
    const std::string action_name = CscArgString(args, "action");
    if (identifier.empty() && label.empty()) {
      return fail("missing_selector",
                  "screen.action needs identifier or label");
    }
    const CscActionName* action = nullptr;
    for (const CscActionName& candidate : kCscActions) {
      if (action_name == candidate.name) action = &candidate;
    }
    if (!action) {
      return fail("unknown_action",
                  "unknown action: " + action_name);
    }
    const auto frame = CscCurrentFrame(error_code, error);
    if (!frame) return false;
    // Identifier wins over label; label must be unambiguous
    // unless the caller passes an explicit index.
    std::vector<const SemanticNode*> matches;
    for (const SemanticNode& node : frame->nodes) {
      const bool hit = !identifier.empty()
                           ? node.identifier == identifier
                           : node.label == label;
      if (hit) matches.push_back(&node);
    }
    if (matches.empty()) {
      return fail("node_not_found",
                  "no node with " +
                      std::string(identifier.empty()
                                      ? "label="
                                      : "identifier=") +
                      (identifier.empty() ? label : identifier) +
                      " in revision " +
                      std::to_string(frame->revision));
    }
    std::size_t index = 0;
    if (const CscJson* index_json = args.Find("index");
        index_json && index_json->IsNumber()) {
      index = static_cast<std::size_t>(index_json->integer);
    } else if (matches.size() > 1) {
      return fail("ambiguous_selector",
                  std::to_string(matches.size()) +
                      " nodes match; pass index");
    }
    if (index >= matches.size()) {
      return fail("index_out_of_range",
                  "index " + std::to_string(index) + " of " +
                      std::to_string(matches.size()) + " matches");
    }
    const SemanticNode& node = *matches[index];
    if (!(node.actions & SemanticActionMask(action->kind))) {
      return fail("action_unavailable",
                  std::string("node ") +
                      std::to_string(node.id) + " (" + node.label +
                      ") does not advertise action " +
                      action_name);
    }
    SemanticAction semantic;
    semantic.kind = action->kind;
    const CscJson* value = args.Find("value");
    switch (action->kind) {
      case SemanticActionKind::SetText:
        if (!value || !value->IsString()) {
          return fail("missing_value",
                      "setText needs string value");
        }
        semantic.value = value->str;
        break;
      case SemanticActionKind::SetValue:
        if (!value || !value->IsNumber()) {
          return fail("missing_value",
                      "setValue needs numeric value");
        }
        semantic.value = value->number;
        break;
      case SemanticActionKind::SetSelected:
        if (!value || !value->IsBool()) {
          return fail("missing_value",
                      "setSelected needs bool value");
        }
        semantic.value = value->boolean;
        break;
      case SemanticActionKind::Custom:
        if (!value || !value->IsNumber()) {
          return fail("missing_value",
                      "custom needs numeric value");
        }
        semantic.value =
            static_cast<std::uint64_t>(value->integer);
        break;
      case SemanticActionKind::Scroll: {
        if (!value || !value->IsArray() ||
            value->array.size() != 2) {
          return fail("missing_value",
                      "scroll needs value [dx, dy]");
        }
        semantic.value = Point{
            static_cast<float>(value->array[0].number),
            static_cast<float>(value->array[1].number)};
        break;
      }
      case SemanticActionKind::SetSelection: {
        if (!value || !value->IsArray() ||
            value->array.size() != 2) {
          return fail("missing_value",
                      "setSelection needs value [start, end]");
        }
        semantic.value = TextRange{
            static_cast<TextOffset>(value->array[0].integer),
            static_cast<TextOffset>(value->array[1].integer)};
        break;
      }
      default:
        semantic.value = std::monostate{};
        break;
    }
    const std::uint64_t node_id = node.id;
    const std::string node_label = node.label;
    const std::string node_identifier = node.identifier;
    ProbeLog("csc_bridge PerformSemanticAction node=" +
             std::to_string(node_id) + " action=" + action_name +
             " identifier=" + node_identifier);
    bool accepted = false;
    try {
      accepted =
          bridge.window->PerformSemanticAction(node_id, semantic);
    } catch (const std::exception& e) {
      return fail("action_exception", e.what());
    }
    if (!accepted) {
      return fail("stale_or_rejected",
                  "PerformSemanticAction rejected node " +
                      std::to_string(node_id) +
                      " (stale node or component refused)");
    }
    bump();
    *result = CscJson::Object();
    result->Set("nodeId",
                CscJson::Int(static_cast<std::int64_t>(node_id)));
    result->Set("label", CscJson::String(node_label));
    result->Set("identifier", CscJson::String(node_identifier));
    result->Set("action", CscJson::String(action_name));
    result->Set("revision", CscJson::Int(static_cast<std::int64_t>(
                                frame->revision)));
    return true;
  }

  if (cmd == "state.read") {
    const std::string domain = CscArgString(args, "domain");
    const csc::ReadResult read =
        CscEnsureEngine(model).Read(domain);
    if (!read.ok) return fail(read.error_code.c_str(), read.error);
    *result = CscJson::Object();
    result->Set("domain", CscJson::String(domain));
    result->Set("version",
                CscJson::Int(static_cast<std::int64_t>(
                    read.version)));
    result->Set("values", csc::ValuesToJson(read.values));
    return true;
  }

  if (cmd == "state.propose") {
    const std::string domain = CscArgString(args, "domain");
    const CscJson* base = args.Find("baseVersion");
    const CscJson* changes_json = args.Find("changes");
    if (!base || !base->IsNumber() || !changes_json ||
        !changes_json->IsArray()) {
      return fail("bad_request",
                  "state.propose needs baseVersion and "
                  "changes[]");
    }
    std::vector<csc::Change> changes;
    for (const CscJson& item : changes_json->array) {
      const CscJson* field = item.Find("field");
      const CscJson* from = item.Find("from");
      const CscJson* to = item.Find("to");
      if (!field || !field->IsString() || !from || !to) {
        return fail("bad_request",
                    "each change needs field/from/to");
      }
      csc::Change change;
      change.field = field->str;
      std::string value_error;
      if (!csc::JsonToValue(*from, &change.from, &value_error) ||
          !csc::JsonToValue(*to, &change.to, &value_error)) {
        return fail("bad_request", value_error);
      }
      changes.push_back(std::move(change));
    }
    const csc::ProposeResult proposed =
        CscEnsureEngine(model).Propose(
            domain, static_cast<std::uint64_t>(base->integer),
            std::move(changes));
    if (!proposed.ok) {
      *result = CscJson::Object();
      result->Set("currentVersion",
                  CscJson::Int(static_cast<std::int64_t>(
                      proposed.current_version)));
      result->Set("currentValues",
                  csc::ValuesToJson(proposed.current_values));
      return fail(proposed.error_code.c_str(), proposed.error);
    }
    CscJson diff = CscJson::Array();
    for (const csc::Change& change : proposed.proposal.diff) {
      CscJson item = CscJson::Object();
      item.Set("field", CscJson::String(change.field));
      item.Set("from", csc::ValueToJson(change.from));
      item.Set("to", csc::ValueToJson(change.to));
      diff.array.push_back(std::move(item));
    }
    *result = CscJson::Object();
    result->Set("proposalId",
                CscJson::String(proposed.proposal.id));
    result->Set("diff", std::move(diff));
    result->Set("reversible",
                CscJson::Bool(proposed.proposal.reversible));
    result->Set("confirmLevel",
                CscJson::String(proposed.proposal.confirm_level));
    return true;
  }

  if (cmd == "state.commit") {
    const std::string proposal_id =
        CscArgString(args, "proposalId");
    const csc::CommitResult committed =
        CscEnsureEngine(model).Commit(proposal_id);
    if (!committed.ok) {
      *result = CscJson::Object();
      result->Set("currentVersion",
                  CscJson::Int(static_cast<std::int64_t>(
                      committed.current_version)));
      result->Set("currentValues",
                  csc::ValuesToJson(committed.current_values));
      return fail(committed.error_code.c_str(), committed.error);
    }
    bump();
    *result = CscJson::Object();
    result->Set("newVersion",
                CscJson::Int(static_cast<std::int64_t>(
                    committed.new_version)));
    result->Set("snapshotId",
                CscJson::String(committed.snapshot_id));
    return true;
  }

  if (cmd == "state.rollback") {
    const std::string snapshot_id =
        CscArgString(args, "snapshotId");
    const csc::RollbackResult rolled =
        CscEnsureEngine(model).Rollback(snapshot_id);
    if (!rolled.ok) {
      return fail(rolled.error_code.c_str(), rolled.error);
    }
    bump();
    *result = CscJson::Object();
    result->Set("restoredVersion",
                CscJson::Int(static_cast<std::int64_t>(
                    rolled.restored_version)));
    result->Set("snapshotVersion",
                CscJson::Int(static_cast<std::int64_t>(
                    rolled.snapshot_version)));
    result->Set("domain", CscJson::String(rolled.domain));
    return true;
  }

  return fail("unknown_command", "unknown command: " + cmd);
}

// Poll the file channel once (UI thread, 50 ms task). Toast
// observation runs every poll so events are queued even when no
// request is in flight.
void CscBridgePoll(ModelPtr model,
                   const std::function<void()>& bump) {
  if (!model || model->storage_root.empty()) return;
  CscBridgeState& bridge = CscBridge();
  for (csc::BridgeEvent& event : bridge.toasts.Observe(
           model->notification, model->status, CscNowMs())) {
    ProbeLog("csc_bridge toast source=" + event.source +
             " text=" + event.text);
    bridge.events.Push(std::move(event));
  }
  namespace fs = std::filesystem;
  const fs::path dir =
      fs::path(model->storage_root) / ".csc-bridge";
  std::error_code ec;
  if (bridge.bridge_dir_ready_for != model->storage_root) {
    fs::create_directories(dir / "snapshots", ec);
    if (!ec) bridge.bridge_dir_ready_for = model->storage_root;
  }
  std::vector<fs::path> requests;
  for (const auto& entry : fs::directory_iterator(dir, ec)) {
    const std::string name = entry.path().filename().string();
    if (name.rfind("req-", 0) == 0 && name.size() > 9 &&
        name.compare(name.size() - 5, 5, ".json") == 0) {
      requests.push_back(entry.path());
    }
  }
  std::sort(requests.begin(), requests.end());
  for (const fs::path& path : requests) {
    const auto started = std::chrono::steady_clock::now();
    const std::string name = path.filename().string();
    const std::string file_id =
        name.substr(4, name.size() - 9);  // req-<id>.json
    CscJson response = CscJson::Object();
    CscJson result = CscJson::Object();
    std::string error_code;
    std::string error;
    std::string cmd;
    CscJson request_id = CscJson::String(file_id);
    bool ok = false;
    try {
      std::ifstream in(path, std::ios::binary);
      std::ostringstream buffer;
      buffer << in.rdbuf();
      const std::string text = buffer.str();
      if (text.size() > (1u << 20)) {
        error_code = "request_too_large";
        error = "request exceeds 1 MiB";
      } else {
        const auto parsed = plugin::ParseJson(text);
        if (!parsed.ok || !parsed.value.IsObject()) {
          error_code = "bad_json";
          error = parsed.error;
        } else {
          if (const CscJson* id = parsed.value.Find("id")) {
            request_id = *id;
          }
          cmd = CscArgString(parsed.value, "cmd");
          const CscJson* args_json = parsed.value.Find("args");
          const CscJson args =
              args_json && args_json->IsObject()
                  ? *args_json
                  : parsed.value;  // tolerate flat form
          if (cmd.empty()) {
            error_code = "bad_request";
            error = "request has no cmd";
          } else {
            ok = CscHandleCommand(model, bump, cmd, args, &result,
                                  &error_code, &error);
          }
        }
      }
    } catch (const std::exception& e) {
      ok = false;
      error_code = "bridge_exception";
      error = e.what();
    }
    const long long ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started)
            .count();
    response.Set("id", request_id);
    response.Set("ok", CscJson::Bool(ok));
    if (ok) {
      response.Set("result", std::move(result));
    } else {
      CscJson err = CscJson::Object();
      err.Set("code", CscJson::String(error_code));
      err.Set("message", CscJson::String(error));
      response.Set("error", std::move(err));
      response.Set("result", std::move(result));
    }
    response.Set("ms", CscJson::Int(ms));
    const fs::path resp_path = dir / ("resp-" + file_id + ".json");
    const fs::path tmp_path =
        dir / ("resp-" + file_id + ".json.tmp");
    {
      std::ofstream out(tmp_path, std::ios::binary);
      out << plugin::SerializeJson(response);
    }
    fs::rename(tmp_path, resp_path, ec);
    fs::remove(path, ec);
    ProbeLog("csc_bridge req id=" + file_id + " cmd=" + cmd +
             " ok=" + (ok ? "1" : "0") +
             " ms=" + std::to_string(ms) +
             (ok ? std::string{} : " error=" + error_code));
  }
}
#endif  // __ANDROID__ && !NDEBUG

[[huxerui::composable]]
View RootScreen() {
  auto model_state = UseState<ModelPtr>(std::make_shared<Model>());
  ModelPtr model = model_state.Get();
  auto version = UseState(0);
  g_pinch_model = model;
  g_pinch_version = version;
  auto search_value = UseState(TextEditingValue{});
  auto find_value = UseState(TextEditingValue{});
  auto replace_value = UseState(TextEditingValue{});
  auto rename_value = UseState(TextEditingValue{});
  auto entry_name_value = UseState(TextEditingValue{});
  auto entry_focus = UseViewHandle();
  auto rename_focus = UseViewHandle();
  // UI-038/039 dialog inputs: 行距 / 取色 hex.
  auto spacing_value = UseState(TextEditingValue{});
  auto color_value = UseState(TextEditingValue{});
  auto url_value = UseState(TextEditingValue{});
  auto tasks = UseTaskScope();
  const auto resources = UseService<Resources>();
  // File picker for 导入工程/安装插件 (UI-022); controller for the
  // embedded browser (UI-042). Both retained at the root so the
  // overlays/pages below can capture them.
  auto picker = UseService<FilePicker>();
  WebViewController browser_controller = UseWebViewController();
  const Size client_size = UseWindow().ClientSize();
  const bool system_dark =
      UseSystemThemeBrightness() == ThemeBrightness::Dark;
  (void)version.Get();
  Model& m = *model;
  if (client_size.width > 0.0F) {
    m.window_w = client_size.width;
    m.window_h = client_size.height;
  }
  const bool landscape = m.window_w > m.window_h && m.window_h > 0.0F;
  if (m.page != Page::Editor) m.editor_attached = false;
  // Returning to the editor builds a fresh controller with no
  // selection, so the 选择文字 bar flag must not survive any
  // leave path (designer / home / docs / ...), not only the
  // designer back callback (2026-12-23 toolbar残留).
  if (m.page != Page::Editor) ClearEditorSelectionState(m);
  auto bump = [version] { version.Update([](int& v) { ++v; }); };
  auto save_settings = [model] {
    core::SaveSettings(model->data_dir, model->settings);
  };

  if (!m.initialized) {
    m.initialized = true;
    try {
      m.data_dir = UseApplication().Directories().data_directory.Path();
    } catch (...) {
      m.data_dir = ".";
    }
    m.settings = core::LoadSettings(m.data_dir);
    // UI-040 deferred columns: snapshot at startup (下次启动生效）.
    m.applied_project_columns =
        std::clamp(m.settings.project_columns, 1, 4);
    m.run_config_ids = LoadRunConfigIds(m.data_dir);
    ResolveStorage(m);
    // Highlight prewarm (2026-12-19 video: first editor open sat
    // uncoloured ~200 ms while the grammar compiled on the
    // decoration worker). Create the provider now and compile
    // the grammar in the background, before any project opens.
    if (!m.decoration_provider) {
      m.decoration_provider =
          std::make_shared<editor::SweetLineDecorationProvider>(
              resources->GetRawResource(app::raw::syntaxes_tiecode_json)
                  .ReadString(),
              resources->GetRawResource(app::raw::syntaxes_java_json)
                  .ReadString(),
              resources->GetRawResource(app::raw::syntaxes_cpp_json)
                  .ReadString(),
              "main.t");
      m.decoration_provider->WarmUp();
    }
  }
  MaybeRefreshPluginRegistries(m);
  // Debug-log keep-alive notification tap returns to the log
  // page: MainActivity drops this flag file on the intent extra
  // (minimal app.cpp touch, debug-log line 2026-12-17).
  {
    std::error_code flag_ec;
    const std::filesystem::path flag =
        std::filesystem::path(m.data_dir) / "open-log-page";
    if (std::filesystem::exists(flag, flag_ec)) {
      std::filesystem::remove(flag, flag_ec);
      m.log_tab_id = "tiehuxer.builtin/log";
      m.show_log_sheet = true;
    }
  }
  // File association (.rmx/.tlb/.tsp/.rsz): MainActivity copied
  // the viewed file into private staging and dropped its path;
  // route by extension into the same approval/install flows the
  // pickers use. .tsp/.rsz inner format is unverified (audit
  // B10): registered, named, not guessed.
  {
    std::error_code flag_ec;
    const std::filesystem::path flag =
        std::filesystem::path(m.data_dir) / "open-file-path";
    const std::filesystem::path error_flag =
        std::filesystem::path(m.data_dir) / "open-file-error";
    if (std::filesystem::exists(error_flag, flag_ec)) {
      std::filesystem::remove(error_flag, flag_ec);
      m.notification = "打开文件失败：无法读取所选文件";
      ProbeLog("open_file error");
    }
    if (std::filesystem::exists(flag, flag_ec)) {
      std::string path;
      {
        std::ifstream in(flag);
        std::getline(in, path);
      }
      std::filesystem::remove(flag, flag_ec);
      std::string ext = std::filesystem::path(path).extension().string();
      for (char& c : ext) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
      }
      ProbeLog("open_file ext=" + ext);
      if (ext == ".rmx" || ext == ".hpk") {
        // Unified .rmx: route by content (PluginKit native /
        // script / legacy native); .hpk is the same bundle bytes
        // under the old suffix and stays importable.
        if (!m.plugin_page) {
          m.plugin_page = plugin_page::MakePluginPageState(m.storage_root, m.data_dir);
        }
        m.plugin_page->show_import = false;
        plugin_page::RoutePluginImport(m.plugin_page, bump, tasks,
                                       path);
        m.page = Page::Plugins;
      } else if (ext == ".tlb") {
        if (!m.tie_lib_page) {
          m.tie_lib_page = tie_lib_page::MakeTieLibPageState(m.storage_root);
        }
        m.tie_lib_page->project_path = m.current_project.path;
        m.tie_lib_page->project_name = m.current_project.name;
        m.tie_lib_page->payload_root = m.data_dir + "/compiler";
        m.tie_lib_page->pending =
            m.tie_lib_page->manager().InspectPackage(path);
        m.tie_lib_page->pending_path = path;
        if (!m.tie_lib_page->pending.ok) {
          m.tie_lib_page->has_pending = false;
          m.tie_lib_page->SetMessage(m.tie_lib_page->pending.error, true);
        } else if (m.tie_lib_page->pending.name_conflict ||
                   m.tie_lib_page->pending.builtin_conflict) {
          m.tie_lib_page->has_pending = true;
        } else {
          const auto result = m.tie_lib_page->manager().InstallPackage(
              path, core::TieLibManager::ConflictPolicy::Fail);
          m.tie_lib_page->has_pending = false;
          m.tie_lib_page->SetMessage(
              result.ok ? "成功安装绳包！" + result.installed_name
                        : result.error,
              !result.ok);
        }
        m.tie_lib_page->show_install = true;
        m.tie_lib_page->Refresh();
        m.page = Page::TieLibs;
      } else if (ext == ".tsp" || ext == ".rsz") {
        m.notification =
            "暂不支持导入 " + ext +
            " 分享包（内层格式未取证，已登记待互通评估）";
      } else if (!path.empty()) {
        m.notification = "不支持打开此文件类型：" + ext;
      }
    }
  }
  m.dark = core::ResolveDarkTheme(m.settings.theme_mode, system_dark);
  const Palette p = m.dark ? DarkPalette() : LightPalette();
  g_editor_dark = m.dark;
  // Immersive bars: status follows the page's top surface,
  // navigation its bottom surface (see SetSystemBars). Splash-like
  // pages keep splashColor; home status is windowBackground over
  // the background top bar, navigation colorButtonNormal over the
  // bottom bar; create/editor/settings-family top bars are surface,
  // and create (form card to the bottom), editor (symbol bar /
  // log tab bar) and docs (bottom buttons) end in surface too.
  const bool splash_like = m.page == Page::Splash ||
                           m.page == Page::Welcome ||
                           m.page == Page::Scheme;
  const Color status_bar_color =
      splash_like ? p.splash
      : m.page == Page::Home ? p.background
                             : p.surface;
  const Color nav_bar_color =
      splash_like ? p.splash
      : (m.page == Page::Home || m.page == Page::Create ||
         m.page == Page::Editor || m.page == Page::Docs ||
         m.page == Page::Terminal || m.page == Page::Designer)
          ? p.surface
          : p.background;
  const bool light_bar_icons = splash_like || m.dark;

  // Probe signature: log every observable state transition once.
  {
    const core::EditorTab* tab = m.tabs.active();
    std::string signature =
        std::string("page=") + PageName(m.page) +
        " dark=" + (m.dark ? "1" : "0") +
        " welcome=" + std::to_string(m.welcome_page) +
        " tabs=" + std::to_string(m.tabs.tabs().size()) +
        " active=" + (tab ? tab->name : std::string("-")) +
        " dirty=" + (tab && tab->dirty ? "1" : "0") +
        " drawer=" + (m.drawer_open ? "1" : "0") +
        " rdrawer=" + (m.right_drawer_open ? "1" : "0") +
        " sheet=" + (m.sheet.empty() ? "-" : m.sheet) +
        " find=" + (m.show_find ? "1" : "0") +
        " logsheet=" + (m.show_log_sheet ? "1" : "0") +
        " building=" + (m.building ? "1" : "0") +
        " centermenu=" + (m.show_center_menu ? "1" : "0") +
        " createsheet=" + (m.show_create_sheet ? "1" : "0") +
        " win=" + std::to_string(static_cast<int>(m.window_w)) + "x" +
        std::to_string(static_cast<int>(m.window_h)) +
        " land=" + (landscape ? "1" : "0");
    if (signature != m.probe_signature) {
      m.probe_signature = signature;
      ProbeLog("state " + signature);
      SetSystemBars(ToArgb32(status_bar_color), ToArgb32(nav_bar_color),
                    light_bar_icons, light_bar_icons);
    }
  }
#if defined(__ANDROID__) && !defined(NDEBUG)
  // 编译式控屏 P0 bridge: capture UiWindow via the platform
  // module factory (committed Lifecycle setup, outside
  // composition), then poll the file channel every 50 ms.
  Lifecycle(
      [tasks, model, version] {
        try {
          auto module =
              OpenPlatformModule<std::shared_ptr<CscWindowModule>>(
                  "tiehuxer/csc-bridge");
          (void)module;
        } catch (const std::exception& e) {
          ProbeLog(std::string("csc_bridge window capture failed ") +
                   e.what());
        }
        TaskHandle handle =
            tasks.Launch([model, version]() -> Task<void> {
              const std::function<void()> bump = [version] {
                version.Update([](int& v) { ++v; });
              };
              while (true) {
                co_await Delay(std::chrono::milliseconds(50));
                CscBridgePoll(model, bump);
              }
            });
        return [handle] { handle.Cancel(); };
      },
      0);
#endif
  // Splash auto-advance: original cold start reached Home between
  // 2.6-3.6s including virtual-display overhead (ORIGINAL-PAGES S1);
  // ~2.6s here. Flow: Splash -> 使用须知 -> Welcome -> Home.
  Lifecycle(
      [tasks, model, version] {
        TaskHandle handle;
        if (model->page == Page::Splash) {
          if (!model->payload_prewarm_started) {
            model->payload_prewarm_started = true;
            // Prime the InstallService class global ref on this
            // (UI) thread: worker threads FindClass through the
            // system classloader and miss app classes, so an
            // unprimed ensurePayload silently returned empty and
            // first-run-after-upgrade materialization copied the
            // stale extracted payload (device 2026-12-24
            // payload1224: HUI rope missing 桥传输.t).
            (void)CallInstallService("nativeLibraryDir", {});
            // Prewarm payload extraction off the UI thread so
            // first project open does not pay it synchronously.
            tasks.Launch([]() -> Task<void> {
              const std::string r = co_await RunWorker(
                  [] { return CallInstallService("ensurePayload", {}); });
              ProbeLog("payload_prewarm " + r.substr(0, 40));
            });
            // PluginKit phase 2+4: batch-migrate installed legacy
            // native plugins (convert + install inheriting
            // approval/grants/enabled, then clean the legacy
            // registry entry + Programs package once the kit
            // package is verified present; failures retain both).
            // Idempotent; already-converted packages skip
            // conversion and go straight to cleanup.
            // Off the cold-start path (splash window), failures
            // named in the probe log + notification, never
            // silently dropped.
            tasks.Launch([model, version]() -> Task<void> {
              std::string summary;
              const std::string error =
                  co_await tiehuxer::pluginkit_host::
                      MigrateInstalledLegacy(model->data_dir,
                                             model->storage_root,
                                             &summary);
              ProbeLog("legacy_migration " + summary);
              if (!error.empty()) {
                model->notification = summary;
                version.Update([](int& v) { ++v; });
              }
            });
          }
          handle = tasks.Launch([model, version]() -> Task<void> {
            co_await Delay(std::chrono::milliseconds(2600));
            if (model->page == Page::Splash) {
              model->page = !model->settings.scheme_seen
                                ? Page::Scheme
                                : model->settings.welcome_seen ? Page::Home
                                                               : Page::Welcome;
              version.Update([](int& v) { ++v; });
            }
          });
        }
        return [handle] { handle.Cancel(); };
      },
      m.page);
  // Toast auto-dismiss: status/notification clear themselves after
  // 2.5s (original Toast behaviour; previously they stuck across
  // pages until tapped).
  Lifecycle(
      [tasks, model, version] {
        TaskHandle handle;
        if (!model->status.empty()) {
          const std::string shown = model->status;
          handle = tasks.Launch([model, version, shown]() -> Task<void> {
            co_await Delay(std::chrono::milliseconds(2500));
            if (model->status == shown) {
              model->status.clear();
              version.Update([](int& v) { ++v; });
            }
          });
        }
        return [handle] { handle.Cancel(); };
      },
      std::make_pair(m.status, version.Get()));
  // Highlight first-render kick (user bug 2026-12-17: entering the
  // editor showed no syntax highlight until the editor was tapped).
  // Lib-CodeEditor dispatches decorations from Frame() only when
  // the visible line range is non-empty, and its wake calculation
  // does not reschedule while that range is still empty on first
  // attach -- so the pending request stalls until an interaction
  // invalidates again. Workaround on our side: shortly after the
  // editor page (or active tab) appears, explicitly request a
  // decoration refresh once layout has settled. Framework side
  // recorded in HUXERUI-ISSUES.md.
  Lifecycle(
      [tasks, model, version] {
        TaskHandle handle;
        if (model->page == Page::Editor) {
          handle = tasks.Launch([tasks, model, version]() -> Task<void> {
            // First kick as early as layout plausibly exists
            // (2026-12-19 video: ~200 ms of uncoloured text;
            // grammar is prewarmed and small documents analyze
            // inline, so an early dispatch paints coloured).
            co_await Delay(std::chrono::milliseconds(60));
            if (model->page == Page::Editor) {
              model->editor_controller.RequestDecorationRefresh();
              ProbeLog("highlight_kick0");
            }
            co_await Delay(std::chrono::milliseconds(340));
            if (model->page == Page::Editor) {
              model->editor_controller.RequestDecorationRefresh();
              // Second kick after drawer/panel animation settles: a
              // refresh taken while the visible range is still a few
              // lines must not be the last one (2026-12-19 video:
              // only the first lines highlighted). The provider
              // follows the example (requested range + ReplaceRange),
              // so this re-request after layout settles is what
              // covers the grown viewport.
              tasks.Launch([model]() -> Task<void> {
                co_await Delay(std::chrono::milliseconds(1100));
                if (model->page == Page::Editor) {
                  model->editor_controller.RequestDecorationRefresh();
                  ProbeLog("highlight_kick2");
                }
              });
              // UI-053: SetCompletionItemRenderer (and the context/
              // selection providers) called on a fresh controller
              // are dropped by Lib-CodeEditor until the session is
              // Active; re-apply now that it is mounted so the
              // original diamond/box completion icons render
              // instead of the library letter form.
              ApplyEditorProviders(*model);
              ProbeLog("highlight_kick");
              version.Update([](int& v) { ++v; });
            }
          });
        }
        return [handle] { handle.Cancel(); };
      },
      std::string(m.page == Page::Editor ? ActivePath(m) : ""));
  Lifecycle(
      [tasks, model, version] {
        TaskHandle handle;
        if (!model->notification.empty()) {
          const std::string shown = model->notification;
          handle = tasks.Launch([model, version, shown]() -> Task<void> {
            co_await Delay(std::chrono::milliseconds(2500));
            if (model->notification == shown) {
              model->notification.clear();
              version.Update([](int& v) { ++v; });
            }
          });
        }
        return [handle] { handle.Cancel(); };
      },
      std::make_pair(m.notification, version.Get()));

  // Tree-dialog autofocus (2026-12-21): the drawer is closed
  // before the dialog opens (modal scope), then focus is
  // requested explicitly once the field has mounted so the
  // keyboard rises without a tap.
  Lifecycle(
      [tasks, model, entry_focus] {
        if (model->tree_create_parent.empty())
          return std::function<void()>([] {});
        TaskHandle handle = tasks.Launch([entry_focus]() -> Task<void> {
          bool ok = false;
          for (int wait_ms : {150, 400, 900}) {
            co_await Delay(std::chrono::milliseconds(wait_ms));
            ok = entry_focus.RequestFocus(true);
            if (ok) break;
          }
          ProbeLog(std::string("tree_dialog_focus field=entry ok=") +
                   (ok ? "1" : "0"));
        });
        return std::function<void()>(
            [handle] { handle.Cancel(); });
      },
      std::make_pair(m.tree_create_parent, m.tree_create_is_dir));
  Lifecycle(
      [tasks, model, rename_focus] {
        if (model->rename_target.empty())
          return std::function<void()>([] {});
        TaskHandle handle = tasks.Launch([rename_focus]() -> Task<void> {
          bool ok = false;
          for (int wait_ms : {150, 400, 900}) {
            co_await Delay(std::chrono::milliseconds(wait_ms));
            ok = rename_focus.RequestFocus(true);
            if (ok) break;
          }
          ProbeLog(std::string("tree_dialog_focus field=rename ok=") +
                   (ok ? "1" : "0"));
        });
        return std::function<void()>(
            [handle] { handle.Cancel(); });
      },
      m.rename_target);

  View content;
  // ---- Splash: original ic_splash full-screen centerCrop (the
  // artwork already carries the white 「结绳手机编程」 at 93.8-95.7%
  // of its height), ICP号 as its own line below it: original
  // activity_splash is QiTextView#splash_icp_code 13sp centered,
  // bottom-anchored with marginBottom 10dp (INVENTORY §3.1). The
  // earlier 28dp bottom spacer lifted the ICP line into the
  // artwork title and the two overlapped on device (user report
  // 2026-12-17); 10dp keeps a clear gap under the title.
  if (m.page == Page::Splash) {
    // UI-007: ICP 13sp textColorPrimary (p.text follows the
    // theme), marginBottom 10 (land 15sp); no tap-to-skip in the
    // original layout -- auto-advance only. Landscape uses the
    // ic_splash_land artwork (UI-003).
    content = Stack{
        Image(landscape ? app::images::ic_splash_land
                        : app::images::ic_splash)
            .Fit(ImageFit::Cover),
        Column{
            Spacer(),
            // 备案号占位（用户 2026-12-20 定）：不沿用结绳真实备案号，
            // 自有备案下来前显示示例号，样式位置与原版一致。
            Text("示例ICP备00000000号")
                .Style(Style(landscape ? 15.0F : 13.0F, p.text)),
            Row{}.With(Frame{.height = 10.0F}),
        }
            .With(CrossAlign(CrossAxisAlignment::Center)),
    }
        .With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch),
              Background{p.primary}, Semantics{.label = "启动页"});
  }
  // ---- 使用须知 (activity_user_scheme, SD-06): icon 90, title 28sp
  // bold, description, 开始探索 48, two 36dp agreement check rows.
  else if (m.page == Page::Scheme) {
    auto check_row = [&](bool checked, const std::string& lead,
                         const std::string& link, auto on_toggle) {
      return Row{
          Row{Text(checked ? "✓" : "")
                  .Style(Style(20.0F, p.on_primary, true))}
              .With(Frame{.width = 36.0F, .height = 36.0F},
                    CrossAlign(CrossAxisAlignment::Center),
                    MainAlign(MainAxisAlignment::Center),
                    Background{checked ? p.primary : p.surface},
                    Border{.color = p.divider, .width = 1.0F},
                    CornerRadius(6.0F)),
          Row{Text(lead).Style(Style(15.0F, p.text)),
              Text(link).Style(Style(15.0F, p.primary))}
              .With(Frame{.height = 40.0F},
                    Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 4.0F}),
                    CrossAlign(CrossAxisAlignment::Center)),
      }
          .With(Frame{.height = 36.0F},
                CrossAlign(CrossAxisAlignment::Center),
                Semantics{.label = lead + link})
          .OnClick(std::move(on_toggle));
    };
    content = Column{
        Column{
            Spacer(),
            OrigIcon(app::images::ic_launcher, 90.0F),
            Text("使用须知")
                .Style(Style(28.0F, p.text, true))
                .With(Padding(EdgeInsets{40.0F, 0.0F, 0.0F, 0.0F})),
            Text("在使用软件之前，请您仔细阅读本软件的用户协议和隐私政策")
                .Style(Style(14.0F, p.text_secondary))
                .With(Padding(EdgeInsets{20.0F, 20.0F, 0.0F, 18.0F})),
            Spacer(),
        }
            .With(Grow(), CrossAlign(CrossAxisAlignment::Center)),
        Column{
            PrimaryButton(p, "开始探索", 48.0F,
                          [model, bump, save_settings] {
                            if (!model->scheme_agree ||
                                !model->scheme_privacy) {
                              model->status = "请先勾选协议";
                              bump();
                              return;
                            }
                            model->settings.scheme_seen = true;
                            save_settings();
                            model->page = model->settings.welcome_seen
                                              ? Page::Home
                                              : Page::Welcome;
                            bump();
                          }),
            // Button margin 20 comes from the column padding
            // below; the extra button padding made it 40 (UI-008).
            Row{}.With(Frame{.height = 20.0F}),
            check_row(m.scheme_agree, "我已阅读并同意", "用户协议",
                      [model, bump] {
                        model->scheme_agree = !model->scheme_agree;
                        bump();
                      }),
            check_row(m.scheme_privacy, "我已阅读并知悉", "隐私政策",
                      [model, bump] {
                        model->scheme_privacy = !model->scheme_privacy;
                        bump();
                      }),
            Row{}.With(Frame{.height = 30.0F}),
        }
            .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch),
                  Padding(EdgeInsets{0.0F, 20.0F, 0.0F, 20.0F})),
    }
        .With(CrossAlign(CrossAxisAlignment::Stretch),
              Background{p.background});
    content = Stack{std::move(content), StatusToast(p, model, version)}
                  .With(Align(HorizontalAlignment::Stretch,
                              VerticalAlignment::Stretch));
  }
  // ---- Welcome (activity_welcome, SD-08/09): black overlay layout,
  // top Lottie 200, page animation area 400 (anim 300), title area 100
  // marginBottom 80 above the 50 bottom bar; 跳过 on pages 1-4,
  // 开始 only on the last page, no 下一页 button.
  else if (m.page == Page::Welcome) {
    static const char* kTitles[] = {"优美UI设计", "书契工程平台",
                                    "优秀核心架构", "性能极致优化",
                                    "云端结合社区"};
    static const char* kIntros[] = {"大圆角、卡片式、强动效设计",
                                    "致力于手机端集成工程开发环境",
                                    "插件式、模块式、可扩展开发",
                                    "精简项目，筛除大量项目冗余",
                                    "动态更新，各路神仙开源盛典"};
    static const RawResource kPageAnim[] = {
        app::raw::anim_welcome_page1_json, app::raw::anim_welcome_page1_json,
        app::raw::anim_welcome_page3_json, app::raw::anim_welcome_page4_json,
        app::raw::anim_welcome_page5_json};
    const int page = std::clamp(m.welcome_page, 0, 4);
    auto finish = [model, bump, save_settings] {
      model->settings.welcome_seen = true;
      save_settings();
      model->page = Page::Home;
      bump();
    };
    View page_anim =
        page == 1
            ? View(Image(app::images::welcome_page2)
                       .Fit(ImageFit::Contain)
                       .With(Frame{.width = 300.0F, .height = 300.0F}))
            : View(lottie::Lottie(kPageAnim[page],
                                  lottie::LottiePlayback{.iterations = 0})
                       .On<lottie::LottieEvents::Loaded>(
                           [page](const lottie::LottieMetadata& meta) {
                             ProbeLog("lottie_loaded page=" +
                                      std::to_string(page + 1) + " frames=" +
                                      std::to_string(meta.frames));
                           })
                       .On<lottie::LottieEvents::Failed>(
                           [page](const lottie::LottieError& err) {
                             ProbeLog("lottie_failed page=" +
                                      std::to_string(page + 1) + " " +
                                      err.message);
                           })
                       .With(Frame{.width = 300.0F, .height = 300.0F}));
    if (page == 4) {
      page_anim = Stack{
          std::move(page_anim),
          Column{
              Spacer(),
              OrigIcon(app::images::ic_launcher, 80.0F),
              Row{}.With(Frame{.height = 30.0F}),
          }
              .With(CrossAlign(CrossAxisAlignment::Center)),
      }
          .With(Frame{.width = 300.0F, .height = 300.0F},
                Align(HorizontalAlignment::Center, VerticalAlignment::Center));
    }
    const Color secondary_dark = Color::Rgb(224, 224, 224);
    content = Stack{
        Column{
            lottie::Lottie(app::raw::anim_welcome_json,
                           lottie::LottiePlayback{.iterations = 0})
                .With(Frame{.height = 200.0F}),
            Spacer(),
        }
            .With(CrossAlign(CrossAxisAlignment::Stretch)),
        Column{
            Spacer(),
            Column{std::move(page_anim)}
                .With(Frame{.height = 400.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center),
                      Semantics{.label = "欢迎页"},
                      DragGesture{.axis = Axis::Horizontal})
                .On<DragEvents::Ended>(
                    [model, bump, finish, page](const DragEvent& event) {
                      // UI-009: original ViewPager right-swipe pages
                      // forward (「右划以继续」); left-swipe goes back.
                      const float dx = event.position.x - event.origin.x;
                      if (dx < -40.0F && page > 0) {
                        model->welcome_page = page - 1;
                        bump();
                      } else if (dx > 40.0F) {
                        if (page < 4) {
                          model->welcome_page = page + 1;
                          bump();
                        } else {
                          finish();
                        }
                      }
                    })
                .OnClick([model, bump, finish, page] {
                  if (page < 4) {
                    model->welcome_page = page + 1;
                  } else {
                    finish();
                    return;
                  }
                  bump();
                }),
            Column{
                Text(kTitles[page]).Style(Style(18.0F, p.primary, true)),
                Text(kIntros[page]).Style(Style(16.0F, secondary_dark, true)),
            }
                .With(Spacing(10.0F), Frame{.height = 100.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center)),
            Row{}.With(Frame{.height = 80.0F}),
            Row{
                page < 4
                    ? View(Text("跳过")
                               .Style(Style(14.0F, secondary_dark))
                               .With(Frame{.width = 100.0F, .height = 50.0F},
                                     Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 5.0F}),
                                     CrossAlign(CrossAxisAlignment::Center),
                                     Semantics{.label = "跳过"})
                               .OnClick(finish))
                    : View(Row{}.With(Frame{.width = 100.0F})),
                Row{Text(page < 4 ? "右划以继续" : "")
                        .Style(Style(14.0F, secondary_dark))}
                    .With(Grow(), CrossAlign(CrossAxisAlignment::Center),
                          MainAlign(MainAxisAlignment::Center)),
                page == 4
                    ? View(Text("开始")
                               .Style(Style(18.0F, Color::Rgb(255, 255, 255),
                                            true))
                               .With(Frame{.width = 100.0F, .height = 50.0F},
                                     Padding(EdgeInsets{0.0F, 5.0F, 0.0F, 0.0F}),
                                     CrossAlign(CrossAxisAlignment::Center),
                                     MainAlign(MainAxisAlignment::End),
                                     Semantics{.label = "开始"})
                               .OnClick(finish))
                    : View(Row{}.With(Frame{.width = 100.0F})),
            }
                .With(Frame{.height = 50.0F},
                      CrossAlign(CrossAxisAlignment::Center)),
        }
            .With(CrossAlign(CrossAxisAlignment::Stretch)),
    }
        .With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch),
              Background{Color::Rgb(0, 0, 0)});
    content = Stack{std::move(content), StatusToast(p, model, version)}
                  .With(Align(HorizontalAlignment::Stretch,
                              VerticalAlignment::Stretch));
  }
  // ---- Home has the bottom bar; Settings/Docs/Plugins are
  // separate pages with their own back bars and no bottom bar/FAB
  // (user comparison screenshots 2026-12-17).
  else if (m.page == Page::Home || m.page == Page::Settings ||
           m.page == Page::Search || m.page == Page::Docs ||
           m.page == Page::Plugins || m.page == Page::EditorSettings ||
           m.page == Page::AboutSettings || m.page == Page::EditorTheme ||
           m.page == Page::PluginSettings ||
           m.page == Page::ProjectProps ||
           m.page == Page::PluginFilePicker ||
           m.page == Page::TieLibs) {  // 绳包管理
    std::vector<View> body;
    // UI-018 hideOnScroll=true (SD-17): scrolling down hides the
    // bottom bar + FAB, scrolling up / back to top shows them.
    if (m.page == Page::Home) {
      const float offset = m.home_scroll.Offset();
      if (offset > m.home_scroll_prev + 4.0F && offset > 60.0F) {
        m.bottom_bar_hidden = true;
      } else if (offset < m.home_scroll_prev - 4.0F || offset <= 0.0F) {
        m.bottom_bar_hidden = false;
      }
      m.home_scroll_prev = offset;
    }
    const bool with_bottom_bar = m.page == Page::Home;
    if (m.page == Page::Home) {
      if (landscape) {
        // Land home (INVENTORY §3.3/SD-54): top bar + bottom bar
        // side by side in one 56dp row, land title「书契」(35dp
        // toolbar), text-only menu, FAB gone. The bottom overlay
        // is skipped in landscape (see assembly below).
        body.push_back(
            Row{Text("书契").Style(Style(18.0F, p.text, true))
                    .With(Padding(EdgeInsets{0.0F, 0.0F, 2.0F, 14.9F})),
                BottomBar(p, model, version).With(Grow())}
                .With(Frame{.height = 56.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      Background{p.background}));
      } else {
        // Top bar: title「项目」only (device frame has no 话题/热榜）.
        body.push_back(
            Row{Text("项目").Style(Style(18.0F, p.text, true))}
                .With(Frame{.height = 56.0F},
                      Padding(EdgeInsets{0.0F, 0.0F, 2.0F, 14.9F}),
                      CrossAlign(CrossAxisAlignment::Center),
                      Background{p.background}));
      }
      // Search bar: tap opens the Search page (command list form).
      // Original (ORIGINAL-PAGES H): pill [9.9,65.9][401.5,96.0],
      // cards start y105.9, so 10dp side insets and a 9.9dp gap
      // below the pill. The insets must sit on a wrapper OUTSIDE
      // the pill: Padding on the pill itself is inside its bounds
      // and the Background paints over it, which made the pill
      // full-width and flush against the cards (user comparison
      // 2026-12-17).
      body.push_back(
          Column{Row{OrigIcon(app::images::ic_search, 14.0F,
                              p.text_secondary),
                     Text("搜索").Style(Style(14.0F, p.text_secondary))}
                     .With(Spacing(8.0F), Frame{.height = 30.0F},
                           CrossAlign(CrossAxisAlignment::Center),
                           MainAlign(MainAxisAlignment::Center),
                           Background{p.surface}, CornerRadius(15.0F),
                           Semantics{.label = "搜索"})
                     .OnClick([model, bump] {
                       model->page = Page::Search;
                       bump();
                     })}
              .With(Padding(EdgeInsets{9.9F, 10.0F, 9.9F, 10.0F}),
                    CrossAlign(CrossAxisAlignment::Stretch)));
      std::vector<View> cards;
      // UI-040: grid uses the startup snapshot, not the just-saved
      // setting (「设置成功，下次启动生效」).
      const int columns = std::clamp(m.applied_project_columns, 1, 4);
      // Card width from the actual window width (UI-016;
      // 192.8x100.2 at 2 columns on the 411.4dp reference).
      const float avail_w = m.window_w > 0.0F ? m.window_w : 411.4F;
      const float card_width =
          (avail_w - 16.0F - static_cast<float>(columns - 1) * 10.0F) /
          static_cast<float>(columns);
      const std::int64_t now =
          static_cast<std::int64_t>(std::time(nullptr));
      for (const auto& project : m.projects) {
        const core::ProjectInfo snapshot = project;
        // Original card: pink outline cube right, type badge next
        // to the modify time. Badge/icon come from the type's
        // declaration (builtin manager declares the frame-proven
        // red APP badge for 安卓/Linux and the blue box for 网页）;
        // ProjectKind is only the fallback for projects whose
        // manager is not registered or declares no badge.
        const plugin::ProjectTypeDecl* decl =
            DeclForProject(m, project);
        const core::ProjectKind kind = core::ResolveProjectKind(
            project.project_type, project.template_id);
        const ImageResource kind_icon = ProjectTypeIcon(decl);
        const std::optional<ImageResource> declared_badge =
            decl ? HostContributionIcon(decl->badge) : std::nullopt;
        const ImageResource badge_icon =
            declared_badge
                ? *declared_badge
                : kind == core::ProjectKind::Web
                      ? app::images::ic_box_blue
                      : app::images::ic_project_framework_app;
        // The APP badge glyph is tinted primary (frame-proven);
        // declared badges carry their own colors.
        const bool badge_tinted =
            declared_badge
                ? decl->badge == "host:ic_project_framework_app"
                : kind != core::ProjectKind::Web;
        if (columns >= 3) {
          // 3/4 columns (user 2026-12-20): the side-by-side card
          // squeezes the text column to a vertical strip. Stack
          // icon / name / time+badge centered instead.
          const float icon_size = columns >= 4 ? 32.0F : 36.0F;
          cards.push_back(
              Column{
                  OrigIcon(kind_icon, icon_size),
                  Text(TruncateProjectName(
                           project.name,
                           (card_width - 16.0F) * 15.0F / 13.0F))
                      .Style(Style(13.0F, p.text)),
                  Row{Text(core::RelativeModifyText(
                               project.modified_unix, now))
                          .Style(Style(9.0F, p.text_secondary)),
                      OrigIcon(badge_icon, 12.0F,
                               badge_tinted
                                   ? std::optional<Color>(p.primary)
                                   : std::optional<Color>())}
                      .With(Spacing(4.0F),
                            CrossAlign(CrossAxisAlignment::Center),
                            MainAlign(MainAxisAlignment::Center)),
              }
                  .With(Frame{.width = card_width,
                              .height = columns >= 4 ? 104.0F : 110.0F},
                        Padding(EdgeInsets{10.0F, 8.0F, 10.0F, 8.0F}),
                        Spacing(6.0F),
                        CrossAlign(CrossAxisAlignment::Center),
                        MainAlign(MainAxisAlignment::Center),
                        Background{p.surface}, CornerRadius(15.0F),
                        Semantics{.label = project.name})
                  .OnClick([model, bump, snapshot, tasks, version] {
                    OpenProject(model, snapshot, tasks, version);
                    bump();
                  })
                  .With(LongPressGesture{})
                  .On<LongPressEvents::Started>(
                      [model, bump, snapshot](const LongPressEvent& event) {
                        model->menu_project_path = snapshot.path;
                        model->menu_x = event.window_position.x;
                        model->menu_y = event.window_position.y;
                        ProbeLog("project_menu name=" + snapshot.name);
                        bump();
                      })
                  .Key(project.path));
          continue;
        }
        cards.push_back(
            Row{
                Column{
                    Text(TruncateProjectName(project.name,
                                             card_width - 80.0F))
                        .Style(Style(15.0F, p.text)),
                    // Badge at a fixed x: the modify-time text takes
                    // a fixed slot so the badge does not wander with
                    // the time string length (user 2026-12-20).
                    Row{Text(core::RelativeModifyText(project.modified_unix,
                                                      now))
                            .Style(Style(10.0F, p.text_secondary))
                            .With(Frame{.width = 82.0F}),
                        OrigIcon(badge_icon, 14.0F,
                                 badge_tinted
                                     ? std::optional<Color>(p.primary)
                                     : std::optional<Color>())}
                        .With(Spacing(6.0F),
                              Padding(EdgeInsets{11.0F, 0.0F, 0.0F, 0.0F}),
                              CrossAlign(CrossAxisAlignment::Center)),
                }
                    .With(Grow(), CrossAlign(CrossAxisAlignment::Start),
                          MainAlign(MainAxisAlignment::Center)),
                // Pixel-measured on the original frame: glyph center
                // 161.7dp from card left, right margin 15.8. Centering
                // in the 60 zone put it ~9dp too far left; end-align.
                Column{OrigIcon(kind_icon, 40.0F)}
                    .With(Frame{.width = 60.0F},
                          CrossAlign(CrossAxisAlignment::End),
                          MainAlign(MainAxisAlignment::Center)),
            }
                // Frame width is the card's outer width (padding
                // inside it): subtracting padding made each card
                // 20dp narrow and the right column's margin grew
                // by ~44dp (user screenshot 2026-12-18, measured
                // left 20px vs right 119px at 926px wide).
                .With(Frame{.width = card_width, .height = 100.2F},
                      Padding(EdgeInsets{14.0F, 10.0F, 14.0F, 10.0F}),
                      CrossAlign(CrossAxisAlignment::Stretch),
                      Background{p.surface}, CornerRadius(15.0F),
                      Semantics{.label = project.name})
                .OnClick([model, bump, snapshot, tasks, version] {
                  OpenProject(model, snapshot, tasks, version);
                  bump();
                })
                .With(LongPressGesture{})
                .On<LongPressEvents::Started>(
                    [model, bump, snapshot](const LongPressEvent& event) {
                      model->menu_project_path = snapshot.path;
                      model->menu_x = event.window_position.x;
                      model->menu_y = event.window_position.y;
                      ProbeLog("project_menu name=" + snapshot.name);
                      bump();
                    })
                .Key(project.path));
      }
      if (cards.empty()) {
        cards.push_back(
            Stack{
                OrigIcon(app::images::ic_main_project_empty, 300.0F),
                Column{
                    Spacer(),
                    Text("当前无项目").Style(Style(14.0F, p.muted)),
                    Row{}.With(Frame{.height = 28.0F}),
                }
                    .With(CrossAlign(CrossAxisAlignment::Center)),
            }
                .With(Frame{.width = 300.0F, .height = 300.0F},
                      Align(HorizontalAlignment::Center,
                            VerticalAlignment::Center))
                .With(Padding(EdgeInsets{50.0F, 0.0F, 0.0F, 0.0F})));
      }
      body.push_back(ScrollView(Flow(std::move(cards))
                                    .With(Spacing(10.0F),
                                          Padding(EdgeInsets{0.0F, 8.0F, 12.0F,
                                                             8.0F})))
                         .Controller(m.home_scroll)
                         .With(Grow()));
    } else if (m.page == Page::Search) {
      body.push_back(BackBar(p, "‹项目", "搜索", false, [model, bump] {
        model->page = Page::Home;
        bump();
      }));
      // UI-024: input bounds [49.9,60.2][386.7,96.4] on the
      // 411.4 reference (dump search_page.xml), no icon node.
      // BackBar is 45+1+5=51 tall, so top margin 9.2 lands y60.2;
      // left 49.9 / right 24.7 scale with the actual window.
      body.push_back(
          Column{Row{TextField(search_value)
                         .Placeholder("输入命令、工程等名称进行搜索")
                         .Variant(TextFieldVariant::Standard)
                         .OnChanged([model, bump, search_value](
                                        const TextEditingValue& value) {
                           search_value = value;
                           model->search_query = value.text;
                           bump();
                         })
                         .With(Grow())}
                     .With(Frame{.height = 36.2F},
                           Padding(EdgeInsets{0.0F, 10.0F, 0.0F, 10.0F}),
                           CrossAlign(CrossAxisAlignment::Center),
                           Background{p.surface}, CornerRadius(4.0F))}
              .With(Padding(EdgeInsets{9.2F, 24.7F, 10.0F, 49.9F}),
                    CrossAlign(CrossAxisAlignment::Stretch)));
      struct Command {
        ImageResource icon;
        const char* title;
        const char* sub;
      };
      const Command commands[] = {
          {app::images::ic_main_bottom_menu_donate, "捐赠", "App: 捐赠"},
          {app::images::ic_main_bottom_menu_help, "结绳教程文档",
           "App: 结绳教程文档"},
          {app::images::ic_main_bottom_menu_web, "打开网址/URL",
           "App: 打开网址/URL"},
          {app::images::ic_main_bottom_menu_plugin, "管理插件",
           "App: 管理插件"},
      };
      std::vector<View> rows;
      for (const auto& cmd : commands) {
        const std::string title = cmd.title;
        if (!m.search_query.empty() &&
            title.find(m.search_query) == std::string::npos) {
          continue;
        }
        rows.push_back(
            Row{OrigIcon(cmd.icon, 50.0F),
                Column{Text(cmd.title).Style(Style(16.0F, p.text)),
                       Text(cmd.sub).Style(Style(13.0F, p.text_secondary))}
                    .With(Spacing(4.0F), Grow())}
                .With(Spacing(9.8F), Frame{.height = 80.0F},
                      Padding(EdgeInsets{0.0F, 16.0F, 0.0F, 9.9F}),
                      CrossAlign(CrossAxisAlignment::Center),
                      Background{p.surface}, CornerRadius(12.0F),
                      Semantics{.label = title})
                .OnClick([model, bump, title] {
                  if (title == "结绳教程文档") {
                    model->browser_url = "https://tiecode.qiplat.com/";
                model->browser_html_loaded = model->browser_html_seq;
                    model->page = Page::Docs;
                  } else if (title == "管理插件") {
                    model->page = Page::Plugins;
                  } else if (title == "捐赠") {
                    model->status = "捐赠需登录结绳账号，暂未接入";
                  } else {
                    model->sheet = "openurl";
                  }
                  bump();
                })
                .Key(title));
      }
      const std::int64_t now =
          static_cast<std::int64_t>(std::time(nullptr));
      for (const auto& project : m.projects) {
        if (m.search_query.empty() ||
            project.name.find(m.search_query) == std::string::npos) {
          continue;
        }
        const core::ProjectInfo snapshot = project;
        rows.push_back(
            Row{OrigIcon(app::images::ic_project_type_default, 50.0F),
                Column{Text(project.name).Style(Style(16.0F, p.text)),
                       Text(core::RelativeModifyText(project.modified_unix,
                                                     now))
                           .Style(Style(13.0F, p.text_secondary))}
                    .With(Spacing(4.0F), Grow())}
                .With(Spacing(9.8F), Frame{.height = 80.0F},
                      Padding(EdgeInsets{0.0F, 16.0F, 0.0F, 9.9F}),
                      CrossAlign(CrossAxisAlignment::Center),
                      Background{p.surface}, CornerRadius(12.0F),
                      Semantics{.label = project.name})
                .OnClick([model, bump, snapshot, tasks, version] {
                  OpenProject(model, snapshot, tasks, version);
                  bump();
                })
                .Key("search-" + project.path));
      }
      body.push_back(ScrollView(Column(std::move(rows))
                                    .With(Spacing(19.8F),
                                          Padding(EdgeInsets{10.0F, 13.0F,
                                                             20.0F, 13.0F}),
                                          CrossAlign(
                                              CrossAxisAlignment::Stretch)))
                         .With(Grow()));
    } else if (m.page == Page::Docs) {
      // Browser form (ORIGINAL-PAGES 文档）: back bar「‹返回」+「浏览器」,
      // WebView placeholder body, forward/back bottom buttons.
      body.push_back(BackBar(
          p,
          m.docs_return_page == Page::Editor ? "‹编辑器" : "‹返回",
          "浏览器", false, [model, bump] {
            model->page = model->docs_return_page;
            model->docs_return_page = Page::Home;
            bump();
          }));
      // Embedded browser (Lib-WebView, UI-022/042): 文档 loads the
      // 结绳 site, 官方网站 the 书契官网, 打开网址 a typed URL;
      // m.browser_url is the controlled URL, navigation snapshots
      // feed the 前进/后退 buttons and system-back.
      if (m.browser_html_seq != m.browser_html_loaded &&
          browser_controller.IsConnected() &&
          browser_controller.LoadHtml({m.browser_html, ""})) {
        m.browser_html_loaded = m.browser_html_seq;
        ProbeLog("browser_preview_html bytes=" +
                 std::to_string(m.browser_html.size()));
      }
      body.push_back(
          WebView({.url = m.browser_url, .java_script_enabled = true},
                  browser_controller)
              .On<WebViewEvents::NavigationChanged>(
                  [model, bump](const WebViewNavigationState& state) {
                    if (model->browser_can_back != state.can_go_back ||
                        model->browser_can_forward !=
                            state.can_go_forward ||
                        model->browser_html_seq !=
                            model->browser_html_loaded) {
                      model->browser_can_back = state.can_go_back;
                      model->browser_can_forward = state.can_go_forward;
                      bump();
                    }
                  })
              .On<WebViewEvents::LoadFailed>(
                  [model, bump](const WebViewLoadError& error) {
                    model->status = "页面加载失败：" + error.message;
                    ProbeLog("browser_load_failed " + error.message);
                    bump();
                  })
              .With(Grow(), Semantics{.label = "浏览器页面"}));
      body.push_back(
          Row{
              // Original bottom buttons: 前进 left, 后退 right,
              // text pills h40 (dump vd-original-r2_dest_doc).
              Row{Text("前进").Style(Style(16.0F, p.text))}
                  .With(Grow(), Frame{.height = 40.0F},
                        CrossAlign(CrossAxisAlignment::Center),
                        MainAlign(MainAxisAlignment::Center),
                        Background{p.surface}, CornerRadius(20.0F),
                        Semantics{.label = "前进"})
                  .OnClick([browser_controller] {
                    browser_controller.GoForward();
                  }),
              Row{Text("后退").Style(Style(16.0F, p.text))}
                  .With(Grow(), Frame{.height = 40.0F},
                        CrossAlign(CrossAxisAlignment::Center),
                        MainAlign(MainAxisAlignment::Center),
                        Background{p.surface}, CornerRadius(20.0F),
                        Semantics{.label = "后退"})
                  .OnClick([browser_controller] {
                    browser_controller.GoBack();
                  }),
          }
              .With(Spacing(9.9F),
                    Padding(EdgeInsets{5.0F, 5.0F, 5.0F, 5.0F}),
                    CrossAlign(CrossAxisAlignment::Center)));
    } else if (m.page == Page::Plugins) {
      body.push_back(BackBar(p, "‹项目", "插件", false, [model, bump] {
        model->page = Page::Home;
        bump();
      }));
      // Real installed-plugin list (THP-P0, src/plugin_page.*):
      // inspect -> approval card -> install/enable/disable/
      // uninstall/settings, import candidates from
      // <storage_root>/import. No execution layer yet (THP-P1/P2/
      // P3) and the page says so; enabling records intent after
      // activate-time verification. Registry snapshots rebuild on
      // the next render via the registry.json stamp check.
      if (!m.plugin_page) {
        m.plugin_page = plugin_page::MakePluginPageState(m.storage_root, m.data_dir);
      }
      body.push_back(plugin_page::BuildPluginPage(
          plugin_page::PluginPageTheme{
              .background = p.background, .surface = p.surface,
              .text = p.text, .text_secondary = p.text_secondary,
              .muted = p.muted, .primary = p.primary,
              .on_primary = p.on_primary, .divider = p.divider,
              .success = p.success, .fail = p.fail, .dark = p.dark},
          model->plugin_page, bump, picker, tasks));
    } else if (m.page == Page::TieLibs) {
      // 绳包管理 page (src/tie_lib_page.*): list/install/uninstall +
      // per-project reference enable/disable. Back returns to the
      // editor with the file tree refreshed.
      body.push_back(BackBar(
          p, m.lib_return_page == Page::Editor ? "‹编辑器" : "‹项目",
          "绳包管理", false, [model, bump] {
            if (!model->current_project.path.empty()) {
              model->file_tree =
                  Store(*model).ListFiles(model->current_project.path);
            }
            model->page = model->lib_return_page;
            bump();
          }));
      if (!m.tie_lib_page) {
        m.tie_lib_page =
            tie_lib_page::MakeTieLibPageState(m.storage_root);
      }
      m.tie_lib_page->project_path = m.current_project.path;
      m.tie_lib_page->project_name = m.current_project.name;
      body.push_back(tie_lib_page::BuildTieLibPage(
          tie_lib_page::TieLibPageTheme{
              .background = p.background, .surface = p.surface,
              .text = p.text, .text_secondary = p.text_secondary,
              .muted = p.muted, .primary = p.primary,
              .on_primary = p.on_primary, .divider = p.divider,
              .success = p.success, .fail = p.fail, .dark = p.dark},
          model->tie_lib_page, bump));
    }
    else if (m.page == Page::PluginFilePicker) {
      // 安装插件 file picker (2026-12-19 video form): current path,
      // 上一级 row, folder list + .rmx/.zip packages; tapping a
      // package runs the existing inspect -> approval -> install
      // flow (approval card on the plugin page).
      body.push_back(BackBar(p, "‹项目", "安装插件", false, [model, bump] {
        model->page = Page::Home;
        bump();
      }));
      namespace fs = std::filesystem;
      if (m.plugin_picker_dir.empty()) m.plugin_picker_dir = "/sdcard";
      const fs::path dir(m.plugin_picker_dir);
      std::vector<View> rows;
      rows.push_back(Text(m.plugin_picker_dir)
                         .Style(Style(13.0F, p.text_secondary))
                         .With(Padding(EdgeInsets{10.0F, 15.0F, 10.0F, 15.0F}),
                               Background{p.surface}, CornerRadius(3.0F))
                         .Key("picker-path"));
      auto entry_row = [&](const std::string& title, const std::string& sub,
                           const std::string& key, auto on_click) {
        return Row{Column{Text(title).Style(Style(16.0F, p.text, true)),
                          Text(sub).Style(Style(13.0F, p.text_secondary))}
                       .With(Spacing(2.0F), Grow()),
                   Text("›").Style(Style(18.0F, p.text_secondary))}
            .With(Frame{.height = 56.0F},
                  Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface}, CornerRadius(3.0F),
                  Semantics{.label = title})
            .OnClick(std::move(on_click))
            .Key(key);
      };
      const fs::path parent = dir.parent_path();
      if (!parent.empty() && parent != dir) {
        const std::string parent_path = parent.string();
        rows.push_back(entry_row("上一级", parent_path, "picker-parent",
                                 [model, bump, parent_path] {
                                   model->plugin_picker_dir = parent_path;
                                   bump();
                                 }));
      }
      std::error_code ec;
      std::vector<fs::path> dirs;
      std::vector<fs::path> packages;
      for (const auto& entry : fs::directory_iterator(dir, ec)) {
        std::error_code entry_ec;
        if (entry.is_directory(entry_ec)) {
          dirs.push_back(entry.path());
        } else if (entry.is_regular_file(entry_ec)) {
          std::string ext = entry.path().extension().string();
          for (char& c : ext) c = static_cast<char>(std::tolower(c));
          if (ext == ".rmx" || ext == ".zip" || ext == ".hpk") {
            packages.push_back(entry.path());
          }
        }
      }
      const auto by_name = [](const fs::path& a, const fs::path& b) {
        return a.filename().string() < b.filename().string();
      };
      std::sort(dirs.begin(), dirs.end(), by_name);
      std::sort(packages.begin(), packages.end(), by_name);
      if (ec) {
        rows.push_back(
            Text("无法读取该目录（可能没有存储权限）")
                .Style(Style(14.0F, p.fail))
                .With(Padding(15.0F), Background{p.surface},
                      CornerRadius(3.0F))
                .Key("picker-error"));
      } else if (dirs.empty() && packages.empty()) {
        rows.push_back(Text("此目录没有文件夹或 .rmx 插件包")
                           .Style(Style(14.0F, p.text_secondary))
                           .With(Padding(15.0F), Background{p.surface},
                                 CornerRadius(3.0F))
                           .Key("picker-empty"));
      }
      for (const fs::path& sub_dir : dirs) {
        const std::string name = sub_dir.filename().string();
        const std::string path = sub_dir.string();
        rows.push_back(entry_row(name, "文件夹", "picker-dir-" + path,
                                 [model, bump, path] {
                                   model->plugin_picker_dir = path;
                                   bump();
                                 }));
      }
      for (const fs::path& package : packages) {
        const std::string name = package.filename().string();
        const std::string path = package.string();
        rows.push_back(entry_row(
            name, "插件包", "picker-pkg-" + path,
            [model, bump, tasks, path] {
              if (!model->plugin_page) {
                model->plugin_page =
                    plugin_page::MakePluginPageState(model->storage_root, model->data_dir);
              }
              model->plugin_page->show_import = false;
              plugin_page::RoutePluginImport(model->plugin_page,
                                             bump, tasks, path);
              ProbeLog("plugin_picker selected");
              model->page = Page::Plugins;
              bump();
            }));
      }
      body.push_back(ScrollView(Column(std::move(rows))
                                    .With(Spacing(8.0F), Padding(8.0F),
                                          CrossAlign(
                                              CrossAxisAlignment::Stretch)))
                         .With(Grow()));
    }
    else if (m.page == Page::Settings || m.page == Page::EditorSettings ||
             m.page == Page::AboutSettings || m.page == Page::EditorTheme ||
             m.page == Page::PluginSettings ||
             m.page == Page::ProjectProps) {
      // Setting rows (widget_text_arrow_item / widget_text_switch_item):
      // 60dp, title 16sp bold + sub 14sp secondary, left 15.
      auto arrow_row = [&](const std::string& title, const std::string& sub,
                           const std::string& value, auto on_click,
                           const char* identifier = "") {
        // Fixed 60dp row: title/sub are single lines truncated to
        // the text column (plugin descriptions wrapped and overlapped
        // the next row, user 2026-12-20). The value slot only takes
        // its 160dp when a value is shown; empty-value rows (plugin
        // entries) give the text the full width minus the arrow.
        const float win_w = m.window_w > 0.0F ? m.window_w : 411.4F;
        const float text_w =
            win_w - 16.0F - 25.0F - (value.empty() ? 24.0F : 160.0F);
        return Row{
            Column{Text(core::TruncateCompletionDetail(
                            title, text_w * 10.0F / 16.0F))
                       .Style(Style(16.0F, p.text, true)),
                   Text(core::TruncateCompletionDetail(
                            sub, text_w * 10.0F / 14.0F))
                       .Style(Style(14.0F, p.text_secondary))}
                .With(Spacing(2.0F), Grow()),
            Row{Text(value)
                    .Style(Style(14.0F, p.text_secondary))
                    .With(Padding(EdgeInsets{0.0F, 2.0F, 0.0F, 0.0F})),
                OrigIcon(app::images::ic_arrow_to_right, 24.0F,
                         p.dark ? p.muted : Color::Rgb(216, 216, 216))}
                .With(Frame{.width = value.empty() ? 24.0F : 160.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::End)),
        }
            .With(Frame{.height = 60.0F},
                  Padding(EdgeInsets{0.0F, 10.0F, 0.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = title,
                            .identifier = CscIdentifier(identifier)})
            .OnClick(std::move(on_click))
            .Key(title);
      };
      auto switch_row = [&](const std::string& title, const std::string& sub,
                            bool on, auto on_toggle,
                            const char* identifier = "") {
        return Row{
            Column{Text(title).Style(Style(16.0F, p.text, true)),
                   Text(sub).Style(Style(14.0F, p.text_secondary))}
                .With(Spacing(2.0F), Grow()),
            SwitchView(p, on, title, std::move(on_toggle), identifier),
        }
            .With(Frame{.height = 60.0F},
                  Padding(EdgeInsets{0.0F, 10.0F, 0.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Center))
            .Key(title);
      };
      auto group = [&](const std::string& title, std::vector<View> rows) {
        std::vector<View> cells;
        cells.push_back(Text(title)
                            .Style(Style(14.0F, p.text_secondary, true))
                            .With(Frame{.height = 40.0F},
                                  Padding(EdgeInsets{10.0F, 0.0F, 0.0F, 15.0F}),
                                  CrossAlign(CrossAxisAlignment::Center)));
        for (auto& row : rows) cells.push_back(std::move(row));
        cells.push_back(Row{}.With(Frame{.height = 5.0F}));
        return Column(std::move(cells))
            .With(CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.surface}, CornerRadius(3.0F));
      };
      auto not_open = [model, bump](const std::string& what) {
        return [model, bump, what] {
          model->status = what + "暂未开放";
          bump();
        };
      };

      if (m.page == Page::PluginSettings) {
        if (!m.plugin_page) {
          m.plugin_page =
              plugin_page::MakePluginPageState(m.storage_root, m.data_dir);
        }
        m.plugin_page->Refresh();
        std::string title = "插件设置";
        for (const auto& installed : m.plugin_page->installed) {
          if (installed.manifest.id == m.plugin_settings_id) {
            title = installed.manifest.DisplayName();
          }
        }
        body.push_back(BackBar(p, "‹设置", title, false, [model, bump] {
          model->page = Page::Settings;
          bump();
        }));
        body.push_back(plugin_page::BuildPluginSettings(
            plugin_page::PluginPageTheme{
                .background = p.background, .surface = p.surface,
                .text = p.text, .text_secondary = p.text_secondary,
                .muted = p.muted, .primary = p.primary,
                .on_primary = p.on_primary, .divider = p.divider,
                .success = p.success, .fail = p.fail, .dark = p.dark},
            model->plugin_page, bump, m.plugin_settings_id));
      } else if (m.page == Page::Settings) {
        body.push_back(BackBar(p, "‹项目", "设置", false, [model, bump] {
          model->page = Page::Home;
          bump();
        }));
        std::vector<View> sections;
        // Header card (local_setting_top): 120dp, launcher 60 radius 8,
        // version card 120x80.
        sections.push_back(
            Row{
                OrigIcon(app::images::ic_launcher, 60.0F)
                    .With(CornerRadius(8.0F)),
                Column{Text("结绳").Style(Style(16.0F, p.text, true)),
                       Text("Tiecode").Style(Style(14.0F, p.text_secondary))}
                    .With(Spacing(5.0F), Grow()),
                Column{Text("当前版本").Style(Style(16.0F, p.text, true)),
                       Text("0.1.0").Style(Style(14.0F, p.text_secondary))}
                    // Frame includes padding (same family as the
                    // button clipping): original 120x80 card, two
                    // lines centred inside (user 14:42: version
                    // fell below the border at 90x50+15).
                    .With(Spacing(5.0F), Frame{.width = 120.0F, .height = 80.0F},
                          Padding(15.0F),
                          CrossAlign(CrossAxisAlignment::Center),
                          MainAlign(MainAxisAlignment::Center),
                          Border{.color = p.divider, .width = 1.0F},
                          CornerRadius(15.0F)),
            }
                .With(Spacing(10.0F), Frame{.height = 120.0F},
                      Padding(EdgeInsets{10.0F, 10.0F, 10.0F, 17.9F}),
                      CrossAlign(CrossAxisAlignment::Center),
                      Background{p.surface},
                      CornerRadius(CornerRadii(15.0F, 15.0F, 3.0F, 3.0F))));
        // 外观 group (device-measured order).
        sections.push_back(group(
            "外观",
            {switch_row("夜间模式", "设置软件的主题", m.dark,
                        [model, bump, save_settings] {
                          model->settings.theme_mode =
                              model->dark ? core::ThemeMode::Light
                                          : core::ThemeMode::Dark;
                          save_settings();
                          bump();
                        },
                        CSC_ID("csc-settings-theme-switch")),
             // UI-034: 软件主题 selection sheet was dead code (no
             // entry); wired back here so 跟随系统 is reachable.
             // 夜间模式 switch above still toggles dark/light
             // directly. Static strings carry 软件主题 (SD-31/32)
             // though the device settings frame shows only
             // 夜间模式/项目展示列数 in 外观.
             arrow_row("软件主题", "设置软件的主题",
                       m.settings.theme_mode == core::ThemeMode::Dark
                           ? "默认暗色主题"
                       : m.settings.theme_mode == core::ThemeMode::Light
                           ? "默认亮色主题"
                           : "跟随系统",
                       [model, bump] {
                         model->sheet = "theme";
                         bump();
                       },
                       CSC_ID("csc-settings-theme")),
             arrow_row("项目展示列数", "设置主页展示工程的分列数",
                       std::to_string(m.settings.project_columns),
                       [model, bump] {
                         model->sheet = "columns";
                         bump();
                       })}));
        sections.push_back(group(
            "平台",
            {arrow_row("编辑器", "更改编辑器属性或管理主题", "",
                       [model, bump] {
                         model->page = Page::EditorSettings;
                         bump();
                       }),
             arrow_row("软件相关", "查看APP的相关信息或权限", "",
                       [model, bump] {
                         model->page = Page::AboutSettings;
                         bump();
                       })}));
        {
          // 项目管理器 group is provided by plugins (2026-12-19):
          // one entry row per installed plugin declaring a settings
          // schema, tapping in renders its declared settings. No
          // declaration, no row (no hardcoded 中文系列/AndroJs).
          if (!m.plugin_page) {
            m.plugin_page =
                plugin_page::MakePluginPageState(m.storage_root, m.data_dir);
          }
          m.plugin_page->Refresh();
          std::vector<View> plugin_rows;
          for (const auto& installed : m.plugin_page->installed) {
            if (installed.manifest.settings.empty()) continue;
            const std::string plugin_id = installed.manifest.id;
            plugin_rows.push_back(arrow_row(
                installed.manifest.DisplayName(),
                installed.manifest.description, "",
                [model, bump, plugin_id] {
                  model->plugin_settings_id = plugin_id;
                  model->page = Page::PluginSettings;
                  bump();
                }));
          }
          if (!plugin_rows.empty()) {
            sections.push_back(
                group("项目管理器", std::move(plugin_rows)));
          }
        }
        sections.push_back(
            Row{Text("ICP备案号：").Style(Style(13.0F, p.text_secondary)),
                Text("示例ICP备00000000号")
                    .Style(Style(13.0F, p.accent_blue))}
                .With(Frame{.height = 49.9F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center)));
        body.push_back(ScrollView(Column(std::move(sections))
                                      .With(Spacing(8.0F),
                                            Padding(EdgeInsets{0.0F, 8.0F,
                                                               70.0F, 8.0F}),
                                            CrossAlign(
                                                CrossAxisAlignment::Stretch)))
                           .With(Grow()));
      } else if (m.page == Page::EditorSettings) {
        body.push_back(BackBar(p, "‹设置", "编辑器", false, [model, bump] {
          model->page = Page::Settings;
          bump();
        }));
        std::vector<View> sections;
        sections.push_back(group(
            "主题相关",
            {arrow_row("编辑器主题", "设置代码编辑器的主题",
                       m.dark ? "默认黑色主题" : "默认亮色主题",
                       [model, bump] {
                         model->page = Page::EditorTheme;
                         bump();
                       }),
             arrow_row("导出编辑器主题", "导出当前编辑器主题为.reh文件", "",
                       not_open("导出编辑器主题")),
             arrow_row("导入编辑器主题", "导入.reh文件为编辑器主题", "",
                       not_open("导入编辑器主题"))}));
        // Own features kept here, labelled as non-original additions.
        sections.push_back(group(
            "编辑器（自有功能）",
            {switch_row("显示行号", "编辑器行号栏",
                        m.settings.show_line_numbers,
                        [model, bump, save_settings] {
                          model->settings.show_line_numbers =
                              !model->settings.show_line_numbers;
                          save_settings();
                          bump();
                        }),
             switch_row("符号栏", "编辑器底部符号输入条",
                        m.settings.symbol_bar,
                        [model, bump, save_settings] {
                          model->settings.symbol_bar =
                              !model->settings.symbol_bar;
                          save_settings();
                          bump();
                        }),
             arrow_row("编辑器字号",
                       std::to_string(
                           static_cast<int>(m.settings.editor_font_size)),
                       "",
                       [model, bump, save_settings] {
                         float size = model->settings.editor_font_size + 1.0F;
                         if (size > 24.0F) size = 10.0F;
                         model->settings.editor_font_size = size;
                         save_settings();
                         bump();
                       }),
             arrow_row("项目存储位置",
                       m.shared_storage ? "/sdcard/AsterIDE（共享目录）"
                                        : "应用私有目录（未授权）",
                       m.shared_storage ? "已授权" : "去授权",
                       [model, bump] {
                         if (!model->shared_storage) {
                           RequestStorageAccess();
                           model->status = "授权后返回本页点「重新检测存储」";
                         }
                         bump();
                       }),
             arrow_row("重新检测存储", "授权后迁移私有项目到共享目录", "",
                       [model, bump] {
                         ResolveStorage(*model);
                         if (!model->shared_storage) {
                           model->status =
                               "仍无共享目录写权限，保持私有目录";
                         }
                         bump();
                       }),
             arrow_row("欢迎页", "重新查看首次欢迎页", "",
                       [model, bump] {
                         model->welcome_page = 0;
                         model->page = Page::Welcome;
                         bump();
                       })}));
        body.push_back(ScrollView(Column(std::move(sections))
                                      .With(Spacing(8.0F), Padding(8.0F),
                                            CrossAlign(
                                                CrossAxisAlignment::Stretch)))
                           .With(Grow()));
      } else if (m.page == Page::AboutSettings) {
        body.push_back(BackBar(p, "‹设置", "软件相关", false, [model, bump] {
          model->page = Page::Settings;
          bump();
        }));
        std::vector<View> sections;
        sections.push_back(group(
            "软件相关",
            {arrow_row("开源相关", "查看本软件使用的开源项目", "",
                       not_open("开源相关")),
             arrow_row("用户协议", "查看本软件的用户使用协议", "",
                       not_open("用户协议")),
             arrow_row("隐私政策", "查看本软件的用户隐私政策", "",
                       not_open("隐私政策")),
             arrow_row("关于我们", "关于移动IPE联合成员", "",
                       not_open("关于我们")),
             arrow_row("特别鸣谢", "特别感谢对本软件作出杰出贡献的人", "",
                       not_open("特别鸣谢"))}));
        body.push_back(ScrollView(Column(std::move(sections))
                                      .With(Spacing(8.0F), Padding(8.0F),
                                            CrossAlign(
                                                CrossAxisAlignment::Stretch)))
                           .With(Grow()));
      } else if (m.page == Page::ProjectProps) {
        // 修改属性 (original page, user 2026-12-20): 图标/软件名称/
        // 软件包名/版本号/版本名称/最低安卓版本/目标安卓版本/
        // 宏定义 + 保存. Values load from project.json (defaults
        // minSdk 26 / targetSdk 36 -- host red lines, the
        // original's 21/28 are not copied down; lower stored
        // values clamp at build time). Android-only fields show
        // only for APK build targets: a web/linux/plugin project
        // has no package name (user 2026-12-26 -- the page used
        // to show 软件包名/安卓版本 for every project type and
        // the save injected app_pkg into web projects).
        const plugin::ProjectTypeRegistryEntry* props_entry =
            plugin::FindProjectTypeEntry(m.project_type_registry,
                                         CurrentProjectType(m));
        const std::string props_build_target =
            props_entry ? props_entry->type.build_target : std::string{};
        const core::ProjectKind props_kind = core::ResolveProjectKind(
            m.current_project.project_type, m.current_project.template_id);
        const bool android_props =
            props_build_target == "apk_activity" ||
            props_build_target == "apk_native" ||
            (props_build_target.empty() &&
             props_kind == core::ProjectKind::Android);
        const char* props_name_label =
            props_kind == core::ProjectKind::Web ? "网页名称" : "软件名称";
        body.push_back(BackBar(p, "‹编辑器", "修改属性", false,
                               [model, bump] {
                                 model->page = Page::Editor;
                                 bump();
                               }));
        if (m.props_loaded_for != m.current_project.path) {
          m.props_loaded_for = m.current_project.path;
          const core::ProjectMetaInfo props =
              core::ReadProjectMeta(m.current_project.path);
          auto set_field = [&m](const std::string& key,
                                const std::string& value) {
            auto [it, inserted] =
                m.props_field_states.try_emplace(key, TextEditingValue{});
            (void)inserted;
            it->second = TextEditingValue::FromText(value);
          };
          set_field("app_name", props.app_name.empty()
                                    ? m.current_project.name
                                    : props.app_name);
          set_field("package_name",
                    core::IsValidPackageName(props.package_name)
                        ? props.package_name
                        : core::DerivePackageName(m.current_project.name));
          set_field("version_code", std::to_string(props.version_code));
          set_field("version_name", props.version_name);
          set_field("min_sdk", std::to_string(props.min_sdk));
          set_field("target_sdk", std::to_string(props.target_sdk));
          set_field("macros", props.macros);
        }
        auto props_state = [&m](const std::string& key) {
          auto [it, inserted] =
              m.props_field_states.try_emplace(key, TextEditingValue{});
          (void)inserted;
          return it->second;
        };
        auto props_field = [&](const char* label, const std::string& key) {
          auto value = props_state(key);
          return Row{Text(label)
                         .Style(Style(15.0F, p.text))
                         .With(Frame{.width = 110.0F}),
                     View(TextField(value)
                              .Variant(TextFieldVariant::Outlined)
                              .OnChanged([value](const TextEditingValue& next) {
                                value = next;
                              })
                              .With(Frame{.height = 40.0F}, Grow()))}
              .With(Frame{.height = 56.0F},
                    Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F}),
                    CrossAlign(CrossAxisAlignment::Center));
        };
        std::vector<View> rows;
        if (android_props) rows.push_back(
            Row{Text("图标").Style(Style(15.0F, p.text))
                    .With(Frame{.width = 110.0F}),
                OrigIcon(app::images::ic_launcher, 48.0F),
                Spacer(),
                Text("选择").Style(Style(14.0F, p.primary))}
                .With(Frame{.height = 64.0F},
                      Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F}),
                      CrossAlign(CrossAxisAlignment::Center),
                      Semantics{.label = "图标"})
                .OnClick([model, bump, picker, tasks] {
                  if (!picker || !picker->CanOpenFiles()) {
                    model->notification = "当前环境不支持文件选择";
                    bump();
                    return;
                  }
                  tasks.Launch([model, bump, picker]() -> Task<void> {
                    FilePickerFilter filter{.name = "图标图片",
                                            .extensions = {"png", "jpg"},
                                            .content_types = {}};
                    auto selected = co_await picker->OpenFileAsync(filter);
                    if (!selected) co_return;
                    const std::string dest =
                        model->current_project.path + "/icon.png";
                    const bool ok = co_await selected->ImportToAsync(
                        File(dest), true);
                    model->notification =
                        ok ? "图标已保存到工程 icon.png（构建时 --icon 生效）"
                           : "图标保存失败";
                    bump();
                  });
                  bump();
                }));
        rows.push_back(props_field(props_name_label, "app_name"));
        if (android_props) {
          rows.push_back(props_field("软件包名", "package_name"));
          rows.push_back(props_field("版本号", "version_code"));
          rows.push_back(props_field("版本名称", "version_name"));
          rows.push_back(props_field("最低安卓版本", "min_sdk"));
          rows.push_back(props_field("目标安卓版本", "target_sdk"));
        }
        rows.push_back(props_field("宏定义", "macros"));
        rows.push_back(
            PrimaryButton(p, "保存", 45.0F, [model, bump, android_props] {
              auto get = [&model](const std::string& key) {
                const auto it = model->props_field_states.find(key);
                return it == model->props_field_states.end()
                           ? std::string{}
                           : it->second->text;
              };
              core::ProjectMetaInfo props =
                  core::ReadProjectMeta(model->current_project.path);
              props.app_name = get("app_name");
              props.package_name =
                  android_props ? get("package_name") : std::string{};
              if (android_props &&
                  !core::IsValidPackageName(props.package_name)) {
                model->notification =
                    "软件包名不合法：" + props.package_name;
                bump();
                return;
              }
              const auto parse_int = [](const std::string& text,
                                        int fallback) {
                try {
                  return std::stoi(text);
                } catch (...) {
                  return fallback;
                }
              };
              props.version_code =
                  std::max(parse_int(get("version_code"), 1), 1);
              props.version_name = get("version_name").empty()
                                       ? "1.0"
                                       : get("version_name");
              props.min_sdk = parse_int(get("min_sdk"), 26);
              props.target_sdk = parse_int(get("target_sdk"), 36);
              // minSdk floor 26 (TLSDESC): below is rejected, not
              // clamped silently. targetSdk may go below 36 but
              // changes system behaviour compatibility (permissions/
              // storage/W^X exec route), so saving warns.
              if (android_props && props.min_sdk < 26) {
                model->notification =
                    "最低安卓版本不能低于 26（TLS 依赖），当前 " +
                    std::to_string(props.min_sdk);
                bump();
                return;
              }
              if (android_props && props.target_sdk < 26) {
                model->notification =
                    "目标安卓版本不能低于 26，当前 " +
                    std::to_string(props.target_sdk);
                bump();
                return;
              }
              const bool target_lowered =
                  android_props && props.target_sdk < 36;
              props.macros = get("macros");
              std::string error;
              if (core::SaveProjectProperties(
                      model->current_project.path, props, android_props,
                      &error)) {
                model->current_project.app_name = props.app_name;
                model->current_project.package_name = props.package_name;
                model->notification =
                    target_lowered
                        ? "属性已保存；目标安卓版本低于 36 将改变系统行为兼容（权限/存储/执行路线）"
                        : "属性已保存";
                ProbeLog("project_props_save pkg=" + props.package_name);
                model->page = Page::Editor;
              } else {
                model->notification = error;
              }
              bump();
            })
                .With(Padding(EdgeInsets{12.0F, 20.0F, 20.0F, 20.0F})));
        body.push_back(ScrollView(Column(std::move(rows))
                                      .With(CrossAlign(
                                          CrossAxisAlignment::Stretch),
                                            Background{p.surface}))
                           .With(Grow()));
      } else {  // EditorTheme: font / line spacing + color list (.ref)
        body.push_back(BackBar(p, "‹编辑器", "编辑器主题", false,
                               [model, bump] {
                                 model->page = Page::EditorSettings;
                                 bump();
                               }));
        // UI-038: 字体 row opens the font selection sheet (preview
        // 「我是字体」, SD-36), 行距 row opens the 输入行距 input
        // dialog (dialog_bottom form) instead of tap-to-cycle.
        std::vector<View> rows;
        rows.push_back(arrow_row(
            "字体", "",
            m.settings.editor_font == 0 ? "默认字体" : "系统字体",
            [model, bump] {
              model->sheet = "font";
              bump();
            }));
        rows.push_back(arrow_row(
            "行距", "编辑器文本行间距",
            core::FormatLineSpacing(m.settings.editor_line_spacing),
            [model, bump, spacing_value] {
              spacing_value = TextEditingValue::FromText(
                  core::FormatLineSpacing(
                      model->settings.editor_line_spacing));
              model->sheet = "spacing";
              bump();
            }));
        rows.push_back(Row{}.With(Frame{.height = 10.0F}).Key("gap"));
        // UI-037: ExpandableListView form (SD-37): group row 50
        // (arrow 50x50 padding 10, name 16sp bold marginStart 10),
        // child row 42 (name 15sp marginStart 20, swatch 180 full
        // height marginEnd 15). Groups follow the .ref sections
        // (general/basic); original group titles not captured.
        // UI-039: child rows open the 取色弹窗 for that slot.
        for (const auto& group : core::EditorColorGroups()) {
          const std::string group_id = group.id;
          const bool open = m.color_groups_open.count(group_id) > 0;
          rows.push_back(
              Row{Row{OrigIcon(open ? app::images::ic_arrow_down
                                    : app::images::ic_arrow_right,
                               30.0F, p.text_secondary)}
                      .With(Frame{.width = 50.0F, .height = 50.0F},
                            Padding(10.0F),
                            CrossAlign(CrossAxisAlignment::Center),
                            MainAlign(MainAxisAlignment::Center)),
                  Text(group.name)
                      .Style(Style(16.0F, p.text, true))
                      .With(Grow(),
                            Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 10.0F}))}
                  .With(Frame{.height = 50.0F},
                        CrossAlign(CrossAxisAlignment::Center),
                        Background{p.surface},
                        Semantics{.label = std::string(group.name) + "分组"})
                  .OnClick([model, bump, group_id] {
                    if (model->color_groups_open.count(group_id)) {
                      model->color_groups_open.erase(group_id);
                    } else {
                      model->color_groups_open.insert(group_id);
                    }
                    bump();
                  })
                  .Key(std::string("group-") + group_id));
          if (!open) continue;
          for (const auto& item : core::EditorColorSlots()) {
            if (group_id != item.group) continue;
          const std::string hex = core::EditorColorHex(
              m.settings.editor_colors, item.id, m.dark);
          std::uint32_t argb = 0xFF000000;
          core::ParseHexColor(hex, &argb);
          const std::string slot_id = item.id;
          const std::string slot_name = item.name;
          rows.push_back(
              Row{Text(item.name).Style(Style(15.0F, p.text)).With(
                      Grow(), Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 20.0F})),
                  Row{Row{}.With(Frame{.width = 180.0F, .height = 42.0F},
                                 Background{Color::Argb32(argb)})}
                      .With(Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 0.0F}))}
                  .With(Frame{.height = 42.0F},
                        CrossAlign(CrossAxisAlignment::Center),
                        Background{p.surface},
                        Semantics{.label = slot_name + "颜色"})
                  .OnClick([model, bump, color_value, slot_id, hex] {
                    color_value = TextEditingValue::FromText(hex);
                    model->color_slot = slot_id;
                    model->sheet = "color";
                    bump();
                  })
                  .Key(item.name));
          }
        }
        body.push_back(ScrollView(Column(std::move(rows))
                                      .With(Spacing(1.0F),
                                            CrossAlign(
                                                CrossAxisAlignment::Stretch)))
                           .With(Grow()));
      }
    }

    // Assemble: content column + bottom bar (Home/Settings) + overlays.
    std::vector<View> layers;
    layers.push_back(
        Column(std::move(body))
            .With(Padding(EdgeInsets{0.0F, 0.0F,
                                     (with_bottom_bar && !landscape)
                                         ? 58.0F
                                         : 0.0F,
                                     0.0F}),
                  CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.background}));
    if (with_bottom_bar && !landscape && !m.bottom_bar_hidden) {
      layers.push_back(Column{Spacer(), BottomBar(p, model, version)}
                           .With(CrossAlign(CrossAxisAlignment::Stretch)));
    }
    layers.push_back(StatusToast(p, model, version));
    if (m.show_center_menu) {
      layers.push_back(CenterMenuOverlay(p, model, version, picker, tasks));
    }
    if (m.show_create_sheet) {
      layers.push_back(CreateSheetOverlay(p, model, version));
    }
    if (!m.menu_project_path.empty()) {
      layers.push_back(ProjectMenuOverlay(p, model, version, rename_value));
    }
    if (!m.confirm_action.empty() || !m.rename_target.empty()) {
      layers.push_back(ConfirmSheet(p, model, version, rename_value, rename_focus));
    }
    if (m.sheet == "theme" || m.sheet == "columns") {
      std::vector<View> rows;
      if (m.sheet == "theme") {
        auto theme_row = [&](const std::string& label, core::ThemeMode mode) {
          return SheetRow(p, label, [model, bump, save_settings, mode] {
            model->settings.theme_mode = mode;
            save_settings();
            model->sheet.clear();
            bump();
          });
        };
        rows.push_back(theme_row("默认暗色主题", core::ThemeMode::Dark));
        rows.push_back(theme_row("默认亮色主题", core::ThemeMode::Light));
        // Follow-system is our addition (D-8), labelled as such.
        rows.push_back(theme_row("跟随系统（自有）",
                                 core::ThemeMode::FollowSystem));
      } else {
        for (int cols = 1; cols <= 4; ++cols) {
          rows.push_back(SheetRow(
              p, std::to_string(cols) + "列",
              [model, bump, save_settings, cols] {
                // UI-040: persist only; the home grid keeps the
                // startup snapshot until the next launch, matching
                // the original wording below.
                model->settings.project_columns = cols;
                save_settings();
                model->sheet.clear();
                model->status = "设置成功，下次启动生效";
                ProbeLog("columns_saved cols=" + std::to_string(cols) +
                         " applied=" +
                         std::to_string(model->applied_project_columns));
                bump();
              }));
        }
      }
      layers.push_back(BottomSheetOverlay(
          p, m.sheet == "theme" ? "软件主题" : "项目展示分列数",
          std::move(rows), true, [model, bump] {
            model->sheet.clear();
            bump();
          }));
    }
    // UI-038 字体选择 (dialog_bottom list): each row previews
    // 「我是字体」 (text_font_show) in its own font; 默认字体 is the
    // bundled Consolas (UI-002).
    if (m.sheet == "font") {
      std::vector<View> rows;
      auto font_row = [&](const std::string& label, int value,
                          FontFamily family) {
        TextStyle preview;
        preview.font = Font::FromFamily(std::move(family), 16.0F);
        preview.foreground = p.text_secondary;
        const bool selected = m.settings.editor_font == value;
        return Row{Text(label).Style(Style(16.0F, p.text)).With(Grow()),
                   Text("我是字体").Style(preview),
                   Text(selected ? "✓" : "")
                       .Style(Style(16.0F, p.primary))
                       .With(Frame{.width = 28.0F})}
            .With(Frame{.height = 56.0F},
                  Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = label})
            .OnClick([model, bump, save_settings, value] {
              model->settings.editor_font = value;
              save_settings();
              model->sheet.clear();
              ProbeLog("editor_font value=" + std::to_string(value));
              bump();
            })
            .Key(label);
      };
      rows.push_back(font_row("默认字体", 0, ConsolasFamily()));
      rows.push_back(font_row("系统字体", 1, FontFamily::System()));
      layers.push_back(BottomSheetOverlay(
          p, "字体", std::move(rows), true, [model, bump] {
            model->sheet.clear();
            bump();
          }));
    }
    // UI-038 行距输入弹窗 (dialog_bottom): title 输入行距, content
    // hint 输入编辑器文本行间距 (SD-36 strings).
    if (m.sheet == "spacing") {
      std::vector<View> rows;
      rows.push_back(
          Column{TextField(spacing_value)
                     .Placeholder("输入编辑器文本行间距")
                     .Variant(TextFieldVariant::Outlined)
                     .OnChanged([spacing_value](
                                    const TextEditingValue& value) {
                       spacing_value = value;
                     })
                     .With(Frame{.height = 40.0F})}
              .With(Padding(EdgeInsets{5.0F, 15.0F, 15.0F, 15.0F}),
                    CrossAlign(CrossAxisAlignment::Stretch)));
      rows.push_back(
          PrimaryButton(p, "确定", 50.0F,
                        [model, bump, save_settings, spacing_value] {
                          float value = 0.0F;
                          if (!core::ParseLineSpacing(
                                  spacing_value->text, &value)) {
                            model->status =
                                "行距不合法，请输入 0.5 到 3 之间的数字";
                            bump();
                            return;
                          }
                          model->settings.editor_line_spacing = value;
                          save_settings();
                          model->sheet.clear();
                          ProbeLog("line_spacing value=" +
                                   spacing_value->text);
                          bump();
                        })
              .With(Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F})));
      layers.push_back(BottomSheetOverlay(
          p, "输入行距", std::move(rows), true, [model, bump] {
            model->sheet.clear();
            bump();
          }));
    }
    // 打开网址/URL (search command): dialog_bottom URL input,
    // opens in the embedded browser. Bare hosts get https://.
    if (m.sheet == "openurl") {
      std::vector<View> rows;
      rows.push_back(
          Column{TextField(url_value)
                     .Placeholder("输入网址，如 www.qiplat.com")
                     .Variant(TextFieldVariant::Outlined)
                     .OnChanged([url_value](
                                    const TextEditingValue& value) {
                       url_value = value;
                     })
                     .With(Frame{.height = 40.0F})}
              .With(Padding(EdgeInsets{5.0F, 15.0F, 15.0F, 15.0F}),
                    CrossAlign(CrossAxisAlignment::Stretch)));
      rows.push_back(
          PrimaryButton(p, "打开", 50.0F, [model, bump, url_value] {
            std::string url = url_value->text;
            const std::size_t first = url.find_first_not_of(" \t");
            const std::size_t last = url.find_last_not_of(" \t");
            url = first == std::string::npos
                      ? ""
                      : url.substr(first, last - first + 1);
            if (url.empty()) {
              model->status = "网址不能为空";
              bump();
              return;
            }
            if (url.rfind("http://", 0) != 0 &&
                url.rfind("https://", 0) != 0) {
              url = "https://" + url;
            }
            model->browser_url = url;
            model->sheet.clear();
            model->page = Page::Docs;
            ProbeLog("browser_open url=" + url);
            bump();
          })
              .With(Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F})));
      layers.push_back(BottomSheetOverlay(
          p, "打开网址/URL", std::move(rows), true, [model, bump] {
            model->sheet.clear();
            bump();
          }));
    }
    // UI-039 取色弹窗 (dialog_editor_color_adjust, SD-38): card
    // height 360, input row 40 marginTop 20 (hex input + color
    // action icon + swatch preview 120 marginEnd 10), 1px divider
    // marginTop 10, code preview fills the rest; 保存 writes the
    // override into the theme settings, 直接退出 discards (the
    // original save-confirm wording family).
    if (m.sheet == "color") {
      const core::EditorColorSlot* slot =
          core::FindEditorColorSlot(m.color_slot);
      std::uint32_t argb = 0xFF000000;
      const bool valid =
          core::ParseHexColor(color_value->text, &argb);
      const std::string slot_id = m.color_slot;
      const std::string slot_name = slot ? slot->name : "";
      const std::string editor_bg = core::EditorColorHex(
          m.settings.editor_colors, "background", m.dark);
      std::uint32_t bg_argb = 0xFF262626;
      core::ParseHexColor(editor_bg, &bg_argb);
      TextStyle code_style;
      code_style.font = Font::FromFamily(ConsolasFamily(), 14.0F);
      code_style.foreground =
          valid ? Color::Argb32(argb) : p.text_secondary;
      std::vector<View> rows;
      rows.push_back(
          Row{Column{TextField(color_value)
                         .Placeholder("#AARRGGBB")
                         .Variant(TextFieldVariant::Outlined)
                         .OnChanged([color_value](
                                        const TextEditingValue& value) {
                           color_value = value;
                         })
                         .With(Frame{.height = 40.0F})}
                  .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)),
              OrigIcon(app::images::ic_domain_menu_color, 24.0F,
                       p.text_secondary),
              Row{}.With(Frame{.width = 120.0F, .height = 40.0F},
                         Background{valid ? Color::Argb32(argb)
                                          : p.divider},
                         Border{.color = p.divider, .width = 1.0F})}
              .With(Frame{.height = 40.0F}, Spacing(10.0F),
                    Padding(EdgeInsets{20.0F, 10.0F, 0.0F, 15.0F}),
                    CrossAlign(CrossAxisAlignment::Center)));
      rows.push_back(Row{}.With(Frame{.height = 10.0F}));
      rows.push_back(Row{}.With(Frame{.height = 1.0F},
                                Background{p.divider}));
      rows.push_back(
          Column{Text(slot_name + "颜色预览").Style(Style(13.0F, p.muted)),
                 Text("类 启动窗口 : 窗口").Style(code_style),
                 Text("    事件 启动窗口:创建完毕()").Style(code_style),
                 Text("        弹出提示([[你好，结绳！]])")
                     .Style(code_style),
                 Text(valid ? core::FormatHexColor(argb)
                            : "颜色值不合法，请输入 #RRGGBB")
                     .Style(Style(13.0F,
                                  valid ? p.text_secondary : p.fail))}
              .With(Spacing(6.0F), Frame{.height = 148.0F},
                    Padding(15.0F),
                    CrossAlign(CrossAxisAlignment::Stretch),
                    Background{Color::Argb32(bg_argb)}));
      rows.push_back(
          Row{Column{Row{Text("恢复默认")
                             .Style(Style(16.0F, p.negative_text))}
                         .With(Frame{.height = 50.0F},
                               CrossAlign(CrossAxisAlignment::Center),
                               MainAlign(MainAxisAlignment::Center),
                               Background{p.negative},
                               CornerRadius(25.0F),
                               Semantics{.label = "恢复默认"})
                         .OnClick([model, bump, save_settings, slot_id,
                                   slot_name] {
                           // Clear the override so the slot falls
                           // back to the .ref default for the
                           // current brightness.
                           model->settings.editor_colors.erase(slot_id);
                           save_settings();
                           model->sheet.clear();
                           model->status =
                               "已恢复默认" + slot_name + "颜色";
                           ProbeLog("editor_color_reset slot=" +
                                    slot_id);
                           bump();
                         })}
                  .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)),
              Column{Row{Text("直接退出")
                             .Style(Style(16.0F, p.negative_text))}
                         .With(Frame{.height = 50.0F},
                               CrossAlign(CrossAxisAlignment::Center),
                               MainAlign(MainAxisAlignment::Center),
                               Background{p.negative},
                               CornerRadius(25.0F),
                               Semantics{.label = "直接退出"})
                         .OnClick([model, bump] {
                           model->sheet.clear();
                           bump();
                         })}
                  .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)),
              Column{Row{Text("保存")
                             .Style(Style(16.0F, p.on_primary))}
                         .With(Frame{.height = 50.0F},
                               CrossAlign(CrossAxisAlignment::Center),
                               MainAlign(MainAxisAlignment::Center),
                               Background{p.primary},
                               CornerRadius(25.0F),
                               Semantics{.label = "保存"})
                         .OnClick([model, bump, save_settings, color_value,
                                   slot_id, slot_name] {
                           std::uint32_t value = 0;
                           if (!core::ParseHexColor(
                                   color_value->text, &value)) {
                             model->status =
                                 "颜色值不合法，请输入 #RRGGBB";
                             bump();
                             return;
                           }
                           model->settings.editor_colors[slot_id] =
                               core::FormatHexColor(value);
                           save_settings();
                           model->sheet.clear();
                           model->status =
                               "已保存" + slot_name + "颜色 " +
                               core::FormatHexColor(value);
                           ProbeLog("editor_color slot=" + slot_id +
                                    " value=" +
                                    core::FormatHexColor(value));
                           bump();
                         })}
                  .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch))}
              .With(Spacing(10.0F),
                    Padding(EdgeInsets{10.0F, 15.0F, 10.0F, 15.0F}),
                    CrossAlign(CrossAxisAlignment::Stretch)));
      // Fixed 360 card: title row (dialog_bottom 20sp centered,
      // ~49) + rows above; the code preview absorbs the slack via
      // the sheet's own height frame.
      layers.push_back(BottomSheetOverlay(
          p, slot_name + "颜色", std::move(rows), false, [model, bump] {
            model->sheet.clear();
            bump();
          }));
    }
    // Floating notification, TOP layer (2026-12-21: it sat in
    // body_layers under drawer+dialog, so tree errors were
    // invisible). Compact row
    // (user 2026-12-20) and lifted above the panel tab bar when
    // the 构建/日志/终端 panel is open so it does not cover the
    // 日志/终端 tabs.
    if (!m.notification.empty()) {
      layers.push_back(Column{
          Spacer(),
          Row{
              Spacer(),
              // Toast bubble: height follows content (fixed 24dp
              // with 8+8 padding clipped the text, user 14:38);
              // 12sp, wrap within the bubble, long text truncated
              // by display width before wrapping.
              Row{Text(core::TruncateCompletionDetail(m.notification, 300.0F))
                      .Style(Style(12.0F, p.text))
                      .With(Grow()),
                  Text("关闭")
                      .Style(Style(12.0F, p.primary))
                      .With(Padding(EdgeInsets{2.0F, 4.0F, 2.0F, 8.0F}),
                            Semantics{.label = "关闭通知"})
                      .OnClick([model, bump] {
                        model->notification.clear();
                        bump();
                      })}
                  .With(Frame{.width = 270.0F},
                        Padding(EdgeInsets{8.0F, 12.0F, 8.0F, 12.0F}),
                        CrossAlign(CrossAxisAlignment::Center),
                        Background{p.surface}, CornerRadius(8.0F),
                        Shadow{.color = Color::Rgb(0, 0, 0, 0.2F),
                               .offset = {0.0F, 2.0F},
                               .blur_radius = 10.0F}),
          }
              .With(Padding(EdgeInsets{0.0F, 12.0F,
                                       m.show_log_sheet ? 64.0F : 20.0F,
                                       0.0F}),
                    CrossAlign(CrossAxisAlignment::End)),
      }
                                .With(CrossAlign(CrossAxisAlignment::Stretch)));
    }
    content = Stack(std::move(layers))
                  .With(Align(HorizontalAlignment::Stretch,
                              VerticalAlignment::Stretch),
                        Background{p.background});
  }
  // ---- Create (activity_create_project, device-measured): back bar
  // 「‹项目」+「创建工程」left, pink box icon card overlapping the form
  // card, 工程类型 spinner row, fields 工程模板（选择钮）/工程名称/
  // 软件名称/软件包名， 创建 45 full-round. Geometry re-measured
  // 2026-12-17 against dumps/create_project.xml + user frames; see
  // research/CREATE-PAGE-CALIBRATION.md.
  else if (m.page == Page::Create || m.page == Page::Templates) {
    // Create-flow back bar: original back mark is the icon_back font
    // glyph U+E679 (advance 16dp at 16sp, ink 7x12.5, left bearing
    // 4.25), not a text 「‹」; extracted as ic_back.svg. Back text
    // [8..56], divider 2 wide with 8 margins, title x=74, bar 45.
    // Scoped to this flow; other pages still use BackBar.
    auto create_back_bar = [&](const char* back_label, const char* title,
                               std::function<void()> on_back) {
      return BackBar(p, back_label, title, false, std::move(on_back));
    };
    if (m.page == Page::Create) {
      // Create fields come from the selected type's declared
      // schema (builtin manager / plugin); defaults apply when
      // the type changes. No schema declared = 工程名称 only.
      const plugin::ProjectTypeRegistryEntry* selected_entry =
          plugin::FindProjectTypeEntry(m.project_type_registry,
                                       m.selected_project_type_id);
      const plugin::ProjectTypeDecl* selected_decl =
          selected_entry ? &selected_entry->type : nullptr;
      std::vector<plugin::CreateFieldDecl> create_fields =
          selected_decl ? selected_decl->create_fields
                        : std::vector<plugin::CreateFieldDecl>{};
      if (create_fields.empty()) {
        create_fields = {{"project_name", "工程名称", "text", "",
                          true}};
      }
      // One input state per declared key, created on first use:
      // a plugin field (author/version/...) never shares the
      // project-name state.
      auto field_state = [&m](const std::string& key) {
        auto [it, inserted] = m.create_field_states.try_emplace(
            key, TextEditingValue{});
        (void)inserted;
        return it->second;
      };
      if (m.create_fields_type != m.selected_project_type_id) {
        m.create_fields_type = m.selected_project_type_id;
        m.create_prefilled = true;
        m.create_package_manual = false;
        std::string default_name;
        for (const auto& f : create_fields) {
          if (f.key == "project_name") default_name = f.default_value;
        }
        for (const auto& f : create_fields) {
          if (f.kind == "text") {
            // 软件包名 default derives from the project name
            // (Chinese full pinyin, user 2026-12-20), not the
            // declared 我的.安卓.应用 placeholder.
            const std::string value =
                f.key == "package_name" && !default_name.empty()
                    ? core::DerivePackageName(default_name)
                    : f.default_value;
            field_state(f.key) = TextEditingValue::FromText(value);
          }
        }
      }
      std::string template_name = m.selected_template;
      for (const auto& t : core::BuiltinTemplates()) {
        if (t.id == m.selected_template) template_name = t.name;
      }
      for (const auto& entry : m.project_type_registry.entries) {
        for (const auto& t : entry.type.templates) {
          if (t.id == m.selected_template) template_name = t.name;
        }
      }
      // Field rhythm (dump): label slot 24.8 (ink sits ~5 above the
      // input), input 40, 20.2 gap to the next label; pitch 85.
      auto field = [&](const char* title, View input) {
        return Column{
            Text(title)
                .Style(Style(14.0F, p.text_secondary, true))
                .With(Frame{.height = 24.8F},
                      CrossAlign(CrossAxisAlignment::Center)),
            std::move(input),
        }
            .With(Padding(EdgeInsets{0.0F, 14.9F, 20.2F, 14.9F}),
                  CrossAlign(CrossAxisAlignment::Stretch));
      };
      auto text_input = [&](const std::string& key,
                            State<TextEditingValue> value) {
        return View(TextField(value)
                        .Variant(TextFieldVariant::Outlined)
                        .OnChanged([model, key, value](
                                       const TextEditingValue& next) {
                          value = next;
                          // Package name follows the project name
                          // (pinyin derivation) until hand-edited;
                          // a hand-filled package name wins.
                          if (key == "package_name") {
                            model->create_package_manual = true;
                          } else if ((key == "project_name" ||
                                      key == "app_name") &&
                                     !model->create_package_manual) {
                            const auto it =
                                model->create_field_states.find(
                                    "package_name");
                            if (it !=
                                model->create_field_states.end()) {
                              it->second = TextEditingValue::FromText(
                                  core::DerivePackageName(next.text));
                            }
                          }
                        })
                        .With(Frame{.height = 40.0F}));
      };
      std::vector<View> field_rows;
      for (const auto& f : create_fields) {
        if (f.kind == "template") {
          field_rows.push_back(field(
              f.label.c_str(),
              Row{Row{Text(template_name).Style(Style(16.0F, p.text))}
                      .With(Grow(), Frame{.height = 40.0F, .max_height = 40.0F},
                            Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 5.0F}),
                            CrossAlign(CrossAxisAlignment::Center),
                            Border{.color = p.divider, .width = 1.0F},
                            CornerRadius(2.0F),
                            Semantics{.label = "工程模板"})
                      .OnClick([model, bump] {
                        model->page = Page::Templates;
                        bump();
                      }),
                  Row{Text("选择").Style(Style(14.0F, p.on_primary))}
                      .With(Frame{.width = 72.0F, .height = 40.0F},
                            CrossAlign(CrossAxisAlignment::Center),
                            MainAlign(MainAxisAlignment::Center),
                            Background{p.primary}, CornerRadius(2.0F),
                            Semantics{.label = "选择模板"})
                      .OnClick([model, bump] {
                        model->page = Page::Templates;
                        bump();
                      })}
                  .With(CrossAlign(CrossAxisAlignment::Center))));
        } else {
          field_rows.push_back(
              field(f.label.c_str(), text_input(f.key, field_state(f.key))));
        }
      }
      View form = Column{
          Row{}.With(Frame{.height = 69.0F}),
          // Type row (dump y145.1-193.1): label slot ends x118.9,
          // spinner fills to the 14.9 right margin; icon in a 60x48
          // slot (40 shown), value left-aligned after it, ▼ pinned
          // right with 20 inset from the spinner edge.
          Row{
              Text("工程类型")
                  .Style(Style(14.0F, p.text_secondary, true))
                  .With(Frame{.width = 89.1F}),
              Row{Row{OrigIcon(ProjectTypeIcon(selected_decl),
                               40.0F)}
                      .With(Frame{.width = 60.0F, .height = 48.0F},
                            CrossAlign(CrossAxisAlignment::Center),
                            MainAlign(MainAxisAlignment::Center)),
                  Text(m.selected_project_type)
                      .Style(Style(14.0F, p.text)),
                  Spacer(),
                  Text("▼").Style(Style(8.0F, p.primary))}
                  .With(Grow(), Frame{.height = 48.0F, .max_height = 48.0F},
                        Padding(EdgeInsets{0.0F, 20.0F, 0.0F, 0.0F}),
                        CrossAlign(CrossAxisAlignment::Center),
                        Semantics{.label = "工程类型"})
                  .OnClick([model, bump] {
                    model->sheet = "type";
                    bump();
                  }),
          }
              .With(Frame{.height = 48.0F},
                    Padding(EdgeInsets{0.0F, 14.9F, 0.0F, 14.9F}),
                    CrossAlign(CrossAxisAlignment::Center)),
          Row{}.With(Frame{.height = 10.3F}),
          Column(std::move(field_rows))
              .With(CrossAlign(CrossAxisAlignment::Stretch)),
          PrimaryButton(
                  p, "创建", 45.0F,
                  [model, bump, create_fields, tasks, version] {
                    // Generic declared-type creation: fields{} is
                    // assembled from the selected type's declared
                    // schema verbatim and passed to the one create
                    // path -- no type-id whitelist, no per-type
                    // field mapping in the host.
                    std::map<std::string, std::string> fields;
                    for (const auto& f : create_fields) {
                      if (f.kind != "text") continue;
                      const auto it =
                          model->create_field_states.find(f.key);
                      fields[f.key] =
                          it == model->create_field_states.end()
                              ? f.default_value
                              : it->second->text;
                    }
                    const std::string project_name =
                        fields.count("project_name")
                            ? fields["project_name"]
                            : std::string{};
                    if (project_name.empty() &&
                        !fields.count("project_name")) {
                      model->status =
                          model->selected_project_type +
                          "未声明 project_name 创建字段";
                      bump();
                      return;
                    }
                    // Template: the selected one when the type
                    // declares it, else its first declared template.
                    std::string template_id =
                        model->selected_template;
                    const plugin::ProjectTypeRegistryEntry* entry =
                        plugin::FindProjectTypeEntry(
                            model->project_type_registry,
                            model->selected_project_type_id);
                    if (entry && !entry->type.templates.empty()) {
                      bool declared = false;
                      for (const auto& t : entry->type.templates) {
                        declared = declared || t.id == template_id;
                      }
                      if (!declared) {
                        template_id = entry->type.templates.front().id;
                      }
                    }
                    core::ProjectInfo created;
                    std::string error;
                    if (Store(*model).CreateProjectDeclared(
                            project_name,
                            model->selected_project_type_id,
                            template_id, fields, &created, &error)) {
                      // Plugin template files随包拷贝 (SDK v3,
                      // audit #4/#6): declared files copy from
                      // the package snapshot over the generic
                      // scaffold, {{key}} substituted from the
                      // create fields. Legacy templates without
                      // files keep the scaffold untouched. A copy
                      // failure rolls the whole project back --
                      // no half-templated project left behind.
                      const plugin::ProjectTemplateDecl* templ =
                          nullptr;
                      if (entry) {
                        for (const auto& t : entry->type.templates) {
                          if (t.id == template_id) templ = &t;
                        }
                      }
                      bool copied = true;
                      if (templ && !templ->files.empty()) {
                        std::map<std::string, std::string> subst =
                            fields;
                        subst["project_name"] = project_name;
                        subst["template_id"] = template_id;
                        subst["project_type"] =
                            model->selected_project_type_id;
                        const plugin::TemplateCopyResult copy =
                            plugin::CopyTemplateFiles(
                                entry->package_dir, templ->files,
                                created.path, subst);
                        copied = copy.ok;
                        if (copy.ok) {
                          ProbeLog(
                              "template_copy ok files=" +
                              std::to_string(copy.written.size()) +
                              " template=" + template_id);
                        } else {
                          std::string delete_error;
                          Store(*model).DeleteProject(created.path,
                                                      &delete_error);
                          model->status = copy.error;
                          ProbeLog("template_copy fail " + copy.error);
                        }
                      }
                      if (copied) {
                        RefreshProjects(*model);
                        model->status.clear();
                        OpenProject(model, created, tasks, version);
                      }
                    } else {
                      model->status = error;
                    }
                    bump();
                  })
              // Button top gap 27.4 from the last input (20.2 field
              // gap + 7.2 here); margins 20, height 45 full-round.
              // No Row wrapper/Grow (B4 leaked into the form Column
              // and squeezed the fields off screen).
              .With(Padding(EdgeInsets{7.2F, 20.0F, 20.0F, 20.0F})),
          Spacer(),
      }
          .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch),
                Background{p.surface},
                CornerRadius(CornerRadii::Top(15.0F)));
      std::vector<View> layers;
      layers.push_back(Column{
          create_back_bar("项目", "创建工程", [model, bump] {
            model->page = Page::Home;
            bump();
          }),
          Stack{
              Column{Row{}.With(Frame{.height = 25.0F}), std::move(form)}
                  .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)),
              // Icon overlay layer: Background Transparent is load-
              // bearing. Without it this Stack layer paints opaque
              // surface over the whole form (bounds/semantics stay
              // correct, paint is blank; user frames 2026-12-18,
              // probe variants B-E in research/UI-CREATE-PAINT-FIX.md).
              Column{
                  Column{OrigIcon(app::images::ic_project_type_default, 60.0F)}
                      .With(Frame{.width = 80.0F, .height = 85.0F},
                            Padding(EdgeInsets{5.0F, 0.0F, 0.0F, 0.0F}),
                            CrossAlign(CrossAxisAlignment::Center),
                            MainAlign(MainAxisAlignment::Center),
                            Background{p.surface}, CornerRadius(15.0F)),
              }
                  .With(CrossAlign(CrossAxisAlignment::Center),
                        MainAlign(MainAxisAlignment::Start),
                        Background{Color::Transparent()}),
          }
              .With(Align(HorizontalAlignment::Stretch,
                          VerticalAlignment::Stretch),
                    Grow()),
      }
          .With(CrossAlign(CrossAxisAlignment::Stretch),
                Background{p.background}));
      layers.push_back(StatusToast(p, model, version));
      if (m.sheet == "type") {
        // Anchored dropdown under the 工程类型 row (original form):
        // white card, icon + name rows, no dimmed backdrop.
        std::vector<View> rows;
        for (const auto& entry : m.project_type_registry.entries) {
          const std::string name = entry.type.name;
          const std::string identifier = entry.type.identifier;
          const std::string first_template =
              entry.type.templates.empty() ? "" : entry.type.templates[0].id;
          rows.push_back(
              // item_project_type: row 60, icon slot 60 (padding
              // 10), title 14 (INVENTORY §3.4, UI-027).
              Row{Row{OrigIcon(ProjectTypeIcon(&entry.type), 40.0F)}
                      .With(Frame{.width = 60.0F, .height = 60.0F},
                            CrossAlign(CrossAxisAlignment::Center),
                            MainAlign(MainAxisAlignment::Center)),
                  Text(name).Style(Style(14.0F, p.text)).With(Grow())}
                  .With(Frame{.height = 60.0F},
                        CrossAlign(CrossAxisAlignment::Center),
                        Semantics{.label = name})
                  .OnClick([model, bump, name, identifier, first_template] {
                    model->selected_project_type = name;
                    model->selected_project_type_id = identifier;
                    // UI-029: template follows the type.
                    if (!first_template.empty()) {
                      model->selected_template = first_template;
                    }
                    model->sheet.clear();
                    ProbeLog("project_type=" + identifier);
                    bump();
                  })
                  .Key(identifier));
        }
        for (const std::string& conflict :
             m.project_type_registry.conflicts) {
          rows.push_back(
              Text(conflict)
                  .Style(Style(12.0F, p.fail))
                  .With(Padding(EdgeInsets{8.0F, 16.0F, 8.0F, 16.0F})));
        }
        layers.push_back(Stack{
            Row{}.With(Semantics{.label = "关闭类型列表"})
                .OnClick([model, bump] {
                  model->sheet.clear();
                  bump();
                }),
            Column{
                Row{}.With(Frame{.height = 196.0F}),
                // Anchor scales with the actual window width
                // (109/210 measured on the 411.4 reference).
                Row{Row{}.With(Frame{
                        .width = 109.0F *
                                 ((m.window_w > 0.0F ? m.window_w
                                                      : 411.4F) /
                                  411.4F)}),
                    Column(std::move(rows))
                        .With(Frame{.width = 210.0F *
                                              ((m.window_w > 0.0F
                                                    ? m.window_w
                                                    : 411.4F) /
                                               411.4F)},
                              CrossAlign(CrossAxisAlignment::Stretch),
                              Background{p.surface},
                              Shadow{.color = Color::Rgb(0, 0, 0, 0.25F),
                                     .offset = {0.0F, 2.0F},
                                     .blur_radius = 12.0F})}
                    .With(CrossAlign(CrossAxisAlignment::Start)),
                Spacer(),
            }
                .With(CrossAlign(CrossAxisAlignment::Stretch)),
        }
                             .With(Align(HorizontalAlignment::Stretch,
                                         VerticalAlignment::Stretch)));
      }
      content = Stack(std::move(layers))
                    .With(Align(HorizontalAlignment::Stretch,
                                VerticalAlignment::Stretch),
                          Background{p.background});
    } else {
      // Templates: 2-column grid (original 选择模板 page, frame
      // r1_templates: card height 300, title 12sp/30). Explicit
      // paired rows with Grow cards: the old Flow with fixed
      // 201-wide cards wrapped to one column on the user's phone
      // (2026-12-18 screenshot), since 2x201+spacing+padding only
      // fits the 411.4dp reference width on paper.
      // The grid lists the selected type's declared templates
      // (builtin manager declares the three android templates with
      // their preview art; a plugin template gets the type icon).
      const plugin::ProjectTypeRegistryEntry* selected_entry =
          plugin::FindProjectTypeEntry(m.project_type_registry,
                                       m.selected_project_type_id);
      const std::vector<plugin::ProjectTemplateDecl> declared_templates =
          selected_entry ? selected_entry->type.templates
                         : std::vector<plugin::ProjectTemplateDecl>{};
      // Group by declared category in declaration order
      // (2026-12-22 form decision: plugin project templates
      // split 脚本插件 / 原生插件， new categories arrive by
      // plugin declaration). Ungrouped templates keep the
      // flat grid (android templates unchanged).
      std::vector<std::pair<std::string, std::string>> categories;
      for (const auto& t : declared_templates) {
        bool seen = false;
        for (const auto& c : categories) seen = seen || c.first == t.category;
        if (!seen) {
          categories.push_back({t.category, t.category_name.empty()
                                                ? t.category
                                                : t.category_name});
        }
      }
      const bool grouped = categories.size() > 1 ||
          (categories.size() == 1 && !categories[0].first.empty());
      std::vector<View> sections;
      for (const auto& category : categories) {
      std::vector<View> cards;
      for (const auto& t : declared_templates) {
        if (t.category != category.first) continue;
        const std::string id = t.id;
        const bool has_preview_art = t.id == "tieapp_old_md" ||
                                     t.id == "tieapp_old_default" ||
                                     t.id == "tieapp_new_default" ||
                                     t.id == "tieapp_hui_default";
        const ImageResource preview =
            t.id == "tieapp_old_md"
                ? app::images::tieapp_old_md
                : t.id == "tieapp_old_default"
                      ? app::images::tieapp_old_default
                : t.id == "tieapp_new_default"
                      ? app::images::tieapp_new_default
                : t.id == "tieapp_hui_default"
                      ? app::images::tieapp_hui_default
                      : ProjectTypeIcon(selected_entry
                                            ? &selected_entry->type
                                            : nullptr);
        // Preview art fills the 269dp card head (android templates).
        // A plugin template only has the type icon: contain-fitting
        // it into the same head scales the square icon to card
        // width (2026-12-23 user screenshot: giant icon, half the
        // screen). Keep the identical card/grid geometry and centre
        // a fixed-size icon + description in the head instead.
        View card_head =
            has_preview_art
                ? View(Image(preview)
                           .Fit(ImageFit::Contain)
                           .With(Frame{.height = 269.0F}))
                : View(Column{OrigIcon(preview, 72.0F),
                              Text(t.description)
                                  .Style(Style(12.0F, p.text_secondary))}
                           .With(Frame{.height = 269.0F}, Spacing(12.0F),
                                 CrossAlign(CrossAxisAlignment::Center),
                                 MainAlign(MainAxisAlignment::Center),
                                 Padding(EdgeInsets{0.0F, 12.0F, 0.0F,
                                                    12.0F})));
        cards.push_back(
            Column{
                std::move(card_head),
                Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
                Row{Text(t.name).Style(Style(
                        12.0F,
                        p.dark ? Color::Rgb(255, 255, 255) : p.text))}
                    .With(Frame{.height = 30.0F},
                          CrossAlign(CrossAxisAlignment::Center),
                          MainAlign(MainAxisAlignment::Center),
                          Background{p.dark ? Color::Rgb(0, 0, 0)
                                            : p.surface}),
            }
                .With(Frame{.height = 300.0F}, Grow(),
                      CrossAlign(CrossAxisAlignment::Stretch),
                      Background{p.surface},
                      Border{.color = p.divider, .width = 1.0F},
                      CornerRadius(2.0F), Semantics{.label = t.name})
                .OnClick([model, bump, id] {
                  model->selected_template = id;
                  model->page = Page::Create;
                  bump();
                })
                .Key(t.id));
      }
      std::vector<View> template_rows;
      for (std::size_t i = 0; i < cards.size(); i += 2) {
        std::vector<View> pair;
        pair.push_back(std::move(cards[i]));
        if (i + 1 < cards.size()) {
          pair.push_back(std::move(cards[i + 1]));
        } else {
          // Odd card out (e.g. one template per category): the
          // empty cell must still claim its half of the row, or
          // the lone card stretches full-width single-column.
          pair.push_back(
              Row{}.With(Frame{.height = 300.0F}, Grow()));
        }
        template_rows.push_back(
            Row(std::move(pair))
                .With(Spacing(4.0F),
                      CrossAlign(CrossAxisAlignment::Stretch)));
      }
      if (grouped) {
        sections.push_back(
            Row{Text(category.second)
                    .Style(Style(14.0F, p.text))}
                .With(Frame{.height = 36.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      Padding(EdgeInsets{8.0F, 0.0F, 0.0F, 0.0F}),
                      Semantics{.label = category.second}));
      }
      for (auto& row : template_rows) sections.push_back(std::move(row));
      }
      content = Column{
          create_back_bar("创建工程", "选择模板", [model, bump] {
            model->page = Page::Create;
            bump();
          }),
          ScrollView(Column(std::move(sections))
                         .With(Spacing(4.0F),
                               Padding(EdgeInsets{2.0F, 2.0F, 70.0F, 2.0F}),
                               CrossAlign(CrossAxisAlignment::Stretch)))
              .With(Grow()),
      }
          .With(CrossAlign(CrossAxisAlignment::Stretch),
                Background{p.background});
      content = Stack{std::move(content), StatusToast(p, model, version)}
                    .With(Align(HorizontalAlignment::Stretch,
                                VerticalAlignment::Stretch));
    }
  }
  // ---- Terminal full page (P2, src/terminal/terminal_page.h):
  // self-written PTY backend behind Lib-Terminal; sessions survive
  // leaving the page and are shared with the log-panel 终端 tab.
  else if (m.page == Page::Terminal) {
    content = terminal::TerminalPage({
        .home_directory = m.data_dir,
        .tmp_directory = m.data_dir + "/cache",
        .working_directory = m.current_project.path.empty()
                                 ? m.storage_root
                                 : m.current_project.path,
        .dark = m.dark,
        .font_size = m.settings.terminal_font_size,
        .on_font_size_changed =
            [model](float size) {
              model->settings.terminal_font_size = size;
              core::SaveSettings(model->data_dir, model->settings);
            },
        .on_back =
            [model, bump] {
              model->page = model->terminal_return_page;
              bump();
            },
    });
    content = Stack{std::move(content), StatusToast(p, model, version)}
                  .With(Align(HorizontalAlignment::Stretch,
                              VerticalAlignment::Stretch));
  }
  // ---- 设计器 (P4b/P4c): full-screen canvas + dual drawers.
  else if (m.page == Page::Designer) {
    if (!m.designer) m.designer = designer_page::MakeDesignerState();
  {
    std::string devices_text;
    std::ifstream in(std::filesystem::path(m.data_dir) /
                     "designer-devices.txt");
    if (in) {
      std::ostringstream buffer;
      buffer << in.rdbuf();
      devices_text = buffer.str();
    }
    m.designer->custom_devices =
        tiehuxer::designer::ui::ParseCustomDevices(devices_text);
  }
    content = designer_page::BuildDesignerPage(
        designer_page::DesignerTheme{
            .background = p.background, .surface = p.surface,
            .text = p.text, .text_secondary = p.text_secondary,
            .muted = p.muted, .primary = p.primary,
            .on_primary = p.on_primary, .divider = p.divider,
            .negative = p.negative, .negative_text = p.negative_text,
            .designer_red = p.designer_red, .success = p.success,
            .fail = p.fail, .dark = p.dark,
            .window_w = m.window_w, .window_h = m.window_h},
        m.designer, MakeDesignerCallbacks(model, tasks, version), bump);
    content = Stack{std::move(content), StatusToast(p, model, version)}
                  .With(Align(HorizontalAlignment::Stretch,
                              VerticalAlignment::Stretch));
  }
  // ---- Editor: full-height drawer + multi-tab Lib-CodeEditor +
  // SweetLine. Top bar measured: hamburger 41.9, run-config area with
  // 「调试打包运行▽」centered, run/undo/edit/dots 41.9 spacing 4.2.
  else {
    if (!m.decoration_provider) {
      m.decoration_provider =
          std::make_shared<editor::SweetLineDecorationProvider>(
              resources->GetRawResource(app::raw::syntaxes_tiecode_json)
                  .ReadString(),
              resources->GetRawResource(app::raw::syntaxes_java_json)
                  .ReadString(),
              resources->GetRawResource(app::raw::syntaxes_cpp_json)
                  .ReadString(),
              "main.t");
    }
    // Separate guard: the decoration provider is prewarmed at
    // startup, so it existing must not skip completion creation.
    if (!m.completion_provider) {
      m.completion_provider = std::make_shared<editor::TieCompletionProvider>();
      m.completion_registry_pushed.reset();
    }
    // Completion merges builtin .t symbols with enabled plugins'
    // static symbols through the registry snapshot (§8/§15); the
    // snapshot pointer swaps when plugin enable state changes, so
    // push only on an actual swap (audit P2), not every render.
    if (m.completion_registry_pushed != m.completion_registry) {
      m.completion_provider->SetRegistry(m.completion_registry);
      m.completion_registry_pushed = m.completion_registry;
    }
    m.completion_provider->SetProjectPath(m.current_project.path);
    if (!m.editor_attached) {
      m.editor_controller = ce::EditorController{};
      m.editor_attached = true;
      // Providers applied now and re-applied after mount by the
      // highlight kick (pre-attach calls are dropped, UI-053).
      ApplyEditorProviders(m);
    }
    const auto editor_controller = m.editor_controller;
    const core::EditorTab* active_tab = m.tabs.active();
    const std::string active_path = ActivePath(m);
    const bool has_active = active_tab && m.documents.count(active_path) > 0;
    // Context completion reads the active document (handle copy);
    // the provider re-indexes only on content-hash change.
    if (has_active) {
      m.completion_provider->SetDocument(m.documents.at(active_path),
                                         active_path);
    } else {
      m.completion_provider->ClearDocument();
    }

    ce::EditorOptions options;
    if (has_active) options.document = m.documents.at(active_path);
    options.theme = CachedTieEditorTheme(m);
    options.settings.editor_text_size = m.settings.editor_font_size;
    options.settings.gutter_visible = m.settings.show_line_numbers;
    options.settings.tab_size = 4;
    // 绳包 files are read-only in the editor (all project types).
    options.settings.read_only =
        core::IsTieLibPath(m.current_project.path, active_path);
    options.settings.line_spacing_mult = m.settings.editor_line_spacing;
    // UI-002: 默认字体 is the bundled Consolas (original
    // assets/fonts/consolas.ttf), not the platform monospace.
    options.settings.font_family = m.settings.editor_font == 0
                                       ? ConsolasFamily()
                                       : FontFamily::System();
    if (!m.editor_language) {
      auto language = std::make_shared<ce::LanguageConfiguration>();
      language->language_id = "tiecode";
      language->brackets = std::vector<ce::BracketPair>{
          {U'(', U')'}, {U'[', U']'}, {U'{', U'}'}};
      language->auto_closing_pairs = language->brackets;
      m.editor_language = language;
    }
    options.language_configuration = m.editor_language;
    // A tab switch loads a fresh document at scroll (0,0); forget
    // the previous document's offsets so the snap-back guard below
    // never restores them into the new document.
    if (m.editor_scroll_path != active_path) {
      m.editor_scroll_path = active_path;
      m.editor_scroll_x = 0.0;
      m.editor_scroll_y = 0.0;
      ++m.editor_scroll_generation;
    }
    options.decoration_providers.push_back(m.decoration_provider);
    options.completion_providers.push_back(m.completion_provider);

    // Async real build driven by the declared run configuration:
    // the sheet passes the tapped entry, the run button / dots
    // 构建 resolve the current type's current config. The host
    // dispatches decl.action + the declared build_target/toolchain
    // only -- which configs exist, their titles, actions and build
    // targets are the project-manager plugin's declaration
    // (builtin 中文系列：安卓 build_install/apk_activity, Linux
    // build_terminal|build_only/linux_elf, 网页
    // build_preview/webpage, 插件工程 plugin_dev|plugin_pack/
    // plugin_rmx, all toolchain aster).
    auto run_compile =
        [model, bump, tasks, version](
            std::optional<plugin::RunConfigEntry> selected =
                std::nullopt) {
      const std::optional<plugin::RunConfigEntry> config =
          selected ? selected : ResolveCurrentRunConfig(*model);
      if (!config) {
        model->notification = "当前工程类型未声明运行配置";
        bump();
        return;
      }
      const std::string action = plugin::RunConfigActionOf(config->decl);
      if (action == "designer" || action == "custom") {
        if (config->builtin && action == "designer") {
          // 更新到设计器 (P4b): open the designer on the project
          // window file, re-parsing from disk (code -> designer
          // sync direction, research §2.1).
          OpenDesignerForProject(*model);
        } else if (config->builtin) {
          RunConfigAction(*model, config->decl.title);
        } else if (action == "designer" &&
                   plugin::FindDesignerSurface(
                       model->designer_surface_registry,
                       config->plugin_id,
                       CurrentProjectType(*model))) {
          // Plugin-declared designer surface: host renders its
          // generic drawn designer on the declared model dir.
          OpenDrawnDesignerSurface(
              *model,
              *plugin::FindDesignerSurface(
                  model->designer_surface_registry, config->plugin_id,
                  CurrentProjectType(*model)),
              config->decl.title);
        } else {
          // Plugin custom/designer action without a declared
          // surface: invoke the declaring manager class in the
          // script sandbox (P3), context carrying the config's
          // qualified id so several configs on one entry class
          // stay distinguishable （宿主.取动作标识）.
          std::string class_name;
          plugin::InstalledPlugin owner;
          if (FindEffectivePlugin(*model, config->plugin_id, &owner)) {
            for (const auto& decl : owner.manifest.extensions) {
              for (const auto& rc : decl.run_configs) {
                if (rc.id == config->decl.id) class_name = decl.class_name;
              }
            }
          }
          RunScriptPluginAction(
              model, config->plugin_id, class_name, config->decl.title,
              plugin::RunConfigActionContext(
                  *config, CurrentProjectType(*model)),
              bump);
        }
        bump();
        return;
      }
      // Plugin project actions (plugin_dev / plugin_pack,
      // build_target plugin_rmx): pack / dev-install through
      // core/plugin_project, never the aster compiler path
      // (plugin_rmx is not a CompileTarget).
      if (action == "plugin_pack" || action == "plugin_dev") {
        std::string save_error;
        for (std::size_t i = 0; i < model->tabs.tabs().size(); ++i) {
          SaveTab(*model, i, &save_error);
        }
        const bool dev = action == "plugin_dev";
        model->compile_log =
            config->decl.title + "：开始" +
            (dev ? "打包并调试安装插件工程…\n" : "打包插件工程…\n");
        model->show_log_sheet = true;
        model->log_tab_id = "tiehuxer.builtin/build";
        // .t 原生形态 (engine=native + 源代码/*.t): pack builds
        // plugin.so with the payload aster (build-t --so
        // --native-plugin). Peek the manifest so script packs
        // never pay payload extraction; native packs ensure the
        // payload first (cached = fast) and pass aster + 基本库
        // 目录. Payload 28d0c73 rejects the new flags and the
        // pack fails closed by name (no C fallback).
        plugin::NativePluginBuildConfig native_build;
        {
          std::ifstream manifest_in(
              model->current_project.path +
              "/META-INF/program.json");
          std::string manifest_text(
              (std::istreambuf_iterator<char>(manifest_in)),
              std::istreambuf_iterator<char>());
          const auto parsed = plugin::ParseManifest(manifest_text);
          if (parsed.ok &&
              parsed.manifest.tier == plugin::Tier::Native) {
            const std::string payload =
                CallInstallService("ensurePayload", {});
            std::string data_dir = model->data_dir;
            std::istringstream fields(payload);
            std::string status, ms, version_stamp, files_dir;
            fields >> status >> ms >> version_stamp >> files_dir;
            if ((status == "ok" || status == "cached") &&
                !files_dir.empty()) {
              data_dir = files_dir;
            }
            const std::string native_lib_dir =
                CallInstallService("nativeLibraryDir", {});
            if (!native_lib_dir.empty()) {
              native_build.aster_exe =
                  native_lib_dir + "/libaster.so";
            }
            native_build.rope_dir =
                data_dir + "/compiler/stdlib-t-linux";
            // Direct native pack stamps the host bridge + cpp_abi
            // into the unified .rmx PluginKit bundle.
            native_build.bridge_so_path =
                tiehuxer::pluginkit_host::BridgePluginSoPath();
            native_build.cpp_abi =
                tiehuxer::pluginkit_host::HostCppAbi();
            model->compile_log +=
                ".t 原生插件：载荷 aster build-t --so "
                "--native-plugin 构建 plugin.so…\n";
          }
        }
        const plugin::PluginProjectResult result =
            dev ? plugin::InstallPluginProjectDev(
                      model->current_project.path,
                      model->storage_root, native_build)
                : plugin::PackPluginProject(
                      model->current_project.path, native_build);
        if (dev && result.ok && result.direct_native) {
          // Direct native dev install: PluginKit inspect +
          // install granting the manifest services, then enable.
          // Async; the log/notification land on completion.
          const std::string data_dir = model->data_dir;
          const std::string rmx_path = result.rmx_path;
          const std::string plugin_id = result.plugin_id;
          const std::string plugin_name = result.plugin_name;
          const std::vector<std::string> granted =
              result.requested_services;
          UseApplicationTaskScope().Launch(
              [model, bump, data_dir, rmx_path, plugin_id,
               plugin_name, granted]() -> Task<void> {
                std::string summary;
                std::string error = co_await tiehuxer::
                    pluginkit_host::Inspect(data_dir, rmx_path,
                                            &summary);
                if (error.empty()) {
                  error = co_await tiehuxer::pluginkit_host::
                      InstallInspected(data_dir, granted);
                }
                if (error.empty()) {
                  error = co_await tiehuxer::pluginkit_host::
                      SetEnabled(data_dir, plugin_id, true);
                }
                if (error.empty()) {
                  model->compile_log +=
                      "原生插件已直装并启用（PluginKit）：" +
                      plugin_id + "\n";
                  model->notification =
                      "插件已调试安装并启用：" + plugin_name;
                  RefreshPluginRegistries(*model);
                } else {
                  model->compile_log +=
                      "原生插件直装失败：" + error + "\n";
                  model->notification =
                      "原生插件直装失败：" + error;
                }
                ProbeLog("plugin_project dev direct ok=" +
                         std::string(error.empty() ? "1" : "0") +
                         " id=" + plugin_id);
                bump();
              });
        }
        for (const std::string& note : result.notes) {
          model->compile_log += note + "\n";
        }
        if (result.ok) {
          model->compile_log +=
              "插件包已产出：" + result.rmx_path + "（" +
              std::to_string(result.files.size()) + " 个文件，摘要 " +
              result.payload_digest.substr(0, 12) + "…）\n";
          if (dev && result.installed) {
            model->compile_log +=
                "插件已安装并启用：" + result.plugin_id +
                (result.native_plugin
                     ? "（原生档无热重载，改源码后重新调试运行）\n"
                     : "，开发模式热重载已开启\n");
          }
          model->notification =
              dev && result.direct_native
                  ? "原生插件直打包完成，正在直装：" +
                        result.plugin_name
                  : dev ? "插件已调试安装并启用：" +
                              result.plugin_name
                        : "插件已打包：" + result.rmx_path;
        } else {
          model->compile_log +=
              config->decl.title + "失败：" + result.error + "\n";
          model->notification =
              config->decl.title + "失败：" + result.error;
        }
        ProbeLog(std::string("plugin_project ") +
                 (dev ? "dev" : "pack") +
                 " ok=" + (result.ok ? "1" : "0") +
                 " id=" + result.plugin_id +
                 " rmx=" + result.rmx_path +
                 " sdk_from=" +
                 std::to_string(result.sdk_version_from) +
                 " sdk_to=" + std::to_string(result.sdk_version_to) +
                 " upgraded=" + (result.sdk_upgraded ? "1" : "0") +
                 (result.ok ? "" : " error=" + result.error));
        if (dev && result.installed) {
          RefreshPluginRegistries(*model);
        }
        bump();
        return;
      }
      // Build dispatch from declarations only: config override,
      // else the project type's build_target/toolchain. No
      // declaration fails closed by name -- the host never
      // guesses a target from the type identifier. A non-aster
      // toolchain dispatches to its native provider (stage 3).
      const plugin::BuildDispatch dispatch =
          plugin::ResolveBuildDispatch(
              DeclForProject(*model, model->current_project),
              config->decl);
      if (dispatch.toolchain != "aster") {
        // Plugin toolchain product forms (library / plugin_rmx)
        // are not aster CompileTargets: require a known declared
        // build_target, then dispatch -- never feed them to
        // ParseBuildTarget/aster, never guess when undeclared.
        if (!plugin::IsKnownBuildTarget(dispatch.build_target)) {
          model->notification =
              config->decl.title +
              "：未声明 build_target，宿主不猜测构建目标";
          ProbeLog("run_config no_build_target config=" +
                   config->QualifiedId() +
                   " type=" + CurrentProjectType(*model));
          bump();
          return;
        }
        // Stage 3 toolchain contract: dispatch to the native
        // plugin providing this toolchain id (async build, same
        // surfaces as aster). Save tabs first, as aster builds do.
        if (model->building) {
          model->show_log_sheet = true;
          bump();
          return;
        }
        std::string save_error;
        for (std::size_t i = 0; i < model->tabs.tabs().size(); ++i) {
          SaveTab(*model, i, &save_error);
        }
        RunNativeToolchainBuild(model, tasks, version, bump, *config,
                                dispatch, action);
        return;
      }
      core::BuildTarget build_target;
      if (!core::ParseBuildTarget(dispatch.build_target,
                                  &build_target)) {
        model->notification =
            config->decl.title +
            "：未声明 build_target，宿主不猜测构建目标";
        ProbeLog("run_config no_build_target config=" +
                 config->QualifiedId() +
                 " type=" + CurrentProjectType(*model));
        bump();
        return;
      }
      const bool build_release =
          config->decl.kind == "release" && action == "build_install";
      if (model->building) {
        model->show_log_sheet = true;
        bump();
        return;
      }
      std::string error;
      for (std::size_t i = 0; i < model->tabs.tabs().size(); ++i) {
        SaveTab(*model, i, &error);
      }
      // SDK v7 build tasks: plan every anchor from declarations
      // before the build starts; a cycle/unknown dependency, a
      // missing workspace+progress grant, or a fine anchor on a
      // non-APK target refuses by name here, never silently
      // skips the declared tasks.
      auto build_task_plan = std::make_shared<BuildTaskPlan>();
      {
        const bool is_apk_target =
            build_target == core::BuildTarget::ApkActivity ||
            build_target == core::BuildTarget::ApkNative;
        const std::string refusal = PrepareBuildTaskPlan(
            *model, build_task_plan.get(), is_apk_target);
        if (!refusal.empty()) {
          model->compile_log = "构建任务计划拒绝：" + refusal + "\n";
          model->show_log_sheet = true;
          model->log_tab_id = "tiehuxer.builtin/build";
          model->notification = config->decl.title + "：" + refusal;
          ProbeLog("build_task plan_refused " + refusal);
          bump();
          return;
        }
      }
      {
        std::lock_guard<std::mutex> lock(model->build_cancel->mutex);
        model->build_cancel->cancelled = false;
        model->build_cancel->running_plugin.clear();
        model->build_cancel->build_handle = TaskHandle{};
      }
      model->building = true;
      model->last_build_ok = -1;
      model->last_build_ms = 0;
      model->compile_log = "开始构建…\n";
      model->show_log_sheet = true;
      // Build information belongs to the 构建页 (panel division).
      model->log_tab_id = "tiehuxer.builtin/build";
      ProbeLog("build_start target=" + dispatch.build_target +
               " toolchain=" + dispatch.toolchain +
               " release=" + (build_release ? "1" : "0") +
               " config=" + config->QualifiedId() +
               " action=" + action +
               " type=" + CurrentProjectType(*model) +
               " project=" + model->current_project.name);
      bump();
      // Cache the InstallService class ref on the UI thread first.
      const std::string native_lib_dir =
          CallInstallService("nativeLibraryDir", {});
      core::CompileRequest request{
          model->current_project.path,
          core::TemplateEntryFile(model->current_project.template_id),
          build_release,
          build_target,
          "",
          "",
          model->storage_root};  // libs_storage_root
      request.stage_anchors = build_task_plan->FineAnchors();
      const std::string fallback_data_dir = model->data_dir;
      BuildTaskRunContext build_task_context;
      build_task_context.project_name = model->current_project.name;
      build_task_context.project_type = CurrentProjectType(*model);
      build_task_context.project_path = model->current_project.path;
      build_task_context.package_name =
          model->current_project.package_name;
      build_task_context.config_id = config->QualifiedId();
      build_task_context.config_title = config->decl.title;
      build_task_context.release = build_release;
      build_task_context.cancel = model->build_cancel;
      model->build_cancel->build_handle =
          tasks.Launch([model, bump, tasks, version, request,
                        native_lib_dir, fallback_data_dir, action,
                        build_task_plan,
                        build_task_context]() -> Task<void> {
        // Cancellation guard: 取消构建 cancels this Task (retiring
        // a running build task's PluginKit exchange); frame
        // teardown then resets the building state here instead of
        // leaving the UI stuck in 构建中.
        struct CancelGuard {
          ModelPtr model;
          std::function<void()> bump;
          bool finished = false;
          ~CancelGuard() {
            if (!finished) {
              model->building = false;
              model->last_build_ok = 0;
              model->notification = "构建已取消";
              ProbeLog("build_cancelled");
              bump();
            }
          }
        } guard{model, bump};
        // Throttled log streaming: worker appends to a pending buffer,
        // flushes to the UI at most every 150 ms.
        struct LogSink {
          std::mutex mutex;
          std::string pending;
          std::chrono::steady_clock::time_point last_flush =
              std::chrono::steady_clock::now();
        };
        auto sink = std::make_shared<LogSink>();
        auto flush = [model, version, sink] {
          std::string chunk;
          {
            std::lock_guard<std::mutex> lock(sink->mutex);
            chunk.swap(sink->pending);
            sink->last_flush = std::chrono::steady_clock::now();
          }
          if (!chunk.empty()) {
            model->compile_log += chunk;
            version.Update([](int& v) { ++v; });
          }
        };
        auto on_log = [tasks, sink, flush](const std::string& line) {
          bool due = false;
          {
            std::lock_guard<std::mutex> lock(sink->mutex);
            sink->pending += line;
            sink->pending += '\n';
            due = std::chrono::steady_clock::now() - sink->last_flush >
                  std::chrono::milliseconds(150);
          }
          if (due) tasks.Post(flush);
        };
        core::CompileResult result;
        bool proceed = true;
        // 任务图：before_compile 插件任务串行在 aster 调用前；
        // 失败点名停链（warn_only 除外），不进编译打包。锚点任务
        // 是 PluginKit 托管调用，在应用任务域 await；aster 编译
        // 本身仍在 worker 上跑。
        if (!build_task_plan->At("before_compile").empty()) {
          on_log("任务: " + build_task_context.project_name +
                 " ==> 准备工程（插件前置任务 " +
                 std::to_string(
                     build_task_plan->At("before_compile").size()) +
                 " 个）");
          const std::string failure = co_await RunBuildTaskAnchor(
              *build_task_plan, build_task_plan->At("before_compile"),
              build_task_context, on_log);
          if (!failure.empty()) {
            on_log(failure);
            result.ok = false;
            result.log = failure;
            proceed = false;
          }
        }
        if (proceed) {
          // Fine anchors: clear before_package asset staging so
          // stale files never inject, launch the stage pump
          // beside the compile worker, ack aster per anchor.
          auto stage_channel =
              std::make_shared<BuildStageChannel>();
          if (!build_task_plan->At("before_package").empty()) {
            std::error_code fec;
            const std::filesystem::path staging =
                std::filesystem::path(
                    build_task_context.project_path) /
                plugin::kStageAssetsDir;
            std::filesystem::remove_all(staging, fec);
            std::filesystem::create_directories(staging, fec);
          }
          if (!request.stage_anchors.empty()) {
            tasks.Launch([stage_channel, build_task_plan,
                          build_task_context, on_log]() -> Task<void> {
              co_await RunBuildStagePump(stage_channel,
                                         build_task_plan,
                                         build_task_context,
                                         on_log);
            });
          }
          result = co_await RunWorker(
              [model, request, native_lib_dir, fallback_data_dir,
               on_log, build_task_context, stage_channel] {
              // Payload extraction (Java shell) on the worker: first
              // run copies assets/compiler to filesDir/compiler.
              const std::string payload =
                  CallInstallService("ensurePayload", {});
              std::string data_dir = fallback_data_dir;
              {
                std::istringstream fields(payload);
                std::string status, ms, version_stamp, files_dir;
                fields >> status >> ms >> version_stamp >> files_dir;
                if ((status == "ok" || status == "cached") &&
                    !files_dir.empty()) {
                  data_dir = files_dir;
                  on_log(status == "ok"
                             ? "编译载荷已解包（" + ms + " ms，" +
                                   version_stamp + "）"
                             : "编译载荷已就绪（" + version_stamp + "）");
                } else if (!payload.empty()) {
                  on_log("编译载荷解包失败：" + payload);
                }
              }
              auto service = std::make_shared<core::CompilerService>(
                  core::CompilerPayload{native_lib_dir, data_dir,
                                        data_dir + "/keys"});
              model->compiler_service = service;
              on_log("任务: " + build_task_context.project_name +
                     " ==> 编译打包");
              return service->Compile(
                  request, on_log,
                  [stage_channel, build_task_context](
                      const std::string& anchor,
                      const std::string& context_json) {
                    return AwaitBuildStageDecision(
                        stage_channel, build_task_context.cancel,
                        anchor, context_json);
                  });
              });
          {
            std::lock_guard<std::mutex> lock(stage_channel->mutex);
            stage_channel->done = true;
          }
          stage_channel->cv.notify_all();
        }
        // after_package 插件任务在产物生成后、安装/预览/执行
        // 前；失败点名停链，产物不落地安装。
        if (result.ok &&
            !build_task_plan->At("after_package").empty()) {
          const std::string failure = co_await RunBuildTaskAnchor(
              *build_task_plan, build_task_plan->At("after_package"),
              build_task_context, on_log);
          if (!failure.empty()) {
            result.ok = false;
            result.log += failure;
          }
        }
        flush();
        guard.finished = true;
        model->building = false;
        model->last_build_ok = result.ok ? 1 : 0;
        model->last_build_ms = result.elapsed_ms;
        // Diagnostics are NOT appended again as plain text: the
        // compiler lines already in compile_log parse into
        // structured events with clickable locations (P1), and
        // the summary row counts errors/warnings. result.
        // diagnostics stays for the probe count below.
        ProbeLog("build_done ok=" + std::string(result.ok ? "1" : "0") +
                 " ms=" + std::to_string(result.elapsed_ms) +
                 " pkg=" + result.package_name +
                 " diag=" + std::to_string(result.diagnostics.size()));
        // Dedicated lines first: the HUI --hui log line sits near
        // the log head, and a long build_log_tail message floods
        // logd so later probes get dropped (huifix1224).
        ProbeLog("build_log_len=" +
                 std::to_string(result.log.size()));
        if (result.log.find("HuxerUI基本库已引用，构建 --hui") !=
            std::string::npos) {
          ProbeLog("hui_build_flag=1");
        }
        if (result.log.find("HuxerUI基本库引用状态") !=
            std::string::npos) {
          ProbeLog("hui_ref_state_seen=1");
        }
        {
          const size_t pos = result.log.find("工程引用清单");
          if (pos != std::string::npos) {
            ProbeLog("hui_refs " +
                     result.log.substr(pos, 300));
          }
        }
        ProbeLog("build_log_tail " +
                 result.log.substr(result.log.size() > 600
                                       ? result.log.size() - 600
                                       : 0));
        for (const auto& d : result.diagnostics) {
          ProbeLog("diag file=" + d.file +
                   " line=" + std::to_string(d.line) +
                   " col=" + std::to_string(d.column) +
                   " msg=" + d.message.substr(0, 120));
        }
        if (result.ok && action == "build_install" &&
            !result.apk_path.empty()) {
          // Debug-log session keep-alive (minimal app.cpp touch):
          // debug build success starts the host foreground
          // service before install so log broadcasts keep
          // arriving while the debug app is in front; a release
          // build ends any running session (and its token).
          if (result.debug_log_injected) {
            const std::string keepalive = CallInstallService(
                "startDebugLogKeepAlive",
                {result.package_name, ""});
            model->compile_log +=
                keepalive == "ok"
                    ? "调试日志保活已启动（通知可停止）\n"
                    : "调试日志保活启动失败：" + keepalive +
                          "（日志可能丢失）\n";
            ProbeLog("debug_log_keepalive start=" + keepalive);
          } else {
            const std::string keepalive = CallInstallService(
                "stopDebugLogKeepAlive", {"", ""});
            ProbeLog("debug_log_keepalive stop=" + keepalive);
          }
          model->compile_log += "正在触发安装…\n";
          bump();
          const std::string install = CallInstallService(
              "installApk", {result.apk_path, result.package_name});
          if (install == "ok") {
            model->compile_log +=
                "已提交系统安装，确认后自动启动 " + result.package_name +
                "\n";
          } else if (install == "need_grant") {
            model->compile_log +=
                "需要先授权「安装未知应用」，授权后返回自动继续安装\n";
          } else {
            model->compile_log += "安装触发失败：" + install + "\n";
          }
          ProbeLog("install_trigger result=" + install +
                   " pkg=" + result.package_name);
        } else if (result.ok && action == "build_preview") {
          model->compile_log +=
              "网页已产出：" + result.output_path + "\n正在预览…\n";
          // WebView denies file:// on device (ERR_ACCESS_DENIED
          // for /sdcard and the private-dir copy alike), so the
          // preview loads the product HTML directly via LoadHtml;
          // the product stays in build/index.html.
          {
            std::ifstream in(result.output_path, std::ios::binary);
            std::ostringstream body;
            body << in.rdbuf();
            model->browser_html = body.str();
            ++model->browser_html_seq;
          }
          model->browser_url = "about:blank";
          model->docs_return_page = Page::Editor;
          model->page = Page::Docs;
          model->show_log_sheet = false;
          bump();
        } else if (result.ok) {
          // /sdcard is noexec: the terminal-runnable copy is the
          // private-dir staging (compiler.cpp), not the project
          // build dir output.
          model->compile_log +=
              result.runnable_path.empty()
                  ? "ELF 已产出：" + result.output_path +
                        "（警告：未拷入私有目录，/sdcard noexec，"
                        "终端无法直接运行，见上方日志）\n"
                  : "ELF 已产出：" + result.output_path + "\n";
          // 调试构建运行 (build_terminal): execute straight in the
          // terminal page once the build lands; 构建二进制文件
          // (build_only) stops at the product.
          if (action == "build_terminal" &&
              !result.runnable_path.empty()) {
            // Short echoed line: runelf (shellrc helper) resolves
            // ~/linux-bin/<name>, runs via linker64 and echoes a
            // newline after the program output so the prompt
            // starts on its own line.
            const std::string elf_name =
                result.runnable_path.substr(
                    result.runnable_path.find_last_of('/') + 1);
            const std::string command =
                "runelf " + ShellQuote(elf_name);
            model->compile_log += "正在底部面板终端执行…\n";
            terminal::QueueTerminalCommandInNewSession(command);
            model->log_tab_id = "tiehuxer.builtin/terminal";
            model->show_log_sheet = true;
            ProbeLog("run_config terminal_exec " + command);
          }
        }
        bump();
      });
    };
    auto top_button = [&](ImageResource icon, const std::string& label,
                          auto on_click) {
      return TapOrigIcon(icon, label, std::move(on_click), 26.0F, p.text,
                         41.9F, 49.9F);
    };

    std::vector<View> children;
    if (m.selection_mode) {
      // Original selection bar, measured from user frame
      // 1000568119 (411dp wide): bar 54.9 tall + 2dp red rule;
      // arrow ink x22-39 (56 slot, centered), title ink x80-166
      // (20sp bold), action ink centers 210/267/325/382 (57.5
      // slots, 14sp bold, glyph h~14.6dp), all on one baseline.
      // Inner texts must sit in centered Rows: a bare Text with a
      // Frame height draws at the frame top, which staggered the
      // title low and the actions high (frame 1000568420).
      auto sel_button = [&](const std::string& label, auto on_click) {
        return Row{Text(label).Style(Style(14.0F, p.text, true))}
            .With(Frame{.width = 57.5F, .height = 54.9F},
                  CrossAlign(CrossAxisAlignment::Center),
                  MainAlign(MainAxisAlignment::Center),
                  Semantics{.label = label})
            .OnClick(std::move(on_click));
      };
      children.push_back(Column{
          Row{
              TapOrigIcon(app::images::ic_arrow_left, "退出选择",
                          [model, bump, editor_controller] {
                            if (const auto pos =
                                    editor_controller.GetCursorPosition()) {
                              editor_controller.SetCursorPosition(*pos);
                            }
                            model->selection_mode = false;
                            bump();
                          },
                          24.0F, p.text, 56.0F, 54.9F),
              Row{Text("选择文字").Style(Style(20.0F, p.text, true))}
                  .With(Frame{.height = 54.9F},
                        Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 22.0F}),
                        CrossAlign(CrossAxisAlignment::Center)),
              Spacer(),
              sel_button("全选", [editor_controller] {
                editor_controller.SelectAll();
              }),
              sel_button("剪切", [editor_controller] {
                editor_controller.CutToClipboard();
              }),
              sel_button("复制", [editor_controller] {
                editor_controller.CopyToClipboard();
              }),
              sel_button("粘贴", [editor_controller] {
                editor_controller.PasteFromClipboard();
              }),
          }
              .With(Frame{.height = 54.9F},
                    CrossAlign(CrossAxisAlignment::Center),
                    Background{p.surface}),
          Row{}.With(Frame{.height = 2.0F}, Background{p.primary}),
      }
                             .With(CrossAlign(CrossAxisAlignment::Stretch)));
    } else {
    children.push_back(
        Row{
            top_button(app::images::ic_domain_menu, "文件树", [model, bump] {
              model->drawer_open = !model->drawer_open;
              if (model->drawer_open &&
                  !model->current_project.path.empty()) {
                // External changes show on open (2026-12-21).
                model->file_tree = Store(*model).ListFiles(
                    model->current_project.path);
                ProbeLog("tree_refresh drawer_open");
              }
              bump();
            }),
            Row{Spacer(),
                Text(CurrentRunConfigTitle(m))
                    .Style(Style(14.0F, p.text)),
                OrigIcon(app::images::ic_arrow_down, 14.0F, p.text_secondary),
                Spacer()}
                .With(Spacing(4.0F), Grow(), Frame{.height = 49.9F},
                      CrossAlign(CrossAxisAlignment::Center),
                      Semantics{.label = "运行配置"})
                .OnClick([model, bump] {
                  model->sheet = "runconfig";
                  bump();
                }),
            top_button(app::images::ic_domain_run, "运行", run_compile),
            Row{}.With(Frame{.width = 4.2F}),
            top_button(app::images::ic_edit_operation_undo, "撤销",
                       [editor_controller] { editor_controller.Undo(); }),
            Row{}.With(Frame{.width = 4.2F}),
            top_button(app::images::ic_domain_edit, "编辑", [model, bump] {
              model->editor_menu =
                  model->editor_menu == "edit" ? "" : "edit";
              bump();
            }),
            Row{}.With(Frame{.width = 4.2F}),
            top_button(app::images::ic_domain_dots, "更多", [model, bump] {
              model->editor_menu =
                  model->editor_menu == "dots" ? "" : "dots";
              bump();
            }),
        }
            .With(Frame{.height = 49.9F},
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface}));
    // Equal-height placeholder (user 2026-12-20): selection bar is
    // 54.9 + 2 rule = 56.9 vs top bar 49.9; reserve the 7dp
    // difference here so entering selection mode does not push
    // the tab bar/editor down.
    children.push_back(Row{}.With(Frame{.height = 7.0F},
                                  Background{p.surface}));
    }
    if (m.building) {
      // Run-area progress state (SD-39 form not captured): 2dp
      // primary bar under the top bar while building (UI-045).
      children.push_back(Row{}.With(Frame{.height = 2.0F},
                                    Background{p.primary}));
    }
    // Tab bar: 1px line + 40dp tabs, each 120 wide, title left +
    // close 24, 2dp primary indicator on the selected tab.
    {
      std::vector<View> tab_views;
      for (std::size_t i = 0; i < m.tabs.tabs().size(); ++i) {
        const core::EditorTab tab = m.tabs.tabs()[i];
        const bool selected = i == m.tabs.active_index();
        tab_views.push_back(
            Column{
                Row{
                    Row{Spacer(),
                        Text(tab.name + (tab.dirty ? " *" : ""))
                            .Style(Style(14.0F, p.text_secondary)),
                        Spacer()}
                        .With(Grow(),
                              Padding(EdgeInsets{0.0F, 2.0F, 0.0F, 2.0F}),
                              CrossAlign(CrossAxisAlignment::Center)),
                    TapOrigIcon(app::images::ic_tab_close, "关闭标签",
                                [model, bump, i] {
                                  if (model->tabs.Close(i) ==
                                      core::CloseTabResult::NeedsSavePrompt) {
                                    model->pending_close =
                                        static_cast<int>(i);
                                  }
                                  bump();
                                },
                                16.0F, p.text_secondary, 24.0F, 24.0F)
                        .With(Padding(EdgeInsets{0.0F, 5.0F, 0.0F, 0.0F})),
                }
                    .With(Frame{.height = 38.0F},
                          CrossAlign(CrossAxisAlignment::Center),
                          Semantics{.label = tab.name})
                    .OnClick([model, bump, i] {
                      model->tabs.Activate(i);
                      bump();
                    })
                    .With(LongPressGesture{})
                    .On<LongPressEvents::Started>(
                        [model, bump, i](const LongPressEvent& e) {
                          model->tab_menu_index = static_cast<int>(i);
                          model->tab_menu_x = e.window_position.x;
                          bump();
                        }),
                Row{}.With(Frame{.height = 2.0F},
                           Background{selected ? p.primary
                                               : Color::Transparent()}),
            }
                .With(Frame{.width = 120.0F},
                      CrossAlign(CrossAxisAlignment::Stretch),
                      Background{selected ? p.background : Color::Transparent()})
                .Key(tab.path));
      }
      children.push_back(
          Column{
              Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
              ScrollView(Row(std::move(tab_views)))
                  .ScrollAxis(Axis::Horizontal)
                  .With(Frame{.height = 40.0F}, Background{p.surface}),
          }
              .With(CrossAlign(CrossAxisAlignment::Stretch)));
    }

    // Editor body or empty state.
    View editor_body =
        has_active
            ? View(ce::CodeEditor(editor_controller, options)
                       .On<ce::EditorEvents::SelectionChanged>(
                           [model, bump](
                               const ce::SelectionChangedEvent& e) {
                             if (model->selection_mode !=
                                 e.has_selection) {
                               model->selection_mode = e.has_selection;
                               bump();
                             }
                           })
                       .On<ce::EditorEvents::ScrollChanged>(
                           [model, tasks, editor_controller](
                               const ce::ScrollChangedEvent& e) {
                             const double prev_x = model->editor_scroll_x;
                             const double prev_y = model->editor_scroll_y;
                             model->editor_scroll_x = e.scroll_x;
                             model->editor_scroll_y = e.scroll_y;
                             const std::uint64_t generation =
                                 ++model->editor_scroll_generation;
                             // Workaround (HUXERUI-ISSUES.md): on
                             // release, the settled decoration batch
                             // makes Lib-CodeEditor clamp scroll_x
                             // against a max-line-width recomputed
                             // from an emptied layout cache (= 0), so
                             // a held horizontal scroll snaps to 0 in
                             // a single event. A genuine user scroll
                             // arrives as many small deltas (drag /
                             // fling ticks), never one >80-unit jump
                             // landing exactly on 0. Detect that
                             // signature and restore the offset once
                             // the next frame has relaid out the
                             // visible lines (restoring immediately
                             // would clamp to 0 again); retry briefly
                             // in case that frame is late, and abandon
                             // if any newer scroll event arrives.
                             if (prev_x - e.scroll_x <= 80.0 ||
                                 e.scroll_x > 0.5) {
                               return;
                             }
                             ProbeLog("hscroll_snap x=" +
                                      std::to_string(prev_x));
                             tasks.Launch(
                                 [model, editor_controller, generation,
                                  prev_x, prev_y]() -> Task<void> {
                                   for (int attempt = 0; attempt < 4;
                                        ++attempt) {
                                     co_await Delay(
                                         std::chrono::milliseconds(50));
                                     if (model->editor_scroll_generation !=
                                             generation ||
                                         model->page != Page::Editor) {
                                       co_return;
                                     }
                                     const auto metrics =
                                         editor_controller
                                             .GetScrollMetrics();
                                     if (!metrics ||
                                         metrics->scroll_x > 0.5) {
                                       co_return;
                                     }
                                     editor_controller.SetScroll(prev_x,
                                                                 prev_y);
                                     const auto after =
                                         editor_controller
                                             .GetScrollMetrics();
                                     if (after &&
                                         after->scroll_x > 0.5) {
                                       ProbeLog("hscroll_restore x=" +
                                                std::to_string(
                                                    after->scroll_x));
                                       co_return;
                                     }
                                   }
                                 });
                           })
                       .On<ce::EditorEvents::LongPressed>(
                           [model, bump](const ce::LongPressEvent& e) {
                             model->editor_long_menu = true;
                             model->editor_menu_x =
                                 e.location_in_editor.x;
                             model->editor_menu_y =
                                 e.location_in_editor.y;
                             {
                               const auto metrics =
                                   model->editor_controller
                                       .GetScrollMetrics();
                               const double scroll_y =
                                   metrics ? metrics->scroll_y : 0.0;
                               const double scroll_x =
                                   metrics ? metrics->scroll_x : 0.0;
                               const float font =
                                   model->settings.editor_font_size;
                               const double line_h =
                                   font * 1.35 *
                                   model->settings.editor_line_spacing;
                               // cursor_position is the caret after the
                               // gesture (CE result.cursor_after); the
                               // location->line estimate drifted by
                               // several lines on device (nav_press
                               // line=12 for a line-7 press), so trust
                               // the caret, estimate only as fallback
                               // when it sits at document end (0,0 doc).
                               model->editor_press_line =
                                   static_cast<int>(
                                       e.cursor_position.line);
                               model->editor_press_col =
                                   static_cast<int>(
                                       e.cursor_position.column);
                               (void)scroll_y; (void)scroll_x;
                               (void)line_h;
                               ProbeLog(
                                   "nav_press line=" +
                                   std::to_string(
                                       model->editor_press_line) +
                                   " col=" +
                                   std::to_string(
                                       model->editor_press_col));
                               // Long press with no selection selects
                               // the word under the press (original
                               // form): the gesture itself collapses
                               // any prior selection to the caret, so
                               // without this the menu always rendered
                               // with has_selection=false and
                               // when.requires_selection plugin items
                               // (domain.menu.editor.code) never
                               // appeared (2026-12-21 device FAIL).
                               // An existing selection (double-tap /
                               // shift-select that survived) is kept.
                               if (model->editor_controller
                                       .GetSelectedText()
                                       .empty()) {
                                 const std::string path =
                                     ActivePath(*model);
                                 const auto doc =
                                     model->documents.find(path);
                                 if (doc != model->documents.end()) {
                                   const std::string line_text =
                                       doc->second.GetLineText(
                                           e.cursor_position.line);
                                   std::size_t sel_begin = 0;
                                   std::size_t sel_end = 0;
                                   std::string word;
                                   if (core::WordRangeAtUtf16(
                                           line_text,
                                           e.cursor_position.column,
                                           &sel_begin, &sel_end,
                                           &word)) {
                                     model->editor_controller
                                         .SetSelection(
                                             {{e.cursor_position.line,
                                               sel_begin},
                                              {e.cursor_position.line,
                                               sel_end}});
                                     ProbeLog(
                                         "editor_press_select word=" +
                                         word);
                                   }
                                 }
                               }
                             }
                             bump();
                           })
                       .On<ce::EditorEvents::TextChanged>(
                           [model, bump](const ce::TextChangedEvent&) {
                             const std::string path = ActivePath(*model);
                             const core::EditorTab* tab = model->tabs.active();
                             if (tab && !tab->dirty) {
                               model->tabs.SetDirty(path, true);
                               bump();
                             }
                           })
                       .With(Grow())
                       .Key("code-editor"))
            : View(Column{
                     OrigIcon(app::images::ic_content_no_file, 300.0F),
                     Text("当前没有打开任何东西")
                         .Style(Style(14.0F, p.muted))
                         .With(Padding(EdgeInsets{-50.0F, 0.0F, 0.0F, 0.0F})),
                   }
                       .With(Padding(EdgeInsets{50.0F, 0.0F, 0.0F, 0.0F}),
                             CrossAlign(CrossAxisAlignment::Center),
                             Background{p.background}));

    std::vector<View> body_layers;
    body_layers.push_back(std::move(editor_body));

    // Find/replace bar overlaying the editor top
    // (widget_finding_operation_bar): two 36 rows, borderless inputs,
    // four 32x32 icon buttons, 替换/全部 54 wide.
    if (m.show_find) {
      auto do_search = [model, editor_controller, find_value] {
        ce::SearchRequest request;
        request.pattern = find_value->text;
        request.options.case_sensitive = !model->find_ignore_case;
        request.options.use_regex = model->find_regex;
        editor_controller.Search(request);
      };
      auto find_icon = [&](ImageResource icon, const std::string& label,
                           bool active, auto on_click) {
        return TapOrigIcon(icon, label, std::move(on_click), 16.0F,
                           active ? p.primary : p.text, 32.0F, 32.0F)
            .With(Background{active ? p.light_red_bright
                                    : Color::Transparent()},
                  CornerRadius(4.0F));
      };
      body_layers.push_back(Column{
          Column{
              Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
              Row{
                  TextField(find_value)
                      .Placeholder("搜索")
                      .Variant(TextFieldVariant::Standard)
                      .OnChanged([find_value](const TextEditingValue& value) {
                        find_value = value;
                      })
                      .With(Grow(), Frame{.height = 36.0F}),
                  Row{}.With(Frame{.width = 1.0F, .height = 36.0F},
                             Background{p.divider}),
                  find_icon(app::images::ic_ignore_case, "忽略大小写",
                            m.find_ignore_case, [model, bump, do_search] {
                              model->find_ignore_case =
                                  !model->find_ignore_case;
                              do_search();
                              bump();
                            }),
                  find_icon(app::images::ic_regex, "正则表达式", m.find_regex,
                            [model, bump, do_search] {
                              model->find_regex = !model->find_regex;
                              do_search();
                              bump();
                            }),
                  find_icon(app::images::ic_find_prev, "上一个", false,
                            [editor_controller, do_search] {
                              do_search();
                              editor_controller.FindPreviousSearchMatch();
                            }),
                  find_icon(app::images::ic_find_next, "下一个", false,
                            [editor_controller, do_search] {
                              do_search();
                              editor_controller.FindNextSearchMatch();
                            }),
              }
                  .With(Frame{.height = 36.0F},
                        Padding(EdgeInsets{0.0F, 2.0F, 0.0F, 4.0F}),
                        CrossAlign(CrossAxisAlignment::Center)),
              Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
              Row{
                  TextField(replace_value)
                      .Placeholder("替换")
                      .Variant(TextFieldVariant::Standard)
                      .OnChanged(
                          [replace_value](const TextEditingValue& value) {
                            replace_value = value;
                          })
                      .With(Grow(), Frame{.height = 36.0F}),
                  Row{}.With(Frame{.width = 1.0F, .height = 36.0F},
                             Background{p.divider}),
                  Text("替换")
                      .Style(Style(13.0F, p.text))
                      .With(Frame{.width = 54.0F, .height = 36.0F},
                            CrossAlign(CrossAxisAlignment::Center),
                            MainAlign(MainAxisAlignment::Center),
                            Semantics{.label = "替换"})
                      .OnClick([editor_controller, replace_value] {
                        editor_controller.ReplaceCurrentSearchMatch(
                            replace_value->text);
                      }),
                  Text("全部")
                      .Style(Style(13.0F, p.text))
                      .With(Frame{.width = 54.0F, .height = 36.0F},
                            CrossAlign(CrossAxisAlignment::Center),
                            MainAlign(MainAxisAlignment::Center),
                            Semantics{.label = "全部替换"})
                      .OnClick([editor_controller, replace_value] {
                        editor_controller.ReplaceAllSearchMatches(
                            replace_value->text);
                      }),
              }
                  .With(Frame{.height = 36.0F},
                        Padding(EdgeInsets{0.0F, 2.0F, 0.0F, 4.0F}),
                        CrossAlign(CrossAxisAlignment::Center)),
              Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
          }
              .With(CrossAlign(CrossAxisAlignment::Stretch),
                    Background{p.surface}),
          Spacer(),
      }
                                .With(CrossAlign(CrossAxisAlignment::Stretch)));
    }

    // Symbol bar overlaying the editor bottom (QiOperatorInputBar):
    // 1px line + 36.9 flat bar. First key is the Tab key (icon,
    // inserts a tab), then ( ) . , = " : [ ] @ + … (tail not
    // measured; common symbols appended, see P1-CALIBRATION).
    // Cells 32 wide, every glyph centered in its cell (user
    // 2026-12-20: the old text arrow sat off-center and the
    // spacing was too wide).
    if (m.settings.symbol_bar) {
      static const char* kSymbols[] = {
          "(", ")", ".", ",", "=", "\"", ":", "[", "]", "@", "+",
          "-", "*", "/", "<", ">", "!", "?", ";", "{", "}", "_", "#",
          "[[", "]]", "//",
      };
      std::vector<View> buttons;
      buttons.push_back(
          Row{OrigIcon(app::images::ic_symbol_tab, 20.0F, p.text)}
              .With(Frame{.width = 36.0F, .height = 36.9F},
                    CrossAlign(CrossAxisAlignment::Center),
                    MainAlign(MainAxisAlignment::Center),
                    Semantics{.label = "Tab"})
              .OnClick([editor_controller] {
                editor_controller.InsertText("\t");
              })
              .Key("tab"));
      for (const char* symbol : kSymbols) {
        const std::string text = symbol;
        buttons.push_back(
            Row{Text(text).Style(Style(16.0F, p.text))}
                .With(Frame{.width = 32.0F, .height = 36.9F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center),
                      Semantics{.label = text})
                .OnClick([editor_controller, text] {
                  editor_controller.InsertText(text);
                })
                .Key(text));
      }
      // Completion entry kept at the bar end (own addition).
      buttons.push_back(
          Text("补全")
              .Style(Style(13.0F, p.primary))
              .With(Frame{.width = 44.0F, .height = 36.9F},
                    CrossAlign(CrossAxisAlignment::Center),
                    MainAlign(MainAxisAlignment::Center),
                    Semantics{.label = "补全"})
              .OnClick([editor_controller] {
                editor_controller.TriggerCompletion();
              }));
      body_layers.push_back(Column{
          Spacer(),
          Column{
              Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
              ScrollView(Row(std::move(buttons)))
                  .ScrollAxis(Axis::Horizontal)
                  .With(Frame{.height = 36.9F}, Background{p.surface}),
          }
              .With(CrossAlign(CrossAxisAlignment::Stretch),
                    // Official 0.8.0: symbol taps must not steal
                    // editor focus / dismiss the IME.
                    PreventFocusChange{}),
      }
                                .With(CrossAlign(CrossAxisAlignment::Stretch)));
    }

    // Log panel (original draggable sheet): drag the title bar to
    // resize/expand, drag down to collapse; bottom tabs
    // 构建/日志/终端 evenly split, selected red; broom clears.

    // Editor long-press menu (original floating card, 8 items with
    // icons). Unimplemented actions say so; 设计布局 is the P4 entry,
    // 在终端运行 routes to the terminal callback.
    if (m.editor_long_menu) {
      auto close_long = [model, bump] {
        model->editor_long_menu = false;
        bump();
      };
      auto not_open = [model, bump, close_long](const std::string& what) {
        return [model, bump, close_long, what] {
          model->notification = what + "暂未接入";
          close_long();
          bump();
        };
      };
      auto item = [&](ImageResource icon, const std::string& label,
                      auto on_click) {
        return Row{Row{OrigIcon(icon, 22.0F, p.text)}
                       .With(Frame{.width = 40.0F, .height = 42.0F},
                             CrossAlign(CrossAxisAlignment::Center),
                             MainAlign(MainAxisAlignment::Center)),
                   Text(label).Style(Style(15.0F, p.text)).With(Grow())}
            .With(Frame{.height = 42.0F},
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = label})
            .OnClick(std::move(on_click))
            .Key(label);
      };
      std::vector<View> rows;
      // Item set/order per original strings (SD-50), minus
      // 转到实现 (user 2026-12-20: same as 转到定义, keep one):
      // 转到定义/查找符号/代码重构/查找引用/重命名/代码生成,
      // then our 设计布局/添加事件 entries.
      auto nav_goto = [model, bump, close_long, tasks, version] {
        close_long();
        const NavWord w = CurrentNavWord(*model);
        ProbeLog("nav_goto word=" + w.word + " recv=" + w.receiver +
                 " line=" + std::to_string(w.line) +
                 " type=" + (w.type_position ? "1" : "0") +
                 " scope=" + std::to_string(w.scope_line));
        if (w.word.empty()) {
          model->notification = "光标处没有符号";
          bump();
          return;
        }
        const auto defs = core::ProjectNavDefs(
            model->current_project.path, NavOverrides(*model));
        const core::NavDef def = core::ResolveNavDef(
            defs, w.word, w.receiver, w.enclosing, w.file,
            w.type_position, w.scope_line);
        if (def.name.empty()) {
          model->notification = "未找到定义：" + w.word;
          bump();
          return;
        }
        NavJump(model, tasks, version, def.file, def.line, def.col,
                def.name);
      };
      rows.push_back(item(app::images::ic_editor_action_gotodef, "转到定义",
                          nav_goto));
      rows.push_back(item(
          app::images::ic_editor_action_symbol, "查找符号",
          [model, bump, close_long] {
            close_long();
            model->nav_defs = core::ProjectNavDefs(
                model->current_project.path, NavOverrides(*model));
            model->nav_sheet = "symbols";
            bump();
          }));
      rows.push_back(item(
          app::images::ic_editor_action_source, "代码重构",
          [model, bump, close_long] {
            close_long();
            if (core::IsTieLibPath(model->current_project.path,
                                   ActivePath(*model))) {
              model->notification = "绳包只读，不能重构";
            } else {
              model->nav_sheet = "refactor";
            }
            bump();
          }));
      rows.push_back(item(
          app::images::ic_editor_action_reference, "查找引用",
          [model, bump, close_long] {
            close_long();
            const NavWord w = CurrentNavWord(*model);
            if (w.word.empty()) {
              model->notification = "光标处没有符号";
              bump();
              return;
            }
            model->nav_word = w.word;
            model->nav_refs = core::ProjectNavRefs(
                model->current_project.path, w.word,
                NavOverrides(*model));
            model->nav_sheet = "refs";
            ProbeLog("nav_refs word=" + w.word + " count=" +
                     std::to_string(model->nav_refs.size()));
            bump();
          }));
      rows.push_back(item(
          app::images::ic_editor_action_rename, "重命名",
          [model, bump, close_long, rename_value] {
            close_long();
            const NavWord w = CurrentNavWord(*model);
            if (w.word.empty()) {
              model->notification = "光标处没有符号";
              bump();
              return;
            }
            const auto defs = core::ProjectNavDefs(
                model->current_project.path, NavOverrides(*model));
            const core::NavDef def = core::ResolveNavDef(
                defs, w.word, w.receiver, w.enclosing, w.file,
                w.type_position, w.scope_line);
            if (!def.name.empty() && def.rope) {
              model->notification = "绳包只读，不能重命名：" + w.word;
              bump();
              return;
            }
            model->nav_word = w.word;
            rename_value = TextEditingValue::FromText(w.word);
            model->nav_sheet = "rename";
            bump();
          }));
      rows.push_back(item(app::images::ic_editor_action_source, "代码生成",
                          not_open("代码生成")));
      rows.push_back(item(app::images::ic_menu_tiecode_layout_design,
                          "设计布局", [model, bump, close_long] {
                            // 设计器 entry (P4b): active .t file.
                            close_long();
                            OpenDesignerForActiveFile(*model);
                            bump();
                          }));
      rows.push_back(item(app::images::ic_menu_tiecode_event_add,
                          "添加事件/方法", [model, bump, close_long] {
                            // 设计器事件区 (P4c): same stub generator
                            // as the designer 事件 list.
                            close_long();
                            OpenDesignerForEvents(*model);
                            bump();
                          }));
      // Plugin long-press items (domain.menu.editor.code, audit
      // #10): registry query with when context (project type /
      // file extension / selection); builtin entries are already
      // rendered above with their own icons, so only plugin items
      // append here, in registry order.
      float editor_menu_w = 156.0F;  // calibrated builtin card width
      {
        plugin::UiQueryContext query;
        query.project_type = m.current_project.path.empty()
                                 ? ""
                                 : CurrentProjectType(m);
        const std::string active = ActivePath(m);
        const std::size_t dot = active.find_last_of('.');
        if (dot != std::string::npos) {
          query.file_extension = active.substr(dot);
        }
        query.has_selection =
            !m.editor_controller.GetSelectedText().empty();
        for (const plugin::UiContribution& entry :
             plugin::QueryUiContributions(
                 m.ui_registry, plugin::UiPlacement::EditorContext,
                 query)) {
          if (entry.builtin) continue;
          const std::string label = entry.decl.title;
          editor_menu_w = std::max(
              editor_menu_w,
              std::min(252.0F, 40.0F + MenuLabelWidth(label) + 12.0F));
          rows.push_back(
              Row{Row{OrigIcon(app::images::ic_editor_action_source,
                               22.0F, p.text)}
                      .With(Frame{.width = 40.0F, .height = 42.0F},
                            CrossAlign(CrossAxisAlignment::Center),
                            MainAlign(MainAxisAlignment::Center)),
                  Text(label).Style(Style(15.0F, p.text)).With(Grow())}
                  .With(Frame{.height = 42.0F},
                        CrossAlign(CrossAxisAlignment::Center),
                        Semantics{.label = label})
                  .OnClick([model, bump, close_long, entry] {
                    close_long();
                    RunScriptPluginAction(
                        model, entry.plugin_id, entry.class_name,
                        entry.decl.title,
                        CaptureMenuContext(*model, entry), bump);
                    ProbeLog("editor_context_menu id=" +
                             entry.QualifiedId());
                    bump();
                  })
                  .Key(entry.QualifiedId()));
        }
      }
      // 在终端运行 deleted (user 2026-12-20).
      // Anchor at the touch point (editor-body coordinates, this
      // overlay lives in the body stack): menu top at the touched
      // line, clamped so the whole card stays inside the body --
      // near the bottom it flips up instead of running off-screen
      // (user 2026-12-20: menu did not follow the touch row and
      // was cut off at the bottom).
      const float win_w = m.window_w > 0.0F ? m.window_w : 411.4F;
      const float win_h = m.window_h > 0.0F ? m.window_h : 910.0F;
      const float menu_h = static_cast<float>(rows.size()) * 42.0F;
      // Body height estimate: window minus top bar+placeholder
      // (56.9), tab bar (41), symbol bar (36.9) and system bars.
      const float body_h = std::max(menu_h, win_h - 215.0F);
      const float menu_x =
          std::clamp(m.editor_menu_x, 4.0F, win_w - editor_menu_w - 4.0F);
      const float menu_y = std::clamp(
          m.editor_menu_y, 4.0F,
          std::max(4.0F, body_h - menu_h - 4.0F));
      body_layers.push_back(Stack{
          Row{}.With(Semantics{.label = "关闭菜单"}).OnClick(close_long),
          Column{
              Row{}.With(Frame{.height = menu_y}),
              Row{
                  Row{}.With(Frame{.width = menu_x}),
                  Column(std::move(rows))
                      .With(Frame{.width = editor_menu_w},
                            CrossAlign(CrossAxisAlignment::Stretch),
                            Background{p.surface}, CornerRadius(8.0F),
                            Shadow{.color = Color::Rgb(0, 0, 0, 0.25F),
                                   .offset = {0.0F, 2.0F},
                                   .blur_radius = 10.0F}),
              },
              Spacer(),
          }
              .With(CrossAlign(CrossAxisAlignment::Stretch)),
      }
                           .With(Align(HorizontalAlignment::Stretch,
                                       VerticalAlignment::Stretch)));
    }


    // Code-navigation sheets （引用/符号/重命名/重构）.
    if (!m.nav_sheet.empty()) {
      auto close_nav = [model, bump] {
        model->nav_sheet.clear();
        bump();
      };
      std::vector<View> rows;
      std::string title;
      if (m.nav_sheet == "refs" || m.nav_sheet == "symbols") {
        std::vector<View> list;
        if (m.nav_sheet == "refs") {
          title = "引用：" + m.nav_word + "（" +
                  std::to_string(m.nav_refs.size()) + "）";
          for (const core::NavRef& ref : m.nav_refs) {
            const std::string label =
                std::filesystem::path(ref.file).filename().string() +
                ":" + std::to_string(ref.line + 1) +
                (ref.is_def ? "（定义） " : " ") + ref.text;
            list.push_back(
                Row{Text(label).Style(Style(13.0F, p.text))}
                    .With(Frame{.height = 40.0F},
                          Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F}),
                          CrossAlign(CrossAxisAlignment::Center),
                          Semantics{.label = label})
                    .OnClick([model, tasks, version, ref,
                              word = m.nav_word] {
                      NavJump(model, tasks, version, ref.file, ref.line,
                              ref.col, word);
                    })
                    .Key(label + std::to_string(ref.line)));
          }
          if (list.empty())
            list.push_back(SheetRow(p, "无引用", close_nav));
        } else {
          title = "查找符号（" + std::to_string(m.nav_defs.size()) + "）";
          int shown = 0;
          for (const core::NavDef& def : m.nav_defs) {
            if (shown++ >= 200) break;
            const std::string label =
                def.kind + " " +
                (def.owner.empty() ? def.name
                                   : def.owner + "." + def.name) +
                (def.rope ? "（绳包）" : "") + "  " +
                std::filesystem::path(def.file).filename().string() +
                ":" + std::to_string(def.line + 1);
            list.push_back(
                Row{Text(label).Style(Style(13.0F, p.text))}
                    .With(Frame{.height = 40.0F},
                          Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F}),
                          CrossAlign(CrossAxisAlignment::Center),
                          Semantics{.label = label})
                    .OnClick([model, tasks, version, def] {
                      NavJump(model, tasks, version, def.file, def.line,
                              def.col, def.name);
                    })
                    .Key(label));
          }
        }
        rows.push_back(ScrollView(Column(std::move(list)))
                           .With(Frame{.height = 360.0F},
                                 CrossAlign(CrossAxisAlignment::Stretch)));
      } else if (m.nav_sheet == "refactor") {
        title = "代码重构";
        auto extract = [&](const std::string& label,
                           const std::string& mode,
                           const std::string& preset) {
          return SheetRow(p, label,
                          [model, bump, mode, preset, rename_value] {
                            if (model->editor_controller
                                    .GetSelectedText()
                                    .empty()) {
                              model->notification =
                                  "先选中要提取的代码";
                            } else {
                              rename_value =
                                  TextEditingValue::FromText(preset);
                              model->nav_sheet = mode;
                            }
                            bump();
                          });
        };
        rows.push_back(extract("提取变量", "extract_var", "新变量"));
        rows.push_back(extract("提取常量", "extract_const", "新常量"));
        rows.push_back(extract("提取方法", "extract_method", "新方法"));
        rows.push_back(SheetRow(p, "重命名符号", [model, bump,
                                                   rename_value] {
          const NavWord w = CurrentNavWord(*model);
          model->nav_word = w.word;
          rename_value = TextEditingValue::FromText(w.word);
          model->nav_sheet = w.word.empty() ? "" : "rename";
          if (w.word.empty()) model->notification = "光标处没有符号";
          bump();
        }));
      } else {
        // rename / extract_* : name input + 确定.
        const bool is_rename = m.nav_sheet == "rename";
        title = is_rename ? "重命名：" + m.nav_word
                : m.nav_sheet == "extract_var"    ? "提取变量"
                : m.nav_sheet == "extract_const"  ? "提取常量"
                                                  : "提取方法";
        rows.push_back(
            Column{TextField(rename_value)
                       .Label("新名称")
                       .Placeholder("新名称")
                       .Variant(TextFieldVariant::Outlined)
                       .OnChanged([rename_value](
                                      const TextEditingValue& value) {
                         rename_value = value;
                       })
                       .With(Frame{.height = 40.0F})}
                .With(Padding(EdgeInsets{5.0F, 15.0F, 15.0F, 15.0F}),
                      CrossAlign(CrossAxisAlignment::Stretch)));
        rows.push_back(PrimaryButton(
                           p, "确定", 50.0F,
                           [model, bump, rename_value] {
                             const std::string mode = model->nav_sheet;
                             const std::string name = rename_value->text;
                             std::string error;
                             if (!core::IsValidNavName(name, &error)) {
                               model->notification = error;
                               bump();
                               return;
                             }
                             if (mode == "rename") {
                               const auto results = core::ProjectRename(
                                   model->current_project.path,
                                   model->nav_word, name,
                                   NavOverrides(*model));
                               int total = 0;
                               for (const auto& r : results) {
                                 total += r.count;
                                 auto doc =
                                     model->documents.find(r.file);
                                 if (doc != model->documents.end()) {
                                   doc->second =
                                       ce::Document(r.new_text);
                                   model->tabs.SetDirty(r.file, true);
                                 } else {
                                   std::string write_error;
                                   Store(*model).WriteFile(
                                       r.file, r.new_text, &write_error);
                                 }
                               }
                               model->notification =
                                   "已重命名 " +
                                   std::to_string(total) + " 处";
                               ProbeLog("nav_rename old=" +
                                        model->nav_word + " new=" + name +
                                        " count=" +
                                        std::to_string(total));
                             } else {
                               auto& controller =
                                   model->editor_controller;
                               const auto sel = controller.GetSelection();
                               const std::string selected =
                                   controller.GetSelectedText();
                               const std::string path =
                                   ActivePath(*model);
                               auto doc = model->documents.find(path);
                               bool ok = false;
                               if (sel && doc != model->documents.end()) {
                                 if (mode == "extract_method") {
                                   const std::string first_line =
                                       doc->second.GetLineText(
                                           sel->start.line);
                                   std::size_t ind = 0;
                                   while (ind < first_line.size() &&
                                          (first_line[ind] == ' ' ||
                                           first_line[ind] == '\t'))
                                     ++ind;
                                   const std::string indent =
                                       first_line.substr(0, ind);
                                   const std::string block =
                                       core::ExtractMethodBlock(
                                           selected, name, "    ");
                                   // Insert before 结束 类 if present.
                                   const std::string text =
                                       doc->second.GetText();
                                   std::size_t insert_line =
                                       doc->second.GetLineCount();
                                   std::istringstream lines(text);
                                   std::string raw;
                                   std::size_t li = 0;
                                   while (std::getline(lines, raw)) {
                                     const std::size_t b =
                                         raw.find_first_not_of(" \t");
                                     if (b != std::string::npos &&
                                         raw.substr(b) == "结束 类")
                                       insert_line = li;
                                     ++li;
                                   }
                                   ok = controller.ApplyTextEdits({
                                       {*sel, indent + name + "()"},
                                       {{{insert_line, 0},
                                         {insert_line, 0}},
                                        block},
                                   });
                                 } else {
                                   const std::string line_text =
                                       doc->second.GetLineText(
                                           sel->start.line);
                                   std::string decl;
                                   if (core::ExtractVariableEdit(
                                           line_text, selected,
                                           mode == "extract_const", name,
                                           &decl)) {
                                     ok = controller.ApplyTextEdits({
                                         {*sel, name},
                                         {{{sel->start.line, 0},
                                           {sel->start.line, 0}},
                                          decl + "\n"},
                                     });
                                   }
                                 }
                               }
                               model->notification =
                                   ok ? "已提取：" + name
                                      : "提取失败（需选中单行表达式/代码块）";
                               ProbeLog("nav_extract mode=" + mode +
                                        " name=" + name + " ok=" +
                                        (ok ? "1" : "0"));
                             }
                             model->nav_sheet.clear();
                             bump();
                           })
                           .With(Padding(
                               EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F})));
      }
      body_layers.push_back(
          BottomSheetOverlay(p, title, std::move(rows), true, close_nav));
    }

    // Tab long-press menu: 关闭当前/关闭其他/关闭所有. Dirty tabs
    // keep the save prompt: bulk close closes clean tabs first and
    // stops at the first dirty one with its prompt.
    if (m.tab_menu_index >= 0 &&
        m.tab_menu_index < static_cast<int>(m.tabs.tabs().size())) {
      const int target = m.tab_menu_index;
      auto close_tab_menu = [model, bump] {
        model->tab_menu_index = -1;
        bump();
      };
      auto bulk_close = [model, bump, target](bool others_only) {
        model->tab_menu_index = -1;
        for (int i = static_cast<int>(model->tabs.tabs().size()) - 1;
             i >= 0; --i) {
          if (others_only && i == target) continue;
          if (model->tabs.Close(static_cast<std::size_t>(i)) ==
              core::CloseTabResult::NeedsSavePrompt) {
            model->pending_close = i;
            break;
          }
        }
        bump();
      };
      auto item = [&](const std::string& label, auto on_click) {
        return Row{Text(label).Style(Style(15.0F, p.text))}
            .With(Frame{.height = 42.0F},
                  Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = label})
            .OnClick(std::move(on_click))
            .Key(label);
      };
      std::vector<View> rows;
      rows.push_back(item("关闭当前", [model, bump, target] {
        model->tab_menu_index = -1;
        if (model->tabs.Close(static_cast<std::size_t>(target)) ==
            core::CloseTabResult::NeedsSavePrompt) {
          model->pending_close = target;
        }
        bump();
      }));
      rows.push_back(item("关闭其他", [bulk_close] { bulk_close(true); }));
      rows.push_back(item("关闭所有", [bulk_close] { bulk_close(false); }));
      const float menu_x = std::clamp(
          m.tab_menu_x, 4.0F,
          (m.window_w > 0.0F ? m.window_w : 411.4F) - 120.0F);
      body_layers.push_back(Stack{
          Row{}.With(Semantics{.label = "关闭菜单"}).OnClick(close_tab_menu),
          Column{
              Row{}.With(Frame{.height = 90.9F}),
              Row{
                  Row{}.With(Frame{.width = menu_x}),
                  Column(std::move(rows))
                      .With(Frame{.width = 112.0F},
                            CrossAlign(CrossAxisAlignment::Stretch),
                            Background{p.surface}, CornerRadius(8.0F),
                            Shadow{.color = Color::Rgb(0, 0, 0, 0.25F),
                                   .offset = {0.0F, 2.0F},
                                   .blur_radius = 10.0F}),
              },
              Spacer(),
          }
              .With(CrossAlign(CrossAxisAlignment::Stretch)),
      }
                           .With(Align(HorizontalAlignment::Stretch,
                                       VerticalAlignment::Stretch)));
    }

    if (m.show_log_sheet) {
      // Bottom-panel tabs from the registry (PLUGIN-INTERFACES §6):
      // builtin 构建/日志/终端 evenly split, selected red; plugin
      // tabs append by order. The builtin 终端 tab embeds
      // TerminalPanel in the panel (same sessions as the full
      // page); plugin tab content providers land at THP-P1 and
      // say so instead of rendering blank.
      plugin::UiQueryContext panel_context;
      panel_context.project_type =
          m.current_project.path.empty() ? "" : CurrentProjectType(m);
      const std::vector<plugin::UiContribution> panel_tabs =
          plugin::QueryUiContributions(
              m.ui_registry, plugin::UiPlacement::BottomPanelTab,
              panel_context);
      std::string panel_title = "日志";
      for (const plugin::UiContribution& tab : panel_tabs) {
        if (tab.QualifiedId() == m.log_tab_id) panel_title = tab.decl.title;
      }
      std::vector<View> tab_views;
      for (const plugin::UiContribution& tab : panel_tabs) {
        const std::string qualified_id = tab.QualifiedId();
        const std::string label = tab.decl.title;
        const bool selected = m.log_tab_id == qualified_id;
        tab_views.push_back(
            Row{Text(label).Style(
                    Style(15.0F, selected ? p.primary : p.text))}
                .With(Grow(), Frame{.height = 49.9F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center),
                      Semantics{.label = label + "页签"})
                .OnClick([model, bump, qualified_id] {
                  model->log_tab_id = qualified_id;
                  ProbeLog("log_tab=" + qualified_id);
                  bump();
                })
                .Key(qualified_id));
      }
      // Title-row actions are Row-wrapped so the glyph centres in
      // the 45dp row; a bare Text with Frame height 45 top-aligns
      // its glyph and sits visibly above the panel title (user
      // frame 2026-12-20).
      View title_bar =
          Row{Text(panel_title)
                  .Style(Style(16.0F, p.text, true))
                  .With(Grow()),
              m.building
                  ? View(Row{Text("取消构建")
                                 .Style(Style(13.0F, p.primary))}
                             .With(Frame{.width = 64.0F, .height = 45.0F},
                                   CrossAlign(CrossAxisAlignment::Center),
                                   MainAlign(MainAxisAlignment::Center),
                                   Semantics{.label = "取消构建"})
                             .OnClick([model, bump] {
                               if (model->compiler_service) {
                                 model->compiler_service->Cancel();
                               }
                               // SDK v7: cancelling the build Task
                               // retires the running build task's
                               // PluginKit exchange (interrupt);
                               // the build coroutine's guard
                               // resets the building state.
                               TaskHandle build_handle;
                               std::string task_plugin;
                               {
                                 std::lock_guard<std::mutex> lock(
                                     model->build_cancel->mutex);
                                 model->build_cancel->cancelled = true;
                                 build_handle =
                                     model->build_cancel->build_handle;
                                 task_plugin =
                                     model->build_cancel->running_plugin;
                               }
                               build_handle.Cancel();
                               ProbeLog("build_cancel task_plugin=" +
                                        task_plugin);
                               bump();
                             }))
                  : View(Row{}),
              m.log_tab_id == "tiehuxer.builtin/terminal"
                  ? View(Row{Text("＋")
                                 .Style(Style(20.0F, p.primary, true))}
                             .With(Frame{.width = 44.0F, .height = 45.0F},
                                   CrossAlign(CrossAxisAlignment::Center),
                                   MainAlign(MainAxisAlignment::Center),
                                   Semantics{.label = "新建终端"})
                             .OnClick([] {
                               terminal::NewTerminalSession();
                             }))
                  : (m.log_tab_id == "tiehuxer.builtin/build" ||
                     m.log_tab_id == "tiehuxer.builtin/log")
                  ? View(Row{Text("日志等级")
                                 .Style(Style(15.0F, p.text))}
                             .With(Frame{.width = 68.0F, .height = 45.0F},
                                   Padding(EdgeInsets{0.0F, 4.0F, 0.0F, 4.0F}),
                                   CrossAlign(CrossAxisAlignment::Center),
                                   MainAlign(MainAxisAlignment::Center),
                                   Semantics{.label = "日志等级"})
                             .OnClick([model, bump] {
                               model->sheet = "loglevel";
                               ProbeLog("log_level_sheet open level=" +
                                        std::to_string(
                                            model->settings
                                                .build_log_level));
                               bump();
                             }))
                  : View(Row{})}
              .With(Frame{.height = 45.0F},
                    Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 16.0F}),
                    CrossAlign(CrossAxisAlignment::Center),
                    Background{p.surface},
                    DragGesture{.axis = Axis::Vertical},
                    Semantics{.label = "拖动日志面板"})
              .On<DragEvents::Changed>(
                  [model, version](const DragEvent& event) {
                    model->log_panel_height = std::clamp(
                        model->log_panel_height - event.delta.y, 120.0F,
                        780.0F);
                    version.Update([](int& v) { ++v; });
                  })
              .On<DragEvents::Ended>([model, version](const DragEvent&) {
                if (model->log_panel_height < 170.0F) {
                  model->show_log_sheet = false;
                  model->log_panel_height = 300.0F;
                } else if (model->log_panel_height > 560.0F) {
                  model->log_panel_height = 780.0F;
                }
                ProbeLog("log_panel height=" +
                         std::to_string(
                             static_cast<int>(model->log_panel_height)) +
                         " open=" + (model->show_log_sheet ? "1" : "0"));
                version.Update([](int& v) { ++v; });
              })
              .On<DragEvents::Canceled>([model, version](const DragEvent&) {
                version.Update([](int& v) { ++v; });
              });
      // Structured log rendering (P1-P3): semantic colours from
      // the palette (dark/light), link clicks jump to the editor
      // location or open the URI in the docs browser.
      const build_log_page::LogPalette log_palette{
          p.text,
          p.text_secondary,
          p.primary,
          p.divider,
          p.dark ? Color::Rgb(255, 107, 107) : Color::Rgb(211, 47, 47),
          p.dark ? Color::Rgb(255, 183, 77) : Color::Rgb(230, 126, 0),
          p.dark ? Color::Rgb(129, 199, 132) : Color::Rgb(46, 125, 50),
          p.dark ? Color::Rgb(100, 181, 246) : Color::Rgb(25, 103, 210),
          p.dark ? Color::Rgb(38, 38, 38) : Color::Rgb(238, 238, 238)};
      auto on_log_link = [model, bump, tasks](std::string target) {
        core::LogLinkTarget decoded;
        if (!core::DecodeLogLink(target, &decoded)) return;
        if (!decoded.is_file) {
          model->browser_url = decoded.uri;
          model->docs_return_page = Page::Editor;
          model->page = Page::Docs;
          model->show_log_sheet = false;
          ProbeLog("log_link uri=" + decoded.uri);
          bump();
          return;
        }
        const std::string entry = core::TemplateEntryFile(
            model->current_project.template_id);
        const std::string path = core::ResolveLogFilePath(
            decoded.file, model->current_project.path, entry);
        if (path.empty()) {
          model->notification = "无法定位该错误位置（无工程入口）";
          bump();
          return;
        }
        const std::string name =
            std::filesystem::path(path).filename().string();
        OpenFile(*model, path, name);
        model->page = Page::Editor;
        model->show_log_sheet = false;
        const int line = std::max(decoded.line - 1, 0);
        const int column = std::max(decoded.column - 1, 0);
        const int end_line = decoded.end_line;
        const int end_column = decoded.end_column;
        ProbeLog("log_link_jump file=" + name +
                 " line=" + std::to_string(line + 1) +
                 " col=" + std::to_string(column + 1));
        bump();
        tasks.Launch([model, path, line, column, end_line,
                      end_column]() -> Task<void> {
          co_await Delay(std::chrono::milliseconds(350));
          auto it = model->documents.find(path);
          if (it == model->documents.end()) co_return;
          const std::string text = it->second.GetLineText(
              static_cast<std::size_t>(line));
          // Compiler column is a 1-based character index, not a
          // byte offset: Utf16ColOf(text, column-1) landed after
          // 结 for 13:4 on "结束 类" (user video 2026-12-20).
          const std::size_t start =
              core::CharColumnToUtf16Offset(text, column + 1);
          // End span (compiler endLine/endColumn) selects exactly
          // the diagnostic range; unknown end keeps selecting to
          // the line end so the landing spot stays visible.
          std::size_t sel_end_line = static_cast<std::size_t>(line);
          std::size_t sel_end = Utf16ColOf(text, text.size());
          if (end_line > 0 && end_column > 0 &&
              (end_line - 1 > line ||
               (end_line - 1 == line && end_column > column + 1))) {
            sel_end_line = static_cast<std::size_t>(end_line - 1);
            const std::string end_text = it->second.GetLineText(
                sel_end_line);
            sel_end = core::CharColumnToUtf16Offset(end_text,
                                                    end_column);
          }
          ProbeLog("log_link_land line=" +
                   std::to_string(line + 1) + " col=" +
                   std::to_string(column + 1) + " utf16=" +
                   std::to_string(start) + " endline=" +
                   std::to_string(sel_end_line + 1) + " endutf16=" +
                   std::to_string(sel_end));
          model->editor_controller.GotoPosition(
              {static_cast<std::size_t>(line), start});
          model->editor_controller.SetSelection(
              {{static_cast<std::size_t>(line), start},
               {sel_end_line, sel_end}});
        });
      };
      auto on_log_message = [model, bump](std::string msg) {
        model->notification = std::move(msg);
        bump();
      };
      // Clear lives beside 复制全部 in the summary row now that
      // the title bar carries 日志等级 (original frame); only the
      // visible tab's buffer clears.
      auto on_log_clear = [model, bump] {
        if (model->log_tab_id == "tiehuxer.builtin/log") {
          const std::string log_file = core::DebugLogLogFileName(
              core::DebugLogProjectId(model->current_project.path));
          std::remove(("/sdcard/AsterIDE/logs/" + log_file).c_str());
          std::remove((model->data_dir + "/debug-log/" + log_file)
                          .c_str());
        } else if (model->log_tab_id.rfind("tiehuxer.builtin/", 0) != 0) {
          model->plugin_log_events.clear();
          model->app_log.clear();
        } else {
          model->compile_log.clear();
        }
        ProbeLog("log_clear tab=" + model->log_tab_id);
        bump();
      };
      View panel_body;
      if (m.log_tab_id == "tiehuxer.builtin/terminal") {
        panel_body = terminal::TerminalPanel({
                         .home_directory = m.data_dir,
                         .tmp_directory = m.data_dir + "/cache",
                         .working_directory = m.current_project.path,
                         .dark = m.dark,
                         .font_size = m.settings.terminal_font_size,
                         .on_font_size_changed =
                             [model](float size) {
                               model->settings.terminal_font_size = size;
                               core::SaveSettings(model->data_dir,
                                                  model->settings);
                             },
                     })
                         .With(Grow());
      } else if (m.log_tab_id.rfind("tiehuxer.builtin/", 0) != 0) {
        // Plugin panel tab (P3): log content renders the plugin
        // diagnostics buffer the sandbox writes via 诊断.上报*.
        panel_body = build_log_page::EventLogPanel({
                         .events = m.plugin_log_events,
                         .empty_text =
                             "插件页签：暂无插件输出（菜单动作经诊断上报写入此处）",
                         .copy_label = "复制全部插件日志",
                         .palette = log_palette,
                         .on_message = on_log_message,
                         .on_link = on_log_link,
                         .level = m.settings.build_log_level,
                         .on_clear = on_log_clear,
                     })
                         .With(Grow());
      } else if (m.log_tab_id == "tiehuxer.builtin/log") {
        // 日志页: runtime log output of the CURRENT project's
        // debug-packaged app only (user 2026-12-19: 按当前项目
        // 获取, not everything mixed), never build information
        // (panel division, user 2026-12-17). Broadcasts carry the
        // project id embedded at build time; DebugLogReceiver
        // files them per project (app-<id>.log), so switching
        // project re-reads that project's file here and lines
        // received while the host UI was away are not lost --
        // the original host's broadcast-only channel drops lines
        // intermittently. Plugin diagnostics (m.app_log) belong
        // to the plugin tab, not this page.
        const std::string log_file = core::DebugLogLogFileName(
            core::DebugLogProjectId(m.current_project.path));
        std::string persisted;
        for (const std::string& path :
             {std::string("/sdcard/AsterIDE/logs/") + log_file,
              m.data_dir + "/debug-log/" + log_file}) {
          std::ifstream in(path, std::ios::binary | std::ios::ate);
          if (in) {
            const std::streamoff size = in.tellg();
            const std::streamoff keep =
                size > 65536 ? 65536 : size;
            in.seekg(size - keep);
            persisted += std::string(
                std::istreambuf_iterator<char>(in),
                std::istreambuf_iterator<char>());
          }
        }
        panel_body = build_log_page::EventLogPanel({
                         .events = core::ParseRuntimeLog(persisted),
                         .empty_text =
                             "暂无运行日志。调试打包运行后，当前项目的应用"
                             "日志输出显示在这里；构建信息在「构建」页。",
                         .copy_label = "复制全部运行日志",
                         .palette = log_palette,
                         .on_message = on_log_message,
                         .on_link = on_log_link,
                         .level = m.settings.build_log_level,
                         .on_clear = on_log_clear,
                     })
                         .With(Grow());
      } else {
        // 构建页: build information only. Note lines fold by
        // default, long-press/复制全部 copies, tail-follow scroll
        // (src/build_log_page.*, user feedback 2026-12-17).
        panel_body = build_log_page::BuildLogPanel({
                         .log = m.compile_log,
                         .project_path = m.current_project.path,
                         .building = m.building,
                         .build_ok = m.last_build_ok,
                         .build_ms = m.last_build_ms,
                         .palette = log_palette,
                         .on_message = on_log_message,
                         .on_link = on_log_link,
                         .level = m.settings.build_log_level,
                         .on_clear = on_log_clear,
                     })
                         .With(Grow());
      }
      body_layers.push_back(Column{
          Spacer(),
          Column{
              Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
              std::move(title_bar),
              std::move(panel_body),
              Row(std::move(tab_views))
                  .With(Frame{.height = 49.9F},
                        CrossAlign(CrossAxisAlignment::Center),
                        Background{p.surface}),
          }
              .With(Frame{.height = m.log_panel_height},
                    CrossAlign(CrossAxisAlignment::Stretch),
                    Background{p.background}),
      }
                                .With(CrossAlign(CrossAxisAlignment::Stretch)));
    }

    children.push_back(
        Stack(std::move(body_layers))
            .With(Align(HorizontalAlignment::Stretch,
                        VerticalAlignment::Stretch),
                  Grow())
            .Key("editor-body"));

    // Tree entry long-press menu lives INSIDE the drawer panel:
    // as an outer layer it rendered under the modal drawer
    // (invisible, unclickable, semantics pruned; probe
    // 2026-12-21 tree_menu fired but no menu in dump/pixels/tap).
    std::vector<View> tree_menu_layers;
    // Tree entry long-press menu: floating card anchored at the
    // press point, no page dimming (original form). Folder 8 items,
    // file 4 items.
    if (!m.tree_menu_path.empty()) {
      const std::string target = m.tree_menu_path;
      const std::string name =
          std::filesystem::path(target).filename().string();
      const bool is_dir = std::filesystem::is_directory(target);
      const std::string parent =
          is_dir ? target
                 : std::filesystem::path(target).parent_path().string();
      auto close_tree_menu = [model, bump] {
        model->tree_menu_path.clear();
        bump();
      };
      auto menu_item = [&](const std::string& label, auto on_click) {
        return Row{Text(label).Style(Style(15.0F, p.text))}
            .With(Frame{.height = 42.0F},
                  Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = label})
            .OnClick(std::move(on_click))
            .Key(label);
      };
      // UI-059: item set/order per original strings (SD-50):
      // 新建文件/新建文件夹/导入文件/打开文件/刷新文件夹/重命名/
      // 删除文件. Invented 复制文件/导入图片 removed.
      std::vector<View> rows;
      if (is_dir) {
        // Opening a dialog closes the drawer first: its modal
        // scope rejects focus outside it, so the filename field
        // never took focus/keyboard (user 2026-12-21). The input
        // resets on every open; cancel returns to the drawer.
        rows.push_back(menu_item(
            "新建文件", [model, bump, parent, entry_name_value] {
              model->tree_create_parent = parent;
              model->tree_create_is_dir = false;
              model->tree_create_error.clear();
              entry_name_value = TextEditingValue{};
              model->tree_menu_path.clear();
              model->tree_dialog_return_drawer = true;
              model->drawer_open = false;
              ProbeLog("tree_create_open parent=" + parent +
                       " is_dir=0");
              bump();
            }));
        rows.push_back(menu_item(
            "新建文件夹", [model, bump, parent, entry_name_value] {
              model->tree_create_parent = parent;
              model->tree_create_is_dir = true;
              model->tree_create_error.clear();
              entry_name_value = TextEditingValue{};
              model->tree_menu_path.clear();
              model->tree_dialog_return_drawer = true;
              model->drawer_open = false;
              ProbeLog("tree_create_open parent=" + parent +
                       " is_dir=1");
              bump();
            }));
        rows.push_back(menu_item(
            "导入文件", [model, bump, parent, picker, tasks] {
              model->tree_menu_path.clear();
              if (core::IsTieLibPath(model->current_project.path,
                                     parent)) {
                model->notification = "绳包只读，不能导入到绳包内";
                ProbeLog("tree_import_refused rope parent=" + parent);
                bump();
                return;
              }
              if (!picker || !picker->CanOpenFiles()) {
                model->notification = "当前环境不支持文件选择";
                bump();
                return;
              }
              tasks.Launch([model, bump, parent,
                            picker]() -> Task<void> {
                auto selected = co_await picker->OpenFileAsync({});
                if (!selected) co_return;
                std::string check_error;
                if (!Store(*model).CheckImportEntry(
                        model->current_project.path, parent,
                        selected->Name(), &check_error)) {
                  model->notification = check_error;
                  ProbeLog("tree_import_refused " + check_error);
                  bump();
                  co_return;
                }
                const std::string dest = parent + "/" + selected->Name();
                if (!co_await selected->ImportToAsync(File(dest),
                                                      false)) {
                  model->notification = "导入文件失败：无法读取所选文件";
                  bump();
                  co_return;
                }
                model->collapsed_dirs.erase(parent);
                model->file_tree = Store(*model).ListFiles(
                    model->current_project.path);
                model->notification = "已导入 " + selected->Name();
                ProbeLog("tree_import ok name=" + selected->Name());
                bump();
              });
              bump();
            }));
      } else {
        rows.push_back(menu_item("打开文件", [model, bump, target, name] {
          model->tree_menu_path.clear();
          if (IsBinaryEntryName(name)) {
            model->notification = "不支持打开此文件类型：" + name;
          } else {
            OpenFile(*model, target, name);
            model->drawer_open = false;
            ProbeLog("tree_open file=" + name);
          }
          bump();
        }));
      }
      if (is_dir) {
        rows.push_back(menu_item("刷新文件夹", [model, bump] {
          model->file_tree =
              Store(*model).ListFiles(model->current_project.path);
          model->tree_menu_path.clear();
          model->notification = "已刷新";
          ProbeLog("tree_refresh");
          bump();
        }));
      }
      rows.push_back(menu_item("重命名", [model, bump, target, rename_value,
                                          name] {
        model->rename_target = target;
        model->rename_is_project = false;
        model->rename_error.clear();
        rename_value = TextEditingValue::FromText(name);
        model->tree_menu_path.clear();
        model->tree_dialog_return_drawer = true;
        model->drawer_open = false;
        bump();
      }));
      rows.push_back(menu_item("删除文件", [model, bump, target] {
        model->confirm_action = "delete_entry";
        model->confirm_target = target;
        model->confirm_error.clear();
        model->tree_menu_path.clear();
        model->tree_dialog_return_drawer = true;
        model->drawer_open = false;
        bump();
      }));
      // Plugin file-tree items (project.event.fileUi, audit #11):
      // when filters on target kind / extension / project type;
      // builtin entries already render above. The tap context
      // carries the project-relative target path; delete effects
      // still go through the host confirmation sheet.
      float tree_menu_w = 128.0F;  // calibrated builtin card width
      {
        plugin::UiQueryContext query;
        query.project_type = m.current_project.path.empty()
                                 ? ""
                                 : CurrentProjectType(m);
        const std::size_t dot = name.find_last_of('.');
        if (!is_dir && dot != std::string::npos) {
          query.file_extension = name.substr(dot);
        }
        query.target_kind = is_dir ? "directory" : "file";
        for (const plugin::UiContribution& entry :
             plugin::QueryUiContributions(
                 m.ui_registry, plugin::UiPlacement::FileTreeContext,
                 query)) {
          if (entry.builtin) continue;
          const std::string label = entry.decl.title;
          tree_menu_w = std::max(
              tree_menu_w,
              std::min(252.0F, MenuLabelWidth(label) + 28.0F));
          rows.push_back(
              Row{Text(label).Style(Style(15.0F, p.text))}
                  .With(Frame{.height = 42.0F},
                        Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
                        CrossAlign(CrossAxisAlignment::Center),
                        Semantics{.label = label})
                  .OnClick([model, bump, entry, target, is_dir] {
                    model->tree_menu_path.clear();
                    plugin::MenuActionContext context =
                        CaptureMenuContext(*model, entry);
                    std::error_code ec;
                    const std::filesystem::path rel =
                        std::filesystem::relative(
                            target, model->current_project.path, ec);
                    context.target_rel_path =
                        ec ? std::string{} : rel.string();
                    context.target_kind = is_dir ? "directory" : "file";
                    RunScriptPluginAction(model, entry.plugin_id,
                                          entry.class_name,
                                          entry.decl.title, context,
                                          bump);
                    ProbeLog("file_tree_menu id=" +
                             entry.QualifiedId() +
                             " target=" + context.target_rel_path);
                    bump();
                  })
                  .Key(entry.QualifiedId()));
        }
      }
      const float menu_height = static_cast<float>(rows.size()) * 42.0F;
      const float menu_x = std::clamp(m.tree_menu_x, 8.0F,
                                      347.4F - tree_menu_w - 8.0F);
      const float menu_y = std::clamp(
          m.tree_menu_y, 8.0F,
          std::max(8.0F, (m.window_h > 0.0F ? m.window_h : 910.0F) -
                             menu_height - 8.0F));
      tree_menu_layers.push_back(Stack{
          Row{}.With(Semantics{.label = "关闭菜单"})
              .OnClick([model, bump] {
                const long long now_ms =
                    std::chrono::duration_cast<
                        std::chrono::milliseconds>(
                        std::chrono::steady_clock::now()
                            .time_since_epoch())
                        .count();
                if (now_ms - model->tree_menu_opened_ms < 700) {
                  ProbeLog("tree_menu_scrim_guard");
                  return;
                }
                model->tree_menu_path.clear();
                bump();
              }),
          Column{
              Row{}.With(Frame{.height = menu_y}),
              Row{Row{}.With(Frame{.width = menu_x}),
                  Column(std::move(rows))
                      .With(Frame{.width = tree_menu_w},
                            CrossAlign(CrossAxisAlignment::Stretch),
                            Background{p.surface}, CornerRadius(8.0F),
                            Shadow{.color = Color::Rgb(0, 0, 0, 0.25F),
                                   .offset = {0.0F, 2.0F},
                                   .blur_radius = 12.0F})}
                  .With(CrossAlign(CrossAxisAlignment::Start)),
              Spacer(),
          }
              .With(CrossAlign(CrossAxisAlignment::Stretch)),
      }
                           .With(Align(HorizontalAlignment::Stretch,
                                       VerticalAlignment::Stretch)));
    }
    // Drawer content: title「结构」only, tree with root project
    // folder, bottom bar with the single centered red「结构」tab
    // (original structure drawer). 新建文件/文件夹 live in the
    // long-press floating menu.
    std::vector<View> tree_rows;
    AppendFileRows(tree_rows, m.file_tree, 0, model, version, p);
    View drawer_content = Stack{
        Column{
            Row{Row{Text("结构").Style(Style(16.0F, p.text, true))}
                    .With(Frame{.width = 72.4F, .height = 45.0F},
                          CrossAlign(CrossAxisAlignment::Center),
                          MainAlign(MainAxisAlignment::Center))}
                .With(Frame{.height = 45.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      Background{p.surface}),
            ScrollView(Column(std::move(tree_rows))
                           .With(CrossAlign(CrossAxisAlignment::Stretch)))
                .With(Grow()),
            Column{
                Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
                Row{Text("结构").Style(Style(15.0F, p.primary))}
                    .With(Frame{.height = 49.9F},
                          CrossAlign(CrossAxisAlignment::Center),
                          MainAlign(MainAxisAlignment::Center),
                          Semantics{.label = "结构页签"}),
            }
                .With(CrossAlign(CrossAxisAlignment::Stretch),
                      Background{p.surface}),
        }
            .With(CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.surface}),
        Stack(std::move(tree_menu_layers))
            .With(Align(HorizontalAlignment::Stretch,
                        VerticalAlignment::Stretch))};

    // UI-050 right drawer (gravity end, full height): title bar 45
    // 「右侧工具页」 (SD-46 ToolPageTitleBar) + Git/AI tool page +
    // bottom tool-switch bar 50. Git G1: the Git tab is the real
    // Lib-Git local page (src/git/git_page.*); AI stays registered.
    if (!m.git_page) {
      m.git_page = git_page::MakeGitPageState();
      m.git_page->on_probe = [](const std::string& event) {
        ProbeLog(event);
      };
      m.git_page->data_dir = m.data_dir;
    }
    if (m.git_page->project_path != m.current_project.path) {
      m.git_page->ResetForProject(m.current_project.path,
                                  m.current_project.name);
    }
    auto tool_tab = [&](const std::string& label, int index) {
      const bool selected = m.right_tool_tab == index;
      return Row{Text(label).Style(
                     Style(15.0F, selected ? p.primary : p.text_secondary,
                           selected))}
          .With(Grow(), Frame{.height = 49.9F},
                CrossAlign(CrossAxisAlignment::Center),
                MainAlign(MainAxisAlignment::Center),
                Semantics{.label = label + "工具页"})
          .OnClick([model, bump, index] {
            model->right_tool_tab = index;
            bump();
          })
          .Key(label);
    };
    View right_drawer_content =
        Column{
            Row{Text("右侧工具页").Style(Style(16.0F, p.text, true))}
                .With(Frame{.height = 45.0F},
                      Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 15.0F}),
                      CrossAlign(CrossAxisAlignment::Center),
                      Background{p.surface}),
            m.right_tool_tab == 0
                ? git_page::BuildGitPage(
                      git_page::GitPageTheme{
                          .background = p.background,
                          .surface = p.surface, .text = p.text,
                          .text_secondary = p.text_secondary,
                          .muted = p.muted, .primary = p.primary,
                          .on_primary = p.on_primary,
                          .divider = p.divider,
                          .negative = p.negative,
                          .negative_text = p.negative_text,
                          .success = p.success, .fail = p.fail,
                          .dark = p.dark},
                      m.git_page, bump)
                : Column{Text("AI")
                             .Style(Style(16.0F, p.text, true)),
                         Text("AI 工具页暂未接入")
                             .Style(Style(13.0F, p.text_secondary))}
                      .With(Spacing(6.0F), Padding(15.0F), Grow(),
                            CrossAlign(CrossAxisAlignment::Stretch),
                            Background{p.background}),
            Column{
                Row{}.With(Frame{.height = 1.0F}, Background{p.divider}),
                Row{tool_tab("Git", 0), tool_tab("AI", 1)}
                    .With(Frame{.height = 49.9F},
                          CrossAlign(CrossAxisAlignment::Stretch)),
            }
                .With(CrossAlign(CrossAxisAlignment::Stretch),
                      Background{p.surface}),
        }
            .With(CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.surface});
    std::vector<View> editor_overlays;
    // Create-entry / rename / delete dialogs live INSIDE the
    // DrawerLayout content stack: as outer layers their text
    // fields sat outside the drawer modal scope, so focus was
    // rejected and taps fell through to the backdrop
    // (probe tree_dialog_focus ok=0, user 2026-12-21).
    if (!m.tree_create_parent.empty()) {
      const std::string parent = m.tree_create_parent;
      const bool is_dir = m.tree_create_is_dir;
      std::vector<View> rows;
      rows.push_back(Column{
          TextField(entry_name_value)
              .Label(is_dir ? "文件夹名" : "文件名")
              .Placeholder(is_dir ? "文件夹名" : "文件名（如 新窗口.t）")
              .Variant(TextFieldVariant::Outlined)
              .OnChanged([entry_name_value](const TextEditingValue& value) {
                entry_name_value = value;
              })
              .OnSubmitted([model, bump, parent, is_dir,
                            entry_name_value] {
                // Keyboard confirm = 创建 button.
                std::string created;
                std::string error;
                const std::string name =
                    TrimEntryName(entry_name_value->text);
                if (Store(*model).CreateEntry(
                        model->current_project.path, parent, name,
                        is_dir, &created, &error)) {
                  model->collapsed_dirs.erase(parent);
                  model->file_tree = Store(*model).ListFiles(
                      model->current_project.path);
                  model->tree_create_parent.clear();
                  model->tree_create_error.clear();
                  model->notification = "已创建 " + name;
                  if (!is_dir) {
                    OpenFile(*model, created, name);
                    model->drawer_open = false;
                    model->tree_dialog_return_drawer = false;
                  } else if (model->tree_dialog_return_drawer) {
                    model->tree_dialog_return_drawer = false;
                    model->drawer_open = true;
                  }
                } else {
                  model->tree_create_error = error;
                  model->notification = error;
                }
                ProbeLog("tree_create " + model->notification);
                bump();
              })
              .With(Frame{.height = 40.0F}, entry_focus,
                    PreventFocusChange(false))}
                          .With(Padding(
                              EdgeInsets{5.0F, 15.0F, 5.0F, 15.0F}),
                                CrossAlign(CrossAxisAlignment::Stretch)));
      if (!m.tree_create_error.empty()) {
        rows.push_back(
            Text(m.tree_create_error)
                .Style(Style(13.0F, p.primary))
                .With(Padding(EdgeInsets{0.0F, 20.0F, 10.0F, 20.0F}),
                      Semantics{.label = "创建错误：" +
                                         m.tree_create_error}));
      }
      rows.push_back(
          PrimaryButton(p, "创建", 50.0F,
                        [model, bump, parent, is_dir, entry_name_value] {
                          std::string created;
                          std::string error;
                          const std::string name =
                              TrimEntryName(entry_name_value->text);
                          if (Store(*model).CreateEntry(
                                  model->current_project.path, parent,
                                  name, is_dir, &created, &error)) {
                            model->collapsed_dirs.erase(parent);
                            model->file_tree = Store(*model).ListFiles(
                                model->current_project.path);
                            model->tree_create_parent.clear();
                            model->tree_create_error.clear();
                            model->notification = "已创建 " + name;
                            if (!is_dir) {
                              OpenFile(*model, created, name);
                              model->drawer_open = false;
                              model->tree_dialog_return_drawer = false;
                            } else if (
                                model->tree_dialog_return_drawer) {
                              model->tree_dialog_return_drawer = false;
                              model->drawer_open = true;
                            }
                          } else {
                            model->tree_create_error = error;
                            model->notification = error;
                          }
                          ProbeLog("tree_create " + model->notification);
                          bump();
                        })
              .With(Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F})));
      editor_overlays.push_back(BottomSheetOverlay(
          p, is_dir ? "新建文件夹" : "新建文件", std::move(rows), true,
          [model, bump] {
            model->tree_create_parent.clear();
            model->tree_create_error.clear();
            if (model->tree_dialog_return_drawer) {
              model->tree_dialog_return_drawer = false;
              model->drawer_open = true;
            }
            bump();
          }));
    }
    if (!m.confirm_action.empty() || !m.rename_target.empty()) {
      editor_overlays.push_back(ConfirmSheet(p, model, version, rename_value, rename_focus));
    }
    View editor_page = DrawerLayout(
                           Stack{Column(std::move(children))
                                     .With(CrossAlign(
                                               CrossAxisAlignment::Stretch),
                                           Background{p.background}),
                                 Stack(std::move(editor_overlays))
                                     .With(Align(
                                         HorizontalAlignment::Stretch,
                                         VerticalAlignment::Stretch))}
                               .With(Align(HorizontalAlignment::Stretch,
                                           VerticalAlignment::Stretch)),
                           StartDrawer(std::move(drawer_content))
                               .Open(m.drawer_open)
                               .OnOpenChanged([model, bump](bool open) {
                                 if (open && !model->drawer_open &&
                                     !model->current_project.path
                                          .empty()) {
                                   model->file_tree =
                                       Store(*model).ListFiles(
                                           model->current_project.path);
                                   ProbeLog("tree_refresh drawer_edge");
                                 }
                                 model->drawer_open = open;
                                 bump();
                               }),
                           EndDrawer(std::move(right_drawer_content))
                               .Open(m.right_drawer_open)
                               .OnOpenChanged([model, bump](bool open) {
                                 model->right_drawer_open = open;
                                 ProbeLog(std::string("right_drawer ") +
                                          (open ? "open" : "close"));
                                 bump();
                               }))
                           .With(Grow());

    std::vector<View> layers;
    layers.push_back(std::move(editor_page));

    // Edit / dots menus, anchored top-right under the bar. One
    // proportion for both (MENU-CALIBRATION.md): row 42, icon 22 in
    // a 40 area, title 15sp (binder title size).
    if (!m.editor_menu.empty()) {
      auto menu_row = [&](std::optional<ImageResource> icon,
                          const std::string& label, bool enabled,
                          auto on_click, const std::string& key = "",
                          float icon_size = 22.0F) {
        View row =
            Row{icon ? View(Row{OrigIcon(*icon, icon_size,
                                         enabled ? p.text : p.muted)}
                                .With(Frame{.width = 40.0F, .height = 42.0F},
                                      CrossAlign(
                                          CrossAxisAlignment::Center),
                                      MainAlign(
                                          MainAxisAlignment::Center)))
                     : View(Row{}.With(Frame{.width = 40.0F})),
                Text(label)
                    .Style(Style(15.0F, enabled ? p.text : p.muted))
                    .With(Grow())}
                .With(Frame{.height = 42.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      Semantics{.label = label})
                .Key(key.empty() ? label : key);
        if (enabled) row = std::move(row).OnClick(std::move(on_click));
        return row;
      };
      auto close_menu = [model, bump] {
        model->editor_menu.clear();
        model->editor_submenu.clear();
        bump();
      };
      std::vector<View> rows;
      if (m.editor_menu == "edit") {
        // Original order: 重做/粘贴/查找/替换/跳转/复制一行/删除一行/
        // 对齐代码. No 撤销 (top-bar button). 跳转/对齐代码 have no
        // Lib-CodeEditor API yet: enabled, say not connected.
        auto not_open = [model, bump, close_menu](const std::string& what) {
          return [model, bump, close_menu, what] {
            model->notification = what + "暂未接入";
            close_menu();
            bump();
          };
        };
        rows.push_back(menu_row(app::images::ic_edit_operation_redo, "重做",
                                true, [editor_controller, close_menu] {
                                  editor_controller.Redo();
                                  close_menu();
                                }));
        rows.push_back(menu_row(app::images::ic_edit_operation_paste, "粘贴",
                                true, [editor_controller, close_menu] {
                                  editor_controller.PasteFromClipboard();
                                  close_menu();
                                }));
        rows.push_back(menu_row(app::images::ic_edit_operation_find, "查找",
                                true, [model, bump] {
                                  model->editor_menu.clear();
                                  model->show_find = true;
                                  bump();
                                }));
        rows.push_back(menu_row(app::images::ic_edit_operation_replace,
                                "替换", true, [model, bump] {
                                  model->editor_menu.clear();
                                  model->show_find = true;
                                  bump();
                                }));
        rows.push_back(menu_row(app::images::ic_editor_action_gotodef,
                                "跳转", true, not_open("跳转")));
        rows.push_back(menu_row(app::images::ic_edit_operation_copy,
                                "复制一行", true,
                                [editor_controller, close_menu] {
                                  editor_controller.CopyLineDown();
                                  close_menu();
                                }));
        rows.push_back(menu_row(app::images::ic_edit_operation_delete,
                                "删除一行", true,
                                [editor_controller, close_menu] {
                                  editor_controller.DeleteLine();
                                  close_menu();
                                }));
        rows.push_back(menu_row(app::images::ic_edit_operation_format,
                                "对齐代码", true, not_open("对齐代码")));
      } else {
        // Dots menu from the registry (PLUGIN-INTERFACES §3/§15):
        // builtin 导航模式/保存/面板/Git/项目操作/小工具/
        // 管理绳包 in calibrated order, enabled
        // plugins' domain.menu items appended by order (the old
        // hard-coded 「Aster：验证…」 placeholder row is gone; it
        // appears only when that plugin is installed+enabled).
        // Taps dispatch by qualified id: builtin ids run the host
        // handlers, plugin ids name the missing execution layer.
        // UI-058 second level: 项目操作 (保存/备份项目/分享源码/
        // 打开工程) and 小工具 (颜色选择/路径选择) per SD-42
        // strings; form follows the same floating card (original
        // submenu frame not captured).
        if (!m.editor_submenu.empty()) {
          const std::string submenu = m.editor_submenu;
          rows.push_back(menu_row(
              app::images::ic_back,
              submenu == "project" ? "项目操作" : "小工具", true,
              [model, bump] {
                model->editor_submenu.clear();
                bump();
              },
              "submenu-back", 14.0F));  // ic_back glyph is tall/narrow;
                                        // at 22 it dwarfed the row icons
                                        // (user 2026-12-20)
          if (submenu == "project") {
            rows.push_back(menu_row(
                app::images::ic_domain_menu_save, "保存", true,
                [model, bump, close_menu] {
                  std::string error;
                  model->notification =
                      SaveActive(*model, &error) ? "已保存" : error;
                  close_menu();
                  bump();
                }));
            rows.push_back(menu_row(
                app::images::ic_domain_menu_backup, "备份项目", true,
                [model, bump, close_menu] {
                  const std::string dest = model->storage_root +
                                           "/Backups/" +
                                           model->current_project.name +
                                           ".zip";
                  const auto result = core::ExportProjectZip(
                      model->current_project.path, dest);
                  model->notification =
                      result.ok ? "已备份 " + dest : result.error;
                  close_menu();
                  bump();
                }));
            rows.push_back(menu_row(
                app::images::ic_domain_menu_share, "分享源码", true,
                [model, bump, close_menu] {
                  const std::string dest = model->storage_root +
                                           "/Backups/" +
                                           model->current_project.name +
                                           ".zip";
                  const auto result = core::ExportProjectZip(
                      model->current_project.path, dest);
                  model->notification =
                      result.ok ? "源码已导出 " + dest : result.error;
                  close_menu();
                  bump();
                }));
            rows.push_back(menu_row(
                app::images::ic_domain_menu_open, "打开工程", true,
                [model, bump, close_menu] {
                  RefreshProjects(*model);
                  model->page = Page::Home;
                  close_menu();
                  bump();
                }));
            // 修改属性 (original dots-menu page, user 2026-12-20):
            // icon / 软件名称 / 软件包名 / 版本号 / 版本名称 /
            // 最低安卓版本 / 目标安卓版本 / 宏定义 + 保存.
            rows.push_back(menu_row(
                app::images::ic_domain_menu_save, "修改属性", true,
                [model, bump, close_menu] {
                  model->props_loaded_for.clear();
                  model->page = Page::ProjectProps;
                  close_menu();
                  bump();
                }));
          } else {
            rows.push_back(menu_row(
                app::images::ic_domain_menu_color, "颜色选择", true,
                [model, bump, close_menu] {
                  model->page = Page::EditorTheme;
                  close_menu();
                  bump();
                }));
            rows.push_back(menu_row(
                app::images::ic_domain_menu_path, "路径选择", true,
                [model, bump, close_menu, picker, tasks,
                 editor_controller] {
                  close_menu();
                  if (!picker || !picker->CanOpenFiles()) {
                    model->notification =
                        "当前环境不支持文件选择";
                    bump();
                    return;
                  }
                  tasks.Launch([model, bump, picker,
                                editor_controller]() -> Task<void> {
                    auto selected =
                        co_await picker->OpenFileAsync({});
                    if (!selected) co_return;
                    editor_controller.InsertText(selected->Name());
                    model->notification =
                        "已插入路径 " + selected->Name();
                    bump();
                  });
                  bump();
                }));
          }
        } else {
        plugin::UiQueryContext dots_context;
        dots_context.project_type =
            m.current_project.path.empty() ? "" : CurrentProjectType(m);
        const std::string active = ActivePath(m);
        if (active.size() > 2 &&
            active.compare(active.size() - 2, 2, ".t") == 0) {
          dots_context.file_extension = ".t";
        }
        const std::vector<plugin::UiContribution> dots_items =
            plugin::QueryUiContributions(
                m.ui_registry, plugin::UiPlacement::EditorDots,
                dots_context);
        for (const plugin::UiContribution& item : dots_items) {
          const std::string qualified_id = item.QualifiedId();
          const std::string title = item.decl.title;
          const std::string item_plugin_id = item.plugin_id;
          const std::string item_class = item.class_name;
          const bool item_builtin = item.builtin;
          auto on_click = [model, bump, close_menu, run_compile,
                           qualified_id, title, item_plugin_id,
                           item_class, item_builtin, item, tasks] {
            model->editor_menu.clear();
            if (qualified_id == "tiehuxer.builtin/save") {
              std::string error;
              model->notification =
                  SaveActive(*model, &error) ? "已保存" : error;
            } else if (qualified_id == "tiehuxer.builtin/panel") {
              // 面板 (user 2026-12-20): 日志/构建/终端 merged into
              // one entry opening the 构建/日志/终端 panel.
              model->show_log_sheet = true;
            } else if (qualified_id == "tiehuxer.builtin/git") {
              // UI-050 + Git G1: Git lives in the right drawer
              // tool page; refresh the repository on every open.
              model->right_tool_tab = 0;
              model->right_drawer_open = true;
              if (!model->git_page) {
                model->git_page = git_page::MakeGitPageState();
                model->git_page->on_probe =
                    [](const std::string& event) { ProbeLog(event); };
              }
              if (model->git_page->project_path !=
                  model->current_project.path) {
                model->git_page->ResetForProject(
                    model->current_project.path,
                    model->current_project.name);
              }
              git_page::RefreshGitPage(model->git_page, tasks, bump);
            } else if (qualified_id ==
                       "tiehuxer.builtin/manage-lib") {
              OpenTieLibPage(*model, false);  // 绳包管理：列表模式
            } else if (qualified_id ==
                       "tiehuxer.builtin/project-ops") {
              model->editor_menu = "dots";
              model->editor_submenu = "project";
            } else if (qualified_id == "tiehuxer.builtin/tools") {
              model->editor_menu = "dots";
              model->editor_submenu = "tools";
            } else if (qualified_id.rfind("tiehuxer.builtin/", 0) == 0 &&
                       item_builtin &&
                       item_plugin_id == plugin::kBuiltinPluginId) {
              model->notification = title + "暂未接入";
            } else {
              // Script plugin menu action (P3): sandbox execution
              // with tap-time context (selection/version snapshot).
              RunScriptPluginAction(model, item_plugin_id, item_class,
                                    title,
                                    CaptureMenuContext(*model, item),
                                    bump);
            }
            ProbeLog("dots_menu id=" + qualified_id);
            bump();
          };
          rows.push_back(menu_row(HostContributionIcon(item.decl.icon),
                                  title, true, on_click, qualified_id));
        }
        }
      }
      layers.push_back(Stack{
          Row{}.With(Semantics{.label = "关闭菜单"}).OnClick(close_menu),
          Column{
              Row{}.With(Frame{.height = 49.9F}),
              Row{
                  Spacer(),
                  Column(std::move(rows))
                      .With(Frame{.width = 148.0F},
                            CrossAlign(CrossAxisAlignment::Stretch),
                            Background{p.surface}, CornerRadius(8.0F),
                            Shadow{.color = Color::Rgb(0, 0, 0, 0.25F),
                                   .offset = {0.0F, 2.0F},
                                   .blur_radius = 10.0F}),
              }
                  .With(Padding(EdgeInsets{0.0F, 4.0F, 0.0F, 0.0F})),
              Spacer(),
          }
              .With(CrossAlign(CrossAxisAlignment::Stretch)),
      }
                           .With(Align(HorizontalAlignment::Stretch,
                                       VerticalAlignment::Stretch)));
    }

    // Dirty-close bottom dialog.
    if (m.pending_close >= 0 &&
        m.pending_close < static_cast<int>(m.tabs.tabs().size())) {
      const int index = m.pending_close;
      const std::string name = m.tabs.tabs()[index].name;
      std::vector<View> rows;
      rows.push_back(Text(name + " 有未保存修改")
                         .Style(Style(14.0F, p.text_secondary))
                         .With(Padding(EdgeInsets{5.0F, 20.0F, 15.0F, 20.0F})));
      rows.push_back(PrimaryButton(p, "保存并关闭", 50.0F,
                                   [model, bump, index] {
                                     std::string error;
                                     SaveTab(*model,
                                             static_cast<std::size_t>(index),
                                             &error);
                                     model->tabs.Close(
                                         static_cast<std::size_t>(index), true);
                                     model->pending_close = -1;
                                     bump();
                                   })
                         .With(Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F})));
      rows.push_back(SheetRow(p, "放弃修改", [model, bump, index] {
        const std::string path =
            model->tabs.tabs()[static_cast<std::size_t>(index)].path;
        model->tabs.Close(static_cast<std::size_t>(index), true);
        model->documents.erase(path);
        model->pending_close = -1;
        bump();
      }));
      layers.push_back(BottomSheetOverlay(p, "未保存修改", std::move(rows),
                                          true, [model, bump] {
                                            model->pending_close = -1;
                                            bump();
                                          }));
    }
    if (m.sheet == "loglevel") {
      // Original 日志等级 bottom sheet (user frame 2026-12-20):
      // 全部 / Info 及以上 / Warning 及以上 / Error 及以上,
      // current marked （当前）, cancel pill below.
      std::vector<View> rows;
      const char* labels[] = {"全部", "Info 及以上", "Warning 及以上",
                              "Error 及以上"};
      for (int i = 0; i < 4; ++i) {
        const bool current = m.settings.build_log_level == i;
        const std::string label =
            std::string(labels[i]) + (current ? "（当前）" : "");
        rows.push_back(
            Row{Text(label).Style(Style(16.0F, p.text))}
                .With(Frame{.height = 56.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center),
                      Semantics{.label = "日志等级：" + label})
                .OnClick([model, bump, i] {
                  model->settings.build_log_level = i;
                  core::SaveSettings(model->data_dir, model->settings);
                  model->sheet.clear();
                  ProbeLog("log_level=" + std::to_string(i));
                  bump();
                })
                .Key("loglevel-" + std::to_string(i)));
      }
      layers.push_back(BottomSheetOverlay(
          p, "日志等级", std::move(rows), true, [model, bump] {
            model->sheet.clear();
            bump();
          }));
    }
    if (m.sheet == "runconfig") {
      // Original form (user screenshots): centered title, tall
      // centered rows, cancel pill. Rows are the run configs the
      // current project type's manager declares (registry query by
      // type, zero hard-coded list): 安卓 调试/正式打包运行/更新到
      // 设计器/还原异常信息，Linux 调试构建运行/构建二进制文件，
      // 网页 调试运行. Tapping a build config executes it
      // immediately and makes it the type's current configuration
      // (persisted per type) the run button repeats.
      std::vector<View> rows;
      const std::vector<plugin::RunConfigEntry> configs =
          CurrentRunConfigs(m);
      // No check/current marker (user 2026-12-19, like the
      // original): the sheet only offers options.
      for (const plugin::RunConfigEntry& entry : configs) {
        rows.push_back(
            Row{Text(entry.decl.title)
                    .Style(Style(16.0F, p.text))}
                .With(Frame{.height = 48.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center),
                      Semantics{.label = entry.decl.title})
                .OnClick([model, bump, entry, run_compile] {
                  model->sheet.clear();
                  model->run_config_ids[CurrentProjectType(*model)] =
                      entry.QualifiedId();
                  SaveRunConfigIds(model->data_dir,
                                   model->run_config_ids);
                  ProbeLog("run_config id=" + entry.QualifiedId() +
                           " type=" + CurrentProjectType(*model));
                  run_compile(entry);
                  bump();
                })
                .Key(entry.QualifiedId()));
      }
      if (rows.empty()) {
        rows.push_back(
            Row{Text("当前工程类型未声明运行配置")
                    .Style(Style(16.0F, p.text_secondary))}
                .With(Frame{.height = 48.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center)));
      }
      layers.push_back(BottomSheetOverlay(p, "运行配置", std::move(rows),
                                          true, [model, bump] {
                                            model->sheet.clear();
                                            bump();
                                          }));
    }
    content = Stack(std::move(layers))
                  .With(Align(HorizontalAlignment::Stretch,
                              VerticalAlignment::Stretch),
                        Background{p.background});
  }

  // System back: close overlays first, then navigate up. Handler is
  // only attached where back has an in-app target, so Home back
  // still exits like the original.
  const bool back_handled =
      !m.tree_menu_path.empty() || !m.tree_create_parent.empty() ||
      m.show_center_menu || m.show_create_sheet ||
      !m.menu_project_path.empty() || !m.sheet.empty() ||
      !m.confirm_action.empty() || !m.rename_target.empty() ||
      m.page == Page::Search || m.page == Page::Docs ||
      m.page == Page::Plugins || m.page == Page::Create ||
      m.page == Page::Templates || m.page == Page::Settings ||
      m.page == Page::EditorSettings || m.page == Page::AboutSettings ||
      m.page == Page::EditorTheme || m.page == Page::Editor ||
      m.page == Page::Terminal || m.page == Page::TieLibs ||
      m.page == Page::Designer ||  // 设计器
      m.page == Page::PluginSettings ||
      m.page == Page::PluginFilePicker;
  if (back_handled) {
    content = std::move(content).On<ViewEvents::BackRequested>(
        [model, bump, browser_controller, tasks, version] {
          if (!model->tree_create_parent.empty()) {
            model->tree_create_parent.clear();
            model->tree_create_error.clear();
            if (model->tree_dialog_return_drawer) {
              model->tree_dialog_return_drawer = false;
              model->drawer_open = true;
            }
          } else if (!model->tree_menu_path.empty()) {
            model->tree_menu_path.clear();
          } else if (model->show_center_menu) {
            model->show_center_menu = false;
          } else if (model->show_create_sheet) {
            model->show_create_sheet = false;
          } else if (!model->menu_project_path.empty()) {
            model->menu_project_path.clear();
          } else if (!model->sheet.empty()) {
            model->sheet.clear();
          } else if (!model->confirm_action.empty()) {
            model->confirm_action.clear();
            model->confirm_target.clear();
            model->confirm_error.clear();
            if (model->tree_dialog_return_drawer) {
              model->tree_dialog_return_drawer = false;
              model->drawer_open = true;
            }
          } else if (!model->rename_target.empty()) {
            model->rename_target.clear();
            model->rename_error.clear();
            if (model->tree_dialog_return_drawer) {
              model->tree_dialog_return_drawer = false;
              model->drawer_open = true;
            }
          } else if (model->page == Page::Designer && model->designer) {
            // 设计器：dialog -> drawer -> dirty-exit prompt -> leave.
            designer_page::DesignerBack(
                model->designer,
                MakeDesignerCallbacks(model, tasks, version), bump);
          } else if (model->page == Page::Editor && model->drawer_open) {
            model->drawer_open = false;
          } else if (model->page == Page::Editor &&
                     model->right_drawer_open) {
            model->right_drawer_open = false;
          } else if (model->page == Page::Editor &&
                     !model->editor_menu.empty()) {
            model->editor_menu.clear();
            model->editor_submenu.clear();
          } else if (model->page == Page::Editor && model->show_find) {
            model->show_find = false;
          } else if (model->page == Page::Editor &&
                     model->show_log_sheet) {
            model->show_log_sheet = false;
          } else if (model->page == Page::Docs &&
                     model->browser_can_back &&
                     model->docs_return_page != Page::Editor) {
            browser_controller.GoBack();
          } else if (model->page == Page::Docs) {
            model->page = model->docs_return_page;
            model->docs_return_page = Page::Home;
          } else if (model->page == Page::PluginSettings) {
            model->page = Page::Settings;
          } else if (model->page == Page::PluginFilePicker) {
            model->page = Page::Plugins;
          } else if (model->page == Page::Terminal) {
            model->page = model->terminal_return_page;
          } else if (model->page == Page::TieLibs) {
            // 绳包管理：return + refresh tree (link/unlink changed it).
            if (!model->current_project.path.empty()) {
              model->file_tree =
                  Store(*model).ListFiles(model->current_project.path);
            }
            model->page = model->lib_return_page;
          } else if (model->page == Page::Editor) {
            RefreshProjects(*model);
            model->page = Page::Home;
          } else if (model->page == Page::Templates) {
            model->page = Page::Create;
          } else if (model->page == Page::EditorSettings ||
                     model->page == Page::AboutSettings) {
            model->page = Page::Settings;
          } else if (model->page == Page::EditorTheme) {
            model->page = Page::EditorSettings;
          } else {
            model->page = Page::Home;
          }
          ProbeLog("back page=" + std::string(PageName(model->page)));
          bump();
        });
  }

  // Theme: Material spec + original-shaped TextField (outlined radius
  // 2 / borderless standard) + drawer width 347.4 full-height modal.
  ThemeSpec spec = m.dark ? MaterialDarkThemeSpec() : MaterialLightThemeSpec();
  ThemeDefinition definition = MaterialThemeDefinition(spec);
  TextFieldStyle field_style;
  field_style.variant = TextFieldVariant::Outlined;
  field_style.show_label = false;
  field_style.outlined.background = Color::Transparent();
  field_style.outlined.border = p.divider;
  field_style.outlined.hovered_border = p.divider;
  field_style.outlined.focused_border = p.primary;
  field_style.outlined.corner_radii = CornerRadii(2.0F);
  field_style.outlined.minimum_height = 40.0F;
  field_style.standard.background = Color::Transparent();
  field_style.standard.border = Color::Transparent();
  field_style.standard.hovered_border = Color::Transparent();
  field_style.standard.focused_border = Color::Transparent();
  field_style.standard.corner_radii = CornerRadii(0.0F);
  field_style.standard.minimum_height = 36.0F;
  field_style.text_style = Style(16.0F, p.text);
  definition.Set(field_style);
  DrawerStyle drawer_style;
  drawer_style.background = p.background;
  drawer_style.scrim = Color::Rgb(0, 0, 0, 0.4F);
  drawer_style.preferred_width = 347.4F;
  drawer_style.minimum_width = 347.4F;
  drawer_style.minimum_content_width = 360.0F;
  drawer_style.modal_content_reveal = 64.0F;
  // Default edge-drag region (24) covers the hamburger button center
  // (21) and eats its tap; keep edge swipe but let the button work.
  drawer_style.edge_drag_width = 12.0F;
  drawer_style.corner_radius = 0.0F;
  definition.Set(drawer_style);
  // Immersive edge-to-edge (original form): page background extends
  // under transparent system bars; content avoids insets via
  // SafeAreaPadding. Splash is full-bleed.
  const bool splash = m.page == Page::Splash;
  // Immersive bands: Android 15+ ignores setStatusBarColor, the
  // bars are transparent and whatever paints behind them shows.
  // Paint the top half in the status-bar color and the bottom
  // half in the navigation-bar color behind the safe-area
  // content, so each bar blends with the surface it touches
  // (editor top bar is surface white; the old single background
  // root left a grey band over it, user 2026-12-20). The seam
  // sits mid-screen, hidden behind the opaque page content.
  View bands = Column{Row{}.With(Grow(), Background{status_bar_color}),
                      Row{}.With(Grow(), Background{nav_bar_color})}
                   .With(CrossAlign(CrossAxisAlignment::Stretch));
  if (!splash) content = std::move(content).With(SafeAreaPadding{});
  View root = Stack{std::move(bands), std::move(content)}
                  .With(Align(HorizontalAlignment::Stretch,
                              VerticalAlignment::Stretch),
                        SystemBarsAppearance{
                            .status_bar_background = status_bar_color,
                            .navigation_bar_background = nav_bar_color,
                            .status_bar_content =
                                light_bar_icons
                                    ? SystemBarContentBrightness::Light
                                    : SystemBarContentBrightness::Dark,
                            .navigation_bar_content =
                                light_bar_icons
                                    ? SystemBarContentBrightness::Light
                                    : SystemBarContentBrightness::Dark});
  return Theme{definition, std::move(root)};
}

View App() { return RootScreen(); }

#if defined(__ANDROID__)
// Pinch bridge from MainActivity.dispatchTouchEvent (HuxerUI 0.8.0
// Android touch collapses multi-touch to one pointer, so native
// gestures never see two fingers). Incremental scale + centre Y
// fraction; ApplyPinch routes editor vs terminal font.
extern "C" JNIEXPORT void JNICALL
Java_com_inanib_aster_MainActivity_nativePinch(
    JNIEnv*, jobject, jfloat scale, jboolean ended,
    jfloat center_x_fraction, jfloat center_y_fraction,
    jfloat delta_x_fraction, jfloat delta_y_fraction) {
  ApplyPinch(scale, ended, center_x_fraction, center_y_fraction,
             delta_x_fraction, delta_y_fraction);
}
#endif

const Application application{
    App,
    {.window = {.title = "结绳",
                .content_mode = WindowContentMode::EdgeToEdge},
     .application_hooks = {lottie::Install, InstallWebView,
                           git::Install, securestorage::Install
#if defined(__ANDROID__) && !defined(NDEBUG)
                           ,
                           CscBridgeInstall  // 编译式控屏 P0, debug-only
#endif
                           }}};  // Git G1
