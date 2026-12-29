# TieHuxer 编译后免安装运行 设计稿（2026-12-23）

用户问：编译后免安装运行（宿主动态加载产物 DEX/.so 直接跑，不走 PackageInstaller）。
本文只探针+设计，不实施。结论先行，决策清单在 §7。

## 0. 结论先行

**能做，且安卓窗口载体路线成熟；但它是「预览运行」不是「真运行」**：
权限、包身份、清单组件（Service/Receiver/Provider/小部件）、通知身份全是宿主的，
与装机后行为有系统性偏差。定位应是新增运行配置「免安装预览运行」与
「调试打包运行（装机）」并存，日常改代码看效果走预览、验收/权限相关走装机；
不能替代装机，更不能砍装机路。

与静默安装取舍：静默更新（UPDATE_PACKAGES_WITHOUT_USER_ACTION）半轮量级、
真包真身份、只解决「更新免弹窗」；免安装解决「首次也免弹窗+不污染已装版+
迭代更快」，代价是数轮工程+长期保真偏差维护。**推荐顺序：先静默更新，
免安装作 P6 独立期**（决策 NI-1）。

## 1. 本地实证

### 1.1 现行运行链
- 宿主 Java 壳只有 6 个类（MainActivity/MainApplication/InstallService/
  InstallResultReceiver/DebugLogReceiver/DebugLogKeepAliveService），
  `InstallService.installApk` 走 PackageInstaller session，装完
  InstallResultReceiver 拉起产物包。宿主清单单 Activity（MainActivity，
  HuxerUI 原生 .so 驱动），无 stub Activity、无动态加载代码。
- 运行配置声明化：安卓「调试打包运行/正式打包运行」action=build_install，
  新增免安装只需新 action（如 build_preview_run）+ 内置管理器声明，
  宿主分发加一分支，不动插件接口形状（PUBLIC-API §3.2 同步）。

### 1.2 产物结构（实物）
模板产物 APK（timing 样本冷包）：`AndroidManifest.xml` 3,368 B +
`classes.dex` 12,328 B + `lib/arm64-v8a/libtieapp.so` 71,504 B + 签名三件。
即产物 = DEX（载体类+基本库 Java 侧）+ 原生 .so（.t 逻辑+运行时）+
清单/资源。免安装要加载的正是这三件，签名在免安装下无意义（不验签，
但须校验产物哈希防半成品，见 §5）。
- 安卓窗口载体：DEX 侧 `TieDirectActivity : android.app.Activity`，
  入口 `Java_<pkg>_TieDirectActivity_nativeOnActivityCreate`，
  输入 dispatchTouchEvent/dispatchKeyEvent（aster-adapt-t DESIGN §载体）。
- 安卓原生窗口载体：入口 `ANativeActivity_onCreate`，AInputQueue 输入泵，
  系统按清单 `android.app.lib_name` 拉 .so。两载体共用 lowering/runtime。

### 1.3 原版对照
- 原版用户应用运行 = 打包安装（运行配置「调试打包运行」；日志通道研究
  research/DEBUG-LOG-CHANNEL.md 实证原版产物注入广播回宿主，
  AppLogReceiver 三 action）。**未见原版有用户应用免安装运行的证据**，
  不宣称对齐原版，此为我们新增能力。
- 原版插件是另一回事：`.rmx`=签名 APK，`DvmPluginClassLoader`
  DexClassLoader 加载，`RapidPluginActivity`/`DynamicActivity` 宿主内
  自绘整页（apk-analysis/APK-REPORT.md:104,261；PLUGIN-CUSTOMIZATION-
  AUDIT-20261221 §1）。证明「宿主内动态加载 DEX+stub Activity 整页」
  在结绳生态有先例，但那是插件页、不是用户应用整包运行，权限面≈宿主
  本身正是其模型——免安装预览继承同一权限模型，须明示用户。

### 1.4 已有地基（可复用）
- P5 原生插件：私有目录 .so dlopen 成立、/sdcard 被 linker namespace 拒，
  私有副本 SHA-256 校验+只读 0444+tmp/rename、worker 进程隔离、
  崩溃只死 worker。免安装的 .so/DEX 落位与校验直接复用此纪律。
- 调试日志通道：产物注入广播回宿主（token+落盘+补读+FGS 保活），
  免安装下同进程/子进程可直连，通道可简化但不改协议（日志页零改动）。
- 构建任务图（方案 A 已落地）：免安装是 after_package 之后的新终端任务，
  与安装任务同级替换，日志同形。

## 2. 方案形态

### 2.1 总体：独立预览进程 + stub Activity + 每轮新 ClassLoader
```
编译产物 APK（不装）
  → 宿主校验哈希，解到 filesDir/preview/<project>/<build-hash>/
    （classes.dex、libtieapp.so、resources.arsc、assets/，全部只读 0444）
  → 启动宿主清单预声明的 PreviewActivity（android:process=":preview"）
  → DexClassLoader(dex, optimizedDir, nativeLibDir, hostClassLoader)
  → 资源：ResourcesLoader/AssetManager 加载产物 arsc+assets（§3.2）
  → 实例化产物入口类，生命周期代理转发（§3.1）
  → 退出/崩溃/重跑：杀 :preview 进程，整进程状态清零
```
- **独立进程是硬要求**：产物崩溃（native segfault/未捕获异常）不能带死
  宿主编辑器；静态状态、.so 全局量、ClassLoader 泄漏靠进程回收一并清。
  重跑=杀进程重启，天然解决热重载的类版本冲突（不做同进程换类）。
- 宿主清单新增 1~2 个 stub Activity（安卓窗口/原生窗口各一或合一分发），
  `exported=false`、独立 taskAffinity、excludeFromRecents，避免污染最近任务。
- 每项目数据目录：`filesDir/preview-data/<project>/` 冒充产物 filesDir/
  cacheDir（ContextWrapper 覆写），与已装版数据互不可见、互不污染；
  清理入口放项目菜单「清除预览数据」。

### 2.2 安卓窗口载体（先行，成熟路）
产物入口是普通 Activity 子类。stub 代理法：
- DexClassLoader 加载 `TieDirectActivity`，反射实例化；
- stub Activity 把 onCreate/onResume/onPause/onDestroy/onActivityResult/
  onRequestPermissionsResult/onConfigurationChanged/dispatchTouch/Key
  全量转发给产物实例，并以 ContextWrapper 把 getResources/getAssets/
  getFilesDir/getPackageName 等指向预览环境；
- 产物内显式 Intent 跳自家第二个窗口：拦截 startActivity，目标类在
  产物 DEX 内则同法再套一层 stub（栈由系统管，stub 池预声明 N 个
  或单 stub+自管栈，二选一见 NI-3）；
- setContentView 的 View 树挂在 stub 窗口上，IME/Insets/主题走 stub
  窗口属性——主题须从产物资源解析（§3.2），否则预览主题≠装机主题。

### 2.3 安卓原生窗口载体（后行，脆弱路）
产物入口 `ANativeActivity_onCreate(ANativeActivity*, savedState, size)`，
正常由系统 NativeActivity 胶水构造 ANativeActivity 结构体后调用。
免安装两条子路：
- (a) stub 声明为 `android.app.NativeActivity` 子类，清单 meta-data
  `android.app.lib_name` 指向宿主自带的小胶水 .so，胶水再 dlopen 产物
  .so 并转发 onCreate/窗口/输入队列回调。胶水要复刻 NativeActivity
  的 ANativeActivity 字段填充（callbacks、instance、assetManager、
  internalDataPath 等）——结构体是公开 ABI，但字段语义随版本，
  SDK 36 上须真机探针逐字段验证。
- (b) 编译器出「预览形态」：aster 加 `--preview` 目标，原生载体入口
  改为可被宿主 stub 直接调用的导出函数（传 Surface/输入回调表），
  不伪造 ANativeActivity。产物与装机包不再同物，但入口层薄、
  逻辑/运行时同源。**推荐 (b)**：伪造系统结构体是长期脆弱点，
  预览形态把契约握在自己手里（与 .t 原生插件契约模板同思路）。
  代价：编译器一期工作+双形态回归（预览过≠装机过须明示）。

### 2.4 编译器配合（可选但推荐）
- `--preview` 产物：免签名、免清单合并的 dex+so+arsc+assets 目录包，
  省签名/对齐/打包耗时，迭代更快；入口类名/载体种类/权限清单/
  组件清单写一份 preview.json 供宿主校验与提示偏差。
- 不做编译器配合也能跑：宿主直接解现行 APK。P0 探针走这条，
  验证后再决定是否要预览形态（NI-2）。

## 3. 关键技术点

### 3.1 生命周期与窗口
- stub 代理须覆盖：创建/恢复/暂停/销毁、配置变化（旋转/深色/字体缩放）、
  返回键、ActivityResult、权限结果、保存状态。漏一项就是预览与装机
  行为差，判定表逐项列。
- 沉浸式/状态栏/导航栏：产物代码调 window API 作用于 stub 窗口，
  基本成立；刘海/挖孔适配按 stub 窗口属性，须与产物清单声明对齐
  （preview.json 带 window 属性，stub 启动时套用）。

### 3.2 资源（arsc/assets）
- Android 11+ `ResourcesLoader`+`ResourcesProvider.loadFromApk` 可把
  产物 APK 作资源源挂到 stub Resources；低版本走 AssetManager
  反射 addAssetPath（minSdk 26 须双路，或只支持 API 30+ 预览、
  低版本回退装机，NI-4）。
- 资源 ID 冲突：产物 arsc 的 package id 若与宿主同为 0x7f，
  合并后 ID 撞车。解法：预览资源独立 Resources 对象、产物 Context
  只给这一份（不与宿主合并）；产物代码经 R 类 ID 查自己资源成立，
  但基本库若引用 android.R/宿主资源须探针核实。编译器预览形态可
  直接把 package id 改成 0x7e 等非冲突值，一劳永逸（又一支持
  --preview 的理由）。
- assets：AssetManager 指向产物包，基本库 assets 读取路径须探针。

### 3.3 权限与身份（保真偏差主源，须 UI 明示）
- 运行时权限：产物声明的权限宿主没声明的，预览里直接无权限
  （SecurityException 或恒拒绝）；宿主预声明超集又扩大宿主权限面、
  商店审核与用户观感都差。策略：宿主只声明自身需要的，预览启动前
  对照 preview.json 权限清单，缺失项弹窗明示「预览无此权限，
  装机运行才有」；权限弹窗归属显示宿主名，无法伪装。
- 包身份：getPackageName 返回宿主包名（或 ContextWrapper 伪造产物
  包名，但 PackageManager 查询、签名校验、FileProvider authority、
  通知渠道、App Links、账号/支付 SDK 按包名+签名校验处处穿帮）。
  策略：伪造到 Context 层为止并明示，深度身份场景引导装机。
- 清单组件：产物 Service/Receiver/Provider/小部件/无障碍服务
  不注册（宿主清单没有），相关功能预览里不存在；前台服务、闹钟、
  开机广播同理。preview.json 列组件，启动时提示被忽略项。

### 3.4 日志与崩溃
- 日志：复用调试注入广播（同 uid 更简单），日志页零改动；
  预览进程 stdout/stderr 可另接管道补 native 输出。
- 崩溃：:preview 进程死，宿主收进程退出+最后日志，弹「预览崩溃」
  带栈（注入的 SEND_STACKTRACE 或 tombstone 摘要），编辑器不受影响。
  这是免安装相对装机的真优势：崩溃定位闭环更快。

### 3.5 安全与系统限制
- 动态代码加载：Android 14+ 要求动态加载的 dex/.so 文件只读，
  writable 文件 DexClassLoader 直接抛错——落位即 0444 正好合规
  （P5 纪律复用）。产物只来自本机编译、哈希校验后加载，
  不加载外部来源包（防把预览变后门）。
- 产物代码权限面 = 宿主（同 uid），与原版插件同模型；用户自己的
  工程代码本就可信，但须在运行配置说明里写明预览与宿主同权限，
  导入的他人工程预览前提示（NI-5）。

## 4. 与已装版共存
- 完全共存：预览不占包名、不动已装版数据/权限/桌面图标；
  同一工程已装版在后台、预览在前台互不影响（数据目录隔离）。
- 反之装机更新也不影响预览数据。两条数据线可能让用户困惑
  （预览里存的数据装机版看不到），UI 须标注「预览数据独立」。

## 5. 代价估算（轮次，非工时承诺）
- P0 探针：安卓窗口模板产物解包→DexClassLoader→stub 代理跑起
  hello+基本库控件页，真机证伪资源/主题/IME 三件（1 轮）。
- P1 安卓窗口预览运行配置：进程隔离、数据目录、权限/组件偏差提示、
  日志/崩溃闭环、判定表（2 轮）。
- P2 原生窗口载体：编译器 --preview 入口+宿主胶水（2 轮，含编译器线）。
- 长期：每新增基本库能力（新组件/新权限/新清单项）都要问
  「预览里成立吗」，判定表常驻回归——这是持续税，不是做完即走。

## 6. 与静默安装取舍表
| | 静默更新安装 | 免安装预览 |
|---|---|---|
| 首次弹窗 | 有（装过一次后免） | 无 |
| 保真 | 真包真身份全保真 | 权限/身份/组件系统性偏差 |
| 已装版污染 | 覆盖更新同一包 | 零污染、数据隔离 |
| 迭代速度 | 打包+签名+安装 | 可省签名/安装，最快 |
| 崩溃隔离 | 产物进程天然隔离 | 靠 :preview 进程，成立 |
| 工程量 | 半轮 | P0+P1 约 3 轮（+P2 原生载体 2 轮） |
| 长期税 | 无 | 基本库演进常驻回归 |
结论：两者不互斥。静默更新是装机路的体验补丁，免安装是新增预览路；
先做前者，后者独立排期。

## 7. 决策清单（待用户拍）
- NI-1 次序：推荐先静默更新、免安装 P6 独立期；或免安装优先、
  静默更新并入其后。
- NI-2 产物形态：推荐 P0 解现行 APK 探针、P1 起编译器 --preview
  形态（资源包 id/入口契约/免签名）；或全程解 APK 不动编译器。
- NI-3 多窗口：推荐 stub 池预声明（如 8 个）+显式 Intent 拦截；
  或单 stub 自管栈（省清单、返回/任务栈语义自理）。
- NI-4 系统下限：推荐预览只支持 API 30+（ResourcesLoader），
  低版本回退装机并明示；或双路兼容 minSdk 26（反射 addAssetPath）。
- NI-5 信任提示：推荐导入工程首次预览弹窗明示同宿主权限；
  自建工程不弹。
- NI-6 原生窗口载体：推荐 P2 用编译器预览入口、不伪造
  ANativeActivity；或 P1 只做安卓窗口、原生载体预览登记不做。
