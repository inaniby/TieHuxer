# HuxerUI 官方 Lib 库 × 结绳 APK 功能映射审计

- 日期：2026-12-16
- 对象：结绳宿主 `com.tiecode.develop` 4.7-alpha2 重构（新包名 `com.inanib.aster`，HuxerUI SDK 0.7.1，Android arm64，minSdk 26）
- 依据：官网库清单 https://huxerui.org/docs/libraries/ （2026-12-16 查）、各库浅克隆只读审计（`~/workspace/projects/Lib-*`，HEAD 见 §2）、`~/workspace/apk-analysis/APK-REPORT.md`、`reference/INVENTORY.md`、`research/COMPILER-ASSESSMENT.md`
- 标注：**实证**=源码/CMake/example 直接读到；**声明**=README/官网声称未实跑；**未核实**=本次没验。本次未构建任何库、未跑其测试，成熟度按代码/测试/文档规模判断；浅克隆看不到提交历史。

## 0. 结论先行

1. 用户判断基本成立：官网现列约 40 个官方库，编辑器、终端视图、Lottie、WebView、Markdown、图标、Git、插件、AI、JS 运行时都有现成库，P0「终端/插件/账号/AI 后置」的理由大半消失。**但有三处不能按字面理解**（见下），这三处正是剩余硬骨头的主体。
2. **终端**：Lib-Terminal 在 Android 上**不是真 PTY shell**。Android 只有注册命令会话与自带字节传输，`OpenShellAsync` 明确返回 Unsupported。库解决 VT 仿真/渲染/IME，Android 上进程怎么跑（PTY 后端、ELF 载荷投放、特殊键条）仍要自研；接口 `TerminalBackend` 已留好，不需 fork 库。
3. **插件**：Lib-PluginKit 是真代码、Android 有进程池实证，但它是**全新 C++ 原生插件体系**（`plugin.json`+`plugin.so`），**不能兼容结绳 `.rmx`**（签名 APK+DEX+Rapid 扩展点）。JS 插件同理：Lib-JSRuntime 是 QuickJS/TSX 运行时，跑不了 Rhino+RapidJSBridge 的旧 JS 插件。要旧生态兼容必须另建宿主；用官方库等于新体系、旧插件重写。
4. **账号云/AI 后端**：Lib-AgentKit 让 AI 助手可做（自带 key 直连模型厂商），Lib-SecureStorage 可存 token/key，Lib-WebAuth 只解决标准 OAuth；结绳自有账号协议（`com.qiplat.cloud`）与「登录后用官方 AI」的服务端，库里没有，做不了的部分是后端，不是客户端。
5. **许可两个雷**：Lib-CodeEditor 组件许可 **pending**、Lib-Archive **无 LICENSE 文件**（自有代码许可未声明）。其余审计库本体 MIT（第三方组件各带许可，见 §2）。分发前这两个必须向作者确认。
6. **SDK 兼容无人声明 0.7.1**：最接近的是钉 0.7.0 的 Icons/ColorPicker/WebAuth/SecureStorage；多数钉 0.5.5 或声明 0.4.0。每个库接入前都要做一次 0.7.1+arm64 编译探针，不能凭 preview 的 android 脚手架认定真机跑过。多个库在 configure 时 FetchContent 拉依赖（版本+SHA 基本钉死），离线/手动管线需预置缓存或改本地路径。

## 1. 官网官方库清单（与结绳相关部分）

官网分四组：UI/编辑器/文档、图形/媒体/捕获、AI/插件/运行时、数据/存储/工作流、系统/连接/硬件。Release=有 GitHub 发布，Source=只有源码。本次克隆审计 16 库（含已在集成的 CodeEditor 与 SweetLine 非官方库）。

| 组 | 相关库 | 官网可用性 |
|---|---|---|
| UI/编辑器/文档 | Lib-CodeEditor、Lib-Terminal、Lib-WebView、Lib-Markdown、Lib-RichEditor、Lib-Icons、Lib-ColorPicker、Lib-Interaction、Lib-CSS、Lib-NodeEditor、Lib-DataTable、Lib-Charts、Lib-PDF、Lib-Office、Lib-Formula | CodeEditor/Markdown/WebView/RichEditor/PDF/Office/Charts 为 Release，其余 Source |
| 图形/媒体 | Lib-Lottie、Lib-Media、Lib-QRCode、Lib-Camera 等 | Lottie 为 Source |
| AI/插件/运行时 | Lib-AgentKit、Lib-PluginKit、Lib-JSRuntime、Lib-A2UI、Lib-RemoteRender | 均为 Source |
| 数据/存储 | Lib-SQLite、Lib-Archive、Lib-Git、Lib-SecureStorage、Lib-WebAuth | SQLite/Archive 为 Release，其余 Source |

未克隆但可能相关的：Lib-Interaction（按压涟漪等动效，结绳强动效）、Lib-CSS（主题）、Lib-NodeEditor（节点图，布局设计器无关）、Lib-RemoteRender（PluginKit 返回 View 的契约需要）、Lib-PDF/Office/Formula（文档/公式，低优先）。本地 `~/workspace/projects/HuxerUI/README.md` 的库表较旧，缺 Terminal/Icons/CSS/Interaction 等，以官网为准。

## 2. 逐库审计表

接入方式统一为 CMake `huxerui_use_library(app TARGET HuxerUI::<Name> PATH/URL+TAG/COMMIT)`，头文件 `<huxerui/<name>.h>`。Android 实证强度：强=有平台代码/交叉编译测试；中=有 android example/CMake 分支；弱=仅声明或空脚手架。

| 库 | 版本 / HEAD | target | Android | 许可 | SDK 声明 | 备注 |
|---|---|---|---|---|---|---|
| Lib-CodeEditor | 0.1.0 / `238c0cd` 12-16 | `HuxerUI::CodeEditor` | 中强：preview android、CMake 链 `log`、源码 `__ANDROID__` 分支 | **pending，无 LICENSE** | `find_package(HuxerUI 0.4)` | 约 30k 行、测试 14k 行；本体不带高亮，靠 decoration provider 接 SweetLine（MIT，上游 tiecode.json 与原版逐字节一致） |
| Lib-Terminal | 0.1.0 / `16b9225` 12-14 | `HuxerUI::Terminal` | 命令/传输可用，**shell Unsupported**；platform/android 无原生代码 | MIT；libvterm MIT、utf8proc 原许可 | mcpp 钉 0.5.5 | 见 §4 专节 |
| Lib-PluginKit | 0.1.0 / `996cf5e` 12-14 | `HuxerUI::PluginKit` | 强（代码）：4 私有 Service 进程池、Binder/socket IPC、verify_android.py；无 Android CI，未实跑 | MIT；依赖 nlohmann_json、Lib-Archive（钉 commit） | 不钉；Android 要 static SDK+`c++_shared` | 见 §5 专节 |
| Lib-Lottie | 0.1.0 / `ae39002` 12-13 | `HuxerUI::Lottie` | **强**：CMake ANDROID 分支编 frame_presenter、链 jnigraphics、ThorVG CPU 渲染 | MIT + ThorVG MIT | README 0.4.0，mcpp 0.5.5 | 只支持矢量关键帧 JSON；表达式/外置图片/字体/`.lottie` 不支持且可能静默忽略 |
| Lib-WebView | 0.1.0 / `6e94a97` 12-13 | `HuxerUI::WebView` | **强**：真 Java 实现（系统 WebView）+ preview 截图 | MIT | Linux 需 ≥0.5.0，无 mcpp | bridge 只有固定 `huxerui.postMessage`；DOM storage 未开；禁 file/content access 与混合内容；无下载/文件选择/自定义 UA API |
| Lib-Markdown | 0.3.1 / `6c5fa66` 12-15 | `HuxerUI::Markdown` | **弱**：无 android example、CMake 无 ANDROID 分支；纯 C++/MD4C 无平台头，可移植性判断高（未实证） | MIT + MD4C MIT | README 0.4.0，mcpp 0.5.5 | CommonMark+GFM、增量/流式、虚拟化；只读渲染，图片/链接激活应用自备，公式默认等宽源码回退 |
| Lib-Icons | 0.1.0 / `d251cf3` 12-14 | `HuxerUI::Icons` | **强**：平台表 Supported、交叉编译测试、run_android_tests.py | MIT + Lucide ISC + Feather 派生 MIT | mcpp **0.7.0** | 2,194 个 Lucide v1.91.0 图标，逐图标死剥离；调运行时注册表会拉入全目录（191KiB） |
| Lib-ColorPicker | 0.1.0 / `1198dde` 12-15 | `HuxerUI::ColorPicker` | **强**：同 Icons | MIT，无依赖 | mcpp **0.7.0** | 色彩空间转换/WCAG/复合选色器；无屏幕取色，只有钩子 |
| Lib-SQLite | 0.1.1 / `a218ab0` 12-13 | `HuxerUI::SQLite` | 中：平台表 Supported、preview android；CMake ANDROID glob 为空 | MIT + SQLite 公有领域 | mcpp 0.5.5 | SQLite 3.53.4 amalgamation 9.1MB 静态编入，arm64 增量未实测；无加密、禁扩展 |
| Lib-Archive | 0.1.1 / `badfa77` 12-14 | `HuxerUI::Archive` | 中弱：preview android、CMake ANDROID glob 为空、无平台声明 | **无 LICENSE，自有代码未声明**；libarchive/zlib/zstd 各自许可 | mcpp 0.5.5 | ZIP/TAR/gzip/zstd 读写，7z/RAR 等可选；解包拒链接/不安全路径；建议 ZIP-only 压载荷 |
| Lib-Git | 0.1.0（mcpp 0.1.1）/ `fafac0d` 12-14 | `HuxerUI::Git` | **强（代码路径）**：Android 自动拉 mbedTLS 作 TLS；平台表核心功能全 Yes | MIT + libgit2 GPLv2 带链接例外 | 0.5.5 | 底层 libgit2 1.9.7 非自研；Android 无 SSH（默认关）、无 LFS/交互 rebase、凭据不保存 |
| Lib-RichEditor | 0.1.0（mcpp 0.1.1）/ `21a5eca` 12-14 | `HuxerUI::RichEditor` | 中弱：preview android 脚手架、CMake ANDROID glob 为空、无平台声明 | MIT + SweetLine 等 MIT | README 0.4.0，mcpp 0.5.5 | 富文本文档编辑（非代码）；依赖钉版 Markdown+nlohmann_json+内置 SweetLine；体积/依赖重 |
| Lib-AgentKit | 0.1.0 / `1d3f11f` 12-15 | `HuxerUI::AgentKit` + `::AgentKitRuntime` | 中：x86_64 模拟器实跑记录，**arm64 只构建未实机** | MIT | mcpp 0.5.5，验收记录 SDK 0.5.0 | 自带 key 直连五家模型方言；视图层拉 Markdown/RichEditor 钉版；无 README，API 变动风险 |
| Lib-JSRuntime | 0.1.1 / `80f5592` 12-14 | `HuxerUI::TSX`（别名 JSRuntime/QuickJS） | **弱**：无 Android 代码/示例，README 明说未验证；quickjs-ng 纯 C11，mcpp 声明 android 链 dl/m，判断大概率可编（未证实） | MIT（QuickJS MIT） | mcpp 0.5.5，验证记录 SDK 0.4.0 | TSX UI 运行时+裸 QuickJS wrapper；单线程应用线程 |
| Lib-WebAuth | 0.1.0 / `845e897` 12-15 | `HuxerUI::WebAuth` | **强**：Custom Tabs 全套 Java + JVM 单测 | MIT | mcpp **0.7.0** | RFC8252 OAuth+PKCE，只拿授权码；依赖 androidx.browser 1.8.0；回调 intent-filter 应用自声明 |
| Lib-SecureStorage | 0.1.0 / `2143fac` 12-14 | `HuxerUI::SecureStorage` | **强**：AndroidKeyStore 混合加密真实现 + Android 测试分支 | MIT | mcpp **0.7.0** | 上限 64KiB；生物识别要求宿主 Activity 为 FragmentActivity（HuxerUI 0.7.1 宿主父类未核实）；依赖 androidx.biometric 1.1.0 |

共性：四库 Android 库模块 minSdk 23、compileSdk 36，与项目 minSdk 26 无冲突；但手动管线（非 Gradle）接入带 Java 代码的库（WebView/WebAuth/SecureStorage/PluginKit）要把其 Java 源码/AAR 与 manifest 条目并进现有 javac+d8+aapt2 管线，并处理 androidx 依赖 jar 的来源——这是集成工作量，不是零成本。

## 3. 功能映射表

判定：✅ 库/核心直接覆盖；⚠️ 库覆盖一部分、余下自研；❌ 库帮不上、自研或后端缺失。

| 结绳功能 | 映射 | 判定 | 说明 |
|---|---|---|---|
| 代码编辑器（高亮/补全/查找/多标签） | Lib-CodeEditor + SweetLine tiecode.json | ⚠️ | 编辑器本体/补全 UI/查找/装饰齐；.t 高亮靠应用侧 provider；补全数据源（IDE 服务）仍缺，见编译行。许可 pending |
| 文件树 | 核心 `TreeView` | ⚠️ | 展开/选择/激活齐；文件图标、增删改菜单、拖拽自研 |
| 终端 | Lib-Terminal + 自研 PTY 后端 | ⚠️ | §4 |
| 欢迎页 Lottie / 深色切换动画 | Lib-Lottie | ⚠️ | 先查 `welcome*.json`/`day2night.json` 是否纯矢量（外置图片/表达式不支持）；动画资产本身授权待定（D-3） |
| 内置浏览器/帮助/官网 | Lib-WebView | ✅ | 帮助站/文档足够；DOM storage 缺口、bridge 限制见 §2；原版 X5 内核不复刻 |
| Markdown 预览/文档页 | Lib-Markdown | ⚠️ | 渲染齐；Android 未实证需冒烟；图片加载自备 |
| 图标 | Lib-Icons（Lucide）+ 自绘 | ⚠️ | 通用字形可补；结绳品牌/文件类型图标 Lucide 没有，标志性图标仍自绘，混用注意风格 |
| 插件宿主（.rmx） | Lib-PluginKit（新体系） | ❌兼容 / ✅新体系 | §5；二选一要拍板 |
| JS 插件 | Lib-JSRuntime（新体系） | ❌兼容 / ⚠️新体系 | QuickJS 无 Java 互操作，旧插件不能原样跑；新桥要自建 RapidJSBridge 等价物 |
| AI 助手 | Lib-AgentKit + SecureStorage | ⚠️ | BYO-key 开箱；官方账号 AI 需自建后端/key 分发；arm64 未实机、体积未测 |
| 账号登录/个人中心/云同步 | WebAuth（仅标准 OAuth）+ SecureStorage（存 token） | ❌ | 结绳自有协议无服务端则做不了；第三方 OAuth 可用 WebAuth |
| 项目/设置存储 | 文件+JSON（现状）或 Lib-SQLite | ✅ | 核心期文件足够；SQLite 载荷大，后置到索引/历史需要时 |
| 模板/.tlb/.rmx 解包、工程导入导出 | Lib-Archive（ZIP-only） | ⚠️ | 中文路径可处理，网页模板 GBK 乱码名需容错；许可未声明先确认；签名校验应用层做 |
| Git 页（右抽屉） | Lib-Git | ⚠️ | 核心操作齐；Android 无 SSH/LFS；载荷偏大，后期 |
| 布局设计器 | 核心 Canvas/DrawerLayout/TreeView + Lib-ColorPicker | ⚠️ | 选色器现成；画布渲染/选中/拖拽/属性面板/TLY 序列化全自研，仍是硬骨头 |
| 编译构建（.t→APK/ELF/网页） | 无库；Aster 编译器载荷 | ❌ | 见 COMPILER-ASSESSMENT：PIE 以 lib*.so 进 jniLibs、约 24MB 级载荷、IDE 服务面缺口（补全/格式化/结构化诊断） |
| 文件选择 | 核心 `FilePicker` | ✅ | 导入工程/插件走系统选择器；原版 FileSelect 页的 1:1 观感另做 |
| 全局搜索 | 核心 TextField/VirtualList + 自研索引 | ⚠️ | 无现成搜索库；工程内文本搜索自研（可复用 CodeEditor 查找） |
| 设置页/主题 | 核心控件 + 自研设置模型 | ✅ | 开关/箭头行按 INVENTORY 规格自绘组件 |
| 富文本（笔记/插件描述编辑） | Lib-RichEditor | ⚠️ | 非核心，后置 |
| 更新检测/崩溃上报 | 核心 HttpClient + 自研 | ⚠️ | 无现成库对应原版 Bugly/更新通道；自有服务端决定 |

## 4. 终端专节

Lib-Terminal 的 Android 真相（源码三处互证）：README 会话表 Android 只有注册命令与自带传输；`src/shell.cpp` 对 Android 返回 Unsupported；真 PTY 实现 `src/posix_shell.cpp`（forkpty+execve+TIOCSWINSZ+进程组清理）守卫显式排除 Android，且用 glibc `<pty.h>` 不能原样搬 bionic；`platform/android/` 无 Java/JNI/jniLibs 载荷。

库给的：libvterm VT 仿真、字符网格渲染、10,000 行 scrollback、选择复制粘贴、IME composition、物理键映射、ANSI 色/主题。公开接口 `TerminalBackend`（ReadAsync/WriteAsync/ResizeAsync/CloseAsync，退出带 code/signal）正好挂自研后端，不需 fork。

自研清单：

1. **Android PTY 后端**：posix_openpt/grantpt/unlockpt/ptsname + fork + setsid + TIOCSCTTY + dup2 + execve。多线程进程 fork 后只能调 async-signal-safe 函数，先真机最小探针（exec `/system/bin/sh`、resize、Ctrl+C、退出码）再定；备选 jniLibs helper + SCM_RIGHTS 传 master fd，复杂度更高。
2. **载荷投放与 W^X**：targetSdk≥29 私有目录文件不能直 exec。跑 Linux 工程 ELF 与 Aster 编译器载荷是同一问题（jniLibs `lib*.so`+nativeLibraryDir exec，或 linker64 间接加载待 SELinux 实测），**统一设计**。`/system/bin/sh` 可直 exec，shell 内再 exec 私有 ELF 撞同一堵墙；`sh script.sh` 可行。
3. **特殊键条**：库无 Termux 式 ESC/TAB/CTRL/方向键条，且 `TerminalSession` 无公开写 API——键条只能经后端共享状态直写 PTY master（与 session writer 互斥排序），或评估 fork 加 SendInput。先走前者。
4. 环境变量/工作目录/信号清理在后端自设（TERM/HOME/PATH/TMPDIR、chdir、SIGHUP→SIGKILL 进程组照 posix_shell 逻辑）。
5. Termux 式完整环境（prefix/coreutils/包管理）库里没有，全自研且涉体积许可；原版若只是跑工程+系统 shell，先不做。
6. 多标签会话 UI 自研（preview 标签页可参考）。

结论：终端可从 P5 占位提前到与编译接入同期（共用载荷投放），但「提前」的是 VT/视图层，PTY+载荷仍是自研工程量，不能按「有库所以零成本」排期。

## 5. 插件专节

Lib-PluginKit 是真实现：宿主 26 源文件、`hpk` 工具（libclang 生成契约绑定）、worker 进程、Android 4 私有 Service 槽位池+Binder/socket IPC+verify_android.py。插件形态：`plugin.json`+`plugin.so` 目录包或 `.hpk` ZIP bundle，C++20 接口 `HPK_REMOTE` 生成绑定，in-process dlopen 或 worker 进程（同 UID、故障隔离非安全沙箱），settings schema、升级/卸载、host services 授权齐。`docs/design.md` 比实现宽（仓库发现、沙箱、PluginCenter UI、签名 planned），以 README+头文件为准。

与 `.rmx` 无任何一层对齐：包（签名 APK vs plugin.so）、清单（program.json vs plugin.json）、代码（DEX vs C++ 原生）、加载（DexClassLoader vs dlopen/worker）、扩展点（Rapid 点位 vs 类型化 C++ 接口）、UI 贡献（菜单/设置页模型 vs 仅 View 返回契约需 RemoteRender）、签名（APK 签名 vs 宿主 verifier 自理）。

两条路线：

- **兼容旧生态**：自研 `.rmx` 宿主（APK 解析/验签、program.json、DexClassLoader、Rapid 扩展点与平台服务兼容层，Java/Kotlin 在 Android 层，与 C++ 层桥接），独立大工程；PluginKit 至多并存为原生新通道。JS 旧插件同理要 Rhino+RapidJSBridge 兼容层。
- **新体系**：PluginKit 定义对应 Rapid 点位的契约（project.manager/toolchain/menu 贡献数据契约+宿主渲染、工程文件 host services），旧插件按 C++ SDK 重写。硬约束：插件与宿主同 SDK/同 ABI/同构建配置，HuxerUI 升级即插件全量重编，第三方生态稳定性弱于 DEX API。Android 接入还要 static SDK 重定向 `libhpk_runtime.so`+`libc++_shared.so` 全局一致，与现有手动管线/STL 选择先核冲突；插件 .so 从安装目录 dlopen 在 targetSdk 36/SELinux 下须真机验。

此项是产品级拍板（兼容 vs 新体系），不在库选型层面能绕过。

## 6. 修订后分期建议

原 P0–P5（DESIGN §6）把终端/插件/账号/AI 放 P5 占位。按本审计修订（P0 已交付、编辑器集成进行中）：

| 期 | 内容 | 验收 |
|---|---|---|
| P1 | 主页/新建/设置逐像素校准；欢迎页 Lib-Lottie（先查资产纯矢量）；编辑器抽屉+多标签（CodeEditor）；导入原版工程（Lib-Archive ZIP-only，许可确认后；或先自研最小 zip 读取）；Icons 补通用字形、ColorPicker 预接 | 与原版同屏截图对照表；欢迎动画真机播；.t 高亮+中文输入真机通 |
| P2 | Aster .t 真编译接入（载荷投放统一设计）；**终端提前**：Lib-Terminal+自研 PTY 后端跑系统 shell 与工程 ELF；构建日志页；诊断定位 | 模板工程宿主内编译→安装→Toast；终端真机 shell 交互/resize/Ctrl+C/退出码；Linux 模板 ELF 在终端跑通 |
| P3 | 编辑器补全数据源/格式化/查找替换完善；文件树增删改；项目设置/签名密钥页（SecureStorage 存口令）；帮助/文档页 Lib-WebView+Lib-Markdown；全局搜索 | 主机+真机用例清单；帮助页与 md 预览真机通 |
| P4 | 布局设计器（Canvas 自研+ColorPicker）；Git 页 Lib-Git（接受无 SSH/LFS） | 设计布局生成 .t 编译运行通；Git 克隆/提交真机通（https） |
| P5 | 插件与 AI 按拍板路线：新体系则 PluginKit 契约+示例插件+JSRuntime 新 JS 插件；AI 助手 Lib-AgentKit BYO-key；账号页（无后端则只做本地/BYO 形态，不冒充云账号）；深色全量校准、性能/体积收口 | 示例插件安装/激活/卸载真机通；AI 对话+工具审批真机通；对照清单关闭率与包体积实测 |

提前项：终端（P5→P2，与编译载荷同批）、欢迎 Lottie 与帮助 WebView/Markdown（P1/P3，本就近）、AI（P5 内从占位变真功能，BYO-key 前提）。不提前：插件（等路线拍板）、Git/SQLite/RichEditor（载荷与非核心）。

每库接入前置动作（统一）：0.7.1+arm64 编译探针 → preview/example 真机冒烟 → 量 .so 增量 → 再进工程。带 Java 的库另核手动管线合并方式。

## 7. 剩余硬骨头（如实清单）

1. **Aster 编译载荷**：约 24MB 级（android.jar 精简 9.5MB+aster PIE 8.7MB+基本库/依赖约 5.5MB），投放/W^X/extractNativeLibs 代价、IDE 服务面缺口（补全/格式化/结构化诊断）——无库可解，见 COMPILER-ASSESSMENT。
2. **布局设计器**：画布/组件面板/结构树/属性配置/TLY 序列化全自研，只有选色器与树控件现成。
3. **插件路线拍板**：兼容 `.rmx`（自研宿主大工程）vs PluginKit 新体系（旧插件重写+ABI 脆弱性）；JS 插件同理。
4. **账号云/AI 官方后端**：服务端不在 APK 里也无库提供；BYO-key 与本地账号是可做形态，官方云账号做不了。
5. **原版资源授权**（D-3）：图标/启动图/模板预览/Lottie 资产/主题 .ref 是否可进新包；Lib-Icons 只能补通用字形，替代不了品牌资产。
6. **许可确认**：Lib-CodeEditor pending、Lib-Archive 无 LICENSE——分发前向作者确认；libgit2 GPLv2 带链接例外、Lucide ISC/Feather MIT 须带声明。
7. **0.7.1 兼容与手动管线**：无库声明 0.7.1；FetchContent 依赖离线预置；Java 库并入 javac+d8+aapt2 管线；PluginKit 的 `c++_shared` 与现有 STL 选择冲突核查；SecureStorage 生物识别的 FragmentActivity 父类核查；WebView DOM storage 缺口对帮助站的影响核查。

## 8. 未核实项

- 所有库均未在本机 0.7.1 SDK 上实际构建/真机运行；Android 实证为代码与仓库内验证资产，非本次实测。
- Lib-Markdown、Lib-JSRuntime 的 Android 可编性为代码形态判断，未探针。
- AgentKit arm64 实机、包体积、冷启未测；PluginKit 插件 .so 在 targetSdk 36 下 dlopen 未测；Terminal PTY 后端路线未做真机探针。
- 官网清单外是否有未公开库、Release 资产形态（预编包内容）未逐个下载核对；版本以克隆 HEAD 的 CMake/mcpp 声明为准。
- 结绳原版终端/AI/插件的运行时行为细节（INVENTORY 未 dump 的 fragment、代码填充区）仍待截图/运行校准，映射按静态证据。
