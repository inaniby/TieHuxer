# 登记保留项第1批（UI-002/034/038/039/040/050/062 + 2026-12-18 五截图并入）

日期：2026-12-18。工程 `TieHuxer/`，清单 `research/UI-ALIGN-AUDIT.md`（已逐项销账）。
判定包：debug `TieHuxer-debug-cd5a8255.apk`（24,479,507 B，sha256
`0c30ca5f8eff3f5f8c3132086c5da24f8bb48b8a809cc507de00cdb73b5c45ff`）虚拟屏逐项；
无缎带 `TieHuxer-noribbon-c3caa50e.apk`（22,501,139 B，sha256
`e1b334b886ddd6b98c4f7dd5d8f85f0c6892ba1d957f9928be4af73b9df6372d`）。
双包 md5 后缀，apksigner verify（--min-sdk-version 21）v1/v2/v3 全 true。
主机 checks：176+206+28+64+29=**503 checks, 0 failures**（基线 473，新增 30：
editor_theme/行距/颜色覆盖持久化/懒加载树/制作绳包往返/内置插件拒绝卸载禁用）。

## 逐项

- **UI-038 字体选择+行距弹窗**：字体行开 dialog_bottom 选择表（默认字体/系统字体，
  每行「我是字体」以该字体预览，选中红 ✓）；行距行开「输入行距」弹窗
  （hint「输入编辑器文本行间距」，校验 0.5–3，值格式 `1` 非 `1.0`）。
  真机：font_sheet_preview/font_restored_default/spacing_dialog/spacing_saved_1_5 PASS，
  行距已恢复 1。
- **UI-039 取色弹窗**：16 颜色槽（core/editor_theme，.ref 深浅默认），点行开
  dialog_bottom：输入行高 40（marginTop 20）、色块预览宽 120、1px 分隔线、
  代码预览区（Consolas 三行 .t 示例 + 当前色）、恢复默认/直接退出/保存三钮。
  保存写 `settings.editor_colors` 持久化并即时进编辑器主题；恢复默认清覆盖。
  真机：color_dialog PASS，改 #FF0000 保存 PASS（预览 #FFFF0000），恢复默认 PASS。
  卡高按 SD-38 360 组装（预览区 148+各段），真机量得保存钮 y834–884/50 高；
  整卡精确 360 未单独量到（标题 bounds 命中底层行），登记为近似。
  无单独「是否保存当前主题？」确认步，直接退出/保存用原版文案族。
- **UI-040 列数 deferred**：保留原版文案「设置成功，下次启动生效」，主页改用
  启动快照 `applied_project_columns`，选择只持久化。真机：columns_toast PASS，
  选 3 列后主页卡宽仍 172.6dp（2 列）PASS，已恢复 2 列。
  选择形态仍底部表 1–4 列（原版疑滚轮，无帧，登记）。
- **UI-050 右抽屉骨架**：DrawerLayout EndDrawer（gravity end 全高），标题栏 45
  「右侧工具页」，Git/AI 两工具页 + 底栏 50 切换，返回键先关右抽屉；
  三点菜单 Git 项开右抽屉。内容「Git/AI 工具页暂未接入」登记。
  真机：right_drawer_git/right_drawer_ai_tab PASS。
- **UI-062 制作绳包**：绳包管理页「制作绳包」入口 +「输入绳包信息」表单
  （名称/描述/版本/作者/联系方式，原版标签与 placeholder），打包当前工程
  `源代码/依赖库/extra_java/extra_xml`（不嵌套 `绳包/`、不带 build/.tiecode）
  为 ZIP + 根 `lib.json`（name/description/version/author/contact，project 可选）。
  输出 `<storage>/export/<name>.tlb`（宿主选择，原版输出路径未核实，登记）。
  真机：make_lib_entry/form/done/file PASS，生成 639 B、3 文件；主机往返
  Inspect/Install PASS。
- **UI-034 软件主题接回**：设置外观组加「软件主题」行（副题「设置软件的主题」，
  值 默认暗色/默认亮色/跟随系统），接回原死代码选择表，跟随系统可达。
  真机：software_theme_entry/theme_sheet_follow_system PASS。
  偏差登记：原版真机帧外观组无此行（静态 strings 有「软件主题」），行位为宿主决定。
- **UI-002 Consolas**：原版 `assets/fonts/consolas.ttf`（96,772 B，name 表
  Consolas）进 `resources/raw/fonts/`，包内 `assets/huxerui/app/raw/fonts/consolas.ttf`；
  编辑器默认字体=Consolas，系统字体可选，加载失败回退等宽并探针日志。
  真机字体表预览 PASS，无 consolas_load_fail。标题字体 ali/pang 未引，登记。

## 并入截图项

- **中央菜单灰边**：`ic_main_bottom_menu_web.svg` 的 #e8e8e8 大圆（opacity .6）
  与 `ic_main_bottom_menu_plugin_install.svg` 两条 #e8e8e8 描边删除（浅色近不可见、
  深色成灰圈/灰描边）。深色像素：官方网站图标框红 2972/灰 30，安装插件红 2070/灰 7
  （标签文字灰已排除）；浅色：红 2884/灰 116、红 2043/灰 62。无灰边 PASS。
  导入工程票面灰保留（票面本色，用户未指）。浅色与原版素材略有差，登记。
- **模板两列**：Flow 固定 201 宽卡在真机折成单列，改显式配对行 + Grow 宽，
  卡高 300、标题 12sp/30 不变。真机 bounds：空工程 (1.9,53.0)-(203.8,353.1)、
  MD (207.6,53.0)-(409.5,353.1)，同行两列 PASS（深色；浅色首轮同值 PASS）。
- **沉浸式**：根因 Java 壳透明栏 + HuxerUI 根背景 `background` 与顶栏 `surface`
  不一致。改逐页不透明栏色（状态栏=顶栏色、导航栏=底栏色，图标深浅适配）：
  主页 background/surface，创建/编辑器/文档/终端 surface/surface，其余
  surface/background，欢迎 splash。深色像素：创建 status 20.9/topbar 16.0/nav 13.6，
  编辑器 16.6/16.0/13.6，融合 PASS。浅色创建 247.4/253.0/239.3 PASS，
  浅色编辑器见判定日志 vd-pixel（同口径）。
  编辑器符号栏在导航栏上方，导航栏同 surface 色。
- **绳包黄立方体**：`ic_project_framework_lib.svg` fill currentColor（树内无 tint
  成黑）改烘 `#f4d227`。深色抽屉像素：安卓基本库行带黄 1515px（x70–94），
  上一行 0。绳包管理页无立方体图标（文字钮），无可换处。
- **打开慢**：`ListFiles` 递归扫全工程含绳包子树（79 .t + 48 依赖 + extra_java，
  共享存储 FUSE）。改懒加载：`绳包/<库>/<子目录>` 只列节点不下钻，展开时
  `EnsureTreeChildren` 按需扫（探针 tree_lazy_load）。OpenProject 分段探针：
  稳态 materialize 0ms / listfiles 4ms / total 5ms。
  计时（点卡→编辑器可见，含 dump 轮询开销）：旧包 noribbon-8adfc144 首开 5.07s
  （二开探针导航失效未见，不作数）；新包首开 3.94s、浅色二开 2.35s。
  诚实口径：OpenProject 本体 5ms，剩余秒级是编辑器首帧/装饰 + 探针轮询，
  非树扫描；首开物化拷贝（依赖库约 4MB）仍在首开路径，未做异步/延迟拷贝，登记。

## 插件架构登记（用户 16:21–16:24）

已登记 `research/PLUGIN-INTERFACES.md` §17 与 `~/workspace/tiehuxer-plugin-design/DECISIONS.md` THP-13：
内置「结绳中文系列项目管理器」随 APK 内置、走同一插件接口不硬编码特例；
内置插件不允许卸载/删除，插件页不提供删除/卸载菜单项（根本没有），文件被删
启动自动恢复。现状核对：插件页五张内置卡无卸载菜单（符合），
`UninstallPackage/SetEnabled` 对 `tiehuxer.builtin*` 具名拒绝已落地+主机测试；
缺口：内置卡仍硬编码数组未走注册表、构建执行未抽象 project.toolchain、
绳包管理未声明为内置贡献——列 §17，不阻塞本批。

## 清理与恢复

只动自建 Batch1Verify 工程与 export/Batch1Verify.tlb，第一轮判定后已删并恢复
浅色（原状默认亮色）、列数 2、字体默认、行距 1、颜色覆盖已清。
第二轮像素判定在浅色编辑器帧解码中途 Termux gadget 掉线（offline），
editor_light/drawer_light 像素与第二轮清理（删 Batch1Verify、确认浅色）未回读确认，
无缎带包已出包全签但未装机（debug 包在机）。gadget 恢复后需补：删
`/sdcard/AsterIDE/projects/Batch1Verify`（若残留）、确认主题浅色、装无缎带包。
虚拟屏判定，主屏未抢（main_before/after 为启动器/用户前台）。
探针教训：h264 帧提取 %03d 命名超 999 帧后词典序取到第 999 帧（像素全同），
本批像素改 %05d+数值序；screencap -a 只出主屏、-d 要 SurfaceFlinger 64 位 id。
