# 调试应用日志通道研究（高版本 Android）

日期：2026-12-17。背景：TieHuxer（`com.inanib.aster`，targetSdk 36）日志页要显示
调试打包安装的应用的运行日志；构建信息在构建页。结绳原版能做到。
结论先行：**走产物内注入日志转发（广播回宿主），与结绳原版同一路线**；
READ_LOGS/logcat 跨应用在高版本不可作产品路线，只能作可选增强。

## 1. READ_LOGS 权限

- 保护级别 `signature|privileged|development`。官方文档明说
  “Not for use by third-party applications, because Log entries can contain
  the user's private information”。Android 4.1（API 16）起普通应用声明了也
  拿不到，只有特权/预装应用可持有。
  （developer.android.com/privacy-and-security/risks/log-info-disclosure）
- `development` 位意味着可用 adb 一次性授予：
  `adb shell pm grant <pkg> android.permission.READ_LOGS`。
  实测结论（多方一致）：授权**跨重启、跨覆盖安装保留**，卸载重装失效；
  授予后应用进程需重启才生效。应用自己 exec `pm grant` 不行（无 shell 身份）。
- Android 13+ 新增 LogcatManager 门：持有 READ_LOGS 的应用读全设备日志时，
  系统弹一次性用户同意（“Allow one-time access”），且**应用必须在前台**
  （top app），后台/前台服务自动拒绝；同意后窗口约 60 秒，过期再弹。
  （support.google.com/android/answer/12986432 及 XLogcatManager 说明）
  对 IDE 场景是致命伤：调试应用在前台运行时宿主在后台，正好被拒；
  切回宿主看日志时 60 秒窗口又大概率已过。只能读到同意后新产生的日志，
  崩溃当场的那段拿不全。
- 判定：不可作默认路线。可作“高级可选”：用户自己 adb 授权后，
  宿主在前台时补读系统级日志（崩溃栈、ANR、系统行），锦上添花。

## 2. 应用内 exec logcat

- 无 READ_LOGS 时，logd 按 uid 过滤：应用只能读**自己 uid** 的日志行。
  `logcat --pid <调试应用pid>` 也一样，跨 uid 的行在 logd 侧就被滤掉，
  不是 logcat 命令行参数能绕的。Android 4.1 起如此，高版本未变。
- 宿主与调试应用是不同包名、不同 uid（除非 sharedUserId，见 §4），
  所以宿主 exec logcat 只能看到宿主自己的日志，看不到调试应用的。
- 判定：单独不可行。它只在两处有用：(a) 调试应用**自己**进程内读自己
  的 logcat 再转发（见 §3 变体）；(b) 已 adb 授 READ_LOGS 时宿主读全量。

## 3. 调试应用自带日志通道（推荐，结绳原版即此路线）

### 原版实物证据（只读分析 host_develop_5_ushs.apk，4.7-alpha2）

- 权限表**没有** `READ_LOGS`；targetSdk 28；有 `MANAGE_EXTERNAL_STORAGE`、
  `SYSTEM_ALERT_WINDOW`、`moe.shizuku.manager.permission.API_V23`。
- Manifest 有导出接收器 `com.qiplat.develop.broadcast.AppLogReceiver`，
  intent-filter 三个 action：
  - `debug.intent.action.SEND_LOG_LINE`
  - `debug.intent.action.SEND_STACKTRACE`
  - `debug.intent.action.SEND_APP_MEMORY`
- 即：调试打包的产物内注入了日志发送代码，运行期把日志行/崩溃栈/内存
  信息以广播发回宿主，宿主接收器收下显示在日志页。Shizuku 是另一条
  可选增强（见 §5），不是日志页主通道。

### 路线变体对比

| 变体 | 机制 | 高版本限制 | 评价 |
|---|---|---|---|
| 广播回宿主 | 产物发显式广播（setPackage 宿主包名）到宿主导出接收器 | 显式广播不受 Android 8 隐式广播限制；接收器 exported=true 即可（Android 12+ 须显式声明 exported）。后台发送显式广播可达 manifest 接收器 | **推荐**。与原版一致，无权限、无存储、实时 |
| 共享目录文件 | 产物写 `/sdcard/AsterIDE/logs/<pkg>.log`，宿主 tail | 产物要写共享存储：targetSdk 36 下需 MANAGE_EXTERNAL_STORAGE 或 MediaStore/SAF，给每个调试产物加全文件访问权限不可接受；应用专属外部目录（Android/data/<pkg>）宿主无权读（Android 11+ 限制） | 不推荐。权限面太重 |
| 本地 socket | 宿主起 localhost server，产物连回 | 产物需 INTERNET 权限（调试包可加）；宿主后台被杀则断；端口管理/鉴权要自理 | 可行但比广播重，无收益 |
| ContentProvider | 宿主导出 provider，产物 insert/call | 每次日志一次 binder 往返，量大时开销；provider exported 的攻击面 | 可行，广播更简单 |
| 产物自读 logcat 转发 | 产物进程内 exec `logcat --pid self`，把读到的行广播回宿主 | 只能读自己 uid，正好够；但多一个子进程+解析，且日志先写 logcat 再读回有延迟/截断 | 作为**补全**手段：捕获未走注入点的日志（第三方库、系统对本进程的行） |

### 注入点设计（产物侧）

调试打包时由编译器/运行时注入，正式打包不注入（或注入空实现）：

1. **日志 API 出口**：基本库的日志/输出类 API（结绳语义的日志输出、
   `控制台.输出` 等）在调试构建下双写：原 logcat + 广播
   `SEND_LOG_LINE`（extras：level/tag/message/pid/time/package）。
2. **未捕获异常**：运行时装 `Thread.setDefaultUncaughtExceptionHandler`
   （安卓窗口载体）/ native 信号处理（安卓原生窗口载体），崩溃时发
   `SEND_STACKTRACE` 再走原崩溃流程。注意广播是异步的，进程将死时
   须用 `goAsync` 等价手段或先落盘后发——原版有此 action 说明它也
   这么做；可靠性上可加“崩溃文件兜底”：写应用专属目录，下次启动
   宿主经广播请求或产物启动时补发。
3. **内存/心跳**（可选，对齐原版 `SEND_APP_MEMORY`）：调试运行时
   周期发内存占用，日志页可显示。非必需，后置。
4. **自读 logcat 补全**（可选第二阶段）：产物内起线程读自己 pid 的
   logcat，过滤掉已双写的 tag 后转发，补第三方库日志。先不做，
   日志页先覆盖注入点日志+崩溃栈。

### 宿主侧

- Manifest 导出接收器（或运行时注册，宿主进程活着时收；manifest
  接收器可在宿主被杀时拉起进程收崩溃栈，推荐 manifest 声明）。
- 安全：接收器 exported 意味着任何应用可伪造日志行。缓解：
  extras 带调试会话 token（构建时生成、注入产物、宿主校验），
  无 token/错 token 丢弃；日志页只显示当前调试包名+token 的行。
  原版 action 名无包名前缀（`debug.intent.action.*`），我们用自有
  前缀如 `com.inanib.aster.debug.SEND_LOG_LINE`，避免与原版串扰
  （两宿主同机时互不收对方调试应用的日志）。
- 日志页缓冲：环形缓冲上限（如 5000 行）、按 level 着色、清空按钮
  已有；构建页与日志页数据分离（已按用户 2026-12-17 说明分工）。

### 与 Aster 编译器的关系

- 注入开关：调试打包 vs 正式打包的差异点。宿主已区分两种运行配置；
  编译器侧需要一个构建参数（如 `--debug-log-channel <host-pkg> <token>`）
  控制是否注入发送代码与 debuggable 标志。改动面在 Aster 的
  packaging/manifest/carrier 层（`src/packaging/`、`src/backend-dex/carrier.*`、
  `src/manifest/` 已有 debug 相关处理），双载体都要接：
  安卓窗口（DEX 侧 Java/Kotlin 运行时代码发广播）、
  安卓原生窗口（native 运行时经 JNI 调 Context.sendBroadcast）。
- 基本库日志 API 的双写点在 stdlib-t 运行时层，编译器只传开关+token，
  不改用户源码语义。正式打包产物逐字节不含通道代码（或含空实现，
  须与结绳正式包语义对齐：正式包不发日志广播）。
- 体积：注入代码量小（一个发送函数+异常处理），对裁包数字影响
  须实测汇报，不许靠砍日志功能换体积——调试包本就不是体积竞赛对象。

## 4. 旁路：sharedUserId / UsageStats / Accessibility

- **sharedUserId**：宿主与调试产物同签名+同 sharedUserId 则同 uid，
  logcat 互读、私有目录互访全通。但 API 29 已 deprecated，
  Android 13-QPR 起官方要求 `sharedUserMaxSdkVersion="32"` 阻止新
  用户拿到共享 uid；新应用在高版本基本走不通，且把 IDE 与任意
  调试产物绑成同一安全域，产物崩溃/恶意代码可读宿主数据。否决。
- **UsageStats**：只能拿前台应用/使用时长，拿不到日志内容。无用。
- **Accessibility**：能读界面文本，读不到日志；且审核与用户信任
  成本极高。否决。
- **ApplicationExitInfo**（API 30+）：应用只能查**自己包名**的退出
  记录（崩溃/ANR/被杀原因+trace），宿主查不了调试应用的。
  但产物可在下次启动时自查并广播回宿主，作为崩溃栈兜底的补充
  （native crash tombstone API 31+）。可作 §3 的增强，非主通道。

## 5. Shizuku / root

- Shizuku 服务以 shell uid 2000 运行，shell 在 log 组（1007）内，
  可读全设备 logcat（不受 uid 过滤；Android 13 LogcatManager 的
  同意门针对持有 READ_LOGS 的应用进程，shell 身份读日志的实际
  行为各 ROM 有差异，须真机实测，不能假设）。
- 原版集成了 Shizuku（权限+ShizukuProvider 在 manifest 里），
  大概率用于免确认安装/文件访问等，日志也可能借它补读。
- 用户真机有 KernelSU 临时 root，但产品路线不能依赖 root/Shizuku：
  普通用户没装、每重启要重激活。定位为**可选增强**：检测到
  Shizuku 可用时，日志页可补系统行/崩溃当场日志；不可用时
  广播通道照常工作。P2 不做，登记后置。

## 推荐路线与实施顺序

1. **主通道：产物注入广播回宿主**（§3），对齐原版三 action 语义，
   自有 action 前缀+会话 token。宿主接收器+日志页缓冲先行，
   编译器加 `--debug-log-channel` 开关与双载体注入点。
2. 崩溃栈：未捕获异常广播+落盘兜底；ApplicationExitInfo 自查补发
   作第二阶段增强。
3. 自读 logcat 补全第三方库日志：第二阶段，按需。
4. READ_LOGS（adb 授权）/Shizuku 补读系统日志：可选增强，后置，
   不进默认流程、不弹窗索要。

未实测项（实施时真机验证）：显式广播在宿主后台/被杀时的到达率与
延迟（厂商 ROM 后台限制差异）、崩溃瞬间广播是否来得及发出、
Android 16（SDK 36）上 LogcatManager 门对 shell/Shizuku 的实际行为。

## 加固清单（用户 2026-12-17 12:50，原版广播不稳定）

原版日志广播有时候获取不到。实施时针对性加固，不照抄不可靠点：

1. **显式广播指定宿主包**（setPackage com.inanib.aster），不走隐式。
2. **宿主接收器 exported + 权限保护**
   （com.inanib.aster.permission.DEBUG_LOG）+ 会话 token 校验。
3. **日志落盘兜底**：接收器先落盘 /sdcard/AsterIDE/logs/app.log
   （1 MiB 环形上限），日志页回来补读尾部 64 KiB；广播丢失不丢已收行，
   宿主进程被杀时 manifest 接收器拉起进程收行。
4. **批量合并发送**：extras `lines` 数组，产物侧合并突发日志，
   防广播风暴被系统限流（产物注入侧实施）。
5. **崩溃栈先落盘再广播**：产物侧未捕获异常先写私有目录再发
   SEND_STACKTRACE，下次启动补发（产物注入侧实施）。
6. **宿主前台服务保活接收**：调试会话期间宿主 FGS 保活，
   降低厂商 ROM 后台杀进程导致的接收丢失（待实施，须处理
   Android 14+ FGS 类型与后台启动限制）。

宿主侧 1–3 已实施（DebugLogReceiver + 日志页补读，2026-12-17）；
4–6 在编译器注入侧与宿主保活轮次实施，正式打包不注入通道。

实测补充（2026-12-17 NX789J）：宿主运行中显式广播+批量 lines
到达并落盘、日志页补读显示 ✅；宿主 stopped（force-stop）状态下
即使产物带 FLAG_INCLUDE_STOPPED_PACKAGES 也未到达——这正是原版
「有时候获取不到」的复现。结论：调试会话期间宿主前台服务保活
（清单第 6 项）是必需项而非可选，产物侧仍须带
FLAG_INCLUDE_STOPPED_PACKAGES + 声明 DEBUG_LOG 权限。

## 实施记录（2026-12-17，宿主/基本库层，未碰编译器）

dex-gc 保留探针（主机，79 文件全量 + --placeholder-externals
--debuggable，入口不调用日志 API，双载体）：

- Provider 类自带 @附加清单 声明：被剪。编译日志明示
  `declared-class component <provider ...AsterDebugLogProvider>
  pruned (declaring class unreachable; permissions unchanged)`，
  DEX 无该类、manifest 无 provider 节点，DEBUG_LOG 权限保留。
  双载体一致（activity 24,122 B / native 33,065 B）。
- Provider 节点改由另一持有类声明（片段命名他类）：存活。
  编译器语义（aster.cpp R6 注释）：命名他类的片段是无条件
  manifest root。dex-gc roots 出现 manifest=1，DEX 有
  AsterDebugLogProvider、manifest 有 provider
  （exported=false、initOrder=100），双载体一致。
- 全量注入形态（生成 provider + 调试操作/控制台双写替换文件）
  入口调用与不调用日志 API、双载体四包全编过且 verify-t-apk
  PASS（activity 27,094/27,023 B，native 36,101/35,977 B）；
  正式形态（原基本库、无 --debuggable）25,044 B，DEX/manifest
  无 provider、无 SEND_LOG_LINE、无 DEBUG_LOG 权限。
- 结论：不需要编译器 GC root 即可实施；但依赖「片段命名他类
  = 无条件 root」这一编译器语义，编译器侧若收紧 R6 需同步
  给出 --debug-log-channel 或 GC root 标记（已登记，未改编译器）。

已实施（TieHuxer）：

- core/debug_log：token 生成（32 hex，/dev/urandom）、注入文件
  生成（provider+持有类、结绳_调试工具.t 与 JVM_控制台相关.t
  双写替换）、token.txt 原子落盘。调试构建在 compiler.cpp
  替换基本库两文件并追加生成文件，token 构建成功后才落盘
  （失败不切断上一会话）；正式打包不注入。
- 产物侧：批量合并（32 行/300 ms，队列上限 2000 行丢弃计数）、
  显式广播 setPackage 宿主 + FLAG_INCLUDE_STOPPED_PACKAGES +
  token/package extras、崩溃先落盘（私有目录，带 crash_id）
  再广播、下次启动补发、宿主按 crash_id 去重、未捕获异常
  handler 链回原 handler。发送调试信息 不再走 TDRSender
  placeholder（调试构建）；正式构建保持原基本库语义。
- FGS 保活 DebugLogKeepAliveService：调试构建成功、触发安装前
  由宿主前台启动；正式打包停；低重要性通知带停止动作、点按
  回日志页；类型 specialUse（非 dataSync：无 Android 15+
  6h/24h 上限，manifest 带 subtype property）；2 小时会话
  超时兜底；停止/超时轮换 token 使旧产物失效。
- 主机测试：core 126 + plugin 203 + terminal 28 + tie_lib 51
  + build_log 29 = 437 checks 0 failures（基线 316 未降）；
  Java 壳 javac、manifest aapt2 link 过。

未验（真机收口）：FGS 在 NX789J 的实际保活效果与通知形态、
POST_NOTIFICATIONS 授权流、provider onCreate 时序下首行日志
到达率、崩溃广播与补发去重、native 载体崩溃（Java handler
覆盖不到 native 信号，ApplicationExitInfo 补发列第二阶段）、
宿主 stopped 时 FGS 能否被调试构建流程拉起（设计上由宿主
前台启动，不依赖 stopped 拉起）。

## 2026-12-17 marker 未到达定性（主机实证）

真机三 marker（调试输出/控制台.输出行/运行报错）全无、app.log
无文件。主机用载荷同款 aster（6112497）+ stdlib-t 79 文件复现
同款调试包，逐段证据：

- 清单段无罪：provider（authorities
  `<pkg>.asterdebuglog`、exported=false、initOrder=100）、
  uses-permission DEBUG_LOG（@附加权限 真进清单）、
  debuggable=true 均在；DEX 内 provider 类全名正确、token 与
  SEND_LOG_LINE/SEND_STACKTRACE action 均在。@调试 是解析期
  接受忽略，不裁方法。
- 根因在替换文件引用形态：`AsterDebugLogProvider.logLine`
  简单名（及全限定产品包名）在 aster @code-leaf degrade 遍
  从异包名（结绳.安卓/结绳.JVM）解析不了，六方法（发送调试
  信息/调试输出/调试输出2/输出行/输出/输出格式文本）全部
  "code leaf not degraded (placeholder remains)"——native 空体、
  DEX 无 peer 方法、无 logLine/consoleLine 调用点，日志静默
  丢弃。原版同位置（android.util.Log/System.out 全限定 JDK
  类）degraded 正常。修法：跨类引用一律
  `#cls<调试日志注入>.logLine(...)`，六方法全 degraded、DEX
  调用点齐全（主机 checks 已固化禁裸简单名）。
- 崩溃段第二根因：运行报错 原样 throw 时，native 分发事件
  （创建完毕）里的 Java 异常被运行时 code-call 胶水 describe
  + clear 吞掉，未捕获 handler 永不触发。调试替换版改为先
  `sendCrash(ex)` 再 `throw ex`；正式版保持原 throw-only。
- 权限对话框：产物清单带全部基本库 @附加权限，危险权限为
  ACCESS_FINE/COARSE_LOCATION、READ/WRITE_EXTERNAL_STORAGE，
  首启申请所有权限弹 GrantPermissionsActivity。vd-final.py
  debug_final 已改逐段证据：A 产物/权限/token/app.log offset、
  B 未预授真实路径（顶层 activity+dump+点允许带 bounds）、
  C pm grant 预授重跑、D logcat TieApp vs TieHuxerProbe
  debug_log（token mismatch/persist 失败）vs app.log delta。

## degrade 防形态清单（2026-12-18，外部 Claude 方案登记）
注入 @code 避免或逐项 dexdump 核：匿名内部类、异常表（try/catch/finally）、字符串拼接、静态初始化块、instanceof 强转、finally、短路条件（已实证 `!= null &&` 反转、synchronized(Class.class) 静默 placeholder）。建议：关键注入方法 dexdump 与 javac+d8 黄金基线比对，纳入校验器旧败新过。
