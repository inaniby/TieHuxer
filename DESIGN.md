# HuxerUI 结绳宿主重构 — 设计（P0）

方向（用户 2026-12-16 确认）：用 HuxerUI 0.7.1 一比一全功能重构结绳宿主
APK（com.tiecode.develop 4.7-alpha2），界面/导航/项目管理/代码编辑器/文件树/
设置/布局设计器按原版还原；编译运行接 Aster .t，不搬原版 libtiec_shared.so；
插件宿主、账号云、AI 助手、终端后置。包名已定 `com.inanib.aster`
（自有域名 inanib.com 倒写）。

原版实测依据：`reference/INVENTORY.md`（aapt2 dump resources/xmltree）。
量不到的标“待截图校准”，本文不编造数值。

## 1. 架构

```
TieHuxer/
  src/app.cpp            UI 层（HuxerUI 组件、页面、Palette 视觉常量）
  src/core/              纯 C++ 核心（不依赖 HuxerUI，主机可测）
    project_store.*      项目存储/模板/文件树/设置持久化
    highlight.*          .t 词法高亮分词（P0 自绘遗留，现仅主机测试覆盖）
    completion.*         .t 本地补全候选（关键字/类型/片段）
  src/editor/            Lib-CodeEditor 接入层
    sweetline_provider.* SweetLine 装饰 provider（改自官方 preview 示例）
    completion_provider.* 本地补全 provider
    compiler.*           编译器后端接口 + P0 桩（Aster 接入点）
  tests/core_tests.cpp   主机核心测试
  platform/android/      Java 壳（MainActivity/MainApplication）+ manifest
  tools/build-apk.sh     手动管线（复用 CircuitIDE：CMake/NDK+javac+d8+aapt2+签名）
```

核心/UI 分离的理由：项目格式、高亮、编译调度可在主机单测；UI 只持有
Model 状态并调用核心。后续布局设计器核心（ViewSpec/组件注册）同样进
core，与壳分离（与既有设计器核心设计稿 ~/workspace/tiedirect-designer-core/
的“核心与壳分离”一致，P4 实施时对接）。

构建：HuxerUI 0.7.1（~/workspace/toolchains/huxerui），minSdk 26、arm64、
targetSdk 36；Gradle 在本机不可用，沿用手动管线。签名 P0 用 debug key，
正式 keystore 待用户定（DECISIONS D-6）。

## 2. 页面与导航模型

原版 33 Activity + 插件动态页；重构收敛为单 Activity + 页面状态机
（HuxerUI 无多 Activity 需求，导航栈在应用内维护，后续可换
NavigationStack<Route>）。P0 已实现可导航骨架：

| 页面 | 原版对应 | P0 状态 |
|---|---|---|
| 启动页 | Splash（红底 #FF000B+启动图） | 红底+自绘标记+进入按钮；启动图/Lottie 待授权与校准 |
| 主页 | IPEMain：56dp 顶栏"结绳"、搜索条、项目卡 100dp 圆角 15dp、底栏 5 项+中央红 FAB | 已还原结构与实测色/尺寸；功能/文档/插件/登录为占位 |
| 新建项目 | CreateProject + SelectTemplate | 模板卡选择+名称+真创建；原版图标卡重叠表单/模板网格待 P1 细化 |
| 编辑器 | Domain：50dp 顶栏、左文件树抽屉、标签 40dp、符号条 37dp | 文件树+高亮预览/编辑切换+符号栏+保存+运行桩；抽屉化/多标签待 P1 |
| 设置 | AppSettings/ExtSettings：头部卡 120dp、开关行 60dp | 深色/行号/符号栏/字号真持久化；设置项清单待截图校准后补齐 |
| 布局设计器 | TieAppLayoutDesign | P4 |
| 欢迎页 | Welcome（黑底 Lottie 5 页） | P1（动画素材授权待定） |

视觉常量集中在 app.cpp `Palette`，全部取 INVENTORY 实测值：主色
#FF000B、背景 #F7F8F9（night #000000）、卡片 #FFFFFF（night #111111）、
主文字 #212121、次文字 #757575、分隔 #E8E8E8；编辑器色取原版
assets/themes/editor-light/dark.ref 全表（关键字浅 #DE3A49/深 #569CD6 等）。
图标原为自绘矢量等价物；2026-12-17 D-3 授权后原版界面素材
直接进包（见 §9 与 research/ORIGINAL-ASSETS.md）。

## 3. 项目存储格式

兼容原版模板目录结构（INVENTORY §4 实测）：模板 zip 内只有
`.gitignore` + `源代码/初始代码.t` + 空 `绳包/`，无工程元数据文件；
入口类 `启动窗口: 窗口`，`创建完毕` 内申请所有权限+弹出提示。

新工程创建生成同构目录：

```
<data>/projects/<项目名>/
  .gitignore          （.cache/.tiecode//build//绳包/安卓基本库，同原版）
  源代码/初始代码.t    （入口，[[...]] 长文本写法）
  绳包/               （依赖库目录）
  project.meta        （P0 自有元数据：name/template；原版 project.json
                        格式未证实，待真机样本确认后迁移，DECISIONS D-4）
```

P0 项目存应用数据目录（com.inanib.aster 私有目录）。原版用外部存储
（MANAGE_EXTERNAL_STORAGE）；是否迁到共享目录以便与原版互读，待用户定
（DECISIONS D-5）。导入原版工程（目录/zip）列 P1。

## 4. 代码编辑器（Lib-CodeEditor + SweetLine，用户 2026-12-16 定）

编辑器用 HuxerUI 官方 Lib-CodeEditor（org.huxerui.lib.codeeditor），
高亮用 SweetLine 引擎——与原版结绳同款（原版 sora 编辑器 + Sweetline
高亮，语法规则 tiecode.json 上游与原版 APK 内文件逐字节一致）。
原 P0 自绘预览/TextField 双模式已移除，core/highlight.* 仅保留主机
测试覆盖，不再进 UI 路径。

接入形态（构建不联网，全部本地克隆）：
- Lib-CodeEditor：huxerui_use_library 本地路径
  （~/workspace/projects/Lib-CodeEditor，HEAD 238c0cd），
  `#include <huxerui/codeeditor.h>`，target HuxerUI::CodeEditor。
- SweetLine 1.3.2（MIT）：FetchContent SOURCE_DIR 指向本地克隆
  （~/workspace/projects/SweetLine，d4b0d08），静态库
  SweetLine::sweetline_static 链接。
- 语法规则 resources/raw/syntaxes/tiecode.json 随包（上游原文件），
  SweetLineDecorationProvider 改自官方 preview 示例（去掉演示用
  gutter 图标/CodeLens，补 property 样式映射）：语法高亮、缩进线、
  折叠、彩虹括号、词高亮、TODO/FIXME 诊断、颜色内嵌、链接。
- 主题：EditorTheme::Light()/Dark() 为底，覆盖原版
  editor-light/dark.ref 实测色（INVENTORY §5：背景/行号/关键字/
  字符串/注释/字面量/函数/类/变量/运算符/选区/补全窗/诊断色），
  映射在 app.cpp TieEditorTheme。
- 设置接 EditorSettings：字号 editor_text_size、行号 gutter_visible；
  符号栏插入走 EditorController::InsertText；保存取
  Document::GetText() 回写文件；文件树切换换 Document 句柄。
- 补全：本地 provider（关键字/类型/结构片段/基本库入口，core/
  completion.* 候选表，前缀过滤），不是 IDE 服务补全；符号表补全
  随 Aster 编译服务（P2/P3）。

集成教训（2026-12-16 真机）：① SweetLine 按 document_key 文件名选
语法规则，key 必须带 .t 后缀，否则 loadDocument 返回空、高亮静默
失效；② CodeEditor controller 只能 attach 一次，离开编辑器页再进
须换新 controller；③ 手动管线须把 HuxerUI 资源包整个目录进
assets/huxerui/，resources.bin 只是索引，raw 载荷是独立文件。

未定/缺口：Lib-CodeEditor 组件许可 pending（发布前确认，DECISIONS
D-7）；.tly 规则上游缺失，.tly 暂无高亮；多标签/抽屉化/查找条
UI 待 P1 按原版规格补（CodeEditor 自带搜索能力）。

## 5. Aster .t 编译器接入

P0 为接口桩（core/compiler.h：CompileRequest/CompileResult/Diagnostic，
StubCompiler 校验入口存在性）。评估结论（research/COMPILER-ASSESSMENT.md）：
**推荐 aster 编成 arm64 PIE 可执行文件、以 lib*.so 命名打进 jniLibs、
extractNativeLibs=true、从 nativeLibraryDir exec**（targetSdk 36 下
合法路径），宿主 CompilerService 抽象封装，先 one-shot build-t-apk、
再升级常驻子进程 serve-t-apk --stdio。理由：aster 是“进程即隔离单位”
设计（守护每次构建 fork 子进程，624 处 static/thread_local 全局），
同进程重复调用未证明安全；静态链接进应用 .so 需 aster 侧库化改造且
无崩溃隔离，列二期。载荷：stdlib-t 1.1MB + 依赖库 4.0 + extra_java
0.4 + runtime/hal 0.5 + android.jar 9.5 + aster 本体约 8.7 ≈ 24MB 级
进 APK（压缩后小于此数），预算与首启解包策略待批（DECISIONS D-2）。
约束：不改 Aster 编译器本体；产物签名 v1+v2+v3 全签、默认事件不裁；
运行 = 编译出 APK 后触发系统安装（REQUEST_INSTALL_PACKAGES 已预留，
PackageInstaller/FileProvider P2 加）。IDE 服务面缺口（diagnose-t
结构化、complete-t、.t 格式化、release 签名参数）需 aster 侧增量，
逐项拍板。

## 6. 分期计划与验收

| 期 | 内容 | 验收 |
|---|---|---|
| P0 | 清点、设计、骨架五页可导航、真项目存储、APK 构建、虚拟桌面验 | 本文档 + INVENTORY + APK 哈希 + 截图 |
| P1 | 主页/新建/设置逐像素校准（截图对照）、欢迎页、编辑器抽屉化+多标签+IME 中文输入复验、导入原版工程 | 与原版同屏截图对照表；真机编辑中文输入通 |
| P2 | Aster .t 真编译接入、产物安装运行、诊断列表定位、构建日志页 | 模板项目在宿主内编译→安装→Toast「你好，结绳！」真机通 |
| P3 | 编辑器补全/格式化/查找替换/撤销栈、文件树增删改、项目设置/签名密钥页 | 主机测试+真机用例清单全过 |
| P4 | 布局设计器（组件面板/结构树/属性配置，设计器红 #E64646） | 设计出的布局生成 .t 并编译运行通 |
| P5 | 深色模式全量校准、插件/账号/AI/终端入口占位页、性能与包体积收口 | 对照清单关闭率、冷启/包大小实测 |

每期真机验证只用虚拟桌面、短时清理、不抢主屏；传包走文件下载路线
（sha256 一致才装）。

## 7. 已知偏差（P0 如实清单）

- 启动页无原版启动图/Lottie；主页底栏目的地页未实现；新建页未做
  图标卡重叠表单与模板预览图网格；编辑器非抽屉、单标签、无补全；
  设置项仅 4 项。以上均已排期，不冒充一比一完成。
- 原版开发版已过期（2026-12-07），截图对照可能受限，结论见 P0 汇报。

## 8. P1 实施记录（2026-12-16 D-2–D-9 全按推荐批准后）

- 页面校准按 research/P1-CALIBRATION.md 39 项偏差逐项修：底栏 5 目的地
  （功能/文档/插件/设置/登录）+ 中央 FAB 菜单弹窗（新建/导入/安装插件/
  官方网站/捐赠）、新建图标卡 80×85 与表单卡重叠 + 模板网格页、设置头部卡
  120 + 分组行 60、主页搜索条/项目卡规格、二级页 45dp 浅底顶栏、编辑器
  50dp surface 顶栏。无后端目的地（账号云/社区/捐赠）为本地形态占位并
  明示未接入，不冒充。
- 编辑器：DrawerLayout 左抽屉文件树（标题 45/底栏 50）、多标签（40dp +
  2dp 主色指示条，core/editor_tabs 策略：重开激活、脏标签关闭提示
  保存/放弃/取消，切换保留各自 Document 与未保存状态）、查找/替换条
  （两行 36dp，接 CodeEditor Search/FindNext/Replace API）。
- 存储 D-5：共享 /sdcard/AsterIDE 优先，私有项目复制迁移不删除；
  MANAGE_EXTERNAL_STORAGE 经 Java 壳跳系统授权页，无权限回退私有目录。
  导入工程用自研最小 ZIP 读取（core/zip_import，stored+deflate，
  防路径穿越；Lib-Archive 无 LICENSE 不引入），从 AsterIDE/import 取 zip。
- 深色 D-8：跟随系统 DayNight + 设置三档（跟随/浅色/深色），Palette 与
  MaterialTheme 同源解析，编辑器主题随之切换；P0 dark_theme 键自动迁移。
- 编译 D-2 本期只备不装：CompilerService + CompilerPayload 布局探针、
  tools/package-payload.sh 骨架，24MB 载荷 P2 注入。
- 欢迎页 5 页黑底原版标题/介绍文案；动画资产为自制 Lottie JSON
  （resources/raw/anim/welcome.json，纯矢量），原版资产不进包（D-3），
  授权后可替换。Lib-Lottie/Lib-Icons 接入以 0.7.1+arm64 探针结论为准，
  见 P1 汇报。
- P1 包：4,654,659 B，sha256 f4ed518e…，v1+v2+v3 全签；主机测试
  51 checks 0 failures。真机（gadget 单脚本合并调用，实际因脚本路径/
  截图路线失败共数次调用）：下载 sha 一致安装、冷启 124–188ms、
  /sdcard/AsterIDE/projects 迁移可见（项目「1」）、虚拟屏帧流抽帧
  见浅色 UI 与启动红屏、主屏前台最终一致、夜模式已恢复。
  未 conclusively 验证：多标签切换未保存保留、抽屉/查找条坐标点按
  命中、欢迎 Lottie 播放画面、深色跟随画面、中文组合输入（仍未验）。

## 9. P1 完善轮记录（2026-12-17，D-3 授权后）

- 原版界面素材直用：58 文件（图标 SVG 化、启动图、模板预览、
  欢迎 Lottie、编辑器 .ref、launcher 图标），来源表
  research/ORIGINAL-ASSETS.md；Lib-Icons 链接移除。welcome_page2
  为内嵌图片层动画，Lib-Lottie 真机黑帧，改提取内嵌 PNG 静态
  显示；welcome2/day2night 与话题/热榜 selected 大图未进包
  （理由见来源表）。
- 校准清单 39 项按已修/剩余重写（research/P1-CALIBRATION.md）；
  原版虚拟屏截图新证据：主页为 2 列项目网格、标题「项目」、
  底栏图标-only 且 FAB 在右端（与 INVENTORY fabAlignmentMode=
  center 不符，以真机截图为准已改）。
- 顺手项：主页项目长按菜单（重命名/导出 zip/删除确认）、文件树
  新建文件/文件夹/重命名/删除确认、设置「重看欢迎页」确认存在；
  ZIP 导出自研 stored 写出可往返导入。核心层主机测试 51 -> 77。
- Debug 探针 logcat tag TieHuxerProbe（release 编译掉）记录
  page/dark/welcome/tabs/active/dirty/drawer/find 等状态迁移；
  虚拟屏验证脚本 TieHuxer/tools/vd-verify.py（scrcpy server
  new_display + python 视频/控制 socket，帧抽取与像素统计）。
- 真机判定：多标签未保存保留、抽屉/查找条点按、欢迎 Lottie
  播放（page2 静态图、page5 小幅帧差）、深色手动与跟随系统
  （像素均值 34 vs 240）均已判定；中文组合输入仍未验。
- 包：5,521,537 B（P1 基线 4,654,659 B，+866,878 B，主要为
  原版 Lottie/话题热榜 PNG/启动与空状态图），sha256 b630942b…，
  v1+v2+v3 全签（apksigner --min-sdk-version 21 核 v1）。
