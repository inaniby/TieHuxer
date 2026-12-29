# 构建/日志输出结构化设计（超链接定位 + 高亮）

日期：2026-12-20。用户要求：原版结绳构建/日志输出有超链接、能定位错误位置并点击跳转、带高亮；我们现在输出太乱。做好后同步 API 接口、更新插件 SDK。
本报告只读调研+设计，未改源码。证据来源：原版 APK 实物 DEX/资源字符串、reference/INVENTORY.md、已有 research、TieHuxer 源码。拿不到实证的标「未证实」。

## 1. 原版形态（实证）

### 1.1 组件与模型（DEX 类名实证）

原版底部日志页 `fragment_domain_bottom_log` 是 `HyperLinkedLogView` 全屏（INVENTORY §136）。DEX 中日志子系统类：

| 类 | 推断职责（类名实证，细节未证实） |
|---|---|
| `com.rapid.android.ui.widget.log.HyperLinkedLogView` | 带超链接的日志视图 |
| `HyperLinkedLogView$DiagnosticLinkSpan` | 诊断链接 span（可点文本片段） |
| `com.rapid.api.component.widget.log.LogView$OnHyperLinkClickListener` | 链接点击回调 |
| `com.rapid.android.ui.widget.log.LogGroupView` + `setGroup/resetGroup` | 日志分组（阶段/来源分组显示） |
| `com.rapid.api.logging.Diagnostic` / `AbstractDiagnostic` | 诊断模型（`getSeverity/getCode/getLine/getPosition/getMessage` 方法名实证，形似 javax.tools.Diagnostic） |
| `FileDiagnostic` / `URIDiagnostic` | 文件位置诊断 / URI 诊断 |
| `link/FileDiagnosticLink` / `link/URIDiagnosticLink` | 两类链接目标：文件位置、URI |
| `LogMessage` / `AndroidLogMessage` / `util/AndroidLogParser` | 日志消息模型 + Android logcat 格式解析 |
| `PrintListener` / `DateFileLogger` / `DelegateLogger` | 输出监听、按日期落盘日志 |

结论：原版不是纯文本拼接，而是**结构化诊断事件 + span 渲染**：每条输出带级别（`ERROR/WARNING/WARN/INFO/DEBUG/VERBOSE` 字符串实证）、可选文件位置、链接目标；视图按组呈现，文件位置渲染为可点 span，点击经 `OnHyperLinkClickListener` 跳转。

### 1.2 用户实机观察（2026-12-20，用户原话）

- 构建/日志输出带**超链接**，错误信息能定位位置、**点击跳转到实际位置**（编辑器对应文件行列）。
- 输出带**高亮**（分色）。

存在性以用户实机观察为准；具体分色元素与色值无原版帧实证，**未证实**：时间戳是否分色、关键字/代码片段上下文行是否存在、深浅两档确切配色、链接已访问态、长按复制行为、成功/失败汇总行格式。实施前若要像素级对齐，需用户在原版触发一次构建错误截图（深浅各一）定版配色；不定版则按 §3.4 语义色自定并标注偏差。

### 1.3 分层推断（标未证实）

`LogGroupView` 存在说明输出按组（构建阶段或来源）组织；组标题格式、阶段划分粒度未证实。`AndroidLogParser` 说明运行日志按 logcat 行格式解析级别/标签后分色呈现，与构建诊断共用同一视图模型。

## 2. 我们现状与差距

### 2.1 现状实证

- **构建页**（`src/build_log_page.cpp`）：整段日志一个 `Text` 纯色 13sp 渲染；仅有 note 行折叠（`core/build_log`，TD-F-301 等 note 折叠计数）、复制全部、长按复制、尾随滚动。无分色、无链接、不可点。
- **日志页**（`app.cpp` 日志页签）：`Text(shown)` 纯色整段；插件页签同为纯色整段（次级色）。
- **数据模型**：`compile_log`/`app_log` 都是 `std::string` 拼接。宿主进度行（载荷就绪、正在触发安装、诊断：…）与编译器原始输出逐行混排，无阶段、无时间戳、无级别字段。
- **诊断已有结构化雏形但被压扁**：`core/compiler` 的 `Diagnostic{file,line,column,message}` + `ParseDiagnostics` 已能解析 `path.t:12:3: msg` 与 `TD-F-201 at 3:4: msg` 两种行格式；但呈现时仅在构建失败后把诊断以纯文本 `文件:行:列 消息` 追加到日志末尾（`app.cpp` 构建完成段），不可点、不分色、与原始输出重复。
- **插件 API**：SDK `宿主接口.t` 只有 `诊断.上报信息/上报警告/上报错误(内容:文本型)` 三个纯文本方法；PUBLIC-API `ui.content:"log"` 为插件写行宿主渲染，`list` 形态已有 `severity?/location?` 字段与点行跳转（§198）——结构化字段在 list 形态存在、log 形态没有。
- 编译器诊断行格式实证：`aster build-t-apk: note: TD-F-301 unresolved call 'x' at …`、`aster build-t-apk: error: …`、清单错误 `aster: error: build-t-apk: manifest <provider …> names class …`。级别词（note/error）与 TD 码在行内，无 JSON 结构化输出。

### 2.2 差距表

| # | 项 | 原版 | 我们 | 差距 |
|---|---|---|---|---|
| 1 | 数据模型 | 结构化诊断事件（级别/位置/链接） | 纯文本字符串拼接 | 无事件模型 |
| 2 | 超链接定位 | 文件位置 span 可点跳编辑器行列 | 诊断纯文本追加末尾 | 不可点 |
| 3 | 高亮分色 | 级别/链接等分色（用户实证） | 全纯色单 Text | 无 span |
| 4 | 分组/阶段 | LogGroupView 分组 | 宿主行与编译器行混排 | 无阶段划分 |
| 5 | 级别区分 | ERROR/WARNING/INFO/DEBUG | 仅 note 折叠，其余同色 | 错误不醒目 |
| 6 | 汇总行 | 未证实 | 仅行数/note 数工具条 | 无成功/失败+错误警告计数汇总 |
| 7 | 链接类型 | 文件位置 + URI 两类 | 无 | URL/产物路径不可点 |
| 8 | 插件输出 | （原版插件日志形态未证实） | 纯文本三方法 | 插件不能发带位置/高亮事件 |
| 9 | 复制 | 未证实 | 复制全部/长按 | 单行复制缺（次要） |
| 10 | 运行日志解析 | AndroidLogParser 解析级别分色 | 原样纯文本 | 崩溃栈/级别不分色 |

已对齐不重做：note 折叠、尾随滚动、复制全部、构建/日志分工、日志按项目分文件。

## 3. 设计方案

### 3.1 结构化事件模型（构建/日志/插件共用一套）

```cpp
enum class LogSeverity { Debug, Info, Note, Warning, Error, Success };
enum class SpanKind { Plain, Severity, FileLocation, Uri, Code, Keyword, Timestamp, Path };
struct LogSpan { SpanKind kind; std::string text; /* link target */ std::string file; int line=0, column=0; std::string uri; };
struct LogEvent {
  LogSeverity severity;
  std::string stage;        // 阶段/分组：准备/编译/打包/安装/运行/插件id
  int64_t timestamp_ms;
  std::vector<LogSpan> spans;  // 富文本：高亮与超链接同一套 span，不搞两套
  std::string raw;             // 原始行（复制/落盘用）
};
```

- 一条事件一行（多行诊断上下文作子事件或 Code span 续行）。
- 渲染层只认 span：`FileLocation/Uri` span 可点（链接色+下划线），其余 span 按 kind 分色。**高亮与超链接同一模型**，插件发事件即同时获得两者。
- `compile_log/app_log` 字符串改为 `std::vector<LogEvent>` 环形缓冲（上限沿用日志 5000 行口径）；落盘仍写 raw 文本，补读时重新分类解析。

### 3.2 编译器诊断接入：宿主解析先行，结构化输出后置

| 路线 | 做法 | 取舍 |
|---|---|---|
| A 宿主侧解析（推荐先行） | 复用并扩展 `ParseDiagnostics`：逐行分类级别（note/warning/error/TD 码）、抽 `文件:行:列` 与 `at 行:列` 位置、路径/URL 识别成 span；宿主进度行由宿主直接发结构化事件带 stage | 不动编译器、立刻可用；解析正则需随诊断格式演进维护，位置缺文件时靠当前工程入口推断并标注 |
| B 编译器结构化输出 | aster 加 `--diagnostics=json` 每行一 JSON（severity/code/file/line/column/message） | 最准、免正则；需编译器边聊排期+载荷同步，宿主仍要兼容旧文本 |

推荐 A 先行、B 作为编译器侧需求登记；事件模型对两者同形，B 落地只换生产者。TD-F-301 note 默认折叠行为保留（按 severity=Note+code 过滤，替代现文本匹配）。

### 3.3 渲染与交互

- 每事件一行富文本（span 拼行），级别色：Error 红、Warning 橙、Note/Debug 次级灰、Success 绿、Info 正文色；`FileLocation` 链接蓝+下划线，`Code` 等宽/底色，`Timestamp` 次级色。深浅两档语义色表（待原版帧定版，见 §1.2）。
- 点击 `FileLocation`：打开编辑器对应文件标签、定位行列、当前行高亮闪烁；绳包只读文件同样可跳（只读打开）。点击 `Uri`：系统浏览器打开。产物路径 span：打开文件管理器/分享（次期）。
- 阶段分组：stage 变化插分组标题行（准备/编译/打包/安装），可折叠；构建结束汇总行：`构建成功 · 用时 X · 警告 N` / `构建失败 · 错误 N · 警告 M`，点汇总跳第一条错误。
- 工具条保留复制全部，加级别过滤（全部/错误警告/仅错误）与单行长按复制。
- 日志页同模型：运行日志行按级别词/崩溃栈特征分类分色，栈帧 `文件:行` 识别为可点 span（能映射到工程源码才跳）。
- 性能：事件行虚拟化渲染（只渲染可见行），5000 行上限；span 构建在生产者侧完成，渲染不做正则。

### 3.4 配色（自定语义色，标注与原版未定版）

深浅两档各一套语义 token（error/warning/success/link/code-bg/timestamp），取现有主题色板延伸，不新造色系；原版帧到手后只换 token 值。

### 3.5 插件 API 同步（PUBLIC-API.md）

- 新增扩展点「结构化日志事件」：`domain.panel` log 页签与构建/日志通道统一事件形 `{severity, stage?, spans:[{kind,text,file?,line?,column?,uri?}], raw?}`；旧纯文本写行自动升级为 Info 事件（兼容）。
- 插件注册链接处理：插件声明自定义 span kind 前缀（如 `plugin:<id>:<kind>`）+ 点击回调动作 id，宿主点击时分发回插件；未注册 kind 按 Plain 渲染不报错。
- `list` 形态已有 `severity/location` 与事件模型对齐字段名，避免两套词表。
- PUBLIC-API.md 新增章节 + 实现状态矩阵更新；插件页签、构建页、日志页三处同渲染组件。

### 3.6 插件 SDK 更新（宿主接口.t）

新增声明（旧三方法保留兼容）：

```
类 诊断
    方法 上报信息/上报警告/上报错误(内容)          // 旧，保留
    方法 上报位置(级别, 内容, 文件, 行, 列)        // 带文件位置链接
    方法 上报链接(级别, 内容, 链接文本, 地址)      // URI 链接
    方法 上报事件(级别, 阶段, 内容)                // 带阶段分组
```

- 级别用文本常量（`信息/警告/错误/成功`）或整数枚举，实施时与脚本子集能力对齐（子集无枚举则文本）。
- `kPluginSdkVersion` 1→2：新方法为新增能力，旧插件（sdkVersion≤1）照常加载运行；新 SDK 工程打包记录 2；宿主拒绝高于自身版本（现行规则不变）。SDK 绳包内容同步（plugin_sdk_content），补全自动关联新方法。

### 3.7 分期与验证

| 期 | 内容 | 验证 |
|---|---|---|
| P1 | 事件模型+宿主解析分类+构建页富文本渲染（分色/链接/分组/汇总/过滤），诊断不再末尾重复追加 | 主机 checks：分类/span/折叠/汇总计数；虚拟屏深浅像素帧 |
| P2 | 点击跳转编辑器定位行列+行高亮、URI 打开、日志页同模型分色 | 真机判定：造编译错误点链接落点行列正确、深浅两档高亮像素核对 |
| P3 | 插件 API/SDK 同步（PUBLIC-API 章节、宿主接口.t 新方法、sdkVersion 2、示例插件发带位置事件） | 主机 checks 兼容旧插件；真机示例插件事件渲染+点击 |
| P4（编译器侧登记） | aster `--diagnostics=json` 结构化输出，宿主切换生产者 | 诊断逐条对照文本解析结果一致 |

## 4. 待拍板（附推荐）

1. **配色定版方式**：等原版深浅截图定版 vs 先自定语义色上线、帧到再换 token。推荐后者，不阻塞 P1。
2. **编译器结构化诊断**：只宿主解析 vs 同步向编译器边聊提 JSON 输出需求。推荐登记需求、宿主解析先行。
3. **sdkVersion 升 2**：新方法即升版 vs 攒批再升。推荐升 2，旧插件兼容加载已是现行规则。
4. **汇总行与阶段分组形态**：原版未证实，按 §3.3 自定 vs 等原版帧。推荐自定、标注偏差。
