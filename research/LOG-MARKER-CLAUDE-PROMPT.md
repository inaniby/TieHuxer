# 请帮我分析：Android 调试日志广播注入链，真机上 marker 始终不到达

你好。我在做一个 Android IDE 宿主应用，卡在一个调试日志通道问题上：主机侧（桌面）证据显示注入代码已正确进包，但真机上日志行始终没有到达宿主。请基于下面全部事实帮我分析可能根因、排查顺序和验证实验设计。事实我尽量写全并标注来源；标「未知」的是我确实还没拿到的数据，请不要替我假设。

---

## 1. 背景：这是什么项目

- **结绳（Tiecode）**是一款中文编程 IDE 应用（Android 上写中文关键字的 `.t` 源码，编译成 APK 运行）。原版包名 `com.tiecode.develop`，版本 4.7-alpha2，targetSdk 28。
- **TieHuxer** 是我用 HuxerUI 框架（C++ UI 框架，SDK 0.8.0）一比一重构的结绳宿主 APK，包名 `com.inanib.aster`，**targetSdk 36**，minSdk 26。界面、项目管理、代码编辑器、文件树、设置等照原版还原。
- **Aster** 是我自研的编译器，负责把 `.t` 源码编译成 APK。它随宿主一起打包（arm64 PIE 可执行文件以 `libaster.so` 名义放 jniLibs，宿主从 nativeLibraryDir exec 它做构建）。基本库（标准库）是 79 个 `.t` 文件，构建时与用户项目文件一起喂给编译器。
- **双载体**：Aster 编译产物有两种形态——
  - 「安卓窗口」：普通 Activity + DEX（Java 字节码）；
  - 「安卓原生窗口」：NativeActivity + native `.so`，DEX 只做薄壳。
  两种载体都要能跑同一份 `.t` 源码，日志注入也必须双载体都通。
- **`@code` 嵌入与 degrade**：`.t` 源码里可以嵌 `@code ... @end` 的 Java 代码片段。编译器有一个「degrade」遍，把这些 Java 片段降级（lower）成 DEX 方法（peer 方法）。**降不了的片段会变成 native placeholder：一个空体的 native 方法声明，DEX 里没有对应方法体，调用它什么都不发生，且默认不报错**——这是后面两个根因的共同土壤。编译日志里有 peer 摘要计数，形如「3 native / 17 degraded」，表示 20 个 @code 方法里 3 个没降下来。
- 真机：NX789J，SDK 36，aarch64。验证在虚拟屏上跑，不抢主屏。主机检查基线 467 checks 0 failures。

## 2. 要解决的问题：调试应用的日志怎么回宿主

IDE 里「调试打包运行」会把用户项目编译成 APK、安装、启动。宿主有一个「日志页」，要显示这个调试应用的运行日志（用户代码里的日志输出、控制台输出、崩溃栈）；构建信息单独在「构建页」，两者不混。

### 为什么不用 READ_LOGS / logcat

研究结论（2026-12-17，`research/DEBUG-LOG-CHANNEL.md`）：

- `READ_LOGS` 保护级别 `signature|privileged|development`，普通应用声明了也拿不到；adb 可一次性授予，但 Android 13+ 有 LogcatManager 门：读全设备日志要用户一次性同意且**应用必须在前台**，窗口约 60 秒。调试应用在前台运行时宿主在后台，正好被拒。不可作产品路线。
- 宿主 exec `logcat`：logd 按 uid 过滤，只能读自己 uid 的行，读不到调试应用（不同包名不同 uid）。
- sharedUserId 同 uid 路线：API 29 deprecated，高版本走不通，且安全域绑死，否决。
- 共享目录写文件：targetSdk 36 下产物要 MANAGE_EXTERNAL_STORAGE，给每个调试产物加全文件访问不可接受。

### 采用方案：产物内注入广播回宿主（与原版同一路线）

原版实物证据（只读分析原版 APK）：权限表没有 `READ_LOGS`；Manifest 有导出接收器 `com.qiplat.develop.broadcast.AppLogReceiver`，三个 action：`debug.intent.action.SEND_LOG_LINE` / `SEND_STACKTRACE` / `SEND_APP_MEMORY`。即原版也是调试产物内注入发送代码、广播回宿主。原版这条通道据用户实测「有时候获取不到、不稳定」，所以我们做了加固（见下）。

## 3. 注入链全貌（当前实现）

全部在宿主/基本库层实施，未改编译器（编译器只按普通 `.t` 源码编译注入文件）。

### 产物侧（调试构建才注入，正式构建不注入）

调试构建时，宿主生成注入文件并替换基本库两个文件，追加进编译输入：

1. **生成 provider 类** `AsterDebugLogProvider`（源码类名「调试日志注入」，`@输出名` 指定 Java 名），extends ContentProvider。`onCreate()` 调 `init(getContext())`。provider 节点不声明在自己身上，而是由另一个持有类「调试日志声明」用 `@附加清单` 注解声明，片段内容原文：
   `<provider android:name=".AsterDebugLogProvider" android:authorities="@PACKAGE@.asterdebuglog" android:exported="false" android:initOrder="100"/>`
   原因：主机探针实证，provider 自带声明时若声明类不可达会被 dex-gc 剪掉（编译日志明示 pruned）；片段命名他类是编译器的无条件 manifest root，能保活。持有类同时带 `@附加权限("com.inanib.aster.permission.DEBUG_LOG")`，产物因此声明该权限。
2. **替换基本库文件**：`结绳_调试工具.t` 与 JVM 控制台相关文件换成双写版本，公开 API 不变：
   - `调试输出(...)` → 原 logcat（`Log.i("TieApp", ...)`）+ 广播；
   - `控制台.输出/输出行(...)` → 原 stdout + 广播；
   - `发送调试信息(异常)` → 崩溃通道；
   - `运行报错` 调试版改为先 `sendCrash(ex)` 再 `throw ex`（原因见 §4 第三条）。
   跨类引用 provider 必须用 `#cls<调试日志注入>.logLine(...)` 形态（原因见 §4 第一条）。
3. **provider 内部逻辑**（纯 Java 写在 `@code` 里，节选关键形态）：
   - 静态字段：`appContext`、队列 `queue`（ArrayList，上限 2000 行，溢出丢最旧并计数）、`flushScheduled`、`crashInstalled`。
   - `init(context)`：在 `synchronized (queue)` 内给 `appContext` 赋值（嵌套 if，原因见 §4 第二条），装未捕获异常 handler，补发上次崩溃文件，flush 队列。
   - `enqueue(line)`：入队；满 32 行立即 flush，否则起守护线程睡 300ms 后 flush（批量合并防广播风暴限流）。
   - `flushLocked()`：队列空或 `appContext == null` 直接 return；否则组 Intent：action `com.inanib.aster.debug.SEND_LOG_LINE`，`setPackage("com.inanib.aster")` 显式指定宿主包，加 `FLAG_INCLUDE_STOPPED_PACKAGES`，extras 带 `token`（构建时生成的 32 hex 会话 token，注入产物）、`package`（产物包名）、`lines`（StringArrayList）。`appContext.sendBroadcast(intent)`，catch 后 `Log.w("TieApp", "debug_log broadcast failed: " + e)`（这一行是后来加的，不再静默）。
   - 崩溃：`sendCrash` / 未捕获 handler 先把栈写私有目录 `aster-debug-crash.txt`（首行 crash_id），再广播 action `com.inanib.aster.debug.SEND_STACKTRACE`（extras 同上加 `crash_id`、`message`）；下次启动 `init` 时补发同一 crash_id，宿主去重。handler 链回原 handler。
4. **token**：宿主构建时生成（/dev/urandom 32 hex），注入产物，构建成功后才原子落盘 `token.txt`（失败不切断上一会话）；停止/超时轮换 token 使旧产物失效。

### 宿主侧

- Manifest 导出接收器 `DebugLogReceiver`，exported + 权限 `com.inanib.aster.permission.DEBUG_LOG` 保护，校验 token 与包名，无/错 token 丢弃。
- 收到先落盘 `/sdcard/AsterIDE/logs/app.log`（1 MiB 环形上限），日志页回来补读尾部 64 KiB。
- **前台服务保活** `DebugLogKeepAliveService`：调试构建成功、触发安装前由宿主前台启动；类型 specialUse（带 subtype property），低重要性通知带停止动作，2 小时会话超时兜底；正式打包停。实测宿主 stopped（force-stop）状态下即使产物带 `FLAG_INCLUDE_STOPPED_PACKAGES` 广播也未到达——这正是原版「有时候获取不到」的复现，所以 FGS 保活是必需项。
- 宿主侧早期实测（2026-12-17）：宿主运行中，显式广播 + 批量 lines 到达并落盘、日志页补读显示 ✅。即接收端本身曾经通过手工广播验证。

## 4. 已定位并修复的三层根因

这条链已经踩过三层「静默丢弃」，全部是 @code degrade 相关的：

### 第一条：跨类引用简单名解析不了（2026-12-17 主机实证）

真机三 marker（调试输出 / 控制台.输出行 / 运行报错）全无、app.log 无文件。主机用同款编译器 + 79 文件基本库复现同款调试包：清单段无罪（provider、DEBUG_LOG 权限、debuggable=true 都在，DEX 内 provider 类名/token/action 都在），但替换文件里 `AsterDebugLogProvider.logLine` 简单名（及全限定产品包名）在 degrade 遍从异包名（结绳.安卓 / 结绳.JVM）解析不了，六个方法（发送调试信息/调试输出/调试输出2/输出行/输出/输出格式文本）全部「code leaf not degraded (placeholder remains)」——native 空体、DEX 无 peer 方法、无调用点，日志静默丢弃。原版同位置用全限定 JDK 类（android.util.Log / System.out）degraded 正常。
**修法**：跨类引用一律 `#cls<调试日志注入>.logLine(...)`，六方法全 degraded、DEX 调用点齐全，主机 checks 已固化禁裸简单名。

### 第二条之一：synchronized(Class.class) 降不了

provider 的 `enqueue/sendCrash/installCrashHandlerLocked` 在 DEX 里是 native placeholder，广播根本没发。共同特征是 `synchronized (AsterDebugLogProvider.class)`——degrade 降不了 `synchronized(Class.class)`，静默丢弃且无 not-degraded 提示，旧 fail-closed 因此没触发（peer 摘要 3 native / 17 degraded）。
**修法**：锁对象改队列 `synchronized (queue)`（含 init 统一），双载体 peer 均 0 native / 20 degraded，DEX 调用点/sendBroadcast 齐全；fail-closed 扩展到注入 peer native 计数 >0 即取消安装，旧包 FAIL / 新包 PASS 回归已固化。

### 第二条之二：复合条件被反转

修完 synchronized 后真机仍不到达。逐段排除：载荷/缓存无罪（主机同 cache 两轮构建 token 随轮更新，peer 0 native/20 degraded，DEX 调用点齐全）；广播/权限/FGS 无罪（真机预授权后重启产物，logcat 出现 `TieApp P2LOG`、`System.out P2CONSOLE`、崩溃栈，宿主 FGS 活着，但 app.log 仍空、广播记录无 SEND_LOG_LINE——广播根本没发出）。
**真根因**：degrade 把 provider `init` 的复合条件 `context != null && appContext == null` 降级反转（主机产物 dexdump 实证：赋值只在 context 为 null 时执行），`appContext` 永不赋值，`flushLocked/broadcastCrash` 在 `appContext == null` 处静默 return。
**修法**：宿主侧 init 改嵌套 if 绕开（`if (appContext == null) { if (context != null) { ... } }`）；两处 sendBroadcast 的 catch 不再静默，`Log.w` 打 `debug_log broadcast failed`；回归检查固化（禁复合条件 + 嵌套 if 在场），旧败新过。
**编译器侧**：已转报 Aster 编译器线，degrade 两 bug（复合条件反转 + synchronized(Class.class) 静默 placeholder）已在编译器分支 `aster-t` 提交 `c1430c4` 修复，旧败新过。

### 第三条：运行报错异常被胶水吞掉

`运行报错` 原样 throw 时，native 分发事件（创建完毕）里的 Java 异常被运行时 code-call 胶水 describe + clear 吞掉，未捕获 handler 永不触发。调试替换版改为先 `sendCrash(ex)` 再 `throw ex`；正式版保持原 throw-only。

## 5. 当前症状（最新一轮真机判定）

包：`TieHuxer-noribbon-77649213.apk`，22,136,707 B，md5 `77649213951abcffe30a9e86601ead2e`，sha256 `787cd1b1f64c4bd1c742b0c755cc7742ae432d5071385b1f7c00e56b1a2367f6`，v1+v2+v3 全签。包内 aster 载荷版本 `d83e19e`（**degrade 修复 c1430c4 之前**的编译器；宿主注入代码已含 §4 全部绕开修法）。换 c1430c4 载荷重出复验**正在进行，尚无结果**。

判定脚本在虚拟屏串行跑 debug_final（调试版）+ formal_final（正式版），结果：

| 项 | 判定 | 证据 |
|---|---|---|
| 上传/装机 | ✅ | 文件重新上传，file.fetch 核 sha 一致，装机 lastUpdateTime 2026-12-18 07:39:50 |
| 正式版零注入 | ✅ | formal_final 3/3：构建安装、无 DEBUG_LOG 权限、app.log 无 marker（新口径，见 §6） |
| 日志 marker+崩溃栈 | ❌ | debug_final：构建安装 / DEBUG_LOG 权限 / FGS ✅，但 app.log delta 空，三 marker + 崩溃栈 + 日志页全 FAIL；**产物反复 FATAL、logcat 无 TieApp/P2LOG**。宿主嵌套 if 修复真机仍未生效 |

注意与上一轮的区别：上一轮（包 `TieHuxer-noribbon-57f28cce.apk`，md5 `57f28ccee845042d759cddfffde6ba6c`，2026-12-18 00:41–01:15）症状是构建安装/DEBUG_LOG 声明/FGS ✅、app.log delta 空、三 marker 全 FAIL；再上一轮（2026-12-17 22:51–23:59）Toast 出现证明「创建完毕」事件运行、logcat TieApp/debug_log/FATAL 全空。**最新一轮出现了「产物反复 FATAL」这一新现象**，且 logcat 无 TieApp/P2LOG（即连双写的 logcat 那一路也没看到）。FATAL 的具体日志原文**未知**（还没拉全文，这是已知缺口）。

## 6. 已排除项（逐段证据）

- **清单段**：provider（authorities `<pkg>.asterdebuglog`、exported=false、initOrder=100）、uses-permission DEBUG_LOG、debuggable=true 均在产物清单；DEX 内 provider 类全名、token、SEND_LOG_LINE/SEND_STACKTRACE action 均在。
- **dex-gc 剪除**：持有类声明形态下 provider 存活，双载体一致（主机四包全编过且 verify 通过；正式形态 DEX/manifest 无 provider、无 SEND_LOG_LINE、无 DEBUG_LOG 权限）。
- **探针坐标**：早期「点错行构建未触发」已修（运行配置顶部 sheet 行 bounds 点按），后续轮次构建+安装确实发生（11–14s），不是没构建。
- **权限**：DEBUG_LOG 声明且 granted=true（预授权轮次），token.txt 落盘，FGS 通知 + specialUse isForeground 均确认。
- **权限对话框拦截**：产物首启申请所有权限会弹 GrantPermissionsActivity；判定脚本分段做了未预授权真实路径与 pm grant 预授权重跑，两段 app.log 均未生成。预授权后重启产物曾出现 logcat TieApp P2LOG / System.out P2CONSOLE / 崩溃栈（§4 第二条之二那轮），说明事件确实运行、双写 logcat 一路曾经通。
- **宿主接收端**：手工显式广播 + 批量 lines 曾到达落盘、日志页补读显示 ✅（2026-12-17）。
- **载荷/构建缓存**：主机同 cache 两轮构建 token 随轮更新，peer 0 native/20 degraded，DEX 调用点齐全。
- **正式版口径**：正式版 logcat 出现 TieApp/System.out marker 曾判 FAIL，后定性为原版基本库行为（调试输出 = Log.i、控制台输出行 = System.out.println），不算注入；零注入口径改为无 DEBUG_LOG 权限/provider + app.log 无 marker，最新轮 formal_final 3/3 ✅。

## 7. 未排除假设清单

1. **旧编译器载荷（d83e19e）的其他 degrade 静默丢弃形态**：宿主绕开了已知两处，但 provider/替换文件里可能还有其他 @code 形态被旧 degrade 静默降错（不止 placeholder，也可能像复合条件那样语义反转/错位），主机 peer 计数 0 native 只能证明「降下来了」，不能证明「降对了」。换 c1430c4 载荷复验就是为排除这条，进行中。
2. **产物反复 FATAL 的来源未知**：可能是 provider onCreate/init 崩、注入类加载失败（NoClassDefFound/VerifyError）、native 载体胶水问题，或与注入无关的产物自身崩溃。FATAL 原文未拉，是当前最大信息缺口。
3. **provider onCreate 时序**：initOrder=100 的 provider 在 Application 之前创建，`getContext()` 是否可能为 null 或 getApplicationContext 异常，被 catch 静默吞（init 路径没有 Log.w 兜底，只有 sendBroadcast 两处有）。
4. **广播发出但被系统/ROM 拦截**：显式广播 + 权限保护 + FGS 保活下，厂商 ROM 后台限制、广播队列限流、接收器权限校验失败（产物声明了 DEBUG_LOG 但签名级权限的授予语义）等，尚无广播记录侧证据（上一轮查过广播记录无 SEND_LOG_LINE，指向「没发出」而非「被拦」，但最新轮未复查）。
5. **token 不匹配被宿主丢弃**：宿主校验 token，构建失败不切 token 的设计下，多轮构建/重装后产物内 token 与宿主 token.txt 是否一致，未在最新轮逐字核对；宿主丢弃时是否有日志（TieHuxerProbe debug_log 的 token mismatch 行）最新轮未捕获。
6. **双载体差异**：判定跑的是哪种载体的产物、两种载体是否同症状，未在最新轮分开记录。native 载体下 provider/DEX 薄壳的类加载路径与安卓窗口载体不同。
7. **队列/flush 线程**：enqueue 后守护线程 sleep 300ms 再 flush，若进程在 flush 前被杀或 FATAL 循环重启，队列行可能永远发不出；但满 32 行立即 flush，且崩溃路径是同步 broadcastCrash，不依赖队列线程。
8. **app.log 落盘路径**：宿主接收后落盘 /sdcard/AsterIDE/logs/app.log，判定看的是 delta；若接收到了但落盘失败（存储权限/路径），症状与没收到相同。手工广播轮次落盘曾 ✅，但最新轮未单独复查宿主侧落盘。

## 8. 请你回答的问题

1. **「产物反复 FATAL + logcat 无 TieApp/P2LOG」**最可能是什么？在 provider 注入 + @code degrade 这个上下文里，哪些崩溃形态会让双写的 logcat 一路也消失（即 logLine 本体根本没执行到 Log.i）？请按可能性排序，并说明各自在 logcat 里应看到什么签名（异常类型/tag/进程行为）。
2. **广播静默失败的完整排查顺序**：从「用户代码调调试输出」到「宿主日志页显示」，逐段列出可观测点和判定方法（产物侧、系统侧、宿主侧），哪些段可以用 `dumpsys activity broadcasts`、logcat tag、落盘文件等手段确证「发出了/没发出/被丢弃」。
3. **@code degrade 类编译器还有哪些静默丢弃/降错形态**值得防：除 placeholder 空体、复合条件反转外，匿名内部类（provider 里用了 Runnable 和 UncaughtExceptionHandler 两个匿名类）、try/catch、字符串拼接、静态初始化顺序、synchronized、instanceof、泛型擦除等，在「Java 片段降级成 DEX」这类实现里常见坑有哪些？我们主机侧 peer 计数之外，还应加什么校验（如 dexdump 关键方法逐行核对清单）？
4. **验证实验设计**：给我一组最小实验，能二分定位到段。候选我已想到：换 c1430c4 载荷重出（进行中）；产物内加无条件 Log.e 心跳（provider onCreate、init 入口、logLine 入口、flush 入口各一行）；宿主侧手工广播复测；拉 FATAL 全文。你补充/排序，并说明每个实验的预期结果如何区分假设。
5. **provider 做注入入口的时序风险**：initOrder=100、exported=false 的 ContentProvider 在双载体（尤其 NativeActivity 薄壳）下 onCreate 时机与 getContext 可靠性如何？有没有更稳的注入入口（Application 子类、Activity 生命周期回调、静态初始化块）及各自代价？
6. 如果是你接手，你下一步**先做哪一件事**？为什么？

## 9. 约束与偏好（回答时请遵守）

- 正式打包必须零注入（产物不含 provider/权限/action），不能靠砍调试功能换体积。
- 不能改用户源码语义；注入只在调试构建替换基本库文件 + 生成文件。
- 编译器侧改动要走分支、带旧包 FAIL/新包 PASS 回归；宿主侧绕开是临时手段，根治在编译器。
- 结论要可验证：每个判断给出可观测证据形态，不要只给「可能是 X」。
