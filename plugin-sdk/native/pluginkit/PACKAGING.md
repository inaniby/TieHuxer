# SDK v8 打包说明（.rmx / plugin.json / 业务声明）

## 包形态

两种等价形态，宿主按内容识别：

1. **目录包**：`plugin.json` + `plugin.so`（+ 可选
   `resources/`）。`hpk_add_plugin` 的构建产物即此形
   （`build/packages/<target>/<Config>/`）。
2. **`.rmx` bundle（PluginKit 原生包）**：ZIP，根
   `bundle.json` 索引（`schema_version/id/version/targets`，
   targets 映射 target → 目录包摘要）+ `targets/<target>/`
   下的目录包内容。只能用
   `hpk bundle <目录包> --output x.rmx` 生成；手工 zip
   目录包不是 bundle，inspect 会具名拒绝。包后缀统一
   `.rmx`、按内容识别：根 `bundle.json` + `targets/` 是
   PluginKit 原生包，`META-INF/program.json` 是脚本/旧
   原生包；旧 `.hpk` 与新包同内容、改名 `.rmx` 即可，
   `.hpk` 仍兼容导入，新分发一律用 `.rmx`。

一包一 target（当前宿主只认 `android-arm64-v8a`）。
摘要绑 `plugin.json` + `plugin.so` + `resources/` 全部
字节，改任何文件 = 新摘要 = 重新批准。

## plugin.json

作者写 `plugin.json.in` 模板，`@package_target@` 与
`@cpp_abi@` 由 `hpk_add_plugin` 构建时替换盖章，不要
写死：

```json
{
  "schema_version": 1,
  "id": "example.pluginkit-hello",
  "version": "0.1.0",
  "target": "@package_target@",
  "execution_modes": ["worker_process"],
  "cpp_abi": "@cpp_abi@",
  "extensions": [
    {"point": "tiehuxer.menu-action.typed",
     "metadata": {"business_point": "domain.menu", "op": "ping"}}
  ],
  "settings": []
}
```

字段纪律：

- `id` 小写 ASCII 点分段（段首字母），与批准/目录/数据
  目录绑定，发布后不要改。
- `version` 升级须递增；同 id 同 version 不同摘要走
  卸载重装语义，不要指望静默覆盖。
- `execution_modes` 只写 `worker_process`；
  in-process 不对第三方开放，声明了也会被具名拒绝。
- `extensions[].point` 只能是四族桥点或四族 typed 点
  （`tiehuxer.menu-action/language/toolchain/build-task`
  及同名 `.typed`）；新 C++ 插件优先声明 `.typed` 点，
  宿主同族优先 typed 工厂、回退桥工厂。声明型业务点
  不写在这里，写 metadata/业务声明。
- `metadata` 宿主自解释：`business_point`（业务扩展点，
  如 `domain.menu`）、`class`（工厂选择键，多工厂同点时
  宿主按 params 的 class_name/tool/task_id 选工厂，
  选不出唯一具名拒绝，不静默取第一个）、`tool`
  （工具链 id）、`build_task_id`、`op`。
- `settings[]` 四型 `boolean/integer/string/enum`，
  与 v7 SettingDecl 同构；enum 默认值不在选项内、
  integer 默认值越界在转换/校验期具名拒绝。设置值经
  族调用传入：桥形为 params 的 `settings{}` 快照，
  typed 形为 request 的 `SettingEntry` 列表。
- host service 授权不在 plugin.json 里自报：批准时由
  用户授予子集（七个 `tiehuxer.host.*` 契约 ID），
  未授予的服务调用逐次具名拒绝。申请面（业务声明里
  的 `services`）只决定批准卡展示，不等于已授予。

## 业务声明 resources/tiehuxer.json

菜单标题/工程类型/模板/运行配置等声明型业务面随包放
`resources/tiehuxer.json`（进摘要、进批准绑定），形态
与 v7 清单声明同源：顶层 `schema/kind/plugin_id/
manifest`，`manifest` 即 v7 `META-INF/program.json`
的声明对象（extension/ui/services/settings 等）。
旧包转换生成的就是这个形态。

**接线状态**：声明快照已接线（四期）。安装/升级时宿主
缓存 `resources/tiehuxer.json` 并绑 PluginKit 包摘要，
菜单/工程类型/模板/运行配置/补全按声明渲染；声明里
`services` 是申请面，批准卡逐项勾选授予子集，授予记录
随快照保存、调用逐次校验；设置值存 PluginKit 设置。
摘要与快照不符时声明具名拒绝生效，须重装。无声明文件
的新包只以 PluginKit 目录行呈现（启停/测试调用/卸载）。

## 构建产物检查清单（分发前）

1. `plugin.json` 的 `cpp_abi` 与 SDK `cpp-abi.txt`
   逐字相同，且为 release 身份（不含 `-debug`）。
2. `plugin.so` 导出 `pluginkit_query_v1`
   （`llvm-nm -D plugin.so | grep pluginkit_query_v1`），
   依赖含 `libc++_shared.so`、不含静态 STL 自带符号冲突。
3. `.rmx` 用 `hpk bundle` 生成，`unzip -l` 能看到根
   `bundle.json` 与 `targets/android-arm64-v8a/`。
4. 包内不带 runtime `.so`、不带源码、不带宿主文件。
5. 换宿主大版本后先在真机走一遍导入：cpp_abi 不符
   会在 inspect 具名报错，按报错里的两串身份核对
   SDK 发布包是否与宿主同版。
