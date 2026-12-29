# TieHuxer IDE 公开接口（插件开发文档）

> 状态：2026-12-27（组件档统一注册表已落地主机、真机判定待报批，§6.5；P3 脚本执行层+执行闭环三件套+Git G1/G2/G3+P5 原生档阶段 1+2+3+.t 原生原版形态与构建任务扩展点已落地；原生档骨干迁 Lib-PluginKit 一期管线、二期桥与旧包转换、三期类型化契约+SDK v8 均已真机收口，见 §7.1；四期为收尾（本文档与示例同步现状）。插件包后缀统一与 .t 直打原生包待迁移全部完成后再统一，现阶段不宣称已统一）。面向第三方插件作者：拿到本文即可按模块实现插件。
> 依据实物：`research/PLUGIN-INTERFACES.md`、插件设计稿 `~/workspace/tiehuxer-plugin-design/DESIGN.md`+`DECISIONS.md`（THP-1–13 已批）、TieHuxer 源码注册表（`TieHuxer/src/core/plugin_manifest.*`、`plugin_core.*`、`plugin_extension.*`）、结绳 `.rmx` 实物清单格式。
> **诚实标注**：每节标。骨架=清单/注册表/治理已落地、执行层未接入；设计未实现=契约已定、代码未写。不要把骨架当可用执行层宣传。

## 0. 总览

三档插件，一套治理：

| 档 | engine | 形态 | 隔离 | 热重载 | 状态 |
|---|---|---|---|---|---|
| 脚本 | `script` | `.t` 子集 → 字节码沙箱 | 真安全隔离（步数/内存/白名单） | 保存原子替换 | 已实现（P3） |
| 组件 | `component` | 设计器组件声明（面板/属性/事件/预览形态） | 声明式，无代码执行 | 启停即进出注册表 | 已实现主机（2026-12-27 统一注册表，真机判定待报批） |
| 原生 | `native` | PluginKit worker：新 C++ `.hpk`（typed/桥契约）；旧 C ABI/.t `.rmx` 桥转换 | 故障隔离（同 UID，非安全沙箱，批准即完全信任；4 槽共享进程） | 换版重启 worker | P5 阶段 1+2+3+构建任务（SDK v7 作者面）+ PluginKit 迁移（SDK v8，§7.1） |

不变式：清单是唯一入口；批准绑字节+档位+授权；失败局部化点名报；热重载只换字节码/数据不换 `.so`；accepted≠completed≠verified。

包后缀现状（未统一，不要按统一后形态写分发说明）：脚本档/组件档仍是 `.rmx`，形态与治理不变、不进 PluginKit；旧原生 `.rmx`（C ABI 与 .t 原版形态，sdkVersion ≤ 7）照常分发，宿主安装时自动桥转换（§7.1），作者零动作；新 C++ 原生插件对 SDK v8 构建 `.hpk`。`.t` 原生插件工程 `plugin_pack` 现仍产 `.rmx`；后缀统一与 .t 直打原生包待迁移全部完成后再由 .t 侧统一设计，本期不提前。

旧结绳插件不兼容：`minSupport` 必须恰为 `3`（1=4.7 前，2=4.7），旧包 inspect 阶段具名拒绝。JS 插件由脚本档替代。

宿主吃狗粮：内置功能（含内置「结绳中文系列项目管理器」安卓/网页/Linux/插件工程四类型）走同一注册表；内置插件不允许卸载/删除，插件页不提供删除/卸载菜单项，文件被删启动自动恢复。

## 1. 插件包与清单

包形态：目录或 `.rmx`/`.zip`/`.hpk` bundle，内含 `META-INF/program.json`。上限：文件 ≤512、总 ≤64MiB、单文件 ≤32MiB、清单 ≤256KiB。

```json
{
"id": "example.hello",
"name": "示例插件",
"description": "菜单动作示例",
"engine": "script",
"versionCode": 1,
"versionName": "0.1.0",
"minSupport": 3,
"sdkVersion": 3,
"vendor": {"name": "作者", "email": "", "url": ""},
"main": "main.t",
"extension": [
{"point": "domain.menu", "class": "HelloAction",
"ui": {"id": "hello", "title": "打招呼", "order": 1000, "group": "plugin"}}
],
"services": ["tiehuxer.host.diagnostics"],
"settings": []
}
```

字段：`sdkVersion` 可选正整数，记录插件所用 SDK 版（SDK 随宿主迭代，宿主常量 `kPluginSdkVersion` 当前 7（v7 新增 .t 原生原版形态作者面+构建任务扩展点 `project.buildTask`，见 §3.5/§7；v6 原生补全源+工具链契约；v5 原生 host-service 回调七词表+result effects，见 §7；v2 结构化日志事件，见 §6.6；v3 执行闭环，见 §3.1/§4.1/§5.2；v4 原生档 worker 执行层；sdkVersion 1–6 的旧插件照常安装运行；注意原生 SDK v8 是 PluginKit 发布包的版本（契约头/bindings/示例，§7.1），与清单 `sdkVersion` 不是同一计数：`kPluginSdkVersion` 仍为 7，脚本/.t 作者面记录不变，新 `.hpk` 不写 `sdkVersion`、兼容门是 `cpp_abi`）；新建插件工程写入当前版，旧工程打包时自动升级写入并提示，高于宿主打包具名拒绝；无此字段的旧包照常安装，兼容门仍是 `minSupport=3`，`sdkVersion` 进契约指纹）；`id` 小写 ASCII 点分段（段首字母）；`name` 中文直写；`engine` ∈ script/component/native（旧 `plugin`/`js` 拒绝）；原生档另需 `target`（一包一 ABI，如 `android-arm64-v8a`）、`page_size`（4k/16k/any）、`execution_modes`；脚本/组件不得带 target，`main` 必填（原生默认 `plugin.so`）；`parent` 可选依赖插件 id；`open` 声明向其他插件开放的点。

扩展点全表（契约版本 1）：

| 点 | 用途 | 档 |
|---|---|---|
| `application` | 插件入口/全局命令 | native/script |
| `project.manager` | 工程类型/模板/运行配置 | native/script |
| `project.language` | 语言支持 | native/script |
| `project.language.engine` | 补全/诊断/hover/definition | native/script |
| `project.toolchain` | 编译工具链（重活） | native |
| `project.buildTask` | 构建任务（六锚点含管线细锚点，SDK v7） | native |
| `project.component` | 项目组件 | native/script |
| `project.file.creationOption` | 新建文件选项 | native/script |
| `project.file.openWithEditor` | 文件打开方式 | native/script |
| `project.event.fileUi` | 文件树长按菜单 | native/script |
| `domain.menu` | 编辑器三点菜单 | native/script |
| `domain.menu.editor.code` | 编辑器长按菜单 | native/script |
| `domain.panel` | 底部面板页签（新增点名） | native/script |
| `domain.home` | 主页中央菜单入口（新增） | native/script |
| `platform.settingsBuilder` | 设置页 | 三档 |
| `designer.component` | 设计器组件（新增） | component |

同一点可重复声明；一点一类时多菜单项/多构建任务同 class 以 `ui.id`/`build_task.id` 区分（事件内按动作/任务标识分发），其余 `(point,class)` 须唯一。声明数据字段全部进契约指纹，改声明=重新批准。

## 2. 生命周期与治理

```text
InspectPackage → Approve(摘要+档位/模式+授权) → InstallPackage
→ SetEnabled(激活三验) → 调用 → Upgrade(重新批准) → Uninstall(默认留数据)
```

- 契约指纹 SHA-256（归一化声明+宿主契约版本），inspect/install/activate 三处验；payload 摘要绑全部文件路径+内容，目录/ZIP 同摘要。
- 授权：`services` 是申请不是已授权；批准时授予子集，升级不自动继承新服务。插件不能给自己授权；危险能力只能本地设置打开。
- 限额：命令参数 ≤128KiB、结果 ≤220KiB、默认 deadline 5s（交互面更紧，见各模块）；原生帧 8MiB、流块 1MiB。
- 设置：`settings[]` schema（boolean/integer/string/enum+默认/上下限/双语标题），数组顺序即显示顺序；插件读激活快照，改设置下次激活生效，revision/active_revision 显示「已保存未生效」。
- capabilities 先报：宿主版本/ABI/扩展点/服务/各档可用性；缺失具名 unavailable。
- 开发模式：本地 opt-in 后脚本/组件保存即编译原子替换，沙箱规则不放宽；已安装插件改字节须重新批准。

宿主服务（申请名）：

| 服务 | 能力 |
|---|---|
| `tiehuxer.host.diagnostics` | 上报诊断/lint |
| `tiehuxer.host.progress` | 长任务进度 |
| `tiehuxer.host.workspace` | 工程目录内文件（拒符号链接/隐藏段，原子写） |
| `tiehuxer.host.complete` | 补全查询 |
| `tiehuxer.host.editor` | 文档只读快照+经批准编辑动作 |
| `tiehuxer.host.designer` | ViewSpec 只读+示例状态 |
| `tiehuxer.host.project` | 项目元数据 |

网络、shell 不是宿主服务，不能申请。安装 APK/悬浮窗等敏感权限只给宿主，插件产出 APK 由宿主代装。


## 3. 编译器模块

### 3.1 工程类型与模板 `project.manager`

```json
{"point":"project.manager","class":"MyManager",
"project_type":{"identifier":"my.proj","name":"我的工程","category":"application",
"icon":"resources/icon.png","badge":"resources/badge.png",
"build_target":"apk_activity","toolchain":"aster",
"templates":[{"id":"empty","name":"空工程","description":"","files":[{"source":"resources/templates/empty/源代码/初始代码.t","target":"源代码/初始代码.t"}]}],
"create_fields":[{"key":"template","label":"工程模板","kind":"template"},{"key":"project_name","label":"工程名称","kind":"text","default":"我的应用"},{"key":"app_name","label":"软件名称","kind":"text","default":"我的应用"}]},
"run_configs":[{"id":"debug","title":"调试打包运行","kind":"debug","action":"build_install","order":0,"build_target":"apk_activity","toolchain":"aster"}]}
```

`category` ∈ application/console/library。创建工程下拉=内置+已启用插件合并，identifier 冲突具名排除；默认选中=注册表第一项（宿主不写死默认类型名/id，选中类型离开注册表时同样回落第一项）。`icon`/`badge`（主页卡徽标）为包内相对路径（内置管理器用 `host:<资源>`），声明文件须随包存在；未声明 badge 时宿主按旧 ProjectKind 徽标回退（仅内置兼容）。创建表单字段全部由工程类型插件声明 `create_fields[]`（宿主零硬编码字段、只渲染）：`key` 唯一（`project_name`=工程目录名，其余进创建动作 `fields{}`）、`label`、`kind` ∈ `text`（`default` 预填）/`template`（模板选择器，列该类型声明的 `templates[]`）、`required` 默认真；每个 key 独立输入状态，任意新 key（如 `author`/`version`）不与工程名称共用。未声明只渲染工程名称。内置中文系列项目管理器同此声明：安卓=模板+工程名称/软件名称/软件包名，网页=工程名称+网页名称（均预填「我的网页」），Linux=工程名称（预填「我的Linux工程」），插件工程（`tiehuxer.plugin`）归类原生插件：创建表单模板选择与安卓工程同形态，模板按声明 `category`/`category_name` 分组（内置脚本插件 `tieapp_plugin` 脚本插件模板/原生插件 `tieapp_plugin_native` 原生插件模板（.t），新档由插件声明新 category 扩展、宿主零硬编码分类），表单=模板+工程名称（预填「我的插件」）+插件标识（`example.my-plugin`）+插件名称（「我的插件」）+作者（「作者」），创建即生成与安卓/Linux/网页同架构的工程：`源代码/初始代码.t`（类名与清单一致）+`绳包/`（打开时物化插件SDK）+根 `META-INF/program.json`（engine script、minSupport 3、sdkVersion 当前版、main=`源代码/初始代码.t`、domain.menu 示例、services diagnostics）+README，`project.meta` 记 fields+`sdk_version`，编辑器打开即 `源代码/初始代码.t`；旧工程根目录 `main.t` 打开/打包时自动迁移到 `源代码/` 并同步清单 main。创建分发无类型白名单：宿主按声明组装 `{type_identifier,template_id,project_name,fields{}}` 走同一创建路径，`fields{}` 逐键记入 `project.meta`（`project_name`/`template` 除外，保留键 `name`/`project_type` 具名拒绝），内置模板用其入口源码；插件模板可声明 `files[]` 随包拷贝（SDK v3）：每项 `{source,target,substitute?}`，`source` 须为包内 `resources/` 下相对路径（声明文件须随包存在，inspect 校验），`target` 为工程内相对路径（不得覆盖 `project.meta`/`project.json`/`.git/`/`绳包/`，不得重复，上限 256 项）。创建时宿主先落通用骨架，再把模板文件拷贝覆盖到新工程：文本内容与 target 路径做 `{{key}}` 占位替换，key 取创建字段值加 `project_name`/`template_id`/`project_type`，未知占位原样保留；二进制内容（含 NUL）或 `substitute:false` 原样拷贝。路径穿越（`..`/绝对路径/符号链接源）在清单校验与拷贝时双重拒绝，任一文件失败整工程回滚删除并具名报错。未声明 `files[]` 的旧插件模板走通用骨架，不回归。需 workspace+project 服务。

构建分发由声明决定、宿主不按类型 id 猜：`project_type.build_target` ∈ `apk_activity`（安卓窗口）/`apk_native`（安卓原生窗口）/`linux_elf`/`webpage`/`plugin_rmx`（插件工程，打包 `.rmx`，不走 aster 编译器）（可空=该类型不声明宿主构建），`toolchain` ∈ `aster`（宿主工具链，空同）或插件工具链 id（小写 ASCII，P5 阶段 3 原生工具链契约分发、不喂给 aster，无提供者具名拒绝不回退）。打开工程加载哪套内置基本库同样按声明的 `build_target`（apk_*→安卓基本库、linux_elf→Linux基本库、webpage→网页基本库，无声明不加载；ProjectKind 只作未注册类型的旧工程回退）。内置声明：安卓=`apk_activity`+APP 徽标、网页=`webpage`+蓝盒徽标、Linux=`linux_elf`+APP 徽标、插件工程=`plugin_rmx`+蓝盒徽标，均 `toolchain:"aster"`（插件工程打开不加载内置基本库）。

### 3.2 运行配置

挂 `project.manager` 的 `run_configs[]`，全部由工程类型插件声明，宿主零硬编码配置表：宿主按当前工程类型查注册表渲染运行配置表、顶栏标题与当前标记，点选即执行，之后运行钮执行当前配置。当前配置按工程类型分别持久化（全限定 id=`<plugin_id>/<id>`），一种类型的选择不串到另一种类型；未选过时默认该类型声明顺序第一项。

```json
"run_configs":[
 {"id":"linux-debug","title":"调试构建运行","kind":"debug","action":"build_terminal","order":0,"build_target":"linux_elf","toolchain":"aster"},
 {"id":"linux-build","title":"构建二进制文件","kind":"release","action":"build_only","order":10,"build_target":"linux_elf","toolchain":"aster"}]
```

字段：`id`（小写 ASCII，插件内唯一）、`title`（表内与顶栏显示名）、`kind` ∈ debug/release/designer/custom、`action` ∈ `build_install`（构建+安装启动）/`build_terminal`（构建完成直接在终端页执行产物）/`build_preview`（构建+预览）/`build_only`（只构建不运行）/`plugin_dev`（插件工程：打包+批准清单 services+安装启用+同步 `plugins/dev/<id>/main.t` 开开发模式热重载）/`plugin_pack`（插件工程：只打包 `build/<id>.rmx`，排除 `build/`、`.git/`、`绳包/`、`project.meta`，产物经 InspectPackage 校验）/`designer`/`custom`（无构建的插件/宿主动作）、`order`（表内顺序）、`icon`（可选）、`project_types[]`（可选，空=声明它的 manager 自己的工程类型）、`build_target`/`toolchain`（可选，覆盖工程类型的构建分发声明，如安卓窗口类型另给安卓原生窗口配置 `apk_native`；空=继承类型声明，toolchain 再空=`aster`）。构建动作解析不到 `build_target`（配置与类型都未声明）时宿主具名拒绝、不猜目标。旧清单无 `action` 时宿主按 kind 推导：debug/release→build_install，designer/custom→自身。

内置「结绳中文系列项目管理器」同此声明：安卓工程=调试打包运行/正式打包运行（build_install，`apk_activity`）+更新到设计器+还原异常信息；Linux 工程=调试构建运行（build_terminal，构建完成在终端页执行）+构建二进制文件（build_only），均 `linux_elf`；网页工程=调试运行（build_preview，构建后预览，`webpage`）；插件工程=调试运行（plugin_dev）+打包插件（plugin_pack），均 `plugin_rmx`；构建配置均 `toolchain:"aster"`，designer/custom 不声明目标。构建是长任务：accepted/completed/verified 三段+取消+progress，不设 5s 硬顶。需 workspace+progress。

### 3.3 工具链 `project.toolchain`（P5 阶段 3，SDK v6）

新目标后端等重活，原生档专属：清单声明 `{"point":"project.toolchain","class":"...","tool":"javac8"}`（tool 小写 ASCII、非 aster、包内不重复），运行配置/工程类型声明 `toolchain:"javac8"` 时宿主分发到该插件 worker 的 `toolchain_build` op（不回退 aster；无已启用提供者/多提供者具名拒绝）。params：tool/class_name/build_target/action/kind/release/config_id/config_title/project{name,type,path,package_name}/output_dir（工程 `build/toolchain-<id>`，宿主预建）/output_rel_path/entry_file/sources[]（工程相对、≤512、排除 build/.git/绳包）/settings 生效快照；deadline 10 分钟（长任务）。构建回调内 diagnostics/progress 流式进构建页，workspace 读写与 project.info/settings 同阶段 2 纪律，editor/designer/complete 无快照具名拒绝。结果 `{"ok":bool,"message"?,"output_path"?,"artifact_path"?,"runnable_path"?,"package_name"?,"diagnostics":[{file?,line?,column?,severity?,message}]（≤500）,"log":[...]}`，路径工程相对且须存在于工程内宿主才按 action 落地（build_install 触发安装、build_preview 预览、build_terminal 拷私有目录终端执行、build_only 报产物）。编译器内部 AST/IR 插件不进 v0。

### 3.4 构建任务 `project.buildTask`（SDK v7，方案 A）

往 aster 构建管线插入任务的扩展点（整包替换工具链见 §3.3）：清单声明 `{"point":"project.buildTask","class":"生成版本号","build_task":{"id":"gen-version","title":"生成版本号","anchor":"before_compile","depends_on":[],"inputs":["源代码/初始代码.t"],"outputs":["build/version.txt"],"on_failure":"fail_build"}}`，宿主不执行代码即可排任务图、绑批准指纹。字段：`id` 小写 ASCII 插件内唯一；`title` 构建日志任务名；`anchor` ∈ 管线顺序六锚点（细锚点 2026-12-27）：`before_compile`（aster 调用前，写源码/生成文件会被本次编译读到）→ `after_lower`（解析+降低+绑定消费后）→ `after_resources`（清单与资源编译后）→ `after_dex`（最终 DEX 发射后）→ `before_package`（DEX+.so+资源定版、打包签名前）→ `after_package`（产物生成后、安装/预览/执行前）。中间四细锚点暂停 aster 本身（`--stage-hooks` 事件行+stdin ack），仅 APK 目标，Linux/网页工程声明细锚点任务构建开始前具名拒绝、不静默跳过；细锚点上下文经 params `stage{}` / .t `任务.源文件数量/类数量/函数数量/资源数量/权限数量/Dex文件数量/Dex字节数/原生库字节数`（对应锚点才有值，其余 0）只读下发，任务写限声明 outputs，`before_package` 写 `build/stage-assets/` 下声明 outputs 的文件进 APK `assets/`（staging 每构建清空、≤256 文件/16 MiB、与已打包条目同名具名拒绝）；细锚点任务不走 inputs 哈希跳过；`depends_on[]` 任务 id 或 `<插件id>/<任务id>`，只定序同锚点，成环/未知/跨锚点具名拒绝；`inputs[]/outputs[]` 工程相对路径（路径安全校验，outputs 不得写 project.meta/project.json/.git/绳包），宿主哈希 inputs 决定跳过（仅 before_compile/after_package）；`on_failure` ∈ `fail_build`（默认）/`warn_only`，声明决定不许运行时改。须申请并获批 workspace+progress，未获批构建具名拒绝。

任务图：准备工程（保存/物化绳包）→ before_compile 任务 → 编译打包（aster 一次调用，细锚点在管线阶段暂停串行跑任务、失败 ack 停链不产包）→ after_package 任务 → 安装/预览/终端执行。每任务日志原版同形 `任务: <工程> ==> <名称>（耗时 ms）`，跳过带 `(跳过)`，失败点名任务停链（warn_only 除外），取消构建中断当前任务调用。执行 op `build_task`，params `task_id/class_name/title/anchor/config_id/config_title/release/project{name,type,path,package_name}/inputs[]/outputs[]/settings{}`（细锚点另带 `stage{}` 阶段上下文），deadline 10 分钟；回调内 diagnostics/progress 流式进构建页，workspace 读任意工程内安全路径、写/删限声明 outputs（越界具名拒绝，effects 同守卫），editor/designer/complete 无快照具名拒绝。结果 `{"ok":bool,"message"?,"log":[...],"diagnostics":[...]}` 与工具链结果同形。.t 作者面：`类 生成版本号 : 构建任务入口` + `事件 生成版本号:被执行(任务: 构建任务参数): 构建任务结果`（见 §7）。

### 3.5 绳包（基本库）

绳包即基本库，`.tlb`=ZIP+`lib.json`。内置/安装的基本库在项目 `绳包/` 目录下，新建默认加载内置安卓基本库；编译优先工程绳包副本，无副本回退宿主载荷。插件可随包分发绳包并声明引用；制作绳包、安装/启用/停用/卸载为宿主页面。内置基本库不支持删除。

## 4. 编辑器模块

### 4.1 三点菜单 `domain.menu` / 长按菜单 `domain.menu.editor.code`

通用 UI 条目（§6.1）声明，placement 由点名决定。三点、编辑器长按（`domain.menu.editor.code`）、文件树长按（`project.event.fileUi`）三面均已接注册表查表渲染：宿主按 `when`（工程类型/文件扩展名/选区/文件树目标 file|directory）过滤，内置项在前、插件项按 order 追加，点击在脚本沙箱执行入口类 `菜单动作()`（回退 `执行()`/`自定义动作()`）。一个入口类服务多项时用 `宿主.取动作标识()`（全限定 `<plugin_id>/<ui id>`）分发；文件树上下文用 `文件树.取目标路径()`（工程相对路径）/`文件树.取目标类型()` 读取。effects 经宿主落笔、插件不碰 View：`编辑器.替换选中文本(文本)` 带文档版本校验（菜单点击时快照全文+选区，落笔时文档已变化则具名拒绝；绳包只读拒绝）；`工作区.请求删除(相对路径)` 只登记删除 effect，宿主弹「确定删除？」确认后才删，多项逐个确认，插件不能绕过，故障回调的 effects 不落笔。三点/长按/文件树 deadline 均为沙箱默认 5s（步数上限 500,000）。需 editor 服务读选区/写回、workspace 服务读文件树目标/请求删除。

### 4.2 文件打开方式与新建选项

```json
{"point":"project.file.openWithEditor","class":"LayoutEditor",
"editor":{"id":"layout","title":"布局设计器","file_extensions":[".t"],"priority":50}}
{"point":"project.file.creationOption","class":"NewLayout",
"creation":{"id":"layout","title":"布局文件","file_name_template":"布局.tly","content_template":""}}
```

priority 高者默认打开，长按列全部，无候选回退宿主文本编辑器（priority 0）。新建选项出现在文件树新建子菜单，宿主校验重名/路径后落盘。

### 4.3 编辑器宿主服务

`tiehuxer.host.editor`：当前文档只读快照（路径/版本/文本/选区）、经批准编辑动作（插入/替换/删除，带版本校验）。文档快照按需取，不塞命令参数。

## 5. 高亮与语言模块

### 5.1 语法高亮

宿主编辑器 Lib-CodeEditor+SweetLine 引擎，`.t` 规则 `syntaxes/tiecode.json`（与结绳原版同文件），document_key 须带 `.t` 后缀选规则；主题色取原版 editor-light/dark.ref。插件贡献新语言高亮的形态：随包分发 SweetLine 语法 JSON + 在 `project.language` 声明语言 id/扩展名/规则文件路径。大文件窗口化分析（>20000 行 1024 行窗口）由宿主处理，插件规则须支持增量/可见视口分析，不得要求全文重扫。

### 5.2 补全 `project.language.engine`

```json
{"point":"project.language.engine","class":"MyEngine",
"language":{"id":"mylang","file_extensions":[".my"],
"capabilities":["completion","diagnostics"],"dynamic":true,
"symbols":[{"label":"输出","kind":"function","detail":"文本.输出","insert_text":"文本.输出($0)"}]}}
```

静态 `symbols` 宿主不执行插件即可供补全（离线兜底）；`kind` ∈ keyword/snippet/type/function/property/member，图标按种类分（类型菱形/方法蓝立方体/属性粉/成员绿/关键字无图标）。动态补全（SDK v3 脚本档）：`capabilities` 含 `completion` 且 `"dynamic":true` 的脚本插件，编辑器补全时宿主在沙箱调用入口类 `补全()`（回退 `提供补全()`），deadline 300ms、步数限额 50,000；回调内 `补全.取前缀()`/`补全.取文件路径()`（工程相对路径）读上下文，`补全.添加候选(标签,详情[,插入文本[,种类]])` 收集候选（单源 ≤200）。原生档（SDK v6 阶段 3）同声明：宿主以 op `completion` 调插件 worker（params class_name/prefix/file_path/language_id/line/column/settings，deadline 300ms；冷拉起超时即弃权，28.9ms 为 v7 自研 worker 时期实测、PluginKit 冷拉起以现行判定束为准），回调内 `complete.context` 读实时查询（仅补全回调），返回 `{"items":[{label,detail?,insert_text?,kind?}]}`（kind 限 keyword/snippet/type/function/property/member，未知整表具名弃权）。结果与内置补全、静态 symbols 合并排序去重（动态排静态之后）；`file_extensions` 按当前文件扩展名过滤。超时/报错/步数超限该源静默弃权（具名记录），不卡编辑器、静态与内置照常显示。补全回调内诊断上报被丢弃、编辑器快照为空、写类调用具名拒绝；设置读注册表构建时快照（改设置触发注册表重建刷新）。需 complete 服务。

绳包补全关联（2026-12-19）：当前工程已启用绳包的 `源代码/**/*.t` 声明符号（类/方法/事件/属性/变量/常量）自动进补全数据源，安卓/网页/Linux 基本库与插件SDK 同规则；绳包内只放接口声明源码，文档与示例发官网、不进绳包（示例代码会被补全引用）。绳包只读：编辑器内禁改、文件操作拒绝，构建时工程副本与官方副本（载荷/已安装库/内嵌 SDK）校验不一致则改用官方并日志警告——本地改绳包定义的符号分享工程后他人无法解析。
### 5.3 诊断

capabilities 含 `diagnostics`。输入 `{language_id,file_path,document_version}`，输出 `Diagnostic[]{file,line,column,end_line?,end_column?,severity,message,source,code?}`，≤500 条/220KiB，deadline 5s。宿主统一画红线/问题列表，过期版本整批丢弃。hover/definition 同理声明 capability 才调用。格式化走菜单动作+editor 编辑效果。

## 6. UI 模块

### 6.1 通用 UI 贡献条目

```json
{"ui":{"id":"verify","title":"验证…","icon":"resources/verify.png","order":1000,
"group":"plugin","when":{"project_types":["my.proj"],"file_extensions":[".t"],
"requires_selection":false,"target":"any"}}}
```

`id` 插件内唯一，全限定 `<plugin_id>/<id>`；order 同落点升序（内置 0–899，插件默认 1000）；when 过滤工程类型/扩展名/选区/文件树目标。落点：三点菜单、长按菜单、文件树菜单（`project.event.fileUi`）、底部页签（`domain.panel`）、主页中央菜单（`domain.home`）。冲突条目不进表具名报，禁用整表退出。UI 贡献数据声明，宿主渲染——插件不自绘 View（v0 无 RemoteRender）。

### 6.2 底部面板页签 `domain.panel`

`ui.content` 二选一：`"log"` 插件经 diagnostics/progress 写行宿主渲染；`"list"` 按查询返回 `[{title,detail?,severity?,location?}]`（≤2000 行/220KiB，deadline 2s），点行跳转。构建/日志/终端为内置页签同形态。

### 6.3 主页入口 `domain.home`

中央菜单入口格，group 定卡片区；动作可声明 `open_page`+页面数据（列表/表单宿主渲染）。主页语境无工程，workspace 只给插件数据目录。

### 6.4 设置页 `platform.settingsBuilder`+`settings[]`

以 schema 数据为主形态宿主自动生成表单；builder 点保留给动态设置面，输出仍同一 schema，不许自绘。

### 6.5 设计器组件 `designer.component`（组件档，统一注册表 2026-12-27）

```json
{"point":"designer.component","class":"星级评分",
"component":{"name":"星级评分","title":"星级评分","category":"选择",
"preview":{"shape":"评分","primary":"#F9A825"},
"properties":[{"name":"星数","type":"integer","group":"内容","default":3,"min":0,"max":10},
              {"name":"只读","type":"boolean","default":false},
              {"name":"星大小","type":"number","default":20}],
"events":[{"name":"星数改变","params":"星数: 整数"}]}}
```

统一注册表口径：设计器只有一个组件注册表，三个来源——内置基本库、启用绳包的 `组件元数据.json`（drawn 导出绳包同此来源，其 `绘制预览` 场景即实际效果预览）、启用组件档插件的 `designer.component` 声明；宿主零库名/插件名硬编码，种名一个全局命名空间。加载顺序绳包优先于插件：插件组件与基本库/绳包/其他插件同名时只排除该组件并具名点名（设计器消息+探针日志），不让设计器打不开；绳包同名冲突仍整库具名拒绝（既有口径）。插件组件是叠加源而非 UI 库模式：基本库工程与元数据（HUI/drawn）工程里都进面板（按 category 并入同名分组），不切换声明写回形态（基本库 marker-first 形）；停用/卸载后下次打开设计器即消失。

字段：`name` 种名（全局唯一）、`title` 面板名、`category` 分组、`icon` 包内相对路径、`container`/`draggable`（默认 false/true）、`layout` 容器布局模式（纵向/横向/堆叠/滚动/流式/分栏，仅 container）、`preview` 预览声明、`properties[]` 属性 schema（面板唯一来源；type ∈ boolean/integer/number/string/enum，default 必填且过范围/可选值校验，`group` 面板分组）、`events[]` 事件（字符串裸名或 `{name,params,return}`）。`designer.component` 声明必须带 `component` 对象，缺失具名拒绝。

预览渲染实际效果（与绳包 `预览形态`/`预览令牌` 同一声明面）：`preview.shape` ∈ 文本/按钮/输入/开关/复选/导航/卡片/列表/评分（缺省按 category 推导），`preview.corner` 圆角 dp，`preview.primary/on_primary/text` 为 `#RRGGBB`/`#AARRGGBB` 令牌色；评分形态按属性 `星数`/`最大星数` 画星。无声明形态退回通用形态只是兜底，不算完成。插件不执行代码、不自绘 View；运行时类由工程提供（手写同名类或绳包提供，属性/事件与声明一致），无同名类构建时编译器具名报未知类。示例：`TieHuxer/examples/plugins/star-rating/`。

### 6.6 结构化日志事件（构建/日志/插件共用，SDK v2）

构建页、日志页、插件页签同一事件模型（对齐原版 HyperLinkedLogView 形态，配色为宿主语义色、原版色值未定版）：事件 `{severity, stage?, spans:[{kind,text,file?,line?,column?,uri?}], raw?}`，`severity` ∈ debug/info/note/warning/error/success，span `kind` ∈ plain/severity/file_location/uri/code/keyword/timestamp/path。高亮与超链接同一套 span：`file_location`/`uri` span 链接色+下划线可点，文件位置点击跳编辑器打开文件定位行列并高亮，URI 点击打开浏览器。构建页按 stage 分组（准备/编译/打包/安装/运行）、汇总行（成功/失败·用时·错误/警告计数，点汇总跳第一条错误）、级别过滤（全部/错误警告/仅错误）、note 默认折叠；日志页运行日志同模型分色解析。旧纯文本写行自动升级为 info 事件（兼容）。

插件经诊断服务发结构化事件（需 `tiehuxer.host.diagnostics`）：脚本档 `诊断.上报位置(级别,内容,文件,行,列)` / `诊断.上报链接(级别,内容,地址)` / `诊断.上报事件(级别,阶段,内容)`，级别文本 信息/警告/错误/成功/调试/提示，未知级别具名拒绝；旧 `上报信息/上报警告/上报错误` 保留。`list` 形态 `severity/location` 与本模型同词表。插件自定义 span kind 前缀（`plugin:<id>:<kind>`）+ 点击回调分发为设计登记、未实现，未注册 kind 按 plain 渲染。

## 7. 其他模块

- **文件树菜单** `project.event.fileUi`：已接查表渲染+沙箱执行（§4.1），context 带目标相对路径/类型，删除类效果宿主弹确认插件不能绕过。需 workspace。
- **终端**：宿主功能（整页+底部页签双形态，真 PTY），插件经 `domain.panel` log 页签或菜单动作接终端运行；shell 不做宿主服务。
- **导入导出**：走菜单动作+workspace，无独立点（另行拍板才设）。
- **应用入口** `application`：启动/退出钩子、全局命令。
- **项目组件** `project.component`：工程级组件贡献。
- **开放点** `open`：插件向其他插件开放扩展点，`parent` 声明依赖。
- **沙箱限额**：代码 32KiB+数据 32KiB、每回调 500,000 步、调用深度 64、槽位上限 16、host_call 白名单唯一出口；表外调用编译错误，伪造故障终止。数据区不跨版本保留，持久化走数据目录。
- **原生档作者面**（P5 阶段 1+2+3+构建任务，SDK v7 作者面；执行骨干已迁 Lib-PluginKit，见 §7.1，自研 worker 已退役）：旧原生 `.rmx` 的契约是纯 C ABI v1 两入口（`tiehuxer_native_query_v1` 回报 abi/id 须与清单一致、`tiehuxer_native_call_v1(op, params_json, out, cap)`），契约头 `plugin-sdk/native/tiehuxer_native.h`；安装时宿主自动桥转换后在 PluginKit worker 执行（4 个 Service 槽位、多包共享进程，一包崩溃连带同槽包报 `WorkerExited`、下次调用重拉；wire ≤8 MiB，params ≤128 KiB、结果 ≤220 KiB、默认 deadline 5 s），作者面与 op 语义不变、不用重打包。新 C++ 插件不要再写 C ABI 旧包形态，对 SDK v8 构建 `.hpk`（typed 契约优先，§7.1）。宿主 op `menu_action`（params 带 qualified_id/class_name/工程类型/扩展名/选中文本/文件树目标/settings 生效快照，结果 `{"message":...}` 作通知）。阶段 2 host-service 回调：插件可选导出 `tiehuxer_native_set_host_v1` 收 host 表，调用期间 `host->call(op, params_json, out, cap)` 经桥转发到宿主七 host service 契约（调用令牌纪律见 §7.1）；七词表 op（diagnostics.report/notify、progress.report、workspace.read_text/write_text/request_delete/target、complete.context（仅补全回调，菜单动作具名拒绝）、editor.selected_text/document_text/replace_selection、designer.snapshot、project.info/settings）逐次按批准 granted_services 子集校验、未授予具名拒绝（授权只作 UX/误用防护，原生代码可绕过、批准卡明示）。effects 与脚本档同纪律：replace_selection 文档版本校验、request_delete 宿主确认队列、write_text 安全相对路径+原子写；结果也可带 `{"effects":[...]}`（notify/replace_selection/write_text/request_delete，≤16 条，未知/畸形整表具名拒绝）由宿主落笔。**信任边界**：同 UID 全权限，故障隔离非安全沙箱，批准卡明示完全信任与脚本档分开；in_process 不对第三方开放。阶段 3：`completion` op 原生动态补全源（300ms 弃权纪律同脚本档，complete.context 真上下文）与 `toolchain_build` 工具链契约（§3.3，10 分钟 deadline、诊断/进度流式、产物路径校验后按 action 落地）。最小 SDK 与验收示例 `plugin-sdk/native/`（example.native-hello：菜单动作+崩溃隔离+host 演示+替换/删除 effects+设计器快照+动态补全+工具链工程类型/构建配置），宿主内不提供 C 原生构建（无 NDK 载荷）。**.t 原生原版形态（SDK v7，2026-12-23 方案 A）**：同一原生档可用 .t 零 C 概念 authoring——入口类自命名 + 继承声明基类（一扩展点一类、多类多文件、任一子集），宿主回调是事件，宿主能力走全局 `插件提示()` 与 `插件工具.*`（15 方法，七词表全映射），`@插件配置.*` 注解只作校验、清单为准：菜单 `类 我的菜单动作 : 菜单动作入口` + `事件 我的菜单动作:被点击(参数: 菜单动作参数)`（清单 `domain.menu`，多菜单项按 `参数.动作标识` 分发，`插件提示`/写/删/替换收 effects 宿主落笔）；补全 `补全入口`/`补全事件(参数, 结果)`（`project.language.engine`，结果对象参数）；工具链 `工具链入口`/`构建事件(参数, 结果)`（`project.toolchain`）；构建任务 `构建任务入口`/`被执行(任务): 构建任务结果`（`project.buildTask`，§3.4）。入口实例每次调用新建；`插件入口/项目组件` 生命周期未接原生执行层、写了具名报错。编译器合成 C ABI 出口，清单 `engine:"native"`/信任边界相同，产物仍是 `.rmx`、安装时同走桥转换进 PluginKit worker（.t 直打原生包未做，见 §0 后缀现状）。**兼容**：旧 typed 固定类形（`类 原生插件` + `@静态 菜单动作/补全/工具链构建` 返回结果对象 + `原生宿主` 具名方法，`标识()` 可选）与旧字符串形（`调用(操作: 文本, 参数: 文本): 文本`+`原生宿主.调用`，`@导出` 兜底）保留兼容照常运行。宿主插件工程模板 `tieapp_plugin_native`（原生插件模板（.t））即原版形态菜单+构建任务示例：`plugin_pack`/`plugin_dev` 对 engine=native 且有 `源代码/*.t` 的工程调载荷 aster `build-t --so --soname plugin.so --native-plugin <id> --rope <基本库目录>` 产 `plugin.so` 进 `.rmx`（源码不进包），`plugin_dev` 安装启用无热重载；无 .t 源码的预编 `plugin.so` 工程原样打包。补全声明 `绳包/插件SDK/源代码/原生接口.t` 含四基类/`扩展点名称`/`插件工具`/`插件提示`/构建任务参数结果。SDK 示例 `plugin-sdk/native/example.t-native-hello/`（菜单问候+host 回调+补全+before/after 构建任务+崩溃隔离）与桌面构建脚本 `build-t-native-hello.sh`（`$ASTER` 约定）。

### 7.1 原生档 PluginKit（SDK v8，迁移一至三期已真机收口）

原生档执行骨干已换 Lib-PluginKit（设计 `research/PLUGIN-KIT-MIGRATION-DESIGN-20261224.md`；一期管线骨干、二期桥与旧包转换、三期类型化契约+SDK v8 均已真机收口）：包管理/worker 进程/契约绑定/设置存储归 PluginKit，业务扩展点与声明渲染保留宿主。脚本/组件/内置不进 PluginKit，脚本 `.rmx` 形态与治理不变。包后缀尚未统一（§0）：新 C++ 是 `.hpk`，旧原生与 .t 原生仍是 `.rmx` 自动转换。

- **旧包零动作**：sdkVersion ≤ 7 原生 `.rmx`（C ABI 与 .t 原版形态）安装时宿主自动转换（合成 `plugin.json`、桥 `plugin.so`、旧库改名 `legacy.so`、业务声明进 `resources/tiehuxer.json`），菜单/补全/工具链/构建任务/host services/设置全保留，批准与授权继承、不重批。已装旧插件宿主升级后启动批量重转换（cpp_abi 变化触发），失败具名保留旧注册表可回滚。
- **新 C++ 包**：对原生 SDK v8 发布包构建（契约头 `tiehuxer_contract.h` + bindings + CMake 入口 + 示例 + 打包说明，`TieHuxer/tools/publish-pluginkit-sdk.sh` 从宿主构建组装目录+tarball+sha256；发布源 `plugin-sdk/native/pluginkit/`），导出 `pluginkit_query_v1`，`hpk bundle` 打 `.hpk`（ZIP+bundle.json 索引，手工 zip 目录包不算 bundle）。桌面从零步骤见 SDK README「桌面从零构建 .hpk」：NDK r29 + `ANDROID_STL=c++_shared` + Release 配置与 SDK 身份一致 → `hpk_add_plugin` 盖章 `cpp_abi` → 目录包 → `hpk bundle`。装入：`.hpk` 放 `/sdcard/AsterIDE/import/`，插件页候选点导入→批准（完全信任+共享槽）→启用；文件选择器直选 `.hpk` 未开放（现只接受 `.rmx`）。
- **契约**：四族桥点 `tiehuxer.menu-action/language/toolchain/build-task`（`Call(op, params_json)`，op 语义同 v7）+ 四族 typed 点 `tiehuxer.<family>.typed`（`TypedMenuAction::Run`/`TypedLanguage::Complete|Diagnose`/`TypedToolchain::Build`/`TypedBuildTask::Run`，类型化 request/result 记录，settings 为 `SettingEntry` 列表、effects 为 `Effect` 列表）；宿主同族优先 typed 工厂、回退桥工厂，新 C++ 插件优先 typed。七 host service 契约 ID 即批准词表 `tiehuxer.host.*`，逐次按授予子集校验；调用令牌须回带（桥 `_tiehuxer_call_id` / typed `call_id`）。effects 宿主落笔纪律不变。限额：wire ≤8 MiB、params ≤128 KiB、默认 5 s、补全 300 ms 弃权、工具链 10 分钟。
- **cpp_abi 兼容门**：`plugin.json` 的 `cpp_abi` 绑 SDK 档哈希+NDK+ABI+debug/release+STL，须与宿主逐字相同；不符 inspect 阶段具名拒绝，报错并列包/宿主两串身份与处置（同版 SDK v8 重编；debug 身份只装 debug 宿主，对外只认 release/noribbon 身份）。宿主大版本换 SDK/NDK 时第三方 C++ 插件须重编，桥插件宿主随包自动修复。
- **隔离语义变化**：4 个 worker Service 槽位、多包共享进程，一包崩溃连带同槽包报 `WorkerExited`（下次调用重拉）；同 UID 完全信任、故障隔离非沙箱不变；in-process 不对第三方开放。
- **runtime**：`libhpk_runtime.so`/`libhpk_android.so`/`libc++_shared.so` 宿主 APK 随包，插件包不带 runtime、不静态链 STL（SDK 发布包内 runtime 仅供链接期引用）。
- **声明/设置/授权改源（四期）**：新 `.hpk` 与旧 `.rmx` 转换包的业务声明都以 `resources/tiehuxer.json` 为源，安装/升级/迁移时宿主缓存声明快照并绑 PluginKit 包摘要（摘要不符具名拒绝生效、须重装或重新迁移）；菜单/工程类型/模板/运行配置/补全按声明渲染，设置值存 PluginKit 设置，七服务授权在批准卡逐项勾选、授予子集随快照记录并逐次校验。旧插件迁移验证通过后宿主 registry 条目清理，声明/设置/授权不丢；四期前安装且无授权记录的包具名提示重装或重新迁移。

## 8. 示例：脚本菜单动作插件（完整包）

```text
example.hello/
META-INF/program.json （见 §1）
main.t
resources/verify.png
```

```text
// main.t ——.t 子集，入口类与清单 class 对应，菜单动作调 菜单动作()
类 你好菜单插件
    方法 菜单动作()
        诊断.上报信息(设置.取文本([[greeting]]))
    结束 方法
结束 类
```

完整可跑示例：`TieHuxer/examples/plugins/hello-menu`（菜单动作）、
`todo-lint`（lint）、`example.my-plugin`（SDK v3 执行闭环四项：
长按菜单选中加引号、文件树菜单请求删除、工程模板随包拷贝、
动态补全）；子集规格与 SDK 见 `plugin-sdk/SCRIPT-SUBSET.md`。

安装流程：插件页导入 → inspect 显示声明/申请服务 → 用户批准授权 → 启用 → 编辑器三点菜单出现「打招呼」。改源码后摘要变化须重新批准（开发模式除外）。

## 9. 实现状态矩阵

| 模块 | 状态 |
|---|---|
| 清单/指纹/批准/安装/启用/卸载/设置 schema | 已实现 |
| 工程类型/运行配置/UI 贡献/补全静态源注册表 | 已实现 |
| 插件页真列表、内置插件治理（无卸载菜单） | 已实现 |
| 菜单动作执行分发（脚本沙箱）、插件页签 log 内容、自定义运行配置 | 已实现（P3） |
| 结构化日志事件（构建/日志/插件超链接定位+高亮、SDK v2 上报位置/链接/事件） | 已实现 |
| 打开方式/新建选项动作执行 | 骨架（具名提示） |
| 脚本沙箱执行（8B 字节码/32KiB+32KiB/500k 步/影子槽原子替换/开发模式） | 已实现（P3） |
| 动态补全（language.dynamic+补全()，300ms/50k 步，超时静默降级） | 已实现（SDK v3） |
| 长按/文件树菜单查表渲染+effects（替换版本校验/删除宿主确认） | 已实现（SDK v3） |
| 插件模板 files[] 随包拷贝+{{key}} 占位 | 已实现（SDK v3） |
| 动态诊断调用 | 设计已定，待接沙箱 |
| 设计器组件（统一注册表：声明进面板/属性/事件/预览形态、重名具名排除、启停进出） | 已实现主机（2026-12-27），真机判定待报批 |
| 原生档作者面（旧包形态） | P5 阶段 1+2+3 已实现（C ABI v1+host-service 七词表/effects+原生补全源+工具链契约）；执行已迁 PluginKit 桥转换，自研 worker 退役（§7/§7.1） |
| .t 原生原版形态+构建任务 | 已实现（SDK v7：四入口基类/事件/插件工具/插件提示，project.buildTask 两锚点任务图/哈希跳过/失败停链/输出守卫；旧 typed/字符串形兼容） |
| 原生档 PluginKit 骨干+SDK v8 | 迁移一至三期真机收口（§7.1：桥转换旧包、四族 typed+桥契约、七 host service、cpp_abi inspect 具名拒绝、SDK 发布脚本组装 tarball；四期声明/设置/授权改源+registry 清理、包后缀未统一） |
| 高亮规则插件贡献字段、hover/definition/格式化 | 设计，待细化 |
| 内置中文系列项目管理器插件化（清单声明四类型含插件工程/字段/运行配置，禁卸载删除、删了自动恢复） | 已实现（P3） |
| 插件工程类型（新建插件工程、plugin_dev 调试安装热重载、plugin_pack 打包 .rmx、sdkVersion 随宿主迭代升级写入） | 已实现 |
| 构建 toolchain 抽象等剩余缺口 | 见 PLUGIN-INTERFACES §17 |

分期：THP-P1 脚本档（菜单动作→lint 示例）、THP-P2 组件档、P5 原生档（阶段 1+2+3 已落地）、THP-P4 治理收口（命令目录对外/市场）。
