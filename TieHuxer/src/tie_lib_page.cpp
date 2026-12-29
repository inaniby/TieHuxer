// 绳包管理 page UI （任务线4). See tie_lib_page.h for the app.cpp
// wiring. Card geometry follows plugin_page (surface cards, radius
// 12, padding 16, spacing 10, title 16 bold / sub 13): the original
// management page was never dumped (research/TIE-LIB-TLB.md §6), so
// this is the host's card language, not a pixel claim. Original
// wording is kept where the DEX strings prove it （安装绳包/管理绳包/
// 绳包列表/覆盖安装/更名绳包/删除绳包/基本库不支持删除/
// 当前没有安装任何绳包/成功安装绳包！).
#include "tie_lib_page.h"

#include "core/package_picker.h"

#include <filesystem>
#include <utility>

namespace tiehuxer::tie_lib_page {
namespace {

using namespace huxerui;

TextStyle Style(float size, Color color, bool bold = false) {
  TextStyle style;
  style.font = Font::System(size);
  style.foreground = color;
  if (bold) style.font = Font::System(size).WithWeight(FontWeight::Bold);
  return style;
}

std::string SizeText(std::int64_t bytes) {
  if (bytes < 1024) return std::to_string(bytes) + " B";
  if (bytes < 1024 * 1024) {
    return std::to_string(bytes / 1024) + " KB";
  }
  const std::int64_t tenth = bytes * 10 / (1024 * 1024);
  return std::to_string(tenth / 10) + "." + std::to_string(tenth % 10) +
         " MB";
}

// QiSwitchButton form, synced with plugin_page's SwitchView.
template <typename F>
View SwitchView(const TieLibPageTheme& p, bool on, const std::string& label,
                F on_toggle) {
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
  // Fixed spacers, never Spacer(): Grow leaks to the parent row
  // and the switch expands past the card (user 2026-12-20).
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
            CornerRadius(17.5F), Semantics{.label = label})
      .OnClick(std::move(on_toggle));
}

template <typename F>
View PillButton(const TieLibPageTheme& p, const std::string& label,
                bool primary, F on_click) {
  // Explicit width: a bare Row{Text} pill stretches to the full
  // row width in a flex Row, pushing sibling buttons off-screen
  // (device-measured 2026-12-17: 删除绳包 center at x=429dp on a
  // 411dp display, uninstall unreachable; the 绳包列表 header
  // text was squeezed out by the full-width 安装绳包 pill).
  float text_width = 0.0F;
  for (std::size_t i = 0; i < label.size();) {
    const unsigned char c = static_cast<unsigned char>(label[i]);
    const std::size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    text_width += len == 1 ? 8.0F : 15.0F;
    i += len;
  }
  return Row{Text(label).Style(
      Style(14.0F, primary ? p.on_primary : p.text, primary))}
      // Frame and Padding are additive in HuxerUI measurement:
      // total width = text + 4 + 32 padding, height 24 + 12. The
      // old 20dp frame clipped the 14sp label to dots (user
      // 2026-12-20: 绳包管理 buttons showed no text).
      // Frame is the total box incl. padding: width must carry
      // the 32dp horizontal padding and height the 12dp vertical,
      // else the label is clipped (user 2026-12-20 screenshots).
      .With(Frame{.width = text_width + 36.0F, .height = 36.0F},
            Padding(EdgeInsets{6.0F, 16.0F, 6.0F, 16.0F}),
            CrossAlign(CrossAxisAlignment::Center),
            MainAlign(MainAxisAlignment::Center),
            Background{primary ? p.primary : p.background},
            CornerRadius(18.0F), Semantics{.label = label})
      .OnClick(std::move(on_click))
      .Key(label);
}

View Card(const TieLibPageTheme& p, std::vector<View> cells,
          const std::string& key) {
  return Column(std::move(cells))
      .With(Spacing(6.0F), Padding(16.0F),
            CrossAlign(CrossAxisAlignment::Stretch), Background{p.surface},
            CornerRadius(12.0F))
      .Key(key);
}

using StatePtr = std::shared_ptr<TieLibPageState>;
using Bump = std::function<void()>;

// Inspect a candidate .tlb; install straight away when there is no
// conflict, otherwise park it for the 覆盖/更名 card.
void BeginInstall(StatePtr state, Bump bump, const std::string& path) {
  state->pending = state->manager().InspectPackage(path);
  state->pending_path = path;
  if (!state->pending.ok) {
    state->has_pending = false;
    state->SetMessage(state->pending.error, true);
  } else if (state->pending.name_conflict ||
             state->pending.builtin_conflict) {
    state->has_pending = true;
    state->message.clear();
  } else {
    const auto result = state->manager().InstallPackage(
        path, core::TieLibManager::ConflictPolicy::Fail);
    state->has_pending = false;
    if (result.ok) {
      state->SetMessage("成功安装绳包！" + result.installed_name, false);
      state->show_install = false;
    } else {
      state->SetMessage(result.error, true);
    }
  }
  state->Refresh();
  bump();
}

View PendingCard(const TieLibPageTheme& p, StatePtr state, Bump bump) {
  const auto& inspect = state->pending;
  const core::TieLibManifest& m = inspect.manifest;
  std::vector<View> cells;
  cells.push_back(Text("绳包名称冲突！").Style(Style(16.0F, p.text, true)));
  cells.push_back(
      Text(m.name + (m.version.empty() ? "" : " · " + m.version) + " · " +
           std::to_string(inspect.files) + " 个文件 · " +
           SizeText(inspect.bytes))
          .Style(Style(14.0F, p.text)));
  cells.push_back(
      Text(inspect.builtin_conflict
               ? "同名基本库已由编译载荷内置，基本库不支持覆盖；"
                 "可更名安装为副本。"
               : "已安装同名绳包。1. 覆盖安装\n2. 更名绳包")
          .Style(Style(12.0F, p.text_secondary)));
  auto finish = [state, bump](core::TieLibManager::ConflictPolicy policy) {
    const auto result =
        state->manager().InstallPackage(state->pending_path, policy);
    state->has_pending = false;
    if (result.ok) {
      state->SetMessage("成功安装绳包！" + result.installed_name, false);
      state->show_install = false;
    } else {
      state->SetMessage(result.error, true);
    }
    state->Refresh();
    bump();
  };
  std::vector<View> buttons;
  if (!inspect.builtin_conflict) {
    buttons.push_back(PillButton(p, "覆盖安装", true, [finish] {
      finish(core::TieLibManager::ConflictPolicy::Overwrite);
    }));
  }
  buttons.push_back(PillButton(p, "更名安装", inspect.builtin_conflict,
                               [finish] {
                                 finish(core::TieLibManager::
                                            ConflictPolicy::Rename);
                               }));
  buttons.push_back(PillButton(p, "取消", false, [state, bump] {
    state->has_pending = false;
    state->SetMessage("绳包取消安装", false);
    bump();
  }));
  cells.push_back(Row(std::move(buttons)).With(Spacing(10.0F)));
  return Card(p, std::move(cells), "tie-lib-pending");
}

View InstallCard(const TieLibPageTheme& p, StatePtr state, Bump bump,
                 std::shared_ptr<FilePicker> picker, TaskScope tasks) {
  std::vector<View> cells;
  cells.push_back(Text("安装绳包").Style(Style(16.0F, p.text, true)));
  cells.push_back(
      Text("选择 .tlb 绳包文件安装。旧 import 目录里的候选仍兼容列出。")
          .Style(Style(12.0F, p.text_secondary)));
  if (state->candidates.empty()) {
    cells.push_back(
        Text("旧导入目录里暂无 .tlb 候选").Style(Style(13.0F, p.muted)));
  }
  for (const std::string& candidate : state->candidates) {
    const std::string name =
        std::filesystem::path(candidate).filename().string();
    cells.push_back(
        Column{Text(name).Style(Style(14.0F, p.text)),
               Text(candidate).Style(Style(11.0F, p.muted))}
            .With(Spacing(2.0F),
                  Padding(EdgeInsets{10.0F, 12.0F, 10.0F, 12.0F}),
                  Background{p.background}, CornerRadius(8.0F),
                  Semantics{.label = "安装 " + name})
            .OnClick([state, bump, candidate] {
              BeginInstall(state, bump, candidate);
            })
            .Key("candidate-" + candidate));
  }
  cells.push_back(
      Row{PillButton(
              p, "选择绳包", true,
              [state, bump, picker, tasks] {
                if (!picker || !picker->CanOpenFiles()) {
                  state->SetMessage(
                      "当前环境不支持文件选择，无法安装绳包",
                      true);
                  bump();
                  return;
                }
                tasks.Launch([state, bump, picker]() -> Task<void> {
                  // extensions must stay empty for .tlb or
                  // Android falls back to */* (package_picker.h).
                  const core::PackagePickerSpec spec =
                      core::TlbPickerSpec();
                  FilePickerFilter filter{
                      .name = spec.name,
                      .extensions = spec.extensions,
                      .content_types = spec.content_types};
                  auto selected = co_await picker->OpenFileAsync(filter);
                  if (!selected) co_return;  // user dismissed
                  {
                    const std::string name = selected->Name();
                    const bool is_tlb =
                        core::HasPackageSuffix(name, spec.suffix);
                    if (!is_tlb) {
                      state->SetMessage(
                          "安装绳包失败：只接受 .tlb 绳包文件（所选 " +
                              name + "）",
                          true);
                      bump();
                      co_return;
                    }
                  }
                  std::error_code ec;
                  const std::string staging_dir =
                      state->manager().staging_dir();
                  std::filesystem::create_directories(staging_dir, ec);
                  const std::string dest =
                      staging_dir + "/" + selected->Name();
                  const bool imported =
                      co_await selected->ImportToAsync(File(dest), true);
                  if (!imported) {
                    state->SetMessage("安装绳包失败！无法读取所选文件", true);
                    bump();
                    co_return;
                  }
                  BeginInstall(state, bump, dest);
                });
              }),
          PillButton(p, "刷新", false,
                     [state, bump] {
                       state->candidates =
                           state->manager().ScanImportCandidates();
                       bump();
                     }),
          PillButton(p, "关闭", false, [state, bump] {
            state->show_install = false;
            bump();
          })}
          .With(Spacing(10.0F)));
  return Card(p, std::move(cells), "tie-lib-install");
}

View BuiltinCard(const TieLibPageTheme& p, StatePtr state, Bump bump,
                 const core::BuiltinTieLib& builtin) {
  const core::TieLibManifest& m = builtin.manifest;
  bool user_copy = false;
  for (const auto& lib : state->installed) {
    user_copy = user_copy || lib.manifest.name == m.name;
  }
  std::vector<View> cells;
  cells.push_back(
      Row{Column{Text(m.name).Style(Style(16.0F, p.text, true)),
                 Text("基本库 · " + m.version)
                     .Style(Style(13.0F, p.text_secondary))}
              .With(Spacing(4.0F), Grow()),
          Text(builtin.payload_included ? "已内置"
               : user_copy              ? "已安装（用户副本）"
                                        : "未内置")
              .Style(Style(12.0F, p.muted))}
          .With(Spacing(10.0F), CrossAlign(CrossAxisAlignment::Center)));
  if (!m.description.empty()) {
    cells.push_back(
        Text(m.description).Style(Style(13.0F, p.text_secondary)));
  }
  cells.push_back(Text(builtin.note).Style(Style(12.0F, p.muted)));
  // HUI is the one builtin that is opt-in per project: referencing
  // materializes 绳包/HuxerUI基本库 from the payload official copy
  // and APK builds then pass --hui; the three basic libraries load
  // by template on project open and need no reference action here.
  if (core::IsHuiLibName(m.name) && !state->project_path.empty()) {
    const std::string name = m.name;
    const core::ProjectTieLibRef* ref = state->FindRef(name);
    cells.push_back(
        Text(ref ? (ref->present
                        ? (ref->enabled ? "已引用到当前工程 · 已启用"
                                        : "已引用到当前工程 · 已停用")
                        : "已引用到当前工程 · 副本缺失，点引用重新复制")
                 : "未引用到当前工程（不默认加载）")
            .Style(Style(12.0F, p.muted)));
    if (state->confirm_unlink == name) {
      cells.push_back(
          Row{PillButton(p, "确认取消引用", true, [state, bump, name] {
                std::string error;
                if (core::UnlinkTieLibFromProject(state->project_path,
                                                  name, &error)) {
                  state->SetMessage("已取消引用 " + name, false);
                } else {
                  state->SetMessage(error, true);
                }
                state->confirm_unlink.clear();
                state->Refresh();
                bump();
              }),
              PillButton(p, "取消", false, [state, bump] {
                state->confirm_unlink.clear();
                bump();
              })}
              .With(Spacing(10.0F)));
      cells.push_back(Text("取消引用会删除工程 绳包/" + name +
                           "/ 副本，副本内改动将丢失。")
                          .Style(Style(12.0F, p.fail)));
    } else {
      std::vector<View> buttons;
      if (!ref || !ref->present) {
        buttons.push_back(PillButton(
            p, "引用到当前工程", true, [state, bump, name] {
              std::string error;
              if (core::EnsureHuiLib(state->project_path,
                                     state->payload_root, &error)) {
                state->SetMessage("已将绳包链接到当前工程：" + name,
                                  false);
              } else {
                state->SetMessage(error, true);
              }
              state->Refresh();
              bump();
            }));
      } else {
        const bool enabled = ref->enabled;
        buttons.push_back(SwitchView(
            p, enabled, name + (enabled ? "停用" : "启用"),
            [state, bump, name, enabled] {
              std::string error;
              if (core::SetProjectTieLibEnabled(state->project_path,
                                                name, !enabled,
                                                &error)) {
                state->SetMessage(
                    !enabled ? "已启用 " + name + "（构建 --hui 进包）"
                             : "已停用 " + name +
                                   "（副本保留，构建排除）",
                    false);
              } else {
                state->SetMessage(error, true);
              }
              state->Refresh();
              bump();
            }));
        buttons.push_back(PillButton(p, "取消引用", false,
                                     [state, bump, name] {
                                       state->confirm_unlink = name;
                                       bump();
                                     }));
      }
      cells.push_back(Row(std::move(buttons)).With(Spacing(10.0F)));
    }
  }
  return Card(p, std::move(cells), "tie-lib-builtin-" + m.name);
}

View InstalledCard(const TieLibPageTheme& p, StatePtr state, Bump bump,
                   const core::InstalledTieLib& lib) {
  const core::TieLibManifest& m = lib.manifest;
  const std::string name = m.name;
  const core::ProjectTieLibRef* ref = state->FindRef(name);
  std::vector<View> cells;
  std::vector<View> head;
  head.push_back(
      Column{Text(name).Style(Style(16.0F, p.text, true)),
             Text((m.version.empty() ? std::string("无版本") : m.version) +
                  " · " + std::to_string(lib.t_files) + " 个 .t · " +
                  SizeText(lib.bytes))
                 .Style(Style(13.0F, p.text_secondary))}
          .With(Spacing(4.0F)));
  head.push_back(Spacer());
  if (ref && !state->project_path.empty()) {
    const bool enabled = ref->enabled;
    head.push_back(SwitchView(
        p, enabled, name + (enabled ? "停用" : "启用"),
        [state, bump, name, enabled] {
          std::string error;
          if (core::SetProjectTieLibEnabled(state->project_path, name,
                                            !enabled, &error)) {
            state->SetMessage(!enabled ? "已启用 " + name +
                                             "（构建时进文件清单）"
                                       : "已停用 " + name +
                                             "（副本保留，构建排除）",
                              false);
          } else {
            state->SetMessage(error, true);
          }
          state->Refresh();
          bump();
        }));
  }
  cells.push_back(Row(std::move(head))
                      .With(Spacing(10.0F),
                            CrossAlign(CrossAxisAlignment::Center)));
  if (!lib.valid) {
    cells.push_back(
        Text("绳包已损坏：" + lib.error).Style(Style(13.0F, p.fail)));
  }
  if (!m.description.empty()) {
    cells.push_back(
        Text(m.description).Style(Style(13.0F, p.text_secondary)));
  }
  std::string meta;
  if (!m.author.empty()) meta += "作者：" + m.author;
  if (!m.contact.empty()) {
    meta += (meta.empty() ? "" : " · ") + m.contact;
  }
  if (!m.project.empty()) {
    meta += (meta.empty() ? "" : " · ") + m.project;
  }
  if (!meta.empty()) {
    cells.push_back(Text(meta).Style(Style(12.0F, p.muted)));
  }
  if (!state->project_path.empty()) {
    cells.push_back(
        Text(ref ? (ref->present
                        ? (ref->enabled ? "已引用到当前工程 · 已启用"
                                        : "已引用到当前工程 · 已停用")
                        : "已引用到当前工程 · 副本缺失，点引用重新复制")
                 : "未引用到当前工程")
            .Style(Style(12.0F, p.muted)));
  }

  if (state->confirm_uninstall == name) {
    cells.push_back(
        Row{PillButton(p, "确认删除绳包", true, [state, bump, name] {
              std::string error;
              if (state->manager().Uninstall(name, &error)) {
                state->SetMessage(
                    "已删除绳包 " + name +
                        "（工程内已引用的副本不受影响）",
                    false);
              } else {
                state->SetMessage(error, true);
              }
              state->confirm_uninstall.clear();
              state->Refresh();
              bump();
            }),
            PillButton(p, "取消", false, [state, bump] {
              state->confirm_uninstall.clear();
              bump();
            })}
            .With(Spacing(10.0F)));
  } else if (state->confirm_unlink == name) {
    cells.push_back(
        Row{PillButton(p, "确认取消引用", true, [state, bump, name] {
              std::string error;
              if (core::UnlinkTieLibFromProject(state->project_path, name,
                                                &error)) {
                state->SetMessage("已取消引用 " + name, false);
              } else {
                state->SetMessage(error, true);
              }
              state->confirm_unlink.clear();
              state->Refresh();
              bump();
            }),
            PillButton(p, "取消", false, [state, bump] {
              state->confirm_unlink.clear();
              bump();
            })}
            .With(Spacing(10.0F)));
    cells.push_back(
        Text("取消引用会删除工程 绳包/" + name + "/ 副本，副本内改动将丢失。")
            .Style(Style(12.0F, p.fail)));
  } else {
    std::vector<View> buttons;
    if (!state->project_path.empty() && lib.valid) {
      if (!ref || !ref->present) {
        buttons.push_back(PillButton(p, "引用到当前工程", true,
                                     [state, bump, name] {
                                       std::string error;
                                       if (core::LinkTieLibToProject(
                                               state->manager(),
                                               state->project_path, name,
                                               &error)) {
                                         state->SetMessage(
                                             "已将绳包链接到当前工程：" +
                                                 name,
                                             false);
                                       } else {
                                         state->SetMessage(error, true);
                                       }
                                       state->Refresh();
                                       bump();
                                     }));
      } else {
        buttons.push_back(PillButton(p, "取消引用", false,
                                     [state, bump, name] {
                                       state->confirm_unlink = name;
                                       bump();
                                     }));
      }
    }
    buttons.push_back(PillButton(p, "删除绳包", false, [state, bump, name] {
      state->confirm_uninstall = name;
      bump();
    }));
    cells.push_back(Row(std::move(buttons)).With(Spacing(10.0F)));
  }
  return Card(p, std::move(cells), "tie-lib-" + name);
}


// 制作绳包 (UI-062): 输入绳包信息 form with the original field
// wording (TIE-LIB-TLB §4: 绳包名称/绳包描述/绳包版本/绳包作者/
// 您的联系方式 + placeholder texts). Packs the current project's
// 源代码/依赖库/extra_java/extra_xml into
// <project>/build/<name>.tlb via core::MakeTieLibPackage.
View MakeCard(const TieLibPageTheme& p, StatePtr state, Bump bump,
              State<TextEditingValue> name_value,
              State<TextEditingValue> desc_value,
              State<TextEditingValue> version_value,
              State<TextEditingValue> author_value,
              State<TextEditingValue> contact_value) {
  auto field = [&](const std::string& label,
                   const std::string& placeholder,
                   State<TextEditingValue> value) {
    return Column{Text(label).Style(Style(13.0F, p.text_secondary)),
                  TextField(value)
                      .Placeholder(placeholder)
                      .Variant(TextFieldVariant::Outlined)
                      .OnChanged([value](const TextEditingValue& next) {
                        value = next;
                      })
                      .With(Frame{.height = 40.0F})}
        .With(Spacing(4.0F), CrossAlign(CrossAxisAlignment::Stretch));
  };
  std::vector<View> cells;
  cells.push_back(Text("输入绳包信息").Style(Style(16.0F, p.text, true)));
  cells.push_back(Text(state->project_path.empty()
                           ? "打开工程后可把当前工程制作成绳包。"
                           : "把当前工程「" + state->project_name +
                                 "」的源代码打包为 .tlb 绳包。")
                      .Style(Style(12.0F, p.text_secondary)));
  cells.push_back(field("绳包名称", "绳包输出的名称", name_value));
  cells.push_back(field("绳包描述", "绳包的相关描述信息", desc_value));
  cells.push_back(field("绳包版本", "绳包的版本名称", version_value));
  cells.push_back(field("绳包作者", "绳包的作者信息", author_value));
  cells.push_back(field("联系方式", "您的联系方式", contact_value));
  cells.push_back(
      Row{PillButton(
              p, "制作绳包", true,
              [state, bump, name_value, desc_value, version_value,
               author_value, contact_value] {
                if (state->project_path.empty()) {
                  state->SetMessage("绳包制作失败：尚未打开工程", true);
                  bump();
                  return;
                }
                core::TieLibManifest manifest;
                manifest.name = name_value->text;
                manifest.description = desc_value->text;
                manifest.version = version_value->text;
                manifest.author = author_value->text;
                manifest.contact = contact_value->text;
                const std::string out = state->project_path + "/build/" +
                                        manifest.name + ".tlb";
                const auto result = core::MakeTieLibPackage(
                    state->project_path, manifest, out);
                if (result.ok) {
                  state->SetMessage("绳包制作完毕，绳包已生成至 " + out +
                                        "（" +
                                        std::to_string(result.files) +
                                        " 个文件）",
                                    false);
                  state->show_make = false;
                } else {
                  state->SetMessage(result.error, true);
                }
                state->Refresh();
                bump();
              }),
          PillButton(p, "取消", false, [state, bump] {
            state->show_make = false;
            bump();
          })}
          .With(Spacing(10.0F)));
  return Card(p, std::move(cells), "tie-lib-make");
}

}  // namespace

std::shared_ptr<TieLibPageState> MakeTieLibPageState(
    std::string storage_root) {
  auto state = std::make_shared<TieLibPageState>();
  state->storage_root = std::move(storage_root);
  state->Refresh();
  return state;
}

[[huxerui::composable]]
huxerui::View BuildTieLibPage(const TieLibPageTheme& p,
                              std::shared_ptr<TieLibPageState> state,
                              std::function<void()> bump) {
  // Composition context (RootScreen): per-window file picker + task
  // scope for the 选择绳包 entry.
  auto picker = UseService<FilePicker>();
  auto tasks = UseTaskScope();
  auto make_name = UseState(TextEditingValue{});
  auto make_desc = UseState(TextEditingValue{});
  auto make_version = UseState(TextEditingValue{});
  auto make_author = UseState(TextEditingValue{});
  auto make_contact = UseState(TextEditingValue{});
  state->Refresh();  // disk is the truth; re-read on every build
  std::vector<View> rows;
  rows.push_back(
      Row{Text("绳包列表（内置 " +
               std::to_string(core::BuiltinTieLibs().size()) +
               " · 已安装 " + std::to_string(state->installed.size()) +
               "）")
              .Style(Style(15.0F, p.text, true))
              .With(Grow()),
          PillButton(p, "制作绳包", false,
                     [state, bump, make_name, make_version] {
                       if (make_name->text.empty() &&
                           !state->project_name.empty()) {
                         make_name = TextEditingValue::FromText(
                             state->project_name);
                       }
                       if (make_version->text.empty()) {
                         make_version =
                             TextEditingValue::FromText("1.0");
                       }
                       state->show_make = true;
                       bump();
                     }),
          PillButton(p, "安装绳包", true, [state, bump] {
            state->candidates = state->manager().ScanImportCandidates();
            state->show_install = true;
            bump();
          })}
          .With(Spacing(10.0F), CrossAlign(CrossAxisAlignment::Center)));
  rows.push_back(
      Text(state->project_path.empty()
               ? "可查看绳包信息以及删除绳包等。打开工程后可把绳包引用到"
                 "工程（绳包/ 目录），启用后构建时进文件清单。"
               : "当前工程：" + state->project_name +
                     "。引用把绳包复制到工程 绳包/ 目录，启用后构建时"
                     "进文件清单，停用保留副本但构建排除。")
          .Style(Style(12.0F, p.muted)));
  if (!state->message.empty()) {
    rows.push_back(Text(state->message)
                       .Style(Style(13.0F,
                                    state->message_is_error ? p.fail
                                                            : p.success)));
  }
  if (state->show_make) {
    rows.push_back(MakeCard(p, state, bump, make_name, make_desc,
                            make_version, make_author, make_contact));
  }
  if (state->has_pending) rows.push_back(PendingCard(p, state, bump));
  if (state->show_install && !state->has_pending) {
    rows.push_back(InstallCard(p, state, bump, picker, tasks));
  }
  for (const auto& builtin : core::BuiltinTieLibs()) {
    rows.push_back(BuiltinCard(p, state, bump, builtin));
  }
  if (state->installed.empty()) {
    if (!state->has_pending && !state->show_install) {
      rows.push_back(Card(
          p,
          {Column{Text("当前没有安装第三方绳包")
                      .Style(Style(16.0F, p.text, true)),
                  Text("内置基本库见上方卡片；点右上「安装绳包」，"
                       "选择 .tlb 文件安装第三方绳包。")
                      .Style(Style(13.0F, p.text_secondary))}
               .With(Spacing(6.0F),
                     CrossAlign(CrossAxisAlignment::Center))},
          "tie-lib-empty"));
    }
  } else {
    for (const auto& lib : state->installed) {
      rows.push_back(InstalledCard(p, state, bump, lib));
    }
  }
  return ScrollView(Column(std::move(rows))
                        .With(Spacing(10.0F), Padding(10.0F),
                              CrossAlign(CrossAxisAlignment::Stretch)))
      .With(Grow());
}

}  // namespace tiehuxer::tie_lib_page
