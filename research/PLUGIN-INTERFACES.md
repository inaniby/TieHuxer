# TieHuxer 插件扩展点接口清单

- 日期：2026-12-17。用户强调：结绳很多功能与界面 UI 都提供接口给插件，重构也要好好设计接口；**宿主自身功能也走同一套接口（吃狗粮）**。
- 依据：THP 设计稿/决策（`~/workspace/tiehuxer-plugin-design/DESIGN.md`、`DECISIONS.md`，THP-1–12 全按推荐 (a)）；THP-P0 骨架（`TieHuxer/src/core/plugin_manifest.*`、`plugin_core.*`、`src/plugin_page.*`）；实物清单（`~/workspace/aster-tiecode-plugin/dist/aster-0.13.rmx` 等的 `META-INF/program.json`、原版 APK 内置 `Javac8.rmx`/`TiecodePasteJava.rmx` 与 `studio.androjs`，见 `~/workspace/apk-analysis/APK-REPORT.md` §插件）。
- 本文是接口清单 + 契约规格；core 落地在 `TieHuxer/src/core/plugin_extension.*` 与清单 schema 扩字段（§14 标注落地范围）。不改 `app.cpp`，接入点见 §15。

## §0 总原则（不变式）

1. **清单数据形态优先**：插件能在界面上出现什么（菜单项、页签、入口、工程类型、运行配置、补全符号、设置项……），先在 `META-INF/program.json` 里以数据声明。宿主**不执行插件代码**即可列出、排序、过滤、画出全部 UI 贡献；执行层（THP-P1 沙箱 / P2 组件 / P3 原生 worker）只负责"点了之后做什么"。这是对原版的修正：原版工程类型、菜单标题等只存在于 DEX 代码（`ProjectManager.getTypeDescription()`、`MenuAction` 类），宿主不加载就列不出来。
2. **实物点名优先**：扩展点名沿用原版 Rapid 点位（`application`、`project.manager`、`project.language`、`project.language.engine`、`project.toolchain`、`project.component`、`project.file.creationOption`、`project.file.openWithEditor`、`project.event.fileUi`、`domain.menu`、`domain.menu.editor.code`、`platform.settingsBuilder`）。只有实物没有对应面的才新增并标注「新增」：`designer.component`（THP 已定）、`domain.panel`（底部面板页签，实物靠代码注册、无清单点名）、`domain.home`（主页/中央菜单入口，同上）。
3. **宿主吃狗粮**：宿主内置功能以「内置插件」形态注册进同一注册表——同一条目结构、同一排序/过滤/冲突规则、同一查询接口。内置条目来源标记 `builtin`（插件 id `tiehuxer.builtin`），与第三方条目的差别只有两条：永远启用、冲突时优先（见 §1.4）。宿主 UI 代码不许再硬编码菜单/页签/运行配置数组，改为查注册表后按条目 id 分发动作。
4. **清单是唯一入口**（DESIGN §2 不变式 1）：没声明的扩展点/服务/UI 贡献一律不给；运行时自报不能超出清单。批准绑字节 + 档位 + 授权（不变式 2）；新声明字段全部进契约指纹，改声明 = 改契约 = 重新批准。
5. **限额与 deadline**（THP-5）：命令参数 ≤128 KiB、结果 ≤220 KiB、默认 deadline 5 秒；交互面（补全/诊断/菜单可见性）用更紧的子限额（各节标注），超限/超时是具名失败，不拖 UI、不静默降级。沙箱档另有步数上限 500,000（THP-7）。
6. **失败局部化、点名报**：冲突条目不进表并具名列入 `conflicts`；禁用插件的条目整表退出；能力缺失报 unavailable 及原因（accepted ≠ completed ≠ verified）。

## §1 通用 UI 贡献条目（菜单/页签/入口共用）

所有"出现在界面上的一行/一格/一个页签"共用同一声明形态，挂在对应扩展点声明的 `ui` 字段下（新增字段，实物无此字段，标题/图标在代码里）。

### §1.1 清单声明形态

```json
{"point": "domain.menu", "class": "AsterVerifyMenuAction",
 "ui": {"id": "verify", "title": "Aster：验证…", "icon": "resources/verify.png",
        "order": 900, "group": "plugin",
        "when": {"project_types": ["aster.proj"], "file_extensions": [".t"],
                 "requires_selection": false}}}
```

| 字段 | 必填 | 语义 |
|---|---|---|
| `id` | 是 | 插件内唯一的小写 ASCII 标识；全限定 id = `<plugin_id>/<id>`，宿主按它分发与持久化 |
| `title` | 是 | 显示标题（中文直接写，同实物 `name` 形态） |
| `icon` | 否 | 包内相对路径图片；缺省宿主用默认图标（同原版 TypeDescription null icon 回退）。内置条目可用 `host:<资源名>` 指宿主资源 |
| `order` | 否 | 整数，默认 1000；同 placement 内升序。内置条目用 0–899 分段，插件默认 1000 起，插件可显式插队但冲突规则不变 |
| `group` | 否 | 分组名（菜单分隔线/页签组/入口区）；同组相邻渲染，组间由宿主画分隔。排序先按条目 `order`，分组只决定分隔位置，不重排 |
| `when.project_types` | 否 | 仅这些工程类型（project_type.identifier）下出现；空 = 不限 |
| `when.file_extensions` | 否 | 仅当前文件扩展名命中时出现（如 `.t`）；空 = 不限 |
| `when.requires_selection` | 否 | true 时仅编辑器有选区才出现（长按菜单用） |

校验：`ui` 只能出现在 UI 类扩展点（`domain.menu`、`domain.menu.editor.code`、`project.event.fileUi`、`domain.panel`、`domain.home`）；同一插件内 `(placement, id)` 重复拒绝；图标文件必须存在于包内（同 project_type.icon 校验）。

### §1.2 placement（落点）由点名决定，不另声明

| placement | 扩展点 | 界面位置 |
|---|---|---|
| `editor.dots` | `domain.menu` | 编辑器顶栏三点菜单（项目操作/小工具/日志…，插件项在尾部，如实物「Aster：验证…」） |
| `editor.context` | `domain.menu.editor.code` | 编辑器长按/选区菜单（实物 PasteJava 在此） |
| `fileTree.context` | `project.event.fileUi` | 文件树长按菜单 |
| `bottomPanel.tab` | `domain.panel`（新增） | 底部面板页签（构建/日志旁的终端页签即用户插件加的，实物证据） |
| `home.center` | `domain.home`（新增） | 主页中央菜单（功能键）入口格 |

### §1.3 宿主调用契约（点击后）

- 输入：`{contribution_id, context}`，context 为宿主快照：当前工程（id/类型/根路径）、当前文件（路径/扩展名）、选区（起止偏移，可空）、触发面 placement。参数 ≤128 KiB。
- 输出：动作结果数据（`{ok, message?, effects[]}`）；effects 是宿主代执行的声明式效果（打开文件、切页签、报诊断、写编辑动作…），插件不直接碰 View。结果 ≤220 KiB。
- deadline：菜单/入口动作默认 5 秒；页签内容提供方（§6）单独契约。
- 授权：动作里要用的宿主服务（editor/workspace/diagnostics…）必须已在批准时授予，未授予的调用在宿主服务层具名拒绝，不因"菜单能点"而放行。

### §1.4 注册表语义（core 已落地，§14）

- 合并顺序：内置条目 + 已启用插件条目，按 `(order, 内置优先, plugin_id, id)` 升序稳定排序。
- 过滤：禁用/未装插件条目整表退出（enable/disable/uninstall 即时进出，同工程类型注册表）；`when` 条件按查询 context 过滤。
- 冲突：同 placement 内全限定 id 重复、或插件条目 id 与内置条目全限定 id 撞车，后到者不进表并具名进 `conflicts`（不静默取一）。标题相同不是冲突（两个插件都叫「验证…」可以并存，靠来源区分）。
- 狗粮：宿主内置菜单/页签/入口以同一 `UiContributionDecl` 形态由 `BuiltinUiContributions()` 注册（§14），app 侧改为查表渲染、按 id 分发（§15 接入点）。

## §2 工程类型注册 `project.manager`（P0 已落地，本节补契约）

- 实物证据：创建工程下拉动态供类型——原版七项（结绳安卓/网页/Linux + 安卓JS/Python + Aster 安卓/Linux）因插件而存在，宿主不硬编码插件类型。
- 清单声明：`extension[].project_type{identifier,name,category,icon,templates[{id,name,description}]}`（P0 已加，新增数据形态，字段对齐实物 `TypeDescription`）。同一插件可声明多个 manager（实物 Aster 两个）。
- 宿主契约：下拉 = `BuildProjectTypeRegistry(builtin_types)`（内置在前、启用插件在后、identifier 冲突具名排除）。选模板创建工程时调用 manager 的创建动作：输入 `{type_identifier, template_id, project_name, package_name?}`，输出 `{ok, files[]}` 或具名错误；deadline 5 秒（大模板走 progress 服务报进度）。模板文件本体可随包 `resources/` 分发，宿主按声明拷贝，插件代码只做参数化生成。
- 授权：创建动作写工作区需 `tiehuxer.host.workspace` + `tiehuxer.host.project`。
- 狗粮：宿主自有工程类型（结绳安卓/网页/Linux）以同一 `ProjectTypeDecl` 形态由宿主供给注册表（P0 已是此形态）；后续把这三项也收进内置插件声明，注册表接口不变。

## §3 编辑器三点菜单项 `domain.menu`

- 实物证据：Aster 插件 `domain.menu` → `AsterVerifyMenuAction`，三点菜单尾部「Aster：验证…」；androjs `domain.menu` → 停用插件菜单项。
- 声明：§1 通用 `ui` 条目，placement=`editor.dots`。建议 `group:"plugin"`、`order≥900`，宿主在插件组前画分隔线。
- 契约：§1.3。典型动作：验证/构建/格式化当前工程；需要当前文件时用 `when.file_extensions` 先过滤，别点开才报错。
- 授权：按动作所需服务申请（editor 只读快照、diagnostics 报结果、workspace 写文件）。
- 狗粮：宿主三点菜单现有项（保存/日志/构建/Git/项目操作/小工具/终端…）注册为内置条目（core 已备示范集，§14），app 改查表后插件项自然接在尾部，不再硬编码「Aster：验证…」占位行。

## §4 编辑器长按菜单项 `domain.menu.editor.code`

- 实物证据：`TiecodePasteJava.rmx` 声明 `domain.menu.editor.code` → `PasteJavaMenuAction`（粘贴 Java 代码转结绳）；宿主长按菜单现有转到定义/查找引用/重命名/代码生成/设计布局/在终端运行。
- 声明：§1 `ui` 条目，placement=`editor.context`；代码动作类常用 `when.requires_selection:true` 与 `when.file_extensions:[".t"]`。
- 契约：§1.3，context 必带选区文本快照（≤128 KiB，超限截断并标记）；输出 effects 以编辑动作（替换选区/插入文本）为主，宿主校验偏移与文档版本后才落笔，版本对不上具名拒绝（不盲写）。
- deadline：2 秒（长按菜单点了要即时反馈；重活转 progress + 诊断面）。
- 授权：读选区属 `tiehuxer.host.editor`；写回编辑动作同样经 editor 服务批准面。
- 狗粮：宿主长按菜单八项注册为内置条目，同一过滤（无选区时 requires_selection 项隐藏）。

## §5 文件树长按菜单项 `project.event.fileUi`

- 实物点名 `project.event.fileUi`（文件界面事件）；宿主文件树长按现有复制文件/刷新文件夹/新建文件夹/删除文件/重命名/导入文件/导入图片/新建文件/打开文件。
- 声明：§1 `ui` 条目，placement=`fileTree.context`；`when.file_extensions` 按目标文件过滤（如只对 `.png` 出现「压缩图片」）。目标是文件还是文件夹由 context 区分，声明可加 `when.target:"file"|"directory"|"any"`（新增字段，默认 any）。
- 契约：§1.3，context 带目标路径（工程内相对路径）与类型；删除/重命名类效果由宿主弹确认，插件不能绕过确认直接删（effects 里声明意图，宿主执行）。
- 授权：`tiehuxer.host.workspace`（限工程目录、拒符号链接与隐藏段、原子写，DESIGN §5.2）。
- 狗粮：宿主文件树菜单九项注册为内置条目。

## §6 底部面板页签 `domain.panel`（新增点名）

- 实物证据：日志/构建旁的终端页签是用户插件加的——原版底部面板页签可由插件贡献，但实物清单无对应点名（代码注册），故新增 `domain.panel` 并标注。
- 声明：§1 `ui` 条目，placement=`bottomPanel.tab`，`title` 即页签标题。页签内容形态二选一，声明在 `ui.content`（新增）：
  - `"log"`：插件往宿主日志面写行（经 diagnostics/progress 服务），宿主渲染文本 + 清除按钮——终端/构建日志类够用，零新渲染契约。
  - `"list"`：插件按查询返回行数据 `[{title, detail?, severity?, location?}]`，宿主渲染列表、点行按 location 跳转——诊断/问题面板形态。
  - 复杂自绘 UI 不在 v0（DESIGN §3：数据契约 + 宿主渲染，不引入 RemoteRender）；表达不了记缺口，不开后门。
- 宿主契约：页签被选中/内容刷新时调用内容提供方，输入 `{tab_id, project}`，输出行数据（≤220 KiB、≤2000 行）；deadline 2 秒，超时显示带错占位（同设计器组件错误隔离形态），不空白。
- 授权：内容来源服务按需（diagnostics/workspace）；纯 log 页签只需 diagnostics。
- 狗粮：构建/日志/终端三页签注册为内置条目（core 已备，§14）；终端在 TieHuxer 是宿主功能（P2），以内置插件形态出现与原版"用户插件加终端页签"在接口上等价——这正是狗粮的意义。

## §7 主页/中央菜单入口 `domain.home`（新增点名）

- 实物：主页功能键中央菜单（官方网站/安装插件/导入工程/捐赠通道…）与主页入口格；原版插件可往主页加入口（代码注册、无清单点名），新增 `domain.home` 标注。
- 声明：§1 `ui` 条目，placement=`home.center`，`group` 决定卡片区（center/start/end 三种标题位由宿主布局决定，插件只给标题图标顺序，不给像素）。
- 契约：§1.3，context 无工程/文件（主页语境）；典型动作：打开插件自有页面（effects 声明 `open_page` + 页面数据契约，宿主渲染列表/表单形态，同 §6 数据契约）、导入、跳转设置。
- 授权：主页入口默认无工程语境，workspace 服务在此语境只给插件数据目录，不给工程目录。
- 狗粮：安装插件/导入工程/官方网站等注册为内置条目（core 示范含安装插件/导入工程）。

## §8 补全数据源 `project.language.engine`（+ `project.language`）

- 实物证据：补全/类型来自插件符号（Aster 插件补全走 `aster complete` + 离线兜底）；`project.language` 声明语言工厂（scope.identifiers 如 `aster.proj`），`project.language.engine` 为语言引擎点。
- 声明（新增 `language` 数据字段，挂 `project.language.engine` 声明）：
  ```json
  {"point":"project.language.engine","class":"AsterEngine",
   "language":{"id":"aster","file_extensions":[".ast",".proj"],
               "capabilities":["completion","diagnostics"],
               "symbols":[{"label":"输出","kind":"function","detail":"文本.输出","insert_text":"文本.输出($0)"}]}}
  ```
  `symbols` 是静态符号表：宿主不执行插件即可提供基础补全（离线兜底形态）；动态补全（按上下文/类型）走调用契约。`capabilities` 子集枚举：`completion`/`diagnostics`/`hover`/`definition`，没声明的不调用。
- 宿主调用契约（core 接口已落地，§14）：
  - 输入 `CompletionQuery{prefix, language_id, file_path, line, column, deadline_ms}`；文档快照经 editor 服务按需取，不塞进参数（128 KiB 上限）。
  - 输出 `CompletionItem[]{label, detail, insert_text, kind, source}`；单源 ≤200 项，合并后 ≤200 项，按 `(sort_order, label)` 排序，同 `(label, insert_text)` 去重（先到源优先，内置源在前）。
  - deadline：默认 300 ms（补全是打字路径，5 秒默认太松）；超时该源本次弃权并记名，不阻塞其他源与静态表。
- 授权：动态补全读文档需 `tiehuxer.host.complete`（查询）+ `tiehuxer.host.editor`（快照）；静态 symbols 无需授权（清单数据）。
- 狗粮：宿主 .t 关键字/类型/片段补全（现有 `core/completion.*` 静态表）以同一 `CompletionSource` 接口注册为内置源，与插件源合并排序——app 补全窗只查合并结果。

## §9 诊断 `project.language.engine`（capabilities 含 diagnostics）

- 实物证据：Aster 插件把 `aster build` 报错转红线；原版另有插件开放点 `tiecode.android.exceptionTranslator`（异常翻译），新体系收进语言引擎诊断面，不另设点。
- 声明：同 §8 `language.capabilities` 含 `diagnostics`；静态形态无（诊断必须跑）。
- 宿主契约：输入 `{language_id, file_path, document_version}`（快照经 editor 服务），输出 `Diagnostic[]{file, line, column, end_line?, end_column?, severity(error|warning|info), message, source, code?}`；单次 ≤500 条、结果 ≤220 KiB；deadline 5 秒（构建类诊断可走 progress 异步，accepted/completed 分段报）。
- 渲染：宿主统一画红线/问题列表（§6 list 页签可复用），插件不自绘；过期版本（document_version 对不上）的诊断整批丢弃并具名，不画错位红线。
- 授权：`tiehuxer.host.diagnostics` + `tiehuxer.host.editor`。
- 狗粮：宿主 .t 编译诊断（aster build 输出解析）以同一 Diagnostic 结构进同一面。

## §10 构建运行配置（挂 `project.manager` 声明）

- 实物证据：运行配置面（调试打包运行/正式打包运行/更新到设计器/还原异常信息）；androjs 有 `RunAsPluginConfig`/`PackagePluginConfig`——运行配置由工程类型插件提供。
- 声明（新增 `run_configs` 数据字段，挂 `project.manager` 声明）：
  ```json
  {"point":"project.manager","class":"AsterProjectManager",
   "project_type":{...},
   "run_configs":[{"id":"debug","title":"调试打包运行","kind":"debug","order":0},
                  {"id":"release","title":"正式打包运行","kind":"release","order":10},
                  {"id":"designer","title":"更新到设计器","kind":"designer","order":20}]}
  ```
  `kind` 枚举：`debug`/`release`/`designer`/`custom`；`project_types` 可选限定（缺省 = 该 manager 的工程类型）。全限定 id = `<plugin_id>/<id>`，宿主持久化"当前运行配置"存全限定 id（现有 run-config.txt 的 debug/release 二值迁移到此）。
- 宿主契约：运行配置 sheet 查注册表渲染（按 order）；点选即执行：输入 `{run_config_id, project}`，输出构建结果数据 + progress；deadline 不设 5 秒硬顶——构建是长任务，走 accepted/completed/verified 三段 + 取消（DESIGN §5.1），但单帧/参数限额不变。
- 授权：`tiehuxer.host.workspace` + `tiehuxer.host.progress`；安装 APK/悬浮窗等敏感权限只给宿主自身功能，不进插件授权（DESIGN §10-4）——插件运行配置产出 APK 后由宿主代装。
- 狗粮：宿主四项（调试/正式/更新到设计器/还原异常信息）注册为内置运行配置（core 已备，§14），sheet 改查表，插件工程类型自动带自己的配置进来。

## §11 设置页 `platform.settingsBuilder` + `settings[]`

- 实物证据：androjs `platform.settingsBuilder` → `AndroJsSettingsBuilder`（代码建设置页）；新体系改为 schema 数据（P0 已落地 `settings[]`：boolean/integer/string/enum + 默认值/上下限/双语标题，数组顺序即显示顺序，revision/active_revision 显"已保存未生效"）。
- 声明：`settings[]` 为主形态；`platform.settingsBuilder` 点保留给需要动态设置面的插件，契约输出仍是同一 schema 数据（宿主渲染），不许自绘设置页。只声明 settings 不声明 builder 点也可以（P0 示例插件即如此）。
- 宿主契约：插件页/设置页从 schema 自动生成表单；插件读激活时快照，改设置下次激活生效（DESIGN §5.3）。
- 授权：设置读写是宿主本地面，不需服务授权；设置值进指纹的只有 schema，值本身不进。
- 狗粮：宿主自身设置（深色模式等）后续按同一 schema 形态声明、同一表单生成器渲染（本轮只定契约，未迁宿主设置）。

## §12 文件打开方式 `project.file.openWithEditor` + 新建文件选项 `project.file.creationOption`

- 打开方式声明（新增 `editor` 数据字段）：
  ```json
  {"point":"project.file.openWithEditor","class":"LayoutEditor",
   "editor":{"id":"layout","title":"布局设计器","file_extensions":[".t"],
             "priority":50}}
  ```
  宿主点文件时按扩展名收集候选打开方式：priority 高者默认打开，长按/「打开方式」列全部；无候选回退宿主文本编辑器。打开契约输入 `{editor_id, file_path}`，输出页面数据契约（同 §6/§7 数据渲染）或 effects 打开宿主编辑器页签。deadline 2 秒。
- 新建文件选项声明（新增 `creation` 数据字段）：`{"id","title","file_name_template","content_template?"}`，出现在文件树「新建文件」子菜单；创建动作输入 `{option_id, parent_dir, file_name}`，宿主校验重名/路径后落盘（插件给模板数据，宿主写文件）。
- 授权：workspace（工程内）；打开方式读文件同理。
- 狗粮：宿主文本编辑器注册为内置打开方式（priority 0 兜底），布局设计器（P4）以同一形态注册 .t 的设计器打开方式——「更新到设计器」与文件打开方式共用一条路。

## §13 布局设计器组件 `designer.component`（P4 预留，THP-P2）

- 点名新增（THP 已定，原版无此点——这正是结绳设计器自定义组件不渲染的老毛病的解法）。
- 声明（新增 `component` 数据字段，P4 前只定形态、core 只校验不执行）：
  ```json
  {"point":"designer.component","class":"RatingBar",
   "component":{"name":"评分条","title":"评分条","category":"输入",
                "icon":"resources/rating.png",
                "properties":[{"name":"星数","type":"integer","default":5,"min":1,"max":10}],
                "events":["星数改变"]}}
  ```
  属性 schema 是组件真实属性表的唯一来源（DESIGN §7.2），设计器属性面板自动生成；组件名冲突（与内置/他包同名）是设计器错误具名报，不静默取一。
- 宿主契约：渲染函数（沙箱，THP-P2）输入节点 ViewSpec + 示例状态 + 渲染上下文，输出子 ViewSpec 树或绘制命令；跑崩/超时/步数超限只坏该节点、红色虚线带错占位框（DESIGN §7.3）。双载体（安卓原生窗口/安卓窗口）各渲染一次。
- 授权：渲染纯函数，沙箱白名单无文件/网络；资源读走受控接口。
- 狗粮：内置组件与自定义组件同一注册表、同一渲染路径，内置不许走设计器硬编码画法捷径（DESIGN §7.2 原话）。

## §14 core 落地范围（本轮）

| 落地项 | 位置 |
|---|---|
| 清单 schema 扩声明字段：`extension.ui`（§1）、`extension.language`（§8/§9）、`extension.run_configs`（§10）、`extension.editor`（§12）、`extension.creation`（§12）、`extension.component`（§13）；新点名 `domain.panel`/`domain.home`；全部进契约指纹、ToJson 往返、图标存在性校验 | `plugin_manifest.*` |
| UI 贡献注册表：placement 查询、when 过滤、order 排序、禁用出表、冲突具名 | `plugin_extension.*` |
| 补全数据源接口 + 合并（去重/上限/排序）+ 静态 symbols 源 | `plugin_extension.*` |
| 运行配置注册表：按工程类型查询、禁用出表、冲突具名 | `plugin_extension.*` |
| 内置插件狗粮数据：三点菜单/长按菜单/文件树菜单/底部页签（构建/日志/终端）/中央入口 + 四项运行配置，同一条目结构注册 | `plugin_extension.*` `BuiltinUiContributions()` / `BuiltinRunConfigs()` |
| 主机测试：注册/过滤/顺序/禁用出表/冲突/清单新字段校验与指纹 | `tests/plugin_tests.cpp` |

未落地（按 THP 分期，不假装）：执行层调用（P1 沙箱/P2 组件/P3 原生）、页签内容提供方与打开方式的运行时分发、宿主设置 schema 化、app.cpp 查表渲染（§15 接入点，校准/真编译线在改 app.cpp，本轮不动）。

## §15 app.cpp 接入点（给集成轮）

1. 构建：`CMakeLists.txt` 显式源文件表与 `tools/run-tests.sh` 本轮已加 `src/core/plugin_extension.cpp`，集成轮无需再改构建表。
2. Model 持 `PluginManager`（`<storage_root>/plugins`，与 plugin_page 共用同一 root）+ 每次插件启用状态变化后重建注册表快照（`BuildUiContributionRegistry` / `BuildRunConfigRegistry`，内置条目由 `Builtin*()` 供给）。
3. 三点菜单/长按菜单/文件树菜单/底部页签/中央菜单：删硬编码数组，改查 `QueryUiContributions(placement, context)` 渲染行（标题/图标/order/group 分隔），点击按全限定 id 分发：内置 id 走现有处理函数，插件 id 在执行层落地前报「插件动作执行层未接入（THP-P1）」具名提示，不静默无反应。当前硬编码的「Aster：验证…」占位行删除——它应由 Aster 插件启用后经注册表出现。
4. 运行配置 sheet：改查 `QueryRunConfigs(project_type)`；持久化存全限定 id（`tiehuxer.builtin/debug` 等），旧 run-config.txt 二值读入时映射 debug/release。
5. 补全窗：`TieCompletionProvider` 改查 `CompletionRegistry::QueryAll`，内置 .t 静态表注册为内置源，启用插件的静态 symbols 源自动并入。
6. 创建工程下拉：已由 P0 `BuildProjectTypeRegistry` 备好，内置三类型以 `ProjectTypeDecl` 供给（同 §2 狗粮）。

## §16 与 THP 已批决策的关系 / 偏差说明

- 无推翻：三档（THP-1）、minSupport=3 旧包不兼容（THP-2）、脚本 .t 子集（THP-3）、自有契约声明（THP-4）、限额数字（THP-5，本清单交互面子限额 300ms/2s 是在 5 秒默认之下的收紧，不是放宽）、worker 默认（THP-6）、沙箱几何（THP-7）、JS 替代（THP-8）、分期（THP-11：本轮是 P0 骨架的接口面补全，执行层仍按 P1/P2/P3）。
- 与 DESIGN §3 表的差异（P0 已先行，本清单沿用并说明）：设计稿的 `tiehuxer.*` 前缀点名在实物中不存在，P0 已改回实物点名；设计稿 `tiehuxer.diagnostics`/`importer`/`exporter` 点未设——诊断收进 `project.language.engine`（§9），导入导出走菜单动作 + workspace 服务，未单独设点。若后续要独立导入导出点，另行拍板。
- 新增点名两个：`domain.panel`、`domain.home`（实物靠代码注册、无清单点名，§6/§7 已标注）。这是接口补全不是决策变更；若协调者认为应并入 `domain.menu` + placement，可改点名映射，注册表结构不变。
- 宿主吃狗粮是用户 2026-12-17 新强调，DESIGN 稿只在组件档写了内置/自定义同表（§7.2）；本清单把同一原则推广到全部 UI 面，core 以内置条目示范三处（菜单/页签/运行配置，另含长按/文件树/中央入口数据）。

## §17 内置项目管理器与内置插件治理（用户 2026-12-18 16:21–16:24 登记）

1. **内置「结绳中文系列项目管理器」随 APK 内置**（安卓/网页/Linux 工程等，同结绳原版形态），且**走同一插件接口**：工程类型注册、模板、构建/运行配置、绳包、菜单/页签/补全数据源全部经 §1–§13 注册表贡献，宿主不写硬编码特例（§0.3 吃狗粮的直接应用）。JS/Python/Java8/SDL3 等内置卡同理。
2. **内置插件不允许卸载/删除**（与绳包基本库不支持删除同口径）：插件页对内置插件**不提供删除/卸载菜单项**（菜单里根本没有，不是点了拒绝，用户 16:24 细化）；`PluginManager::UninstallPackage/SetEnabled` 对 `tiehuxer.builtin*` id 具名拒绝作第二道防线（已落地+主机测试）。
3. **文件被删自动恢复**：内置载荷（编译器 payload、基本库物化）启动时由 ensurePayload/物化从 APK 恢复；内置插件注册表条目不落盘为可删文件（内置条目由代码供给、每次启动重建），删注册表文件只影响第三方插件。
4. 现状核对（2026-12-18 登记保留第1批）：插件页五张内置卡目前是 `plugin_page.cpp` 硬编码数组（无卸载菜单，符合第2条表面），但**尚未经注册表供给**——与第1条有差距，列缺口：①内置卡改由 Builtin*() 注册表条目渲染；②工程类型/模板/运行配置已走注册表（§15 已接入），构建执行仍宿主直调 aster 载荷、未抽象为 project.toolchain 贡献；③绳包管理（安装/制作/链接）是宿主页面，未声明为内置插件贡献；④补全内置 .t 静态表已注册为内置源（§15.5），插件 symbols 并入待执行层。以上不阻塞 UI 登记项批次，归插件 P1/P2 轮。
