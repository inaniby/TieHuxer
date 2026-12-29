# 插件自定义面审计：原版结绳 vs TieHuxer 现状

- 日期：2026-12-21。只读研究，不改代码。
- 来源：`~/workspace/apk-analysis/APK-REPORT.md` §6（原版插件机制实测）、`reference/INVENTORY.md`、`research/PLUGIN-INTERFACES.md`、`research/PUBLIC-API.md`（15 扩展点+§6.6）、TieHuxer 源码（`src/core/plugin_*.cpp`、`src/app.cpp` 注册表查询点）。
- 证据等级：**实证**=原版 APK program.json/DEX 类名/assets 实测；**推测**=由类名/形态推断；**无**=原版无此面或无证据。
- 根本差异先说清：原版插件是 **DEX 原生代码**（`.rmx`=APK，DexClassLoader 加载，`RapidPluginActivity`/`DynamicActivity` 自绘整页，JS 桥直达 App/Clipboard/Command/Dialog/File/Project/Toast），权限面≈宿主本身。我们是**三档治理**：脚本沙箱（已实现，20 个 host_call 白名单）/组件档（未做）/原生 worker（未做），清单数据声明+宿主渲染。**覆盖面差距大半来自这个安全模型差异，不是漏做**；下表把「模型差异有意不做」与「真缺口」分开标。

## 逐面对照

| # | 自定义面 | 原版证据 | 我们现状 | 缺口 | 建议/优先级 |
|---|---|---|---|---|---|
| 1 | 自定义页面/整页 UI | 实证：`RapidPluginActivity`、`SimplePluginActivity`、`DynamicActivity` 插件自绘整页 | 部分：`domain.panel` 页签 log/list 两形态、`domain.home` open_page 数据页设计（PUBLIC-API §6.2/6.3）；无自绘页 | 插件不能做复杂表单/自绘界面，只能列表/日志/表单 schema | 组件档 ViewSpec 页面（P4 设计器同批）**P1**；自绘整页有意不做 |
| 2 | 设置页 | 实证：`platform.settingsBuilder`（androjs 代码建页）、`PluginSettings`/`ExtSettings` 纯代码填充、`AndroidSettingsBuilder` 含签名密钥页 | 已实现：`settings[]` schema 宿主生成表单、revision 生效语义（plugin_manifest/plugin_core） | 动态设置面（builder 输出 schema）未接；宿主自身设置未 schema 化（狗粮未吃完） | builder 动态面 **P2**；宿主设置 schema 化 **P2** |
| 3 | 主页/底栏 | 推测：中央菜单/主页入口代码注册（无清单点名）；底栏 5 目的地宿主固定 | 部分：`domain.home` 新增点+注册表+内置条目（plugin_extension.cpp），app 侧渲染接入程度待核；底栏不可插件改 | 主页入口点击动作 open_page 执行层未完整 | home 动作执行闭环 **P1**；底栏有意不开放 |
| 4 | 工程/项目类型 | 实证：`project.manager`，创建下拉动态供类型（安卓/网页/Linux/JS/Python/Java8/SDL3…），`TypeDescription` 在代码里 | 已实现：清单声明 project_type+templates+create_fields，内置四类型同接口（plugin_builtin.cpp），冲突具名排除 | 插件模板文件随包拷贝/参数化生成未接（通用骨架）；创建动作执行层未接沙箱 | 模板 resources 拷贝+创建动作 **P0**（插件工程类型可用性的关键） |
| 5 | 创建字段 | 实证：CreateProject `#project_info_layout` 空容器插件动态加字段 | 已实现：create_fields 全声明宿主渲染，任意 key 独立状态 | 字段 kind 只有 text/template，无 enum/开关/文件选择 | kind 扩展 enum/boolean **P2** |
| 6 | 模板 | 实证：SelectTemplate、模板 zip 随包 | 部分：内置模板真区分；插件模板只声明 id/name | 同 #4，模板内容分发未接 | 同 #4 **P0** |
| 7 | 运行配置 | 实证：androjs `RunAsPluginConfig`/`PackagePluginConfig`，调试/正式/设计器/还原异常 | 已实现：run_configs 全声明、点选即执行、按类型持久化、build_target/toolchain 分发 | custom 动作执行只限内置语义，插件自定义动作未接沙箱回调 | custom action 沙箱回调 **P1** |
| 8 | 构建流程/工具链 | 实证：`project.toolchain`（Javac8.rmx tool=javac）、`com.rapid.toolchain.*` 185 类 | 部分：toolchain 声明+分发，非 aster 具名拒绝（app.cpp:5844） | 插件工具链执行层未做（原生档前提） | 原生档探针后 **P1**（THP-P3） |
| 9 | 编辑器三点菜单 | 实证：`domain.menu`（Aster 验证/androjs 停用插件） | 已实现：注册表渲染（app.cpp:7724 QueryUiContributions EditorDots）+脚本沙箱执行 | when 条件种类有限（类型/扩展名/选区） | 基本够用，**P2** 扩 when |
| 10 | 编辑器长按/选中菜单 | 实证：`domain.menu.editor.code`（PasteJava 粘贴 Java 转结绳） | 部分：点名+注册表+内置条目；app 侧长按菜单查表渲染未确认接入（grep 无 EditorContext 查询点） | 插件长按项可能不显示/不可点；编辑动作 effects 版本校验未闭环 | 长按菜单查表+effects 落笔 **P0** |
| 11 | 文件树菜单 | 推测：`project.event.fileUi` 点名实物有（PLUGIN-INTERFACES §5），原版长按菜单九项 | 部分：注册表+内置条目齐；app 侧 FileTreeContext 查询点 grep 未见 | 同 #10，插件文件树项接入未闭环 | 文件树菜单查表+删除确认 effects **P0**（与文件树排查同批） |
| 12 | 文件管理操作 | 实证：JS 桥 File 模块、`ProjectFileManager`、`PluginLockConcealer`（文件隐藏） | 部分：host_call 工作区.读取/写入文本（工程内、拒链接/隐藏段） | 无列目录/删除/重命名/二进制读写 host_call；无文件隐藏/过滤钩子 | 工作区 host_call 补列目录/删除/重命名（宿主确认）**P1**；隐藏钩子有意不做 |
| 13 | 文件关联/打开方式 | 实证：Splash 关联 .rmx/.tsp/.tlb/.reh、`tiecode://plugin` 深链 | 部分：`project.file.openWithEditor` 声明+校验，执行骨架具名提示；宿主文件关联已接（.rmx/.tlb 限定） | 插件打开方式运行时分发未做；深链未做 | openWithEditor 分发 **P1**（布局设计器 P4 前置）；深链 **P2** |
| 14 | 新建文件选项 | 推测：creationOption 点名沿用实物 | 部分：声明+校验，执行骨架 | 新建子菜单渲染+模板落盘未闭环 | 与 #11 同批 **P1** |
| 15 | 导入导出 | 推测：菜单动作+File 桥，无独立点 | 部分：走菜单+workspace，无独立点（设计已定） | 无导入器/导出器注册面（如导入工程格式） | 独立点另行拍板 **P2** |
| 16 | 补全 | 实证：插件符号补全（Aster complete+离线兜底）、`project.language(.engine)` | 部分：静态 symbols 注册表合并已实现；动态补全调用未接沙箱 | 动态/上下文补全、hover、definition 插件源未接 | 动态补全接沙箱（300ms deadline 已定）**P0** |
| 17 | 诊断/lint | 实证：构建报错转红线、`tiecode.android.exceptionTranslator` 开放点 | 部分：诊断上报 host_call+结构化事件已实现（§6.6）；语言引擎诊断调用未接 | 主动 lint（打开/编辑触发）未接；异常翻译面收进诊断未落地 | 诊断调用接沙箱 **P1** |
| 18 | 格式化/代码操作 | 推测：菜单动作形态 | 部分：菜单+编辑器.替换选中文本 host_call 可拼 | 无格式化专用契约（全文替换+光标保持） | 格式化契约 **P2** |
| 19 | 高亮/语法 | 实证：SweetLine 语法 JSON、编辑器主题 AdjustEditorTheme | 部分：宿主 .t 规则+主题；插件贡献语法字段设计未细化 | 插件新语言高亮/主题贡献未接 | language 声明带语法文件路径落地 **P1** |
| 20 | 构建/日志输出 | 实证：HyperLinkedLogView 结构化诊断链接 | 已实现：事件模型+span 超链接+插件上报位置/链接/事件（SDK v2） | 插件自定义 span kind+点击回调未实现（已登记） | 自定义 span 回调 **P2** |
| 21 | 终端 | 实证：终端页签用户插件加的（代码注册）；jackpal Term | 已实现：宿主真 PTY 内置页签同形态；插件经 panel log/菜单接 | 插件不能注册终端命令/会话类型；shell 不做服务（有意） | 基本够用 **P2** |
| 22 | 绳包/库管理 | 实证：.tlb、TlbSettingBuilder、Maven 远程依赖 | 部分：宿主绳包页制作/安装/启停；插件随包分发绳包声明设计有 | 插件声明绳包引用未落地；绳包页未插件化（狗粮缺口 §17） | 插件绳包分发 **P1** |
| 23 | 主题/外观 | 实证：DayNight+手动切换、编辑器主题页、字体 assets | 未做：插件主题/字体贡献无面 | 主题包插件形态缺失 | 主题贡献点 **P2**（先宿主主题可调） |
| 24 | 快捷键/手势 | 无证据（原版无插件快捷键面实测） | 未做 | — | 有意不做，登记 |
| 25 | 通知/弹窗 | 实证：JS 桥 Dialog/Toast 模块 | 部分：宿主.通知 host_call | 无弹窗表单（输入框/选择列表）契约，插件交互只能靠设置页/菜单 | 弹窗表单契约（宿主渲染）**P1**，插件可用性大项 |
| 26 | 账号/云 | 实证：Login/UserCenter/Bmob 云、插件在线分发推测 | 未做：账号本地化 P5 登记；无插件市场 | 市场/更新检查/云同步全缺 | P5 **P2**，先本地账号 |
| 27 | AI | 实证：`studio.ai.base`+`studio.ai.android_assistant` 内置插件、右抽屉 AI 页、ListFilesTool | 未做：AI BYO-key P5 登记 | AI 工具面（文件/编辑器工具调用）无契约 | AI 工具契约随 P5 **P1** |
| 28 | 布局设计器组件 | 无（原版无此点，自定义组件不渲染是其老毛病） | 部分：`designer.component` 声明+校验，渲染 THP-P2/P4 | 组件档渲染函数未做，设计器本身 P4 未开工 | 随 P4 **P1** |
| 29 | 调试 | 实证：AppLogReceiver 日志/堆栈/内存广播、还原异常信息 | 部分：日志通道+结构化事件；插件调试面无 | 断点/变量查看类调试插件面缺失 | 登记 **P2** |
| 30 | 应用入口/生命周期 | 实证：`application` 入口、JS activate/deactivate（返回 false 需重启） | 部分：点名保留；脚本插件无启动/退出钩子执行 | 全局命令/启动钩子未接 | application 钩子接沙箱 **P1** |
| 31 | 插件互开放点/依赖 | 实证：`open` 段（exceptionTranslator）、`parent` 依赖（PasteJava→Javac8） | 部分：清单字段有，开放点运行时分发未做 | 插件间服务调用未落地 | **P2** |
| 32 | 脚本语言本身 | 实证：JS Rhino+X5 桥（App/Clipboard/Command/Dialog/File/Project/Toast 全模块） | 部分：.t 子集沙箱，20 host_call；无数组/闭包/继承（子集 v0） | 剪贴板/命令执行/弹窗/文件列举等桥模块缺失；子集表达力 | host_call 补剪贴板/弹窗/列目录 **P1**；子集扩数组/闭包 **P1** |
| 33 | 原生插件 | 实证：DEX 全权限（模型差异） | 未做：原生 worker 设计已定，五项探针前提 | 重活插件（工具链/语言引擎）无路 | THP-P3 探针 **P1** |

## 汇总

- **已覆盖**（声明+执行闭环）：工程类型/创建字段/运行配置、三点菜单、设置 schema、底部页签 log、结构化日志上报、插件治理（批准/指纹/启停/热重载）、内置管理器插件化、插件工程全流程。
- **部分覆盖**（声明/注册表有、执行未闭环）：长按菜单、文件树菜单、主页入口、打开方式、新建选项、静态补全、诊断上报、工具链分发、设计器组件声明、绳包分发、application 钩子。
- **未覆盖**：动态补全/诊断调用、弹窗表单、主题贡献、AI 工具面、账号/市场、原生档、组件档渲染、插件间开放点分发、深链。

## 建议先做三项

1. **执行闭环三件套（P0）**：长按菜单+文件树菜单 app 查表渲染与 effects 落笔、插件模板随包拷贝、动态补全接沙箱——都是「声明已就绪、差最后一公里」，做完插件面从骨架变可用。
2. **弹窗表单+host_call 补齐（P1）**：输入/选择弹窗契约、剪贴板/列目录/删除重命名、子集数组/闭包——插件交互表达力，示例插件能做出真功能。
3. **原生档探针（P1，THP-P3）**：工具链/语言引擎重活的唯一路，探针不过后面全堵；与 P4 设计器组件档并行评估。
