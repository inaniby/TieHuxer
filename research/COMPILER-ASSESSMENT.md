# P0 子任务 B：Aster .t 编译器接入评估 + HuxerUI 编辑器能力核查

日期：2026-12-16。范围：只评估落盘，不改 Aster 编译器、不改 CircuitIDE、不写应用骨架、不推送。
目标形态：HuxerUI 0.7.1 重构结绳宿主 APK（原版 com.tiecode.develop 4.7-alpha2），
编译运行接 Aster .t；新工程 minSdk 26、arm64、targetSdk 36 方向。

## 0. 结论先行（推荐方案）

**推荐 (b)：aster 编成 Android arm64 PIE 可执行文件，以 `lib*.so` 命名打进
`jniLibs/arm64-v8a/`，`extractNativeLibs=true`，从 `nativeLibraryDir` exec；
宿主侧用一层 `CompilerService` 抽象封装，先 one-shot `build-t-apk`，
再升级为常驻子进程 `serve-t-apk --stdio`（NDJSON）。**

理由一句话：aster 现状是“进程即隔离单位”的设计——常驻守护每次构建都 fork
子进程跑（`src/aster.cpp:33510` residentRunBuild），同进程重复调用
`runBuildTApk` 从未被证明安全（624 处 static/thread_local 全局）；子进程方案
零改编译器即可复用全部现成面（CLI、缓存、守护、日志、退出码），崩溃不带走
IDE，且 targetSdk 36 下从 nativeLibraryDir exec 是合法路径（见 §2）。
静态链接进应用 .so（方案 a）作为二期可选优化，前提是 aster 侧先做库入口
改造（改名 main、日志汇、取消、全局重置/隔离），不在 P0 关键路径上。

编辑器推荐：**Canvas/NodeExtension 全自绘 + 公开 `TextInputClient` 接 IME**
（不是隐藏 TextField，更不是改造 TextField）。HuxerUI 0.7.1 已把自定义
编辑器的输入契约做成公开 API（`include/huxerui/text_input.h:391-402`
注释明说 “Custom editors may keep their own document model”），
`TextField` 则无富文本/无字体样式入口，撑不起语法高亮（见 §5）。

---

## 1. aster 编译器形态核查

### 1.1 源码语言 / 构建方式 / 入口

- 纯 C++17，单一程序，无第三方依赖（仅标准库 + POSIX 头）。
  证据：`~/workspace/projects/Aster/CMakeLists.txt`（一个
  `add_executable(aster ...)`，34 个 .cpp）、`README.md` Quick start 的
  g++ 一行命令、`build/build-aster.sh`。当前检出分支 `aster-t`，
  HEAD `aad1fa9`，版本 0.24.0-dev（README 标题）。
- 规模：`src/aster.cpp` 36,938 行（driver 本体：CLI 分发、build-t-apk
  接线、守护、缓存都在里面），其余模块在 `src/{common,lexer,parser,
  sema,backend-aarch64,backend-dex,binding,manifest,packaging,ir,cli,
  verify}/`。.t 前端 `src/parser/t_frontend/`（lexer/parser/code 块），
  .t 降级 `src/ir/t_lowering.cpp`，DEX 后端 `src/backend-dex/`。
- 入口：`int main(int argc,char**argv)` 在 `src/aster.cpp:34167`，
  命令分发在同一函数内；`build-t-apk` 分发到
  `static int runBuildTApk(int argc,char**argv)`（`src/aster.cpp:25374`，
  static、无公开头文件声明）。**没有库 API**：没有 libaster 目标、
  没有 C ABI、没有公开的 build 函数签名；CMakeLists 只有三个
  executable 目标（aster / aster-cn-lex / aster-cn-parse）。
- 错误模型：异常（`Error`/`std::exception`），main 顶层 catch 后
  `reportError` 返回 1（`src/aster.cpp:36937`）；日志直接写
  `std::cout/std::cerr`（build-t-apk 全程 cerr 打 note/cache/placeholder
  行）。这意味着进程内调用要接管 stdout/stderr 才能拿到日志。

### 1.2 能否编成 Android arm64 静态库/共享库被 HuxerUI C++ 直接链接

技术上能编，语义上不能直接“链接即用”：

- 可移植性面很干净：`src/aster.cpp:1-110` 的 include 全是标准库 +
  POSIX（unistd/sys/wait/sys/socket/sys/un/poll/fcntl/dirent/
  sys/utsname/sys/statvfs），无内联汇编、无平台 `#ifdef` 分支
  （grep `__asm|asm(|#ifdef __linux|_WIN32|__APPLE` 无命中；
  `__builtin_*_overflow` 在 `src/common/ast.cpp:147-178`、
  `src/parser/parser.h:1706-1764`，clang 支持）。`std::filesystem`、
  `std::thread`、Unix socket、fork/exec 都是 bionic 支持面。
- 本轮实测（探针，未改源码）：NDK 29.0.14206865 的
  `aarch64-linux-android26-clang++`（clang 21）逐 TU 编译 CMakeLists
  的 34 个源文件（`-std=c++17 -O1 -fPIC -Isrc`）。
  结果见 §1.4（探针完成情况）。
- 但链接进 HuxerUI 应用 .so 有四道现成障碍：
  1. `main` 符号冲突：aster 的 `main`（aster.cpp:34167）与 HuxerUI
     应用入口同名，静态链接必须先改名/加编译开关——要改 aster 源码。
  2. 全局状态不可重入：`src/aster.cpp` 有 624 处 `static`/
     `thread_local` 声明（含 `g_resident`、`g_ondemandPack`、
     `tapkJobsCap`、resident 记录表等）。守护进程的设计恰恰绕开这点：
     每次构建 fork 子进程在子进程里跑 `runBuildTApk`
     （aster.cpp:33510-33552，注释 “Run one build request in a
     forked child”），父进程只保留 resident store。**同进程第二次
     调用 runBuildTApk 是否干净，没有任何现成证据。**
  3. fork 依赖：守护路径 fork+dup2+_exit（aster.cpp:33510 起）；
     在 ART 多线程进程（HuxerUI 渲染/输入线程在跑）里 fork 后继续跑
     大量 C++（malloc 锁、iostream 锁、线程池状态）是经典雷区。
     one-shot build-t-apk 本身不用 fork（用 std::thread 并行，
     aster.cpp:38、807），但要拿到守护的速度就得 fork。
  4. 崩溃与取消：编译器 segfault/OOM/死循环会直接带走 IDE 进程；
     无取消 API、无进度回调，日志只能靠重定向 fd 捕获。
- 结论：编成 .a/.so 本身是半天活（CMake 加目标 + main 改名开关），
  但“被 HuxerUI C++ 直接链接调用”要先在 aster 侧做库化改造
  （入口函数、日志汇、全局隔离或明确单次调用语义、取消），
  且仍解决不了崩溃隔离。列为二期，见 §2 方案 (a)/(c1)。

### 1.3 编译一个 .t 安卓模板项目的实际调用面

现成调用面只有 CLI。模板项目（结绳安卓模板：用户 .t + 基本库 79 文件）
的构建形如（证据：`tools/check-template-fix.sh:392`、
`tools/check-gc-sections.sh:2170` 的 STDLIB79 收集方式）：

```sh
aster build-t-apk --carrier activity|native \
    --package <dotted.package> --label <label> --so-name <name> \
    --min-sdk 26 --target-sdk 36 \
    --runtime-dir <src/runtime 绝对路径> \
    --android-jar <android.jar 路径> \
    --cache-dir <可写缓存目录> \
    <用户 .t 文件...> <stdlib-t 79 个 .t 文件...> \
    -o <output.apk>
```

关键事实（逐条有源码证据）：

- **输入是显式文件清单，没有 .t 项目文件概念**：build-t-apk 的位置参数
  就是全部 .t 文件（aster.cpp:25401 usage、25773 非 .t 输入报错）。
  基本库不自动加载：79 个 `stdlib-t/**/*.t`（共 1.1 MB）必须由调用方
  逐个列入（check-gc-sections.sh:2170 `find stdlib-t -name '*.t'`）。
  宿主侧要自己维护“项目文件 + 基本库文件”清单与排序。
- **运行时/HAL 源码是外部文件依赖**：`--runtime-dir` 指向含
  `td_runtime_r1.ast` 的目录（`src/runtime/`，408 KB），HAL 在其兄弟
  目录 `src/hal/`（96 KB，aster.cpp:13814 附近 p5AmalgamateRuntime
  按 `dir/../hal` 读取）。不传时按 `--runtime-dir > $ASTER_RUNTIME_DIR
  > argv[0] 同目录 src/runtime > cwd src/runtime` 探测
  （aster.cpp:13685-13705 p5RuntimeDir）——在手机上 argv[0]/cwd
  都不可靠，**必须显式传 --runtime-dir**，且打包时要保持
  runtime 与 hal 的兄弟目录结构。
- **android.jar 是硬依赖**：绑定表要读平台类壳。查找顺序
  `--android-jar > $ASTER_ANDROID_JAR > $ANDROID_HOME/platforms/
  android-<minSdk>/android.jar > ~/workspace/aster-tiecode-plugin/
  tools/android.jar`（`src/binding/binding_table.cpp:366-390`
  findAndroidJar）。手机上前三者都不存在，**必须显式传
  --android-jar**。体积：SDK 原版 android-36/android.jar 27 MB；
  已有精简版 `~/workspace/aster-tiecode-plugin/tools/android.jar`
  9.5 MB（binding_table.cpp 的 fallback 正指向它）。这是宿主 APK
  里最大的一块载荷，P0 必须拍板用精简 jar 还是再瘦身
  （只留类壳、剥 Code 属性；aster 对平台 jar 只读 shell，
  body 仅 D8 依赖时才物化，aster.cpp:25540 附近注释）。
- **依赖库/extra_java/资源靠相对路径注解**：基本库 .t 里的
  `@外部依赖库("...")`、`@外部Java文件("../../extra_java/...")`
  按声明文件所在目录解析（aster.cpp:13988-14030 p7ExtraJavaFiles）。
  载荷：`依赖库/` 21 个 aar/jar 共 4.0 MB、`extra_java/` 16 个
  .java 共 376 KB、`extra_xml/` 4 KB。解包到应用私有目录时
  **必须原样保留 stdlib-t / extra_java / extra_xml / 依赖库 的
  相对布局**，否则注解路径全断。
- **签名密钥：build-t-apk 没有 --keystore 选项**（usage 全表见
  aster.cpp:25401；`--sign-schemes 1,2,3` 只有方案选择）。
  它固定用 debug 密钥：`debugKeyFor(projectKeyDir(""),256)`
  （aster.cpp:33111），即 EC P-256（2026-12-16 定版，默认生成 EC，
  已有 RSA 继续复用），v1+v2+v3 全签。密钥目录解析：
  `$ASTER_KEY_DIR` > cwd 祖先中含 `.git/` 或 `.aster/` 的目录 >
  cwd 本身，密钥落在 `<dir>/.aster/debug.key.pem` +
  `debug.crt.pem`（`src/packaging/packaging.cpp:1855-1876`）。
  手机上 cwd 不可控，**宿主必须设 ASTER_KEY_DIR 到应用私有目录**
  （如 filesDir/keys），保证同一用户项目每次构建同一把钥匙、
  可覆盖安装；首次自动生成（packaging.cpp:1956-1966）。
  偏差登记：原版结绳有签名配置界面（自有 keystore），aster
  build-t-apk 目前无 release 签名入口，这是功能缺口（见 §4）。
- **缓存**：默认在输出 APK 同目录建 `.aster-t-cache/`
  （aster.cpp:25460-25466），可用 `--cache-dir`/`$ASTER_CACHE_DIR`
  改址、`--no-cache` 关闭。缓存键含编译器自身哈希
  `TApkCache::selfHash()` = hash `/proc/self/exe`
  （aster.cpp:14437-14438）——子进程方案下 /proc/self/exe 指向
  nativeLibraryDir 里的 aster 文件，可读，成立；静态链接方案下
  它会 hash 整个应用 .so/进程镜像，语义变味（每次宿主发版缓存全失效，
  可接受但要知情）。
- **环境变量面**：ASTER_KEY_DIR、ASTER_RUNTIME_DIR、
  ASTER_ANDROID_JAR、ASTER_CACHE_DIR、ASTER_T_JOBS（并行度）、
  ASTER_TIMING=1（阶段耗时打 stderr）、ASTER_DEBUG_LOG。
  子进程方案由宿主在 exec 前 setenv 注入，干净。
- **输出**：单个已签名 APK 写到 `-o` 路径；日志全走 stderr
  （note/cache hit/placeholder 逐个登记）；退出码 0 成功、
  1 构建失败、2 usage 错误。无结构化进度/诊断输出
  （--size-report 有体积报告文件，属可选）。
- **常驻守护面（现成）**：`aster serve-t-apk --stdio|--socket <path>
  [--cache-dir <dir>]`，NDJSON 请求
  `{"id":1,"argv":[<build-t-apk 参数>],"cwd":"/abs"}`，
  另有 ping/status/shutdown（aster.cpp:33644-33690 usage 注释）。
  客户端形：`aster build-t-apk --daemon-socket <path> <args>`
  （aster.cpp:34683-34700）。守护内每次构建 fork 子进程、
  父进程保留 resident store（解析/归档/绑定/codegen 缓存），
  无改动构建走 replay 直接重写 APK 字节。

### 1.4 耗时量级（现成数据，x86 主机口径）

来自 MEMORY.md 2026-12-16 记录（模板项目、load 偏噪）：

- 守护：无改动 replay 17 ms；改一行首次 2.30 s；缓存变体
  1.64–1.86 s；冷构建 19.6 s。链接侧约 230 ms。
- one-shot 全链路（f5fd836，load 约 3.5）：冷 27.62 s /
  热 3.86–4.43 s / 改一行 7.07 s / verify 12 ms。

手机 arm64 单核性能与 x86 主机不同，量级判断：冷构建十几到几十秒、
热构建数秒、守护改一行约 2 秒级。结论：**必须异步 + 进度/日志流 +
可取消（杀子进程）**，且守护常驻对体验是刚需不是优化；
冷缓存首次构建要在 UI 上明示（预热：首次启动后台跑一次模板构建
把缓存喂热，是可选项，P 期再定）。

NDK 交叉编译探针结果（本轮实测，产物在 /tmp/aster-ndk-probe/，
未改 aster 源码）：NDK 29.0.14206865
`aarch64-linux-android26-clang++`（clang 21）以
`-std=c++17 -O1 -fPIC -Isrc` 编译 CMakeLists 的全部 34 个 TU，
**34/34 通过、零源码修改**；链接 PIE 可执行文件
（`-fPIE -pie -static-libstdc++`）与共享库（`-shared`）均成功。
PIE：17 MB 未 strip / **8.7 MB strip 后**，ELF aarch64、
解释器 `/system/bin/linker64`，DT_NEEDED 仅 libm/libdl/libc
（libc++ 已静态链入，无额外 .so 依赖）。共享库形 18 MB 未 strip。
即方案 (b) 的二进制本体约 8.7 MB（-O2/-Os + gc-sections 还能再压，
P 期实测）；方案 (a)/(c1) 的静态链接在编译层同样无障碍，
障碍全在 §1.2 的语义层。注意 aster.cpp 单 TU clang -O1 编译
很吃内存（峰值约 1 GB）且慢，CI/构建脚本要给足并行与内存。

---

## 2. 方案对比

### 2.0 Android 执行限制查实（targetSdk 36）

- **应用数据目录 exec 被禁**：官方文档 “Behavior changes: apps
  targeting API 29+” 明文：从可写应用主目录执行文件是 W^X 违规，
  target Android 10（API 29）+ 的 untrusted 应用不能对应用主目录
  内的文件直接 `execve()`，只能加载 APK 内嵌的二进制代码；
  dlopen 的 .so 也不能含 text relocations。
  来源：https://developer.android.com/about/versions/10/behavior-changes-10.html
  （“Removed execute permission for app home directory” 节）；
  同文见 https://developer.android.com/privacy-and-security/security-best-practices 。
  即：把 aster 解包到 filesDir/cacheDir 再 exec，targetSdk 36 下必死
  （SELinux untrusted_app 对 app_data_file 无 execute_no_trans）。
  注意原版结绳 targetSdk 28（`~/workspace/apk-analysis/APK-REPORT.md:89`
  min/target/compile = 26/28/35），正好卡在豁免线内——原版能从数据
  目录跑 libtiec 是吃 targetSdk 28 的兼容域，新工程 targetSdk 36
  这条路不存在，不要照抄原版的解包执行方式。
- **nativeLibraryDir exec 合法**：APK 内 `lib/<abi>/lib*.so` 在
  `extractNativeLibs=true` 时由安装器解到 nativeLibraryDir
  （apk_data_file 标签、只读、带执行权），exec 该目录下的 PIE
  可执行文件（哪怕内容是程序、名字是 .so）是多年通行做法
  （Termux Play 版、各类 IDE/终端应用同款）。官方对
  extractNativeLibs 的说明见 AGP 8.1 发布说明
  https://developer.android.com/build/releases/agp-8-1-0-release-notes
  （useLegacyPackaging 与 manifest extractNativeLibs 的对应关系）。
  代价：所有 .so 都解包（安装体积/时间增加）、不能用
  uncompressed+页对齐直映射的省空间装法；需 zipalign。
- **16 KB 页**：targetSdk 35+ 在 64 位设备上须支持 16 KB 页
  （Play 要求，2027-02-01 起强制更新门槛），NDK 库须 16 KB
  ELF 对齐。来源：https://developer.android.com/guide/practices/page-sizes 。
  NDK 29 clang 默认产 16 KB 对齐段；aster 生成的用户 APK .so
  侧已有 --page-size 16384 能力（help 文本明示 targetSdk>=35
  需要），宿主打包时要核 HuxerUI .so 与 aster 文件的对齐。
- **linker64 技巧**（exec /system/bin/linker64 再喂数据目录 ELF）
  能绕 W^X 且有现成先例，但属未被官方祝福的口子，随时可能被封，
  且与“只加载 APK 内嵌代码”的官方口径相悖。**不用。**

### 2.1 方案 (a)：JNI/静态链接进应用 .so 直接调用

- 形态：aster 34 个 TU 编成静态库链进 HuxerUI 应用 .so，
  C++ 侧直接调（需新增库入口函数），或再包一层 JNI。
- 优：无 exec 问题；无进程启动开销；resident 缓存天然常驻；
  日志/进度可做回调（改造后）。
- 劣/风险：§1.2 四道障碍全中——main 改名要改 aster 源码；
  全局不可重入未证明（守护靠 fork 绕开，进程内重复调用是
  未知水域）；fork 守护路径在 ART 多线程进程里危险，等于
  放弃守护只能 one-shot 语义硬扛全局污染；编译器崩溃带走 IDE；
  取消只能靠标志位轮询（要改 aster）；符号与 HuxerUI 同 TU
  命名空间相撞风险（aster 大量 static 符号在 aster.cpp 内，
  跨 TU 的 aster:: 命名空间相对干净，但仍需实测链接）。
  selfHash 语义变味（见 §1.3）。
- 工作量：aster 侧库化改造（入口+日志汇+取消+全局审计）是
  编译器仓库的正式改动，要走用户拍板+回归套件；宿主侧接入
  本身小。估计 aster 侧 3–5 天起，且重复调用安全性要专项验证
  （连跑 N 次不同项目比对产出哈希）。
- 判定：**二期可选**，不作 P0 路径。

### 2.2 方案 (b)：打包 aster 可执行文件到 nativeLibraryDir 执行（推荐）

- 形态：NDK clang 编 arm64 PIE，命名 `libaster.so`（内容是程序）
  放 `jniLibs/arm64-v8a/`，manifest `extractNativeLibs=true`；
  宿主从 `ApplicationInfo.nativeLibraryDir` 拼路径 exec，
  参数按 §1.3，环境变量注入 ASTER_KEY_DIR 等，
  工作目录设项目目录，stdout/stderr 管道捕获进构建日志面板。
  进阶形态：exec 一次 `serve-t-apk --stdio` 常驻，
  NDJSON 发构建请求（守护内部 fork 隔离每次构建，fork 发生在
  单用途子进程里，安全）。
- 优：零改 aster 源码（只加构建脚本）；崩溃/卡死只死子进程，
  宿主可杀可重启；日志、退出码、缓存、守护、replay 全是现成面；
  与主机 CLI 行为逐字一致，问题可在主机复现；
  targetSdk 36 合法（§2.0）。
- 劣/风险：extractNativeLibs=true 的安装体积代价（HuxerUI .so
  一并解包）；aster 二进制本体 arm64 strip 后 8.7 MB
  （本轮探针实测，§1.4）进 APK；进程启动+管道 IPC 的
  固定开销（守护形态下只付一次）；守护子进程生命周期要宿主
  管理（应用退后台被杀、守护变孤儿、socket/stdio 断开重连）；
  载荷文件（stdlib-t/依赖库/android.jar/runtime/hal）仍要
  解包到私有目录并保相对布局（数据文件不受 W^X 限制，
  只有 exec 受限）。
- 工作量：构建脚本（NDK 编 aster + 打包 jniLibs）0.5 天；
  宿主 CompilerService（exec/管道/日志流/取消/守护管理）
  2–3 天；载荷解包与版本管理 1 天。无 aster 源码改动。
- 判定：**P0 推荐**。接口抽象留好，二期可换 (c1)/(a) 不动 UI。

### 2.3 方案 (c)：其他

- (c1) **独立进程 + 静态链接**：manifest 声明
  `android:process=":compiler"` 的 Service/Activity，
  aster 静态链进应用 .so 但只在该进程调用，Binder/Messenger/
  本地 socket IPC。优：崩溃隔离 + 无 exec + resident 常驻；
  劣：仍要 aster 库化改造（main 改名等）+ IPC 协议自研 +
  第二进程的 HuxerUI/ART 初始化成本；fork 守护路径在该进程
  里相对安全（线程少）但仍要审计。工作量介于 (a)(b) 之间，
  收益主要是省进程 exec 与管道。判定：二期若 (b) 的进程开销
  或 extractNativeLibs 代价被实测证明不可接受，再迁。
- (c2) **dlopen 数据目录 .so**：W^X 只禁 execve，dlopen
  app_data_file 仍允许（execute 权限保留，见 §2.0 引文的
  dlopen 条款）。把 aster 编成 .so 解包到 filesDir 再
  System.load/dlopen 调用——技术上通，但等于 (a) 的全部
  劣势 + 动态下发代码的合规风险（Play 政策禁执行未审核
  代码；本应用若不上 Play 风险降级，但无收益）。不用。
- (c3) **降 targetSdk 到 28** 学原版：与任务定的 targetSdk 36
  方向冲突，且丢新系统行为/上架资格。不用。
- (c4) **云端编译**：与原版离线行为不符、引入账号/网络依赖。
  不用。

### 2.4 对比表

| 维度 | (a) 静态链接 | (b) nativeLib exec（推荐） | (c1) 独立进程+静态链接 |
|---|---|---|---|
| 改 aster 源码 | 必须（库化） | 不改 | 必须（库化） |
| targetSdk 36 合法性 | 合法 | 合法（extractNativeLibs） | 合法 |
| 崩溃隔离 | 无 | 有 | 有 |
| 守护/resident 复用 | fork 路径危险 | 现成 serve-t-apk | 需审计后可用 |
| 重复调用安全 | 未证明 | 进程隔离，天然安全 | 进程隔离+fork |
| 日志/取消 | 需改造 | 管道/杀进程，现成 | IPC 自研 |
| APK 体积 | aster 代码进 .so | aster 文件+全 .so 解包 | aster 代码进 .so |
| 工作量 | aster 侧 3–5 天+验证 | 宿主侧 3–4 天 | 两边都动，约 1 周 |

---

## 3. 编译产物安装运行链路

原版对照事实：原版 manifest 含 `REQUEST_INSTALL_PACKAGES` 权限与
androidx `FileProvider`（`~/workspace/apk-analysis/work/ag1.txt:142,2157`
androguard 解析记录），extractNativeLibs=true、targetSdk 28
（APK-REPORT.md:89,92）。即原版走“生成 APK → FileProvider 给
content:// → 系统安装器”标准路，新工程照此形态、按 targetSdk 36
的规矩实现：

1. **产物落点**：build-t-apk 输出到应用私有目录
   （filesDir/projects/<项目>/build/<包名>.apk 或 cacheDir）。
   私有目录文件不能 file:// 外抛（targetSdk 24+ FileUriExposed），
   必须 FileProvider。
2. **FileProvider**：manifest 声明 provider
   （authority `com.inanib.aster.fileprovider`（宿主包名
   com.inanib.aster，用户 2026-12-16 定），exported=false，
   grantUriPermissions=true），file_paths.xml 只开放产物目录
   （files-path/cache-path 的 build 子目录，不开放根）。
   官方：https://developer.android.com/reference/androidx/core/content/FileProvider.html
3. **安装触发**：Intent ACTION_VIEW + data=content Uri +
   type=`application/vnd.android.package-archive` +
   FLAG_GRANT_READ_URI_PERMISSION + FLAG_ACTIVITY_NEW_TASK。
   或 PackageInstaller.Session（可拿安装结果回调、进度，
   官方：https://developer.android.com/reference/android/content/pm/PackageInstaller.html ）。
   推荐 PackageInstaller：原版行为是“编译→弹系统安装→装完可
   直接打开”，Session 的 STATUS_PENDING_USER_ACTION /
   STATUS_SUCCESS 回调能准确驱动 UI 状态（安装中/成功/失败
   原因），ACTION_VIEW 拿不到结果。P0 可先 ACTION_VIEW 打通，
   接口留 Session 升级位。
4. **未知来源授权**：manifest 声明
   `android.permission.REQUEST_INSTALL_PACKAGES`；首次安装前
   查 `PackageManager.canRequestPackageInstalls()`，false 时
   跳 `Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES`
   （data=package:<宿主包名>）让用户授权，回来再触发安装。
   这是 targetSdk 26+ 的既定流程，原版同权限同流程。
5. **覆盖安装一致性**：同一项目每次构建必须同包名+同签名钥匙
   （§1.3 ASTER_KEY_DIR 固定）+ versionCode 不回退，
   否则系统拒装（签名不一致/降级）。versionCode/versionName
   由宿主从项目配置传 `--version-code/--version-name`
   （build-t-apk 支持，aster.cpp:25428-25429）。
6. **装完运行**：PackageInstaller 成功回调后，
   `getLaunchIntentForPackage(<用户包名>)` 拉起；或监听
   ACTION_PACKAGE_ADDED。注意用户应用双载体
   （安卓窗口/安卓原生窗口）都是普通 launcher Activity，
   拉起方式无区别。
7. **与原版行为对照要点**（验收清单）：
   - 编译日志滚动面板 → 成功后自动弹系统安装界面（不需用户
     再点“安装”才弹；原版即自动）。是否自动弹由设置项控制
     与否，P 期与原版逐项对。
   - 首次安装的未知来源授权引导只出现一次、文案对齐原版。
   - 覆盖安装不弹“签名冲突”；卸载重装路径可用。
   - 构建失败不触发安装、错误定位到文件行（见 §4 诊断缺口）。
   - 产物 APK 同时留档在项目目录，可分享/导出（FileProvider
     同一 Uri 可走 ACTION_SEND）。
8. **HuxerUI 侧落点**：安装触发是 Android 平台能力，
   HuxerUI 无内建“安装 APK”服务；走 PlatformModule 的
   Android Java 工厂（`android::JavaPlatformModuleFactory`，
   references/platform-modules.md）或宿主 Java 壳直接写
   InstallService，C++ 侧只见类型化 facade。P0 桩接口见 §6。

---

## 4. IDE 服务面：aster 侧现成能力与缺口

| 能力 | aster 现状 | 证据 | 缺口与建议 |
|---|---|---|---|
| .t 语法诊断（单文件） | **有**：`diagnose-t [--format text\|json] <file.t>...`，逐文件 PASS/FAIL，JSON 含 file/ok/code/line/column/message；本轮实测坏文件输出 `TD-F-201 at 3:4: 期望)，遇到“类”`，rc=1 | aster.cpp:34670 分发；`src/parser/t_frontend/t_frontend.h` runDiagnoseT；TParseError 带 code/line/column（t_lexer.h） | 只报**首个**错误、无恢复多错误；只到 parse 层（lowering/sema 错误要跑 build 才出，且是 stderr 文本无结构化）。P1：编辑器保存/停顿触发 diagnose-t（子进程或守护扩展命令）做红波浪线；P2：aster 侧加 diagnose-t 多错误+lowering 诊断 JSON（要改 aster，单独立项） |
| .ast 诊断 | 有：`diagnose [--project DIR] [--format json\|text]`，结构化 JSON，但只认 aster.proj 的 .ast 项目 | aster.cpp:34717 起 | 对 .t 项目无用；不要误接 |
| 补全 | **.t 无**。`complete` 只服务 .ast 标准库包（manifest exports + --cursor/--stdin，aster.cpp:34509 起），输入是 package-dir/manifest.json + file.ast | aster.cpp:34509-34669 | .t 补全要新建：基本库 79 文件 + 用户代码的符号表（类/方法/属性/事件）索引。好消息：.t 前端有完整 AST（t_ast.h）与 dumpTOutline（t_frontend.h），可离线抽符号表。建议 P2：宿主侧先用正则/大纲抽取做静态补全（类名.成员、关键字、注解名），P3 再评估 aster 侧 `complete-t` 命令（改 aster） |
| 语法高亮 | 无现成输出，但**词法器可复用**：`lexTSource(source,file)` 返回带 kind/text/pos/byteLength 的 token 流，kind 含 Keyword/Ident/IntLit/StringLit/LongStringLit([[..]])/注释外全部标点（t_lexer.h:54-117） | src/parser/t_frontend/t_lexer.h | token 流不含注释与空白（高亮要自己扫注释/字符串续行）；首个词法错误即抛异常（编辑中途的半截代码会整文件无 token）。建议 P1 宿主侧自写容错词法高亮（规则简单：关键字表可从 t_lexer 抄），不依赖 aster；或 P2 给 aster 加 `lex-t --json` 容错模式 |
| 格式化 | **.t 无**。`fmt` 只格式化 .ast 双语源码（cn_formatter，aster.cpp fmt 分支 usage 明示 source.ast）；本轮实测 fmt 对 .t 文件原样吐回（不报错也不格式化） | aster.cpp fmt 分支；src/parser/cn_formatter.cpp | .t 格式化（缩进：类/方法/事件/如果/循环的 结束 配对）宿主侧可先做纯缩进版 P2；完整格式化（空格/换行规范）需 .t AST 打印器，P3+ 评估改 aster |
| 跳转定义/大纲 | 半成品：`diagnose-t --dump` 出类/成员大纲（dumpTOutline）；lower-t 出降级计数 | t_frontend.h；aster.cpp:34675 lower-t | 大纲可直接喂编辑器侧边栏（P1）；跳转定义要符号位置表，P2 宿主侧索引 |
| 构建诊断定位 | build-t-apk 错误走 stderr 文本，多数带文件:行（lowering/peer 日志），但无统一结构 | aster.cpp build-t-apk 全程 cerr | P1 宿主侧正则解析 `file.t:line:col` 形态做点击跳转；结构化诊断列 P2 aster 侧需求 |
| 签名配置 | build-t-apk 只有 debug EC 钥匙自动生成，无 release keystore 入口（§1.3） | aster.cpp:33111；packaging.cpp debugKeyFor | 原版有签名设置。P2/P3：aster 侧给 build-t-apk 加 --keystore/--cert（packaging 层已有 releaseKey 实现，build-apk 在用，packaging.cpp:1985 起），属小改但要改 aster+回归 |
| 项目模型 | 无 .t 项目文件；包名/label/版本全靠 CLI 参数，清单靠调用方列文件 | aster.cpp:25401 usage | 宿主自建项目模型（对齐原版工程结构），构建时翻译成 CLI 参数+文件清单。P0 桩接口按此设计（§6） |

总判断：P0/P1 的 IDE 服务面靠“diagnose-t JSON + 宿主侧高亮/大纲/
静态补全”能撑起可用编辑器；补全质量、结构化构建诊断、.t 格式化、
release 签名四项是 aster 侧增量需求，逐项单独立项、走用户拍板，
不要塞进宿主 P0。

---

## 5. HuxerUI 0.7.1 编辑器相关能力核查

核查材料：`~/workspace/custom-skills/huxerui-app-development/SKILL.md`
+ references/text-input-and-semantics.md、components.md、
canvas-paint-and-images.md、layout-and-ui.md；SDK 头文件
`~/workspace/toolchains/huxerui/include/huxerui/`（huxerui --version
实测 0.7.1）。

### 5.1 TextField：富文本/选区/IME

- 形态：受控组件，值是完整 `TextEditingValue`
  （text + TextSelection + 可选 composition 组合区），
  OnChanged 回吐下一个完整值（view.h:1166-1177 类注释、
  text_input.h:66-72）。选区与 IME 组合输入是一等公民：
  composition 是可选 TextRange，TextEditingValue 提供
  BeginComposition/UpdateComposition/Commit/Cancel 等完整
  组合编辑语义（text_input.h:90-116）。中文拼音组合输入
  在模型层成立。
- **无富文本**：TextField 构造只吃 TextEditingValue（纯文本），
  配置面只有 Label/Placeholder/图标/Variant/LineLimits/
  MaxLength/Validation/Secure/Shaping/Align/InputConfiguration
  （view.h:1177-1240 全表）——**没有 AttributedText 入口、
  没有字体/字号/颜色样式入口**。语法高亮在 TextField 里
  无处安放。`AttributedText`（text.h:453 起，TextSpan/
  样式区间，UTF-16 偏移）只服务静态 `Text` 与 Canvas 绘制。
- 多行：LineLimits::MultiLine(min[,max])，超高内部滚动
  （view.h:1127-1165）；但内部滚动的偏移/光标几何不对外
  暴露，行号栏同步、错误行定位跳转都做不了。
- 判定：TextField 适合表单输入，**不适合做代码编辑器**，
  改造它等于等框架加富文本编辑 API，不在掌控内。

### 5.2 Canvas 自绘 + 文本测量

- `Canvas(CanvasPainter)` 动态绘制（view.h Canvas 类；
  references/canvas-paint-and-images.md）；PaintContext 提供
  DrawRect/DrawText（rect 形、AttributedText 形、
  `DrawText(Point, TextLayout)` 形）、DrawTextRun(s) 定位
  文本行、PushClip/PushTransform（paint.h:675-817）。
- 文本测量是真 API：`UseTextMeasurer()`（组合期借用）/
  `TextMeasurer::Create()`（无窗口，Android 须应用线程）；
  `CreateTextLayout(AttributedText, TextStyle, width, options)`
  返回不可变 TextLayout，带 Lines()（每行 UTF-16 区间+
  bounds+baseline）、HitTest(Point)->TextPosition、
  CaretRect、RangeRects、Previous/NextCaretOffset
  （text.h:711-881）。这正是代码编辑器要的：逐行 layout、
  点击定位、选区矩形、光标矩形全有。
- 字体：Font::Monospace 等宽可选（text-input 参考）；
  自定义字体 Font::FromResource/FromFile/FromBytes
  （静态 TTF/OTF）。中文等宽混排靠系统字体回退，
  逐行测量以 layout 结果为准，不假设字符等宽。
- 注意：TextLayout 只能在创建它的 UI 线程用、输入变化要
  重建（text.h:711-717 注释）；大文件要按可见行增量
  layout+缓存，不能整文件每帧重排。

### 5.3 自定义编辑器的官方接入点：TextInputClient

这是本轮最重要的发现——不需要隐藏 TextField 偷 IME：

- `NodeExtension::GetTextInputClient()` 返回
  `std::shared_ptr<TextInputClient>`（modifier.h NodeExtension
  类），UiWindow 负责焦点与会话路由、PlatformTextInput
  负责平台输入连接（Android InputConnection）。
- TextInputClient 是公开抽象类（text_input.h:391-402 注释：
  “Editable component capability… Custom editors may keep
  their own document model instead of a TextEditingValue.
  Ordinary applications use TextField and do not implement
  this interface.”）——框架明确为自研编辑器留了门。
- 契约面：Configuration()（TextInputConfiguration：
  type/capitalization/action/multiline/secure/autocorrect/
  read_only/keyboard_policy，text_input.h:238-258）、
  State()（会话/修订号/选区/组合区）、BeginTextInput、
  ApplyTextInput(命令批，原子应用)、Context 查询
  （周边文本切片，大文档不用整拷，text_input.h:337-377）、
  Geometry（caret/range 矩形，节点本地坐标）、
  HitTest、EndTextInput。修订号契约保证 IME 同步不丢字。
- NodeExtension 还给：OnKey（键盘事件，KeyEvent 带
  modifiers/text，event.h:307-474）、OnPointer（指针序列，
  PointerResult 含 Capture）、OnFocusChanged、ShowKeyboard/
  HideKeyboard、PaintBehind/AboveContent、PrepareGeometry
  （借 TextMeasurer）、BuildSemantics（无障碍虚拟子节点）、
  OnFrame（光标闪烁定时）。一个编辑器节点要的全齐。
- 剪贴板：Runtime::Clipboard() 平台服务
  （clipboard.h:101-149），Cut/Copy/Paste 语义与
  TextSelectionClient（text_input.h:495 起）配合选区手势
  与浮动工具栏。需实测 Android 端选区手柄/工具栏的
  现成程度（头文件有契约，行为要真机验）。

### 5.4 滚动 / TreeView / VirtualList

- ScrollView：单轴/双轴、Controller、FillViewport
  （view.h:1960-1980）；ScrollController 经
  UseScrollController 创建，ScrollTo/ScrollBy/ScrollToItem
  返回 bool（layout-and-ui.md Scrolling 节）。
  编辑器自绘滚动建议不用 ScrollView 包 Canvas（内容尺寸
  = 全文尺寸会逼出大画布），而是编辑器节点自管 scroll
  offset + 只画可见行，滚动手势经 OnPointer/嵌套滚动
  契约（NodeExtension::OnPreScroll/OnPostScroll/OnPreFling）
  或外层 ScrollView 只作手势源——P1 做原型时二选一实测。
- VirtualList/VirtualGrid：固定/估计/实测行高、CacheExtent、
  Controller（view.h:1982-2010）。适合构建日志、补全列表、
  问题面板；不适合编辑器本体（行内编辑状态与虚拟回收冲突）。
- TreeView：受控展开+单选、Children 同步快照、
  OnExpandedChanged/OnSelectionChanged/OnActivated、
  固定行高虚拟行、需有界高度（view.h:2099-2234；
  components.md TreeView 节）。文件树直接可用；
  注意 Children 必须同步返回，目录扫描要预加载/异步后
  换快照，行根加稳定 .Key。

### 5.5 编辑器自研路线与风险

**路线：NodeExtension 全自绘编辑器**（文档模型自有：
行数组+选区+组合区+撤销栈；逐可见行 TextLayout 缓存；
AttributedText 区间做高亮；TextInputClient 接 IME；
OnKey 处理硬件键盘/快捷键；OnPointer 处理点击/拖选/
长按选词；行号栏与编辑区同一节点绘制保证同步滚动）。

分期建议：
- P1 原型：单文件编辑闭环（输入含中文组合、选区、滚动、
  高亮、行号、保存）+ 真机 IME 验证（拼音组合、候选上屏、
  删除组合区、软键盘遮挡时光标可见）。这是全项目最高
  风险点，先于界面铺开验证。
- P2：多标签、查找替换、补全弹窗（VirtualList）、
  诊断波浪线（diagnose-t）、大纲（--dump）、格式化（缩进版）。
- P3：折叠、括号匹配、跳转定义、重构类功能按原版对照补。

风险清单：
1. IME 行为未经真机验证：TextInputClient 契约完整，但
   Android 端组合输入的实际手感（候选窗跟随、组合下划线
   绘制要自绘、surrounding text 查询频率）必须真机测；
   CircuitIDE 的 TextField 用过不等于自研 client 通。
2. 性能：大文件（基本库单文件数千行）逐行 layout 缓存
   失效策略、长行（[[..]] 长文本）测量成本，要压测。
3. 选区手柄/浮动工具栏：TextSelectionClient 有契约，
   现成 UI 程度未知，可能要自绘手柄。
4. 无障碍：自绘编辑器要自己 BuildSemantics 暴露文本/
   选区，否则 TalkBack 不可用（原版对照项，P2+）。
5. 框架版本风险：0.7.1 是年轻框架，TextInputClient 契约
   可能随版本变；编辑器层与框架 API 之间留一层薄适配，
   SDK 升级先跑编辑器回归。

被否路线：TextField 改造（无富文本入口，§5.1）；
Canvas+隐藏 TextField 偷输入（双状态同步、组合区几何
对不齐、焦点抢夺，且已有官方 client 没必要）。

---

## 6. 推荐方案与 P0 桩接口形状

推荐重申：**(b) nativeLibraryDir exec + serve-t-apk 守护**，
CompilerService 抽象隔离进程细节；编辑器 **NodeExtension
全自绘 + TextInputClient**。P0 只定桩接口形状（签名级），
实现可先返回假数据/未实现，但形状按真实现定，免 P1 推倒。

```cpp
// ---- 编译器服务（宿主 C++ 侧，进程细节全藏在实现里）----
namespace tiehuxer {

enum class Carrier { Activity, NativeActivity };  // 安卓窗口 / 安卓原生窗口

struct ProjectSpec {
  std::filesystem::path project_dir;      // 用户工程目录（私有存储）
  std::vector<std::filesystem::path> sources;  // 用户 .t 文件（相对 project_dir）
  std::string package_name;               // dotted.package
  std::string label;
  std::string so_name;
  int min_sdk = 26;
  int target_sdk = 36;
  int version_code = 1;
  std::string version_name = "1.0";
  Carrier carrier = Carrier::Activity;
  bool placeholder_externals = false;     // 显式占位开关，默认 fail-closed
};

struct BuildRequest {
  ProjectSpec project;
  std::filesystem::path output_apk;       // 私有目录内产物路径
  bool install_after_build = true;        // 对齐原版：成功自动弹安装
};

enum class BuildPhase { Preparing, Compiling, Packaging, Signing, Installing, Done, Failed };

struct BuildEvent {                        // 日志/进度流，UI 线程回调
  BuildPhase phase;
  std::string log_line;                    // aster stderr 原文一行
  // 可选结构化定位（宿主正则解析，解析不到为空）
  std::optional<std::filesystem::path> file;
  int line = 0, column = 0;
};

struct BuildResult {
  bool ok = false;
  int exit_code = -1;                      // aster 退出码；被取消 = -2
  std::filesystem::path apk;               // ok 时有效
  std::string error_summary;               // 首个错误行（给 UI 标题）
  std::chrono::milliseconds elapsed{0};
};

class CompilerService {
 public:
  virtual ~CompilerService() = default;
  // 载荷就绪检查：解包 stdlib-t/依赖库/extra_java/runtime/hal/android.jar
  // 到私有目录（保相对布局），设 ASTER_KEY_DIR；返回载荷版本串。
  virtual std::string EnsurePayload() = 0;
  // 异步构建；同一时刻只跑一个（守护串行），重复调用排队或拒绝由实现定并文档化。
  virtual void BuildAsync(BuildRequest req,
                          std::function<void(const BuildEvent&)> on_event,
                          std::function<void(BuildResult)> on_done) = 0;
  virtual void CancelBuild() = 0;          // 杀守护子进程/当前构建，守护自动重启
  // 单文件语法诊断（diagnose-t JSON 的类型化形）
  struct Diagnostic { std::filesystem::path file; bool ok;
                      std::string code; int line, column; std::string message; };
  virtual void DiagnoseAsync(std::vector<std::filesystem::path> files,
                             std::function<void(std::vector<Diagnostic>)> on_done) = 0;
};

// ---- 安装服务（Android 平台侧，Java 壳实现，C++ 只见 facade）----
enum class InstallState { NeedsUnknownSourceGrant, PromptingUser, Installing, Success, Failed };
struct InstallResult { InstallState state; std::string message; std::string package_name; };

class InstallService {
 public:
  virtual ~InstallService() = default;
  virtual bool CanRequestInstalls() = 0;   // canRequestPackageInstalls()
  virtual void RequestInstallGrant() = 0;  // 跳 ACTION_MANAGE_UNKNOWN_APP_SOURCES
  virtual void InstallApk(std::filesystem::path apk,
                          std::function<void(InstallResult)> on_result) = 0;
  virtual bool LaunchPackage(const std::string& package_name) = 0;
};

// ---- 编辑器文档接口（自绘编辑器与 IDE 服务之间）----
struct TextRangeUtf16 { std::size_t start, end; };   // 与 HuxerUI 偏移口径一致
struct HighlightSpan { TextRangeUtf16 range; int token_kind; };  // token_kind 对齐 t_lexer TTokenKind 子集

class EditorDocument {
 public:
  virtual ~EditorDocument() = default;
  virtual std::string Text() const = 0;                       // UTF-8 全文
  virtual bool Dirty() const = 0;
  virtual void SetDiagnostics(std::vector<CompilerService::Diagnostic>) = 0;
  virtual void RevealPosition(int line, int column) = 0;      // 诊断点击跳转
};

}  // namespace tiehuxer
```

桩实现约定（P0）：CompilerService 桩可直接 exec 真 aster
one-shot（接口形状已按守护定，P1 换守护不改签名）；
InstallService 桩走 ACTION_VIEW，P1 换 PackageInstaller；
EditorDocument 先由 P1 编辑器原型实现。

## 7. 待拍板/待验证清单（给主线）

1. android.jar 载荷：用现有 9.5 MB 精简版，还是再瘦身到
   只留类壳（目标体积？）；载荷总预算（stdlib-t 1.1 +
   依赖库 4.0 + extra_java 0.4 + runtime/hal 0.5 +
   android.jar 9.5 + aster 本体 8.7 ≈ 24 MB 级进 APK
   （压缩后小于此数，载荷多为文本/jar 可压），
   是否可接受，还是载荷首启下载/按需解包）。
2. extractNativeLibs=true 的代价接受与否（方案 b 前提）；
   若不可接受，提前启动 (c1) 独立进程评估。
3. aster 侧增量需求排期：build-t-apk --keystore/--cert
   （release 签名）、diagnose-t 多错误/结构化构建诊断、
   complete-t、.t 格式化——均要改 aster 仓库，逐项拍板。
4. 真机验证顺序建议：先验 (b) 最小闭环（exec aster 编
   模板→安装→运行）与编辑器 IME 原型两件最高风险事，
   再铺界面一比一还原。
