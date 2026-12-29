# 插件安装结构与项目保存路径结构审计（2026-12-20）

只读审计，未改源码、未实施整改。用户 2026-12-20 03:50 提出：插件安装后的结构跟原版结绳不一样、项目保存路径的目录结构也不一样，整理不一致项并给整改方案。

## 证据来源与边界

- 原版实物：`~/workspace/user/files/host_develop_5_ushs.apk`（`com.tiecode.develop` 4.7-alpha2）zip 条目清单、嵌套 `.rmx`/`.tlb` 条目清单、`META-INF/program-*.json` 与 `assets/template/program.json` 原文、DEX 字符串表（只读字符串，不反编译方法体）。
- 已有记录：`reference/INVENTORY.md`（模板内层、`.gitignore`、project.json 未证实结论）、`~/workspace/apk-analysis/APK-REPORT.md` §6（插件机制）、`research/TIE-LIB-TLB.md`（绳包实证）、`research/PUBLIC-API.md`（我们公开接口）。
- 我们现状：`TieHuxer/src/core/` 下 `plugin_core/plugin_builtin/plugin_manifest/plugin_project/project_store/tie_lib/compiler` 与 `src/app.cpp` 存储根逻辑，2026-12-20 03:50 前后工作树（含另一子任务正在改的模板入口，本文只记结构不记入口内容）。
- **未动手机**：原版结绳在用户手机上的私有数据未读。原版「安装落盘到哪、项目根路径确切形态、project.json 位置与格式」在 APK 实物里只有字符串线索，凡此类一律标**未证实**，并在 §4 写清需要什么样本才能定版，不编造原版路径。

结论速览（**2026-12-20 样本定版后已修正，详见 §5**）：共 **20 项**不一致，其中**有意偏差 4 项**（用户已拍板，不整改）、**待整改 16 项**；原 6 项未证实中 **5 项已被用户样本定版、1 项部分定版**。样本推翻了原推测①：原版项目并不按平台分目录，而是全类型混放在 `/sdcard/Tiecode/Projects/<项目名>/`，平台靠 `project.json` 的 `typeId` 区分——与我们混放形态一致，差异只剩根名与大小写（`Tiecode/Projects` vs `AsterIDE/projects`）。②项目元数据原版确为项目根 `project.json`，字段格式已实证（§5.3），我们是自创 `project.meta`。③插件安装落盘原版在共享存储 `/sdcard/Tiecode/Programs/<插件id>/`（保留 `.rmx` 本体 + 抽出的 `program.json`，启用状态写在该清单的 `enabled` 字段），我们是 `/sdcard/AsterIDE/plugins/` 自创布局。

## 1. 总表

### A. 插件安装后结构

| # | 项 | 原版结绳 | 我们现在 | 影响 | 分类 |
|---|---|---|---|---|---|
| A1 | `.rmx` 包内结构 | 签名 APK 改后缀：`classes.dex`+`AndroidManifest.xml`+`resources.arsc`+`res/`+`META-INF/program.json`（Javac8/PasteJava 两样本实测）；`engine` 只有 `plugin`（DVM/DexClassLoader）与 `js`（Rhino）两档 | zip/目录：`META-INF/program.json`+`.t` 源码（`main: 源代码/初始代码.t`），无 dex/manifest/签名；`engine: script` 沙箱字节码；另接受 `.zip`/`.hpk` 别名 | 原版旧插件（minSupport 1/2）装不上——用户 2026-12-17 已拍板只接受 minSupport 3 并明确拒绝；我们的插件也无法被原版识别 | **有意偏差**（THP 决策，不整改；`.zip/.hpk` 别名可考虑收窄，见整改 P1） |
| A2 | 清单 `program.json` 字段 | `id/name/engine?/description/versionCode/versionName/minSupport/vendor{name,url,email}/extension[{point,class,tool?}]/open[{point,class}]/parent/main`（JS 模板）；`extension.class` 是 JVM 全限定类名；内置插件清单在宿主 APK `META-INF/program-<名>.json` | 字段超集：另加 `services/settings/sdkVersion`，`extension[]` 内嵌 `project_type{templates,create_fields,run_configs}` 等声明；`class` 是 `.t` 类名；未知字段直接拒绝（RejectUnknownFields） | 同名清单、语义已分叉；原版清单字段我们基本能读，但扩展点声明形态（原版靠代码注册、我们靠清单声明）完全不同，插件作者心智模型不一致 | 待整改（字段兼容层+文档对齐，P1） |
| A3 | 内置插件构成与物化位置 | 内置 4 个 program 插件（`cn.tiecode` 中文系列项目管理器、`studio.androjs` JS项目管理器、`studio.ai.base`、`studio.ai.android_assistant`，清单在 APK `META-INF/program-*.json`，代码在宿主 DEX）+ `assets/plugins/` 内置 2 个 `.rmx`（Javac8、TiecodePasteJava）与登记表 `plugins.json`（只登记 Javac8，含 version） | 内置只有 1 个中文系列项目管理器，清单+入口以 C++ 字符串常量嵌在宿主二进制，运行时物化到共享存储 `plugins/builtin/tiehuxer.builtin.cn-manager/{META-INF/program.json,main.t}`，删改自动恢复、禁卸载；无 AndroJs/AI/Javac8/PasteJava 对应物 | 插件页与原版构成对不上；内置文件摊在共享存储可被用户/其他应用看见改动（靠恢复兜底）；JS 工程类型缺失 | 待整改（构成属待拍板 D4；物化位置随 A4 一并定） |
| A4 | 第三方插件安装落盘目录 | **样本已定版（§5.4）**：共享存储 `/sdcard/Tiecode/Programs/<插件id>/`，内含保留的原始 `.rmx` 本体 + 抽出的 `program.json`（安装时加 `file` 字段指向 rmx 文件名）；个别插件另有解出的数据目录（如 javac25 的 `classpath/`） | 共享存储 `/sdcard/AsterIDE/plugins/`：`registry.json`（注册表）、`packages/<id>/`（解开的包快照）、`data/<id>/`（插件数据）、`.staging/`（解压暂存）、`builtin/`、`dev/`、`dev-mode` 全摊在用户可见目录 | 用户在文件管理器里看到的插件结构与原版完全不同（用户本次指出的即此类）；共享存储上插件代码可被篡改（靠 digest 校验拦截激活） | 待整改（先取证 P0，再定落盘根 D2） |
| A5 | 启用/停用状态存储 | **样本已定版（§5.4）**：启用状态写在 `Programs/<id>/program.json` 的 `enabled` 字段（停用样本为 `"enabled": false`，其余 3 个已装插件无此字段，推断缺省=启用）；另有已证实行为：不兼容旧插件自动停用（4.7-alpha2 更新日志）、JS 插件 `deactivate()` 返回 false 表示需重启 App 才停用干净 | `plugins/registry.json` 内每插件一条：`enabled`+清单副本+`payload_digest`+`contract_fingerprint`+`granted_services`+`settings_overrides`+`installed_unix`；内置插件设置以 shadow 条目混在同一注册表 | 状态文件形态自创；内置 shadow 条目与第三方条目同表，排查问题时易混淆 | 待整改（随 A4 取证后对齐或明确自创并文档化） |
| A6 | 插件私有数据目录 | **未证实**（原版插件经 Platform API 取数据目录，路径无实物证据） | `plugins/data/<id>/`，卸载默认保留 | 同 A4，可见性与原版不一致（程度待取证） | 待整改（随 A4） |
| A7 | 插件 SDK 形态 | 无 SDK 绳包；插件开发模板在 `assets/template/`：`program.json`（`${id}/${name}/${desc}/${author}` 占位）+`main.js`+`plugin.js`，JS 插件工程由 AndroJs 项目管理器创建 | SDK 以绳包形式默认加载进插件工程：`绳包/插件SDK/{lib.json,源代码/宿主接口.t}`，只留接口声明源码，文档/示例走网站 | 形态与原版不同，但是用户 2026-12-19 定版（SDK 跟绳包走、文档发网站） | **有意偏差** |
| A8 | 开发模式/热重载落盘 | AndroJs 有 `RunAsPluginConfig/PackagePluginConfig`（类名实证），落盘形态未证实；JS 插件 activate/deactivate 注册注销菜单 | 调试运行把入口源码同步到 `plugins/dev/<id>/main.t` 并写 `plugins/dev-mode` 开关文件，沙箱影子热重载；内部槽文件名仍叫 `main.t`，与工程内 `源代码/初始代码.t` 不一致 | 内部形态用户可见（共享存储）；槽名与工程入口名不一致易误解 | **有意偏差**（热重载机制本身）；槽名/开关文件位置可随 A4 顺手收敛（P1） |
| A9 | 插件工程目录结构 | JS 插件工程：`main.js` 在根（模板 `main: main.js`）+`META-INF/program.json`，由 AndroJs 管理器建，确切骨架未证实 | 与其他工程同骨架：`源代码/初始代码.t`+`绳包/`（物化插件SDK）+根 `META-INF/program.json`+`README.md`+`.gitignore`+`project.meta`；打包树原样入 `.rmx`（排除 build/.git/绳包/project.meta） | 骨架是用户 2026-12-19 定版（源码放源代码/、入口名初始代码.t）；多出的 `project.meta` 见 B3 | **有意偏差**（骨架部分） |
| A10 | 插件安装入口/文件关联 | Splash 关联 `.rmx/.tsp/.tlb/.reh` 打开即安装 + `tiecode://plugin` 深链（APK-REPORT §6.5 已证实） | 应用内文件选择器选 `.rmx` 安装 + 扫描 `AsterIDE/import/` 目录候选；无系统文件关联、无深链 | 从文件管理器/浏览器点 `.rmx` 不能直达安装，与原版手感不一致 | 待整改（P1，不破坏现有数据） |

### B. 项目保存路径与目录结构

| # | 项 | 原版结绳 | 我们现在 | 影响 | 分类 |
|---|---|---|---|---|---|
| B1 | 项目根路径 | ~~DEX 字符串 `Tiecode/Android|Linux|WebPage` 推断按平台分目录~~ **已修正（样本定版 §5.2）**：实际全类型混放 `/sdcard/Tiecode/Projects/<项目名>/`，那组字符串对应的是 `Libs/Tiecode/{Android,Linux,Html}/` 基本库分平台目录；平台靠 `project.json.typeId` 区分 | `/sdcard/AsterIDE/projects/<项目名>`，安卓/网页/Linux/插件四类全混在一个 `projects/` 下，类型只记在 `project.meta` | 用户在文件管理器里找项目的位置与原版完全不同（本次指出项）；与原版共存时两边项目互不可见；按平台备份/清理不便 | 待整改（先取证 P0，根名待拍板 D1，迁移 P2） |
| B2 | 单项目骨架 | 模板 zip 实测：`.gitignore`+`源代码/初始代码.t`+空 `绳包/`，无其他文件（五模板同形） | 同骨架 + 根 `project.meta`（所有类型）；插件工程另有 `META-INF/program.json`+`README.md` | 多一个自创元数据文件在项目根，进版本库/分享时与原版项目长得不一样 | 待整改（随 B3） |
| B3 | 项目元数据文件与格式 | DEX 字符串有 `project.json`（classes.dex/3/5/8 多处）与 `project.properties`（classes3.dex）；位置（项目根还是 `.tiecode/` 下）与字段格式**未证实**（INVENTORY §4/§7 已登记） | 自创 `project.meta`，key=value 行格式：`name/template/project_type`+创建字段（`app_name/package_name/web_name/plugin_id/sdk_version` 等） | 原版项目导入我们这边识别不了类型/包名等字段；我们的项目拿回原版同样对不上；这是互通的最大单点 | 待整改（先取样本 P0，再双读双写迁移 P1/P2） |
| B4 | `.gitignore` 内容 | 四行：`.cache`、`.tiecode`、`/build`、`/绳包/安卓基本库`（Linux 末行 `/绳包/Linux基本库`；网页模板末行亦写安卓基本库，疑上游复制错误，条目名还有 GBK 乱码） | 安卓/Linux 与原版逐行一致；网页改成 `/绳包/网页基本库`（修正上游笔误）；插件工程 `/绳包/插件SDK` | 基本对齐；网页一处与原版字面不同但是修正向 | 待整改（小：确认保留修正还是字面照抄，P1 顺手） |
| B5 | 绳包引用登记 | **未证实**。线索：字符串「正在将绳包链接到当前工程...」；引用关系存哪（project.json 内？`.tiecode/` 下？）无实物证据 | 自创 `.tiecode/libs.txt`（`1\t名称`/`0\t名称` 行格式，注释行写 TieHuxer）；引用即把绳包整树复制进项目 `绳包/<名称>/` | 登记文件自创；原版项目带过来引用关系丢失（靠扫描 `绳包/` 目录兜底的程度有限） | 待整改（随 B3 取证） |
| B6 | 基本库在项目内的物化形态 | `绳包/安卓基本库/` = `.tlb` 解开形态：`lib.json`+`源代码/`79 个 .t+`依赖库/`48 个（aar/jar）+`extra_java/`16+`extra_xml/`；Linux 基本库含 `cpp/tie_base.{h,cpp}`+5 个 .t；网页基本库含 `源代码/mapping/*.prm` 3 个 | 安卓：同布局（载荷即解开形态）+ 合成 `lib.json`，对齐；Linux：只有 `源代码/`（自研基本库，无 `cpp/`）；网页：只有 `源代码/`（无 `mapping/*.prm`） | 安卓已对齐；Linux/网页项目内基本库缺原版文件，分享给原版用户时结构缺件 | 待整改（P1 补齐或明确标注自研差异） |
| B7 | 构建产物与缓存位置 | `.gitignore` 证实项目内有 `build/`、`.cache/`、`.tiecode/` 三目录；DEX 字符串 `.cache/layout/`（布局缓存）；产物命名未证实 | 产物 `build/<项目名>.apk` / `build/index.html` / `build/<项目名>`（ELF）；编译缓存与密钥在应用私有目录（`compiler-cache/`、`ASTER_KEY_DIR`），项目内无 `.cache/`；`.tiecode/` 只有自创 `libs.txt` | `build/` 位置对齐、命名未证实；`.cache` 缺席与 `.tiecode` 内容自创，项目目录观感不同 | 待整改（产物命名随 P0 取证；缓存位置属内部实现可保留但需文档说明） |
| B8 | 全局目录布局（项目之外） | 工具链/基本库在 APK `assets/toolchain/`、`assets/tiecode-toolchain/`，运行时解到哪未证实；绳包全局安装位置未证实 | 共享存储 `AsterIDE/{projects,plugins,libs,import,export}` + 私有目录 `{compiler,compiler-cache,settings.txt,run-config.txt,调试日志}`；已装绳包在 `AsterIDE/libs/<名称>/` | 用户可见的全局目录树全是自创命名（libs/import/export/plugins），与原版观感不一致 | 待整改（随 B1/D1 一并定版，迁移 P2） |
| B9 | 工程类型与目录的对应 | ~~类型由所在平台目录区分~~ **已修正（样本定版 §5.2）**：全类型同在 `Projects/`，类型由 `project.json` 的 `typeId/type/kind` 区分（安卓/JS/Python/Linux/网页/go/文件夹工程混放实证）；创建表单字段由工程类型插件动态加（`#project_info_layout`） | 类型只存 `project.meta` 的 `project_type`，目录不区分；插件工程与安卓工程同级混放 | 同名项目跨类型不能共存（原版分目录天然可同名）；列表页靠 meta 区分，meta 丢了类型就丢了 | 待整改（随 B1 迁移一并解决） |
| B10 | 导入/导出形态 | 导入工程、`.tsp/.tlb/.reh` 关联（用途部分未证实，`.reh` 仅字符串出现 3 次） | 导出到 `AsterIDE/export/`，导入走文件选择器/`import/` 目录扫描；项目 zip 形态自创 | 与原版分享包互通性未验证 | 待整改（P0 取证后评估） |

## 2. 整改方案（分期）

原则：先取证再定版；先双读兼容再迁移；迁移只复制不删除、旧位置保留可回退；不破坏现有用户项目与已装插件（registry.json/packages 与 projects/ 在迁移完成前始终可读）。

### P0 取证（不改代码，先行）

需要原版样本定版的未证实项：A4/A5/A6（插件落盘与状态）、B1（项目根确切路径）、B3（project.json 位置与格式）、B5（绳包引用登记）、B7（产物命名）、B10（分享包形态）。

取证办法（不读原版私有数据、只看共享存储与用户自建样本）：

1. 用户在原版结绳里新建一个安卓项目、一个 Linux 项目（或用已有项目），在文件管理器里截共享存储目录树（预期能看到 `Tiecode/` 树），并把新建项目的目录清单（文件名即可）发回；project.json 若在共享存储项目目录内，直接发文件内容。
2. 用户在原版里安装一个插件（或看已有已装插件），截共享存储里新增的目录；若共享存储无变化，即证明落盘在私有目录，我们对齐方向改为「插件落盘进私有目录」。
3. 构建一次原版项目，截项目目录树（build/ 内产物命名、.cache/.tiecode 内容清单）。

工作量：用户侧约 10 分钟操作；我们侧整理样本半天。验证：样本与本文推断逐项对账，更新本报告未证实标记。

### P1 不破坏现有数据的对齐（取证后可立即做）

| 改动 | 落点文件 | 工作量粗估 | 验证 |
|---|---|---|---|
| 项目元数据双读：识别原版 `project.json`（按样本格式）导入为工程类型/包名等字段；`project.meta` 继续写，导入的原版项目补写 meta | `core/project_store.cpp` | 0.5–1 天 | 主机 checks 加原版样本项目导入用例；虚拟屏真机导入样本项目打开/构建 |
| 清单字段兼容：未知字段从拒绝改「忽略并记录」或白名单放行原版字段形态；`extension.class` 语义在 PUBLIC-API 写清与原版差异 | `core/plugin_manifest.cpp`、`research/PUBLIC-API.md` | 0.5 天 | 主机 checks：原版四份 program-*.json 与两份 .rmx 清单 inspect 结果具名（拒绝原因只剩 minSupport/engine） |
| `.rmx` 别名收窄评估：`.zip/.hpk` 是否保留（原版只有 .rmx） | `core/plugin_core.cpp` | 0.5 小时（决策后） | 主机 checks |
| 文件关联与深链：`.rmx/.tlb` 打开即安装、`tiecode://plugin` 深链接收（与原版同形） | AndroidManifest/宿主入口、`src/app.cpp` | 0.5–1 天 | 虚拟屏真机：文件管理器点 .rmx 拉起安装确认 |
| Linux/网页基本库物化补齐原版文件（`cpp/`、`mapping/*.prm`）或在 lib.json 标注自研差异 | `core/tie_lib.cpp`、载荷打包 | 0.5 天 | 主机 checks 断言物化树清单；真机建 Linux/网页项目看目录 |
| dev 槽名与开关文件收敛：`plugins/dev/<id>/main.t` 改与入口同名或移入私有目录（随 D2） | `core/plugin_project.cpp`、`src/app.cpp` | 0.5 天 | 主机 checks+真机热重载回归 |
| 网页 `.gitignore` 末行定版（保留修正/字面照抄） | `core/project_store.cpp` | 0.5 小时 | 主机 checks |

### P2 需要迁移的对齐（定版后做，带回退）

| 改动 | 迁移办法与回退 | 落点文件 | 工作量粗估 | 验证 |
|---|---|---|---|---|
| 项目根路径对齐原版平台分目录（B1/B9，根名见 D1）：新项目建到新位置；旧 `AsterIDE/projects/` 项目首次启动时复制迁移（不删除旧目录），列表双扫去重，迁移完成标记落私有目录 | 回退：删标记即回旧扫描路径，旧目录原样保留；同名跨类型靠平台目录天然消解，迁移冲突具名提示不覆盖 | `core/project_store.cpp`、`src/app.cpp` 存储根逻辑 | 1.5–2.5 天 | 主机 checks：旧布局项目迁移/同名冲突/回退；虚拟屏真机：旧项目迁移后打开构建、主屏不抢占 |
| 插件落盘对齐（A4/A5/A6，方向见 D2）：若定版进私有目录，`registry.json/packages/data/builtin/dev` 整体复制迁移，共享存储旧目录保留一版作回退；若定版留共享存储但改目录命名，同法迁移 | 回退：旧目录保留，启动时新位置无 registry 则读旧位置；digest 校验保证迁移后包字节不变 | `core/plugin_core.cpp`、`core/plugin_builtin.cpp`、`src/app.cpp` | 1–2 天 | 主机 checks：迁移前后 ListInstalled 一致、启用状态/设置保留；真机装插件/停用/卸载/热重载全流程 |
| 元数据双写转正（B3/B5）：新建项目同时写原版格式 `project.json`（字段按样本），`project.meta` 降为兼容读、下一版移除；绳包引用登记并入 project.json 或对齐原版位置，`.tiecode/libs.txt` 双读过渡 | 回退：meta 仍在，旧版宿主可读；libs.txt 双读保证引用不丢 | `core/project_store.cpp`、`core/tie_lib.cpp` | 1–1.5 天 | 主机 checks：新项目双文件字段一致、旧项目打开补写；真机与原版互导一个项目验证 |
| 全局目录命名对齐（B8）：`libs/import/export` 等随 D1 根名一并定版，旧目录双扫过渡 | 回退同上，保留旧目录 | `src/app.cpp`、`core/tie_lib.cpp`、`src/plugin_page.h` | 0.5–1 天 | 主机 checks+真机绳包安装/引用、导入导出回归 |

### P3 清理（迁移稳定一版后）

- 移除 `project.meta` 写入与 `.tiecode/libs.txt` 写入（保留读兼容再一版）。
- 移除旧根路径扫描与共享存储插件旧目录（提示用户后清理，不静默删用户文件）。
- PUBLIC-API 与插件 SDK 文档同步新结构；示例插件工程模板更新。

## 3. 待拍板

| # | 取舍 | 选项 | 推荐 |
|---|---|---|---|
| D1 | 项目根名与布局 | (a) 照原版 `/sdcard/Tiecode/{Android,Linux,WebPage}/`，与原版共存互通；(b) 保留自有品牌 `/sdcard/AsterIDE/{Android,Linux,WebPage}/` 只对齐分平台结构；(c) 维持现状混放 | **(a)**：用户本次诉求就是与原版一致，且共存互通价值最大；插件工程放哪（原版归 AndroJs 未证实）取证后定，暂拟 `Tiecode/Plugin/`。正式产品名未定前先对齐结构、根名可再议，但改两次迁移成本翻倍，建议一次定版 |
| D2 | 插件落盘位置 | (a) 进应用私有目录（用户不可见，防篡改）；(b) 留共享存储但按原版命名（待取证） | 先等 P0 取证：原版若在私有目录选 **(a)** 对齐；若原版在共享存储则按原版命名对齐。无论哪种，registry 与包快照不应再摊在项目同级可见目录里裸奔 |
| D3 | project.json 字段定版 | 等样本后定：全字段照抄 / 只对齐互通必需字段（类型、包名、应用名、绳包引用） | 只对齐互通必需字段起步，宿主私有字段放 `.tiecode/` 下自有文件，避免与原版字段语义冲突 |
| D4 | 内置插件构成 | 是否补 AndroJs（JS 工程）、AI 基础/助手、Javac8/PasteJava 对应物 | 不为对齐而对齐：JS 工程与 AI 属功能范围决策（P4/P5 已有规划），本轮只对齐「已有的中文系列管理器」物化形态；插件页构成差异在 UI 对照里登记为范围差异 |
| D5 | 旧 `.rmx` 兼容 | 已拍板只接受 minSupport 3 | 不重开；仅 P1 做字段层兼容让拒绝原因准确具名 |

## 4. 未证实清单与所需样本（汇总）

| 未证实项 | 现有线索 | 需要的样本 |
|---|---|---|
| 原版项目根确切路径与层级（B1） | DEX 字符串 `Tiecode/Android` 等 + `getExternalStorageDirectory` | 原版新建项目后共享存储目录树截图/清单 |
| `project.json` 位置与字段（B3） | DEX 字符串多处出现，模板 zip 内无此文件 | 原版新建项目目录清单+project.json 内容（若在共享存储） |
| 绳包引用登记位置（B5） | 「正在将绳包链接到当前工程...」字符串 | 原版项目引用一个绳包后的目录清单变化 |
| 插件安装落盘与状态存储（A4/A5/A6） | `plugins/`、`plugins/plugins.json` 字符串，ProgramManager 类名 | 原版装插件前后共享存储目录变化；无变化即私有目录 |
| 构建产物命名与 `.cache/.tiecode` 内容（B7） | `.gitignore` 四行、`.cache/layout/` 字符串 | 原版构建后项目目录树清单 |
| 分享/导入包形态（B10） | `.tsp/.reh` 关联字符串 | 原版导出一个项目/绳包的产物文件名与内层清单 |

以上样本全部来自共享存储与用户自建项目，不需要读原版私有数据；拿到后本报告未证实标记逐项销账，P1/P2 才能定版实施。

## 5. 样本定版（2026-12-20）

样本来源：用户在原版结绳手机上运行只读收集脚本，上传 `tiecode-structure-20261220-040313.tar.gz`（sha256 `6e43b121…73f0c3`），解压于 `research/tiecode-sample-20261220/`。内容：`/sdcard/Tiecode` 全树清单 39,386 条（类型/大小/路径）、144 个小配置文件镜像（project.json/program.json/.gitignore/初始代码.t 等）、归档包内清单。**排除项：`Tiecode/Plugins/` 整棵子树是用户手动创建用来收集插件包的目录（用户 2026-12-20 04:09 纠正说明），不是原版布局证据，本文全部结论已排除该子树**（其 3 条记录、约 25.8 MiB 不计入下表）。样本含用户真实项目，本文只引用结构与格式，入口代码只摘模板特征行。

### 5.1 原版真实布局（实证）

顶层（`/sdcard/Tiecode/`，排除用户手动的 `Plugins/`）：

| 目录 | 内容实证 |
|---|---|
| `Projects/` | 全部工程，57 个项目目录混放（见 5.2） |
| `Programs/` | 已安装插件，4 个，按插件 id 分目录（见 5.4） |
| `Libs/` | 绳包全局库：`Libs/Tiecode/{Android,Linux,Html}/<库名>/`，另有散放的 `.aar` |
| `Maven/` | Maven 缓存（`androidx/com/org` 三棵树，含 pom/sha1） |
| `Resources/` | `Android/Sdk/`（多版本 android.jar 等，约 15,793 条）+ `Android/testkey/`（签名测试密钥）+ `Tiecode/Tools/android-layout.lpk` |
| `Cache/` | `tempProject/`（临时工程骨架）、`tiec_out/`（编译中间 Java 源码）、插件日志 |
| `Backups/` | 项目备份包：`.tsp`、`.rsz`、`.zip`（见 B10） |
| `Crashes/` | 崩溃日志 `crash-<时间>.log` |
| `.nomedia` | 根目录空文件，防媒体扫描 |

没有我们自创的 `import/export/libs/plugins` 全局目录；导入/导出不靠固定目录（分享包散放在根目录与 `Backups/`）。

### 5.2 项目存放与单项目结构（B1/B2/B9 定版，推翻原推测）

- **全类型混放**：57 个项目全在 `Projects/<项目名>/`，安卓 33、JS 10、Python 6、Linux 3（含 1 个旧 typeId `tie`）、网页 1、go 1、Aster 1、文件夹工程 1。原报告「按平台分 `Tiecode/Android|Linux|WebPage`」推测**错误，已修正**：那组字符串对应 `Libs/Tiecode/{Android,Linux,Html}/` 基本库目录。平台/类型靠 `project.json` 的 `typeId`（`cn.tiecode.android`/`cn.tiecode.linux`/`cn.tiecode.html`/`studio.androjs`/`py.python` 等）+ `type`（中文名）+ `kind`（0/1，Linux 与部分 Python 为 1，语义未证实）区分。**与我们混放形态一致**，差异只剩根路径 `Tiecode/Projects` vs `AsterIDE/projects`；同名跨类型不能共存原版同样如此，B9 影响项随之消解大半。
- **每项目必有**：`project.json`（57/57）、`.cache/`（57/57，内含 `windows.json`、多为 `workspace.json`，7 个有 `layout/*.tly` 布局缓存）、`.git/`（57/57，宿主自动建仓）。安卓/Linux/网页项目另有 `.gitignore`+`源代码/`+`绳包/`；JS 项目是根 `main.js`（插件型 JS 项目另有 `META-INF/program.json`+空标记文件 `.plugin`+`bridge.js`）；Python 项目根 `main.py`。
- `.gitignore` 实证变体：主流 30 个为四行 `.cache/.tiecode//build//绳包/安卓基本库`（无尾换行，46 B）；5 个旧项目缺 `.cache` 行；Linux 为 `/绳包/Linux基本库`。注意 `.tiecode/` 只出现在 gitignore 里，**57 个项目无一实际存在 `.tiecode/` 目录**。
- 构建产物（B7 定版）：`build/outputs/generateApk/{debug,release}/<项目名>.apk`；插件工程产物 `build/outputs/generateTiePlugins/undefined/<项目名>.rmx`；中间产物 `build/intermediates/…`、`build/generated/`、`build/.cache/`。我们 `build/<项目名>.apk` 位置浅一层、命名同为项目名。

### 5.3 project.json 格式（B3/B5 定版）

位置：项目根。现行格式脱敏示例（安卓 MD 模板新建项目实测）：

```json
{
    "source_version": 47,
    "app_name": "我的应用",
    "kind": 0,
    "name": "<项目目录名>",
    "typeId": "cn.tiecode.android",
    "project_version": 2,
    "type": "结绳安卓工程",
    "app_pkg": "我的.安卓.应用"
}
```

- 字段频次（56 个可解析，1 个旧项目 JSON 本身损坏）：`kind/name/typeId/type` 51 个；安卓项目另有 `app_name`（32）、`app_pkg`（26）、`project_version: 2`（25）、`source_version: 47`（4，最新建的项目）；Linux/网页只有 `kind/name/typeId/type`（网页多 `app_name`）；JS 插件工程另有 `id` 等插件字段。
- 旧格式 5 个：`project_name/project_kind/classification/classification_id/app_name/package`（+可选 `version_code/version_name/min_sdk/target_sdk`），导入兼容须双读新旧两套字段名。
- **绳包引用没有登记文件**（B5 定版）：无 `.tiecode/libs.txt` 对应物，引用关系即项目 `绳包/<库名>/` 目录本身的存在（安卓基本库 34 个项目、Linux基本库 3、网页基本库 1、第三方库若干），每库带 `lib.json`。我们的 `.tiecode/libs.txt` 是多余自创，扫描 `绳包/` 即可与原版一致。
- 基本库全局形态（B6/B8 定版）：`Libs/Tiecode/Android/安卓基本库/`（源代码 89 条+依赖库 52+extra_java 25+extra_xml 2+lib.json，与项目内物化同形）、`Libs/Tiecode/Linux/Linux基本库/`（源代码 5 个 .t+`cpp/tie_base.{h,cpp}`+lib.json）、`Libs/Tiecode/Html/网页基本库/`（源代码 2 个 .t+`源代码/mapping/*.prm` 3 个+lib.json）；另有 `结绳插件基本库1.1`、第三方库与散放 `.aar`。平台目录名是 `Android/Linux/Html`（不是 WebPage）。

### 5.4 插件安装落盘（A3/A4/A5/A6 定版）

- 落盘：`/sdcard/Tiecode/Programs/<插件id>/`，每插件一个目录，内含**保留的原始 `.rmx` 本体**（文件名即插件显示名/版本名，如 `<名称>.rmx`）+ **抽出的 `program.json`**。安装时往清单里加 `"file": "<rmx文件名>"` 字段；**启用状态写在同一清单的 `enabled` 字段**（4 个已装插件中 1 个停用样本为 `"enabled": false`，其余 3 个无此字段，推断缺省启用）。无独立注册表文件、无 data 目录样本（A6 插件私有数据仍未证实，样本里没有插件数据目录，可能在私有目录）。
- 个别插件在自己目录下另有解出的数据（如 javac25 的 `classpath/java/lang/invoke/*.class`），形态由插件自定。
- `.rmx` 本体包内清单实证仍为签名 APK 形态（classes.dex、META-INF/program.json、lib/*.so、assets/ 等），与 A1 结论一致；已装 4 个插件 minSupport 为 1 或 2（即我们按拍板会拒绝的那批）。
- 内置插件不在 `Programs/` 出现（4 个全是第三方/用户装的），证明内置插件不物化到共享存储，与我们物化到 `plugins/builtin/` 不同（A3 定版：构成差异属 D4，物化位置应随 A4 收敛为不摊共享存储或至少不冒充已装插件）。
- 清单字段实证补充（A2）：已装清单含 `extension[{point,class,tool?/scope?}]`（scope 样本：`{"unit":"project","identifiers":"aster.proj"}`）、`engine/file/vendor{name,email,url}/name/description/id/versionName/versionCode/minSupport/enabled?`；JS 插件工程清单含 `main: "main.js"`。`file/enabled` 是安装后才有的字段，包内清单没有。

### 5.5 三模板入口差异（关系第 15 项模板修复）

样本里有用户 2026-12-20 03:42 在原版新建的 MD 模板项目，入口 402 B，与 `reference/INVENTORY.md` 记录的模板 zip 内入口大小逐字节同量级，实证 MD 形态：入口类仍是 `启动窗口 : 窗口`，区别全在主题注解——

```tie
@全局主题("Blue")
类 启动窗口 : 窗口
	事件 启动窗口:创建完毕()
		申请所有权限()
		弹出提示("你好，结绳！")
	结束 事件
	@主题配置.主题类型(主题类型.MD亮主题_暗色标题栏)
	@主题配置.主题色("#2196f3")
	@主题配置.强调色("#2196f3")
	@主题配置.按钮背景色("#2196f3")
	变量 蓝色主题 : 主题资源 = "Blue"
结束 类
```

- 空工程模板入口 151 B：同骨架无任何主题注解（样本多个未改动项目实证）。
- 新手模板：样本项目里无未改动的新手入口留存（无「新手」字样）；据 INVENTORY 模板 zip 实测为 1,187 B，同骨架多两段新手块注释（布局设计/添加事件指引、动态权限说明）。样本未直接证实，标**部分定版**（靠模板 zip 证据，足够落码）。
- 三模板 project.json 无区别（同为安卓工程字段集），模板差异只在入口源码；创建时同时物化 `绳包/安卓基本库/` 全树、建 `.git/`、`.cache/{windows,workspace}.json`、写 `.gitignore`——比我们「空绳包目录+后台物化」多 `.git/.cache` 两项。

### 5.6 20 项逐项回填

| # | 定版结论 | 整改方案变化 |
|---|---|---|
| A1 | 定版不变：.rmx 签名 APK、minSupport 1/2 实证 | 无（有意偏差） |
| A2 | 定版：字段集补 `file/enabled/scope` 实证 | P1 字段兼容按实证字段集做 |
| A3 | 定版：内置不物化共享存储；构成仍缺 AndroJs/AI 等 | 物化位置随 A4 收敛；构成仍 D4 |
| A4 | **定版**：`Tiecode/Programs/<id>/{program.json,<名称>.rmx}` | 整改目标明确：对齐 Programs 形态（保留包本体+清单），不再等取证 |
| A5 | **定版**：状态在清单 `enabled` 字段，缺省启用（推断） | 取消独立 registry 的必要性，状态并入清单副本 |
| A6 | 仍未证实：样本无插件数据目录 | 维持自创 data 目录或移私有，文档注明；缺样本：带数据目录的插件实测 |
| A7/A8/A9 | 不变（有意偏差）；A9 补实证：原版 JS 插件工程根 `main.js`+`META-INF/program.json`+`.plugin` 空标记 | 无 |
| A10 | 部分定版：分享包 `.tsp/.rsz` 实证存在于 Backups/根目录，关联行为仍靠 APK 证据 | P1 文件关联照旧，扩展名加 `.tsp/.rsz` 评估 |
| B1 | **定版且推翻原推测**：`Tiecode/Projects/<项目名>` 混放 | 迁移大幅简化：只改根名一层，不分平台目录 |
| B2 | 定版：骨架多 `project.json/.cache/.git` | 新建项目补 `.cache` 骨架；`.git` 是否自动建仓待拍板 D6 |
| B3 | **定版**：根 project.json，新旧两套字段名实证 | P1 双读、P2 双写字段集明确 |
| B4 | 定版：四行无尾换行、旧项目缺 .cache 行 | 字面照抄（含无尾换行可忽略） |
| B5 | **定版**：无登记文件，引用=绳包目录存在 | 删 libs.txt 写入、改扫描目录，与原版一致 |
| B6 | 定版：全局库在 `Libs/Tiecode/{Android,Linux,Html}/`，Linux 含 cpp、网页含 mapping/*.prm | P1 补齐照旧，落点目录名明确 |
| B7 | 定版：产物 `build/outputs/generateApk/{debug,release}/<项目名>.apk`，插件 `generateTiePlugins/undefined/<项目名>.rmx`；`.cache` 在项目根 | 产物路径对齐与否待拍板 D7（影响用户找包习惯） |
| B8 | 定版：全局目录 Backups/Cache/Crashes/Libs/Maven/Programs/Projects/Resources | 全局布局按此对齐，import/export 自创目录取消 |
| B9 | **定版且推翻原推测**：类型靠 typeId 不靠目录 | 与我们一致，无需整改（meta 换 project.json 后更稳） |
| B10 | 部分定版：`.tsp`（项目备份/分享）、`.rsz`（插件工程备份）实证，内层格式未取证（收集脚本只列归档清单，tsp/rsz 未在清单范围） | 缺样本：一个 .tsp/.rsz 的包内清单；互通评估后置 |

统计：20 项中**定版 16 项**（含推翻原推测 2 项 B1/B9）、**部分定版 3 项**（A10/B10/新手模板入口）、**仍未证实 1 项**（A6 插件私有数据目录）。原「6 项未证实」已全部销账或降为部分定版。

## 6. 修订后整改分期与待拍板

P0 取证已完成（本样本），分期修订为：

- **P1 不破坏数据的对齐**（可立即做）：project.json 双读（新旧字段名）导入原版项目；清单字段兼容（`file/enabled/scope` 识别、未知字段忽略并记录）；绳包引用改扫描 `绳包/` 目录、停写 `.tiecode/libs.txt`（保留双读）；新建项目补 `.cache/{windows,workspace}.json` 骨架与 project.json 双写；三模板入口按 5.5 落真实差异；Linux/网页基本库物化补 `cpp/`、`mapping/*.prm`；文件关联 `.rmx/.tlb`（评估加 `.tsp/.rsz`）。
- **P2 带迁移对齐**（只复制不删除、旧目录保留回退）：项目根 `AsterIDE/projects/` → 定版根（见 D1 修订）`Projects/`，列表双扫去重；插件落盘 `AsterIDE/plugins/` 自创布局 → `Programs/<id>/{program.json,包本体}` 形态，registry 状态并入清单 `enabled`，内置管理器不再物化到共享存储冒充已装插件；全局绳包库 → `Libs/Tiecode/{Android,Linux,Html}/`；取消 import/export 目录（改文件选择器直达）；元数据 project.json 转正、project.meta 降兼容读。
- **P3 清理**：移除 project.meta/libs.txt 写入与旧根扫描，文档同步。

待拍板（修订）：

| # | 取舍 | 推荐 |
|---|---|---|
| D1（修订） | 项目根：(a) 照原版 `/sdcard/Tiecode/Projects/`，与原版共存互通、两边能打开同一批项目；(b) `/sdcard/AsterIDE/Projects/` 只对齐结构与大小写 | **(a)**：样本证明结构本就同形，照原版根名后互通零成本；但须注意与原版同时写同一目录的并发/缓存冲突（`.cache/windows.json` 等），双开同一项目需防呆。正式产品名未定前若选 (b)，将来改名要二次迁移 |
| D2（修订） | 插件落盘：原版在共享存储 `Programs/`，是否照抄 | **照抄 Programs 形态**（用户诉求即与原版一致）；包本体保留+清单 enabled，digest 校验保留作防篡改 |
| D3 | project.json 字段范围 | 只对齐互通必需字段（kind/name/typeId/type/app_name/app_pkg/project_version/source_version），宿主私有字段不进 project.json |
| D4 | 内置插件构成 | 不为对齐而对齐（同前） |
| D6（新增） | 新建项目是否自动建 `.git/` 仓（原版每项目都有） | 建：与原版一致且给用户版本历史；成本是每项目多一棵 .git 目录，gitignore 已覆盖 build/.cache |
| D7（新增） | 构建产物路径是否对齐 `build/outputs/generateApk/{debug,release}/<项目名>.apk` | 对齐：用户找包位置与原版一致，正式/调试分目录也更清楚；宿主内安装路径同步改 |
