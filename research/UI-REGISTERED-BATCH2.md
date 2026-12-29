# 登记保留项第2批

日期：2026-12-18。工程 `TieHuxer/`，清单 `research/UI-ALIGN-AUDIT.md`
（已逐项更新状态）。判定包见文末。主机 checks：507（基线 503，
新增 4：颜色分组 8/8、工程 kind 映射、模板类型），0 failures。
真机：Termux gadget 全程 offline（last_seen 09:37Z），虚拟屏判定
未跑；`TieHuxer/tools/vd-batch2.py` 已备好一键判定（第1批尾巴+
本批逐项+深浅像素），gadget 恢复后跑。只动自建工程，未动原版数据。

## 销账（实现完成，待真机判定）

- **UI-042 文档 WebView**：官方 Lib-WebView 接入（CMake PATH 本地
  checkout、`InstallWebView` hook、Android Java 适配类进 dex、
  INTERNET 权限+cleartext）。文档页加载结绳官网
  https://tiecode.qiplat.com/（原包 DEX 字面量 http 同域），
  前进左/后退右接 controller，系统返回先退网页历史，加载失败
  toast+探针。dex 内含 HuxerUIWebView 已核。
- **UI-022 中央菜单后端（捐赠除外）**：官方网站→内嵌浏览器开
  书契官网 www.qiplat.com（原版 tip_browser 文案）；导入工程→
  系统文件选择 .zip 走 ImportProjectZip（成功/失败用原版文案
  「导入工程成功/失败」），import 目录兜底；安装插件→插件页
  打开导入卡，新增「选择插件包」文件选择 .rmx/.zip 复制进
  import 后走同一检查/批准流。搜索命令「打开网址/URL」补
  dialog_bottom 输入框开内嵌浏览器，「结绳教程文档」开官网。
  **捐赠保留**：原版为云账号 sponsor 流程（DEX userSponsor），
  无账号后端（UI-041）做不了，文案改「捐赠需登录结绳账号，
  暂未接入」。
- **UI-037 主题颜色分组**：ExpandableListView 形态（SD-37）：
  组行 50、箭头 50×50 padding 10、组名 16sp 粗左距 10；子行
  42、名 15sp 左距 20、色块 180 满高右距 15。分组按 .ref
  段 general/basic（各 8 槽，core/editor_theme 新增 group 字段
  +主机测试），组名「通用/基础」为登记偏差（原版组名未截到，
  截帧需进原版 AdjustEditorTheme，本轮 gadget 离线）。默认
  两组展开，点组行折叠/展开。
- **UI-003 横屏**：`UseWindow().ClientSize()` 判横屏。主页顶栏
  +底栏并排一行 56、标题「书契」、底栏纯文字 35 五项、FAB
  gone（INVENTORY §3.3/SD-54）；中央菜单 450 宽靠右、卡高
  压缩（70/70/40，总高约 260 口径）；启动页 land 图
  ic_splash_land、ICP 15sp。虚拟屏旋转判定待 gadget。
- **UI-016 卡宽**：按实际窗宽均分（ClientSize），不再写死
  411.4。**UI-020/UI-055 锚点**（及标签/文件树菜单、创建页
  类型下拉）全部按实际窗宽高 clamp/缩放。
- **UI-015 工程类型图标**：project.meta 新增 project_type 字段
  （创建时按模板记录），core `ResolveProjectKind` 映射+主机
  测试。安卓/Linux 保持帧证粉盒+红 APP 徽标，网页蓝盒徽标；
  Python/自定义无类型字段仍登记。搜索结果图标对齐卡片粉盒。
- **UI-007 启动**：ICP 改 textColorPrimary（随主题）、去点按
  跳过（原版无此声明）、land 15sp。时长 2.6s 保留（真机冷启
  2.6–3.6s 下限，登记）。
- **UI-024 搜索输入框**：去自创图标，输入区按 dump bounds
  左 49.9/右 24.7/高 36.2（y60.2）。底色/圆角无帧保留。
- **UI-008 使用须知**：开始探索按钮 margin 双叠加已修
  （40→20）。QiCheckView 勾选形态无原版首启帧（不能清原版
  数据截）保留。
- **UI-055 长按菜单**：项/顺序按 SD-50 strings 补「转到实现/
  代码重构」（转到定义/转到实现/查找符号/代码重构/查找引用/
  重命名/代码生成+设计布局/添加事件/在终端运行），锚点按
  实际屏宽。动作后端未接入、原版长按帧未截，保留。
- **UI-058 三点子菜单**：项目操作（保存/备份项目 zip/分享
  源码导出 zip/打开工程回主页）、小工具（颜色选择→编辑器
  主题页/路径选择→文件选择插入文件名）二级菜单已接，形态
  沿用浮动卡（原版子菜单帧未截）；分享为导出非系统分享，
  登记。
- **UI-061 运行配置**：当前配置行 ✓+主色标记（原版有无标记
  未量到，登记）；更新到设计器/还原异常信息仍未接入。
- **UI-054 补全窗**：副字改次色；行高 62/字号无原版补全帧
  保留。**UI-025 搜索工程结果**：卡几何对齐命令卡（图标
  50/高 80/左距 9.9），形态无原版帧保留。

## 保留（明说）

- **第1批尾巴**：gadget 离线，装无缎带包/浅色编辑器沉浸像素/
  清理 Batch1Verify 未做；vd-batch2.py 首段即清理+浅色编辑器
  沉浸判定，恢复后一并跑。
- **UI-028/UI-057**：探针脚本此前已修，vd-batch2 含
  type_dropdown/edit_menu_no_undo 重跑项，gadget 离线未重跑。
- **UI-063 终端三问题**：代码侧此前已处理（短提示符/折行/
  键栏内距 12），vd-batch2 含终端判定，未真机判定。
- **UI-010 欢迎**：welcome2 层原版 invisible、指示点 gone，
  缺失与原版视觉等价；page2 内嵌图片 Lottie 黑帧未在 SDK
  0.8 复验（怕黑帧回归，未换），跳过/开始显隐时机无首启帧。
- **UI-046 选择文字栏/UI-064 构建日志面板**：原版帧未截到
  （选择态需在原版工程内编辑、面板帧需原版构建），保留。
- **UI-020 行高**：36（菜单校准保留）vs 帧量 42 冲突，待
  用户同屏定档。
- **UI-035/UI-041/UI-044**：需用户拍板/P3–P5，按任务明说
  保留不硬做（自有功能行去留、登录账号体系、插件执行层）。

## 包

- debug `TieHuxer-debug-b6f209f9.apk`（24,602,387 B，sha256
  `6ca1779ba065f33ec8de2e47a85b95eb7b0832735259f3681bf22d46d82d43bb`）
- 无缎带 `TieHuxer-noribbon-5724563e.apk`（22,595,347 B，sha256
  `7e660448e73f67513f84206280571534e68dd384eb2c6f0483e2e2af269727d8`）
- 双包 md5 后缀，apksigner v1/v2/v3 全 true，REUSE_PAYLOAD
  复用已发货 c1430c4 载荷。主机 180+206+28+64+29=507 checks
  0 failures（dist/host-tests-batch2.log）。
- 真机判定未跑（gadget offline）：装包、vd-batch2.py 全项、
  横屏旋转、深浅像素均待 gadget 恢复；主屏未动。

## 真机判定（2026-12-18 19:27 用户批准解包运行判定脚本）

包 TieHuxer-noribbon-5724563e 已装机，虚拟屏判定，主屏 Aura 未变，
自建 Batch1Verify/Batch2Verify/Batch2Fix 已清理，主题恢复浅色。

- PASS：batch1_cleanup、home_cards、editor_light_open、
  run_config_current_mark、longpress_items、type_dropdown（UI-028）、
  theme_groups/theme_group_collapse（UI-037）、docs_browser（UI-042）、
  center_menu_items、search_commands/search_project_result。
- 首跑 FAIL 经针对性复测 PASS（探针问题）：dots_menu/
  dots_project_submenu/dots_tools_submenu/terminal_open（UI-063）
  坐标点按未中，改按 content-desc 点按后全过；donate_wording
  延长捕获后过；edit_menu_no_undo（UI-057）首跑菜单未打开，
  按描述点按打开（重做/粘贴/查找/替换/跳转在场）后无撤销行过。
- 沉浸/深浅像素（录制帧量测，screencap -a 只回主屏帧）：
  home status=topbar=247.0、editor_light status=topbar=253.0；
  深色切换 body 247.2→2.8、恢复 247.2，主题已恢复。
- 未判定：window_size_probe（Release 包 probe 日志为空）、
  UI-003 横屏旋转（判定脚本未含、虚拟屏固定竖屏）。
- 脚本修复：vd-batch2.py 入口原直调 scenario() 未启虚拟屏，
  已改注册 SCENARIOS+vd.main()；新增 vd-batch2fix.py、
  vd-editmenu.py 针对性复测。
