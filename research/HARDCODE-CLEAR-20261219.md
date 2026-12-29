# 分发层硬编码清除（2026-12-19）

清单：`research/PLUGIN-HARDCODE-AUDIT-20261219.md` 5 处。主机 checks
519 → **538 全过**（core 182→190、plugin 211→222、terminal 28、
tie_lib 69、build_log 29），双包 v1+v2+v3 全签（见末）。未真机
（另派判定）。

## 1. 创建白名单去、按声明 fields{} 通用传参

- `app.cpp` 创建按钮删 `tiecode.android/linux/web` 白名单与
  `is_web` 二分：按选中类型声明的 `create_fields` 组装 `fields{}`
  （text 字段逐键取值），`project_name` 为目录名，模板取选中模板
  （须在该类型声明内，否则其第一声明模板），走唯一创建路径
  `ProjectStore::CreateProjectDeclared(name, type_id, template_id,
  fields{}, ...)`。
- `CreateProjectDeclared`（core/project_store）：任意已注册类型可
  建；`fields{}` 除 `project_name`/`template` 外逐键记入
  `project.meta`（空值不记、换行清洗）；key 须小写 ASCII 标识，
  保留键 `name`/`project_type` 具名拒绝。内置模板
  （安卓三模板/Linux/网页）保持原入口源码与 .gitignore；插件模板
  落通用骨架入口（`// 由工程类型插件声明的模板创建…`）+ 通用
  .gitignore——模板文件随包拷贝待插件执行层 THP-P1，未冒充已通。
- 旧 `CreateProject(name, template, app_name, package_name)` 保留
  为内置模板便利形（未知模板仍拒绝），内部转通用路径；meta 键序
  不变（app_name 在 package_name 前）。网页 `web_name` 不再别名
  写成 `app_name`，编译器 label 回退链加 `web_name`
  （compiler.cpp，旧网页工程 meta 里的 app_name 仍优先）。
- 模板选择页改列选中类型声明的 `templates[]`（原写死
  BuiltinTemplates 三项）；内置安卓类型声明补齐三模板
  （空/MD/新手，预览图按模板 id 取原图，插件模板用类型图标），
  安卓侧无回归。
- 顺带修 `RenameProject`：原重写 meta 只留 name/template，丢
  project_type 与声明字段；现逐行保留、只换 name 行（有 check）。

## 2. 字段状态 key→state map

- 删固定四槽 `name/app_name/package/web_name` UseState；
  `Model::create_field_states: map<string, State<TextEditingValue>>`，
  `field_state(key)` 首次用时建槽。任意声明 key（如
  author/version）独立状态、独立预填，不与工程名称共用。
- 类型切换时按新类型声明 default 逐键预填（行为同前）。

## 3. build_target/toolchain 声明分发

- `ProjectTypeDecl` 与 `RunConfigDecl` 新增 `build_target` /
  `toolchain`（清单字段同名）：build_target ∈
  `apk_activity`（安卓窗口）/`apk_native`（安卓原生窗口）/
  `linux_elf`/`webpage`，空=不声明宿主构建；toolchain 空/`aster`
  =宿主工具链，其余为插件工具链 id（小写 ASCII）。解析校验、
  ToJson 往返、契约指纹（连同 create_fields 一并入指纹——此前
  create_fields 改动不触发重新批准，现补上）全通。
- `ResolveBuildDispatch(type, config)`：配置覆盖 > 类型声明 >
  未声明；toolchain 默认 `aster`。`ParseBuildTarget` 把声明 id
  映射宿主 `BuildTarget`，类型 id（如 `tiecode.linux`）解析
  失败——宿主不猜。
- `app.cpp` 构建分发删 `type == tiecode.web` 与整数
  `build_target` 0/1/2（Model 字段已删；原 `1`=安卓原生窗口从未
  被赋值、是死路，现经声明 `apk_native` 可达）：按
  action + 声明分发；未声明 build_target 或 toolchain≠aster
  具名拒绝（插件工具链执行层 THP-P1，不喂给 aster）。
- 打开工程加载哪套内置基本库同样按声明 build_target
  （apk_*→安卓、linux_elf→Linux、webpage→网页，无声明不加载，
  不再给未知类型塞安卓基本库）；ProjectKind 只作未注册类型旧
  工程回退。
- 内置声明（dogfood）：安卓类型 `apk_activity`、网页 `webpage`、
  Linux `linux_elf`，均 `toolchain:"aster"`；内置运行配置逐项
  声明目标（designer/custom 不声明）。

## 4. badge/icon 声明，kind 兼容回退

- `ProjectTypeDecl` 新增 `badge`（清单同名）：包内相对路径或
  `host:<资源>`，声明文件须随包存在（ValidateManifestAgainstFiles
  校验，host: 跳过）；`icon` 同样认 `host:` 形。
- 主页卡徽标/右图标、创建页类型行/下拉图标均取声明
  （`ProjectTypeIcon(decl)` + HostContributionIcon 补
  ic_project_type_default/ic_project_framework_app/ic_box_blue）；
  未声明 badge 或类型未注册时回退旧 ProjectKind 徽标
  （Web 蓝盒、其余红 APP）。APP 徽标 primary 着色保持
  （frame-proven），声明徽标用自身颜色。
- 内置声明：安卓/Linux badge=`host:ic_project_framework_app`，
  网页=`host:ic_box_blue`，三类型 icon=
  `host:ic_project_type_default`——像素形态与清除前一致。
- 插件包内相对路径图标/徽标仍未渲染（宿主默认图标，原
  TypeDescription null-icon 回退形），与清除前一致，未冒充。

## 5. 默认类型取注册表第一项

- Model 选中类型名/id/模板初始为空；`RefreshPluginRegistries`
  末尾：选中 id 不在注册表（含首次、类型被停用/卸载）时取注册表
  第一项的名称/id/第一模板。宿主不再写死「结绳安卓工程」/
  `tiecode.android`/`tieapp_old_default` 默认值。
- app.cpp 内剩余 `tiecode.*` 字面量：内置管理器声明三处
  （dogfood）+ 旧单值运行配置迁移（审计明确保留）。

## PUBLIC-API 同步

`research/PUBLIC-API.md` §3.1/§3.2：示例加
badge/build_target/toolchain；写明默认选中=注册表第一项、
字段独立状态、创建无白名单 fields{} 入 meta、模板页列声明
模板、构建分发声明语义与未声明具名拒绝、基本库按声明加载、
内置三类型声明值、插件模板文件拷贝/插件工具链待 THP-P1。

## 验证

- `tools/run-tests.sh`：core 190 + plugin 222 + terminal 28 +
  tie_lib 69 + build_log 29 = **538 checks, 0 failures**
  （基线 519，新增 19：通用创建/meta/保留键/改名保留/
  build_target 解析 8，声明解析/覆盖继承/往返指纹/三负例/
  badge 文件/词汇/内置声明/注册表查找 11）。
- 双包 `REUSE_PAYLOAD=1`（载荷复用已发货 fe4f4d5 形态，
  未重编 Aster 载荷；javac 取 toolchains/jdk21）：
  - `dist/TieHuxer-debug-dde19a67.apk` 24,820,386 B
    md5 `dde19a674809f41c6c4620e44bfbfb1d`
    sha256 `32b69ccfbd0a3872b5d74203e5fcc059b7cd7b3e14857bd23716f27105a8e078`
  - `dist/TieHuxer-noribbon-8c47b9a3.apk` 22,801,058 B
    md5 `8c47b9a30d9c6efb16e3340355cc4413`
    sha256 `be0a315b6e427c4a8f03c41268c86e2b9af3a91827a7127d71728184a0b73da2`
  - `apksigner verify --verbose --min-sdk-version 21` 双包
    v1/v2/v3 均 true（默认按 minSdk 26 验时 v1 显示 false，
    与上一版 17053982 同形态；v1 文件在包内）。
- 未真机：创建页字段状态 map、默认类型、徽标、三类型创建/构建
  分发均待真机判定（与运行配置判定同轮）。
