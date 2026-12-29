# 插件化硬编码残留审计（2026-12-19 00:22）

背景：创建表单字段（23:09/23:12）与运行配置（00:10）已改为插件声明，
PUBLIC-API §3.1/§3.2 写「宿主零硬编码字段/配置表」。本审计只查声明
之外的宿主分发层：第三方工程类型插件声明了字段和运行配置之后，
宿主能不能真的创建、构建、显示。结论：声明层已通，分发层仍是
三类型封闭集，新类型会在下面 5 处被挡或走错。

## 残留点（按阻断程度）

1. **创建分发白名单** `TieHuxer/src/app.cpp:4079-4092`
   创建按钮只认 `tiecode.android/linux/web`，其余类型直接
   「暂未接入」；且 `is_web` 二分决定传 `web_name` 还是
   `app_name`。插件类型声明了 create_fields 也建不了工程。
2. **字段状态写死四键** `TieHuxer/src/app.cpp:3963-3968`
   `field_state(key)` 只认 app_name/package_name/web_name，
   其余全部落到 name_value。插件声明任意新 key（如
   `author`、`version`）会与工程名称共用同一输入状态，
   预填互相覆盖。应改为 key→state 的 map。
3. **构建目标写死** `TieHuxer/src/app.cpp:830`（template_id
   == tieapp_linux → ELF，其余 APK）与 `app.cpp:4449-4455`
   （type == tiecode.web → Webpage，其余按 build_target
   整数 0/1/2）。`core::BuildTarget` 是封闭枚举
   （`core/compiler.h:23` ApkActivity/ApkNative/LinuxElf/
   Webpage），运行配置的 action 已声明化，但 action 背后
   编什么仍由宿主按类型 id 猜。应在 ProjectTypeDecl 或
   RunConfigDecl 声明 build_target（或 toolchain id），
   宿主只按声明分发。
4. **ProjectKind 封闭枚举** `core/project_store.cpp:148-164`
   模板→类型、类型→kind 两张写死表；主页卡徽标
   `app.cpp:2939-2956` 只分 Web/非 Web。新类型落
   Unknown，徽标/图标无声明入口。应在 ProjectTypeDecl
   声明 badge/icon，kind 只作内置兼容回退。
5. **默认选中写死** `TieHuxer/src/app.cpp:343-344`
   默认类型名/id 写死结绳安卓工程；内置管理器不可卸载
   时无碍，但应改为注册表第一项，避免内置声明改名后
   两处不一致。

## 不算残留

- `BuiltinProjectTypes()`（app.cpp:505-521）与内置运行配置
  （core/plugin_extension.cpp:310-327）：这是内置管理器
  自己的声明，形态与插件一致，属 dogfood，不是宿主硬编码。
- 旧单值运行配置迁移到 tiecode.android（app.cpp:854-858）：
  一次性兼容迁移，保留。
- compiler.cpp 构建日志文案提调试/正式打包：文案非分发。

## 建议顺序

先 2（字段 map，纯宿主小改）+ 1（创建按声明 fields{}
通用传参，去白名单），再 3（decl 加 build_target，
PUBLIC-API §3.1/§3.2 同步），4/5 随内置管理器插件化一并。
每步主机 checks + 三类型真机回归（gadget 恢复后与运行
配置判定同轮）。
