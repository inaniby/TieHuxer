# TieHuxer P4 Lib-Git 探针（2026-12-21，只读+主机探针）

范围：只读核实本地 Lib-Git / Lib-SecureStorage / Lib-WebAuth + TieHuxer 现管线；主机 x86_64 实编实跑四件套；Android arm64 交叉编译探针测体积与 HTTPS backend。未动手机，未改工程代码（三库 `git status` 均干净）。探针源码/日志在 `research/libgit-probe-scratch/`（build 目录测后已清）。

结论先行：**Lib-Git 可接，本地四件套主机实证 PASS，Android HTTPS 是开箱的（bundled mbedTLS 3.6.7 + 系统 CA 目录），SSH 默认关。** 主要接入成本不在引擎，在三处：①离线预置两份上游源码（现管线 `FETCHCONTENT_FULLY_DISCONNECTED=ON` 会直接挡住 Lib-Git 的 FetchContent）；②APK 增量约 +1.1~1.4 MB（压缩后）；③凭据配套的 SecureStorage/WebAuth 需要 androidx AAR 进手动 dex 管线，且生物识别路径要求 FragmentActivity、现宿主不满足（非生物识别存储不受影响）。

## 1. Lib-Git 本地核实

- 位置 `~/workspace/projects/Lib-Git`，尖 `fafac0d`（2026-12-14，refactor(result)…），远端 `github.com/HuxerUI/Lib-Git`，无 tag。版本：CMake `project(git VERSION 0.1.0)`，mcpp.toml `0.1.1`（两处不一致，接入时以尖 SHA 钉住，别用 tag 形——无 tag 可钉）。
- 许可：Lib-Git 本体 MIT（Copyright 2026 HuxerUI）；底层 libgit2 v1.9.7 GPLv2 + linking exception（探针下载的 COPYING 原文核实：可链接进组合程序分发不受 GPL 约束，改 libgit2 本身仍受 GPL）；Android bundled mbedTLS 3.6.7 双许可 Apache-2.0 OR GPL-2.0-or-later（取 Apache-2.0）。Preview 的 CMake 已示范把 libgit2-COPYING / mbedtls-LICENSE 拷进 Android assets/licenses，接入时照抄这一段。
- 规模：公共头 `include/huxerui/git.h` 1,293 行；`src/*.cpp` 6 个文件约 4,867 行（git/changes/inspection/integration/repository_management/transfer + git_cli）；测试 `tests/repository.cpp` 932 行 + smart_http.py。README 要求 SDK 0.5.5 + C++20；TieHuxer 现 SDK 0.8.0-official，主机探针以 0.8.0 编库本体通过（见 §2，测试目标有 GCC ICE，属工具链问题非 API 不兼容证据）。
- API 面（`huxerui::git`，链接 `HuxerUI::Git`，`Install` 注册到 application_hooks 或直接构造 `GitService`；全部协程 `Task<>`，阻塞活在库内 4 worker 线程）：
  - 仓库：`DiscoverAsync/OpenAsync/InitAsync`（源为 `File|FileReference`，保留目录授权）、`StartClone`（含 bare/分支/深度）。
  - 历史/检视：`OpenHistoryAsync` 分页游标、`ReadCommitAsync/ReadTreeAsync/ReadBlobAsync`、blame、refs/分支/标签列表、`CompareReachabilityAsync`（ahead/behind）。
  - status/diff/暂存：`StatusAsync`（staged/unstaged/untracked/ignored/conflicted 分开报，带 `CommitPrecondition` 评审令牌）、`SummarizeDiffAsync`（Worktree/Staged/Commit 三种）、`ReadPatchAsync`（hunk+行，带 `StagingSnapshot`）、`StageFilesAsync/UnstageFilesAsync/ApplySelectionAsync`（文件/hunk/行三级暂存与取消暂存）、`RestoreAsync`。
  - 提交：`CommitAsync/AmendAsync`（评审令牌防 stale、author/committer 覆盖、allow_empty、应用自备 signer 签名）、identity 读写。
  - 集成：`SwitchAsync/ResetAsync`（带 WorktreeVersion 防覆盖）、`MergeAsync/RebaseAsync`（线性）、`CherryPickAsync/RevertAsync`、`ReadOperationAsync`（冲突三方 base/ours/theirs）、`ResolveConflictAsync/ContinueAsync/SkipAsync/AbortAsync`。交互式 rebase 与 Git LFS 走外部 git 可执行文件，Android 无此路（平台表明示 No）——P4 若要交互 rebase 须另想，线性 rebase 本地可用。
  - 管理：分支增删改名/upstream、标签、remotes、stash、submodule、linked worktree。
  - 远程：`StartFetch/StartPull/StartPush`（Transfer 句柄：进度快照、协作停止 `RequestStop`、push 策略 Normal/ForceWithLease/Force、pull 默认 FF-only）、`ReadRemoteRefsAsync`。凭据：构造 `GitService(CredentialProvider)` 同步回调自动查，或传输中 `Transfer::AnswerAuth()` 手动答；一次传输每端点自动查一次。凭据策略归应用，库不存凭据。
  - 能力自报：`GetCapabilities()` 返回 local/https/ssh/shallow/interactive_rebase/signing/git_lfs，UI 应按此显隐，别硬编码。
- 构建方式：CMake（`huxerui_add_library(huxerui_git)`，别名 `HuxerUI::Git`），C++20。libgit2 与 mbedTLS 均 **FetchContent 按 URL+SHA256 钉版下载**（libgit2 v1.9.7 tarball、mbedtls 3.6.7 tar.bz2，仅 Android 且未指定 HTTPS provider 时拉 mbedTLS），静态链接（`BUILD_SHARED_LIBS OFF`、PIC on），最终并入宿主单个 .so，无额外 .so 文件。开关：`HUXERUI_GIT_SSH`（默认 OFF，可选 libssh2/exec）、`HUXERUI_GIT_HTTPS`（默认空=平台默认；Android 自动 mbedTLS）。
- STL 构成与冲突：Lib-Git 本身不指定 STL，libgit2/mbedTLS 是纯 C。TieHuxer 现管线 `tools/build-apk.sh` 钉 `-DANDROID_STL=c++_static`、arm64-v8a、android-26、NDK 29.0.14206865；探针以同一组参数交叉编译通过（见 §2），**无 STL 冲突，不引入 c++_shared，不新增 NEEDED**（探针 .so NEEDED 仅 libz/liblog/libm/libdl/libc，均为系统库；zlib 用系统 libz，TieHuxer 已链 z）。

## 2. 主机探针实证（x86_64）+ Android 交叉探针

主机：cmake 3.28.3 + g++ 13.3，`HUXERUI_HOME=toolchains/huxerui-0.8.0-official`，Release，`HUXERUI_GIT_BUILD_TESTS=ON`。

- 配置通过（20.8s，含 FetchContent 拉 libgit2 v1.9.7）；libgit2 特性：HTTPS 用系统 OpenSSL、SHA256 用 OpenSSL、SSH 关、iconv 关。
- 库本体编过：`libhuxerui_git.a` 4,917,442 B（text 1,326,288）、`libgit2.a` 3,595,080 B（text 1,803,028）。
- 自带测试目标 `huxerui_git_repository_test` **编不过：GCC internal compiler error**（`repository.cpp:452 build_special_member_call cp/call.cc:11096`，hcg 生成副本上）。这是 g++13 对该 TU 的 ICE，未判定是 SDK 0.8.0 与 Lib-Git 0.5.5 基线差异还是纯编译器 bug；库本体与自写探针均可编可跑。接入时主机 checks 若要跑 Lib-Git 自带测试，需换 clang 或拆 TU 先验证——登记为未验项。
- 自写四件套探针（`libgit-probe-scratch/probe.cpp`，只用公共 API + UiTest 泵，与自带测试同 harness 形）：init → 写文件 → status（untracked=1）→ stage → staged diff（1 文件）→ patch（1 hunk/2 行）→ commit（oid 0d5b326c）→ 改文件 → status（unstaged=1）→ history（1 条，subject 正确）。输出 `PROBE PASS`，`cap local=1 https=1 ssh=0`；系统 git 交叉核对 `git log`/`git status` 一致。**四件套实证成立。**

Android arm64 交叉探针（同 TieHuxer 参数：NDK 29、arm64-v8a、android-26、c++_static、Release，只编 Lib-Git 本体）：

- 配置通过（24.6s，FetchContent 拉 mbedTLS 3.6.7 + libgit2 v1.9.7）；libgit2 特性：**HTTPS using mbedTLS**、SHA256 using mbedTLS、SSH 关。注意一行 `CERT_LOCATION, using certificates from /usr/lib/ssl/cert.pem`——这是构建机路径被烘进默认 CA 位置，运行时被库代码覆盖（见 §3），但若覆盖失败会落到这个不存在的路径，真机须验。
- 构建通过（约 132s，-j4）。静态库体积（.a 含调试信息，不可直接当增量）：`libhuxerui_git.a` 44,851,266 B / text 1,392,592；`libgit2.a` 16,886,592 B / text 1,596,481；mbedTLS 三件 `libmbedtls.a` text 231,737 + `libmbedx509.a` 50,266 + `libmbedcrypto.a` 447,359。text 合计约 3.72 MB。
- 链接探针 .so（stub 只引用 Install/GetCapabilities/InitAsync/OpenAsync，--gc-sections，-static-libstdc++）：stripped 3,523,048 B，gzip-9 1,380,779 B。粗粒度对象文件使仅引用入口也拉入大半。TieHuxer 已含 c++_static（NDK libc++_static.a text 全量 792,381，已在包内的部分不重复计），故**真实增量估算：stripped .so +2.7~3.2 MB，APK 压缩后 +1.1~1.4 MB**。对照现包：debug-2baf2fd2 约 26 MB（libtiehuxer.so raw 22,885,784 / 压缩 6,648,346）、noribbon-ecd16785 约 24 MB（raw 10,928,920 / 压缩 4,525,222）；增量约占现 APK 4~6%。此为探针估算，接入后以双包差分实测为准（同构建类型、同载荷，量 libtiehuxer.so stripped 与 APK 压缩差）。
- 构建耗时增量：冷构建多约 2~2.5 分钟（-j4，本机）；增量构建只在 Lib-Git/上游源码变动时重编。

## 3. Android HTTPS backend 与凭据配套

HTTPS 开箱结论（源码+交叉配置双证，真机未验）：

- Android 且未指定 provider 时，CMake 自动 FetchContent mbedTLS 3.6.7 静态编入，`USE_HTTPS=mbedTLS`，并给 wrapper 定义 `HUXERUI_GIT_ANDROID_MBEDTLS=1`。
- CA 来源：`src/git.cpp` Runtime 初始化时 `GIT_OPT_SET_SSL_CERT_LOCATIONS(nullptr, "/apex/com.android.conscrypt/cacerts")`，失败回退 `/system/etc/security/cacerts`；注释明示 libgit2 仍逐连接验链+主机名。证书错误映射为 `ErrorCode::TrustFailed`。无自带 CA 包、无需应用塞证书；企业自签 CA 无公开配置口（技术设计稿写了 configured CA roots，公共 API 未见入口——需要时登记缺口）。
- 传输超时：连接 15s / 服务器 30s（库内写死）。
- SSH 默认关：`HUXERUI_GIT_SSH=OFF`，开需自备 libssh2 交叉构建+known_hosts 策略，P4 首版建议只做 HTTPS（token/密码），SSH 登记后续。
- manifest：Preview 的 AndroidManifest 只多 `INTERNET` 权限；TieHuxer 现 manifest 已有 INTERNET，**零新增权限**。

Lib-SecureStorage（本地 `~/workspace/projects/Lib-SecureStorage`，尖 `2143fac` 2026-12-14，MIT，mcpp 0.1.0，依赖 HuxerUI 0.7.0，无 tag）：

- API：`huxerui::securestorage`，`Install/MakeInstallHook`，`SecureStorage::WithScope/WriteAsync/ReadAsync/Contains/Delete/ListKeys/Clear`（单值上限 64 KiB，SecretBytes 析构清零），`Biometrics::AuthenticateAsync/QueryCapabilitiesAsync`；策略 Accessibility 三档 × UserVerification 四档，不静默降级。
- Android 后端：AndroidKeyStore（AES-256-GCM + RSA-OAEP DEK 混合包装，密文在 getNoBackupFilesDir），API 23+；生物识别走 androidx.biometric BiometricPrompt+CryptoObject。
- 接入摩擦（实证）：①其 AAR 声明 `USE_BIOMETRIC` 并依赖 `androidx.biometric:biometric:1.1.0`——TieHuxer 手动管线目前只 dex HuxerUI.aar classes + 自家 Java + Lib-WebView 一个类，biometric 及其传递依赖（fragment/core/activity 等）须预置 AAR 并扩 build-apk.sh 的 dex 输入，manifest 手工合并 USE_BIOMETRIC；②**生物识别要求宿主 Activity 是 FragmentActivity**（Java 源码 instanceof 检查+报错文案双证），而 TieHuxer MainActivity extends HuxerUIActivity extends android.app.Activity——**BiometricPrompt 路径现宿主不可用**，除非 SDK 改基类或加 trampoline；UserVerification::None 的纯存储路径不经此检查，可用。Git token 存储用 None 档即可，生物识别门控登记为受限项。
- 体积：本体 1.6 MB 源码树，Android Java 938 行 + C++ 255 行；原生增量小（无第三方原生库），主要增量是 androidx biometric AAR 链的 dex，未实测。

Lib-WebAuth（本地 `~/workspace/projects/Lib-WebAuth`，尖 `845e897` 2026-12-15，MIT，mcpp 0.1.0，目标 HuxerUI 0.7.0，无 tag）：

- API：`huxerui::webauth`，`Install`，`WebAuthService::AuthenticateAsync/HandleCallbackUrl/QueryCapabilitiesAsync`，PKCE S256（OS CSPRNG）、state/nonce、BuildAuthorizationUrl/ParseCallbackUrl；token 交换归应用用 HuxerUI HttpClient，持久化归 SecureStorage，库只管系统浏览器会话。
- Android 后端：Chrome Custom Tabs（androidx.browser:browser:1.8.0）+ TrampolineActivity；回调 CustomScheme 或 Https App Links，应用须在 manifest 声明 WebAuthCallbackActivity 的 intent-filter 并把 UrlActivation 转发 HandleCallbackUrl。GitHub OAuth 需注册 client_id + redirect scheme（应用侧账号配置，非代码量）。
- 接入摩擦：同上，androidx.browser AAR 链须进手动 dex 管线，manifest 手工合并 trampoline activity + queries；自定义 scheme 回调有被其他应用抢注的固有风险，App Links 需域名 assetlinks（inanib.com 可用但要部署验证文件）。
- 体积：1.7 MB 源码树，Android Java 5 文件 642 行 + C++ 207 行；原生增量小，dex 增量未实测。

配套关系：Lib-Git CredentialProvider（同步、工作线程、可并发调用）← 应用凭据缓存 ← SecureStorage（异步 API）。注意同步回调里不能直接 co_await SecureStorage：须在传输前把凭据预载入内存缓存，或回调 miss 后走 AnswerAuth 手动/异步补答。Preview 的 credentials.cpp 是现成参照模型（其 Android 凭据保存平台表为 No，桌面 Keychain——Android 侧要自己接 SecureStorage）。

## 4. 接入 TieHuxer 管线的工作量与风险

管线现状（实证）：CMakeLists 已用 `huxerui_use_library(... PATH 本地克隆)` 接 CodeEditor/Lottie/Terminal/WebView 四库；Lottie/Terminal 的上游源码靠 `FETCHCONTENT_SOURCE_DIR_*` 预置到 `~/workspace/toolchains/`，且 Lottie 处已 `set(FETCHCONTENT_FULLY_DISCONNECTED ON ... FORCE)` 全局断网。build-apk.sh 手动管线：CMake/NDK 编 libtiehuxer.so → javac+d8（HuxerUI.aar classes + 自家 Java + WebView 类）→ aapt2 → zip → strip → v1+v2+v3 签名。

接入清单（按序）：

1. **离线预置（必做，否则配置直接失败）**：Lib-Git 的 FetchContent 声明名为 `libgit2` 与 `mbedtls`，预置形与现有两库一致：把钉版源码放 `~/workspace/toolchains/libgit2-src`（v1.9.7，tarball SHA256 `1a4fbe75…`）与 `~/workspace/toolchains/mbedtls-src`（3.6.7，SHA256 `a7e8bcbe…`），CMake 里在 use_library 前设 `FETCHCONTENT_SOURCE_DIR_LIBGIT2` / `FETCHCONTENT_SOURCE_DIR_MBEDTLS`。探针已下载的源码在 scratch build 的 _deps 下（61 MB / 51 MB 含测试数据），预置时建议只留构建所需或整树留存并记哈希。风险：FULLY_DISCONNECTED 下若预置路径缺失，报错信息不直观，须在 CMake 注释写清。
2. **CMake 接入**：`huxerui_use_library(tiehuxer TARGET HuxerUI::Git PATH ~/workspace/projects/Lib-Git)` 一段 + 上条预置；app.cpp application_hooks 加 `git::Install`（现为 `{lottie::Install, InstallWebView}`）。许可证文件照 Preview 形拷入 assets/licenses（libgit2-COPYING + mbedtls-LICENSE），build-apk.sh 的 stage 段要带上（现只拷 huxerui-resources，须确认 licenses 落点在资源包内还是另加拷贝）。
3. **manifest**：Git 本体零新增（INTERNET 已有）。SecureStorage 加 USE_BIOMETRIC；WebAuth 加 trampoline/callback activity + queries——均手工合并，与现有 HuxerUI.aar manifest 手工合并同形。
4. **dex 管线**（仅凭据配套时）：build-apk.sh javac/d8 输入扩 androidx AAR（biometric 1.1.0 / browser 1.8.0 及传递依赖）。载荷里已有给用户工程用的旧版 androidx AAR（fragment 1.3.6/core 1.6.0/activity 1.2.4 等，在 assets/compiler/依赖库/ 下），版本与两库要求不完全对齐、且缺 biometric/browser 本体，不建议直接挪用，另行预置并记版本。d8 min-api 26 与两库 API 23+ 要求兼容。
5. **/sdcard 仓库路径**：项目在 `/sdcard/AsterIDE/Projects/<项目>`（ProjectStore 实证，MANAGE_EXTERNAL_STORAGE 已声明）。Lib-Git 后端需要真实本地路径（File/FileReference.AsFile），/sdcard 真实路径可直接传，不走 SAF content://，与技术设计稿「Android 先 app 私有存储、SAF 只导入导出」的保守建议不同——TieHuxer 有全文件访问权限，原地操作可行，但以下须真机验：①FUSE/共享存储上 .git 锁文件、rename 原子性、mtime 精度（status 刷新性能与误报）；②文件权限位/可执行位在 /sdcard 上基本不保留（core.fileMode 误报、hook 不可执行——libgit2 本就不跑 hook）；③大小写不敏感（Projects/projects 同目录已有先例）对分支名/路径的冲突；④其他应用（原版结绳、文件管理器）同时改工作区时的 index.lock 残留恢复。`.git` 在项目目录内与现有 project.json/绳包/构建产物共存：status 会把 build 输出、.cache 等报为 untracked，须靠项目 .gitignore 模板或 status 过滤策略（应用层），且文件树/项目扫描要跳过 .git 目录（现扫描逻辑未核，接入时查）。
6. **UI 工作量（大头）**：引擎 API 齐全，但 TieHuxer 界面须对原版结绳的 Git 面（原版形态未在本探针核查）；Preview 应用（历史图/diff/选择性暂存/冲突解决）只作交互模型参照不照搬。评审令牌（CommitPrecondition/StagingSnapshot/WorktreeVersion）要求 UI 以「先评审后执行、stale 即刷新」建模，与原版若为即时操作形需做状态层适配。
7. **风险登记**：①SDK 版本差：Lib-Git 基线 0.5.5、SecureStorage/WebAuth 0.7.0、宿主 0.8.0——库本体主机+交叉均编过，但自带测试 GCC ICE 未定位，运行时行为（TaskScope/服务注册）在 0.8.0 上未验；②CA 默认路径烘焙构建机路径，靠运行时覆盖，真机 HTTPS 首验必须含证书错误用例（自签/过期应报 TrustFailed 而非放行）；③无 SSH、无交互 rebase、无 LFS（Android），原版若有对应功能须登记偏差或另寻路；④凭据同步回调与 SecureStorage 异步 API 的桥接设计；⑤libgit2 GPLv2+linking exception 与 mbedTLS Apache-2.0 的许可证文件随包分发别漏。

## 未验项

- 真机一切：HTTPS 实连（含 CA 覆盖生效、证书错误拒绝）、/sdcard 上 status/commit/锁与权限位行为、克隆大仓性能、传输取消。
- Lib-Git 自带测试在现工具链跑通（GCC ICE）；smart_http/credentials 测试未跑。
- SecureStorage/WebAuth 本体编译与 dex 增量实测；生物识别 FragmentActivity 限制的绕法（SDK 侧）。
- 原版结绳 Git 界面形态对照（决定 UI 工作量与偏差清单）。
- 接入后 APK 体积差分实测（本报告为探针估算 +1.1~1.4 MB 压缩增量）。
