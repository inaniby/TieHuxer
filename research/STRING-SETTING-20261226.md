# 插件 string 设置 UI 可编辑审计与修复（2026-12-26，主机轮）

残差第一项。结论先行：string 设置 TextField+保存按钮
（`src/plugin_page.cpp` SettingsRows，2026-12-25 drawn 线所加）
本身成立，kit 路径 export_dir 已于 2026-12-25 真机判定 PASS
（drawn-component/EXPORT-REPORT.md §C 项 4，设置 UI 改
export2→export3 产物落新目录）；残差清单「只读」已过期。
未判的是 registry 路径（脚本档 hello-menu greeting 此前只经
registry override 写入判定，vd-pluginkit4 注释）。审计另抓
三个真 bug，已修带回归；真机判定待用户确认 SSH 包锁。

## 审计（两条 apply 路径）

- registry（脚本档/内置）：`PluginManager::SetSetting` 按声明
  校验（类型/4096 字节上限，具名错误「设置「key」字符串过长
  （上限 4096 字节）」），写 registry settings_overrides，
  revision+1，保存消息「设置已保存（下次启用生效）」，
  未生效行提示。空串合法（声明无 min）。
- kit-sourced（原生 .rmx/PluginKit，export_dir 属此）：
  `pluginkit_host::SetKitSetting` → PluginKit
  SetSettingsAsync。PluginKit 校验类型/范围/枚举，但**无
  字符串长度上限**；而读回 `KitSettingsView` 用宿主
  `ValidateSettingValue`（4096 上限）过滤，超长值被替换为
  默认值。且 SettingsRows 捕获 `kit_settings_error` 后从未
  渲染。净效果：超长保存报「设置已保存」，重开设置页静默
  回默认值，无任何提示。bug 1+2。
- 字段同步：保存后 `setting_field_synced` 不推进（停在保存前
  值）。后果：其后外部改值时干净字段永不刷新；把旧值打回
  字段会被误判干净、下一帧重建覆盖正在输入的内容。旧逻辑
  精确复刻探针证：after save synced=old（stale）、external
  change refreshed=0、retype old clobbered=1。bug 3。
- 保存按钮捕获 State 句柄读 `field_value->text`，OnChanged
  写穿；export_dir 真机 PASS 已证打字+保存成立。
- 生效语义两条一致：保存即落存储，插件侧下次启用生效
  （registry revision/active_revision 差、kit revision 差
  均有「设置已保存未生效，重新启用后生效」行）。

## 修复（未提交）

- `src/core/plugin_kit_bridge.{h,cpp}` 新增
  `ValidateKitSettingValue(manifest,key,value)`：声明 schema
  校验、与 registry 同文案具名错误。`SetKitSetting` 新增
  manifest 参数，写 PluginKit 前先校验（声明无 schema 的
  catalog-only 插件仍由 PluginKit 自身 schema 把关；已装
  manifest 的 settings 已由 catalog schema 回填）。
- `src/core/plugin_setting_field.h`（新，纯函数
  `SyncSettingField`）：字段已显示 current 则推进 synced；
  字段仍是 synced 且 current 已变则重置；打字中不动。
  plugin_page 改用之。
- plugin_page 渲染 `kit_settings_error`：读失败不再冒充
  「该插件没有设置项」，无效存储值被默认值替换时具名行
  提示（p.fail 色）。
- 回归（旧 FAIL/新 PASS）：plugin_kit_bridge_tests 新增
  kit 校验 6 项（正常/空/4096 边界/4097 具名拒/类型错/
  未知 key）+ 字段同步 5 项（干净跟随外部、打字不覆盖、
  保存后推进、保存+外部刷新、打回旧值不覆盖）；
  plugin_tests 测试清单加 greeting string 声明，registry
  正常/空串保存读回、4097 具名拒且存储不动 5 项。
  旧 FAIL 证据：同步三项为旧分支复刻探针输出（上）；
  kit 超长旧路径无校验调用（代码审计+PluginKit
  plugin_settings.cpp ValueIssue 无长度项）。

## 主机测试

`tools/run-tests.sh` 全套 exit 0，共 2,361 checks 0 failures
（core 376、plugin 417、script 45、terminal 31、tie_lib 106、
build_log 98、designer 133、designer_ui 190、git 222、
syntax 34、csc 83、native 78、kit_bridge 86、kit_legacy 103、
drawn 359，另 icp 占位 PASS）。

## 双包（全量重编，新 build 目录，禁手动 relink）

REUSE_PAYLOAD=1 复用载荷 aster=dddf945，HPK_HOST_TOOL 指
既有 hpk，HPK_LLVM_ROOT 指 NDK llvm。工作树含并行 drawn
线在途改动（drawn_editor/designer_page，mtime 12-26 03:37
UTC，本轮构建期间 src 无新改动），包差含该部分。

- debug `TieHuxer-string1226-debug-2ce6c826.apk`
  33,493,926 B，SHA256
  `f9e5b26fedd183c6dee4863c092584ec30c97403542dca3848888978060c225d`，
  md5 `2ce6c8266db0718d4ce35915469b2997`，导出 2,041，
  签名 v2/v3 true（v1 minSdk26 不产）。
- noribbon `TieHuxer-string1226-noribbon-7c034fef.apk`
  30,086,054 B，SHA256
  `9711e023f8d355d648aaea89a18d174842407a785ae5871fad690a486daae3d5`，
  md5 `7c034fef0df36e307aab6697496e538a`，导出 1,823，
  签名 v2/v3 true。

## 判定脚本与束

`tools/vd-stringsetting1226.py`（vd-batch1220 基础设施、
ITEM 输出、主题恢复、虚拟屏不抢主屏；无判定工程需要）：
- registry 腿：导入脚本档 hello-menu-string1226.rmx
  （examples/plugins/hello-menu 打包）→批准→启用→设置页
  greeting 改 StrReg1226→保存→registry.json override 读回
  →离开重开值仍在→清空保存→override "" 读回→卸载删数据
  →registry 条目消失。
- kit 腿：导入 pluginkit-declared.rmx（pluginkit4-bundle
  declared 包同件，内容识别）→批准→启用→greeting 改
  StrKit1226→保存→离开重开字段值仍在（kit profile 应用
  私有，读回走 GetKitSettings effective）→卸载删数据。
- export_dir 同 kit 路径已真机 PASS（上），不重判；超长
  拒绝主机已测，不在真机打 4097 字。
- 判定束 `dist/stringsetting1226.tgz` 34,418,329 B SHA256
  `c894152c19f52c18498980cefb3b0d7952581d483e208fb750618031e4c5d8ec`，
  含 debug 包+判定脚本及依赖链+两插件包+scrcpy-server.jar
  +SHA256SUMS。插件包 SHA256：hello-menu
  `a611aaaa…beb8`、declared `60e75663…db8b8`。

改动未提交。停在真机判定确认一步，未上真机。
