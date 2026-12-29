# 细锚点判定三残差修复（2026-12-28）

主机收口，真机判定待另行报批。改动未提交未推送（共享工作树）。
载荷 aster=506715d 不回退（REUSE_PAYLOAD 复用已暂存载荷，
双包内 VERSION 均为
`aster=506715d+libaster=293d7e7e7dbe77b1+tlb=c8d050d9da43b0ff`）。

## 1. 安装确认虚拟屏崩宿主（真 bug）

根因：`InstallResultReceiver.startOnDisplay` 对
`setLaunchDisplayId(虚拟屏)` 的 `startActivity` 无捕获，
SecurityException 穿出 BroadcastReceiver 杀宿主进程
（anchor1228 每轮安卓构建后宿主死、靠 vd 重拉）。

修复（`InstallResultReceiver.java` / `InstallService.java`）：

- `startOnDisplay` 返回 boolean，显示屏启动失败捕获
  RuntimeException 全族（SecurityException /
  ActivityNotFoundException 等），具名日志
  `start_on_display_failed ... fallback=default_display` 后
  在默认屏重试一次；默认屏也失败具名
  `start_on_default_display_failed` 返回 false。
- 安装确认两屏都打不开：具名日志 `install_prompt_degraded`
  + Toast「安装确认无法打开（当前屏幕无权限），请在主屏重新
  运行安装」，宿主不崩。
- 安装成功后启动产物同路：失败具名 `launch_degraded`，
  `launchPackage` 返回 false，不再假成功。

回归：plugin_kit_bridge 套件新增源结构检查（catch /
fallback / degraded 具名 / boolean 返回），旧源无 catch 无
fallback 必 FAIL、新源 PASS。主机无 Android 运行时，真机
虚拟屏复判待报批（判面：虚拟屏构建安装确认不崩宿主、
降级具名、主屏确认照常）。

## 2. 整数设置不可达

旧形态：±1 步进器 + 数值纯文本不可编辑，
dex_budget_bytes 1048576 调到小值经 UI 不可达。

修复（`core/plugin_setting_field.h` 纯函数 +
`plugin_page.cpp` 设置行）：

- 数值可直接编辑（与字符串设置同字段同步逻辑：干净字段
  跟随外部变化、打字中不被冲掉），「保存<key>」按钮保存。
- `ParseIntegerSetting` 严格解析：空/非整数/溢出/超声明
  min/max 全部具名错误点名 key，不静默钳制。
- 步进器保留，步长量级缩放（`IntegerSettingStep`：
  1048576 步 100000、22300 步 1000、小值步 1，声明范围
  更窄时范围封顶），步进结果钳制到声明范围。
- 保存生效语义核清（未改语义）：注册表插件保存后
  revision 前进、active_revision 在下次启用时追平
  （`SetEnabled`），UI 提示「下次启用生效/重新启用后
  生效」与实现一致；内置插件保存即生效；kit 插件设置存
  PluginKit，同样下次启用生效。整数编辑走同一 apply()
  路径，语义不变。

## 3. 同 id 插件覆盖重装不生效

审计：注册表（脚本/组件档）`InstallPackage` 本就替换同 id
条目；问题在 PluginKit 原生档——同 id 同版本不同摘要
（重编包/调试运行/改设置默认值）落到 kit `InstallPackage`
被 AlreadyInstalled 拒，错误无具名标签，覆盖不生效。
`UpgradePackage` 要求版本不同，不能用。

定版：覆盖重装真生效（按现有包管理语义，旧转换路径
`InstallConvertedPackage` 已有 Keep-data 替换先例）。

- 纯决策 `DecideKitInstallRoute`
  （`core/plugin_kit_bridge.h`，主机单测）：未装 Fresh；
  同 id 不同版本 Upgrade；同 id 同版本不同摘要
  ReplaceSameVersion；同 id 同版本同摘要 RefuseIdentical。
- `pluginkit_host::InstallInspected` 执行：Replace 走
  uninstall Keep-data（数据/设置保留）→ install 批准快照
  → 恢复原启用状态 → 记录声明快照；授权以本次批准清单
  为准。替换中途 install 失败具名「同 id 覆盖重装失败，
  旧包已卸载（数据保留），可重新导入」，不静默丢失。
  Identical 具名拒绝「同 id 插件已安装且版本与摘要相同，
  无需覆盖重装」。
- 批准卡同步命名路由：「批准覆盖重装 PluginKit 插件？」
  /「批准并覆盖重装」/成功「已覆盖重装（数据、设置与
  启用状态保留）」；调试运行直装同路，失败具名进日志与
  通知。

## 数字

- 全量 `run-tests.sh` rc=0：15 套合计 2,792 checks
  0 failures（plugin_kit_bridge 109，含本项新增 21 项：
  整数解析/步长 13、同 id 路由 4、安装确认回归 4）。
  run-tests 改为给 kit-bridge 套件传 $ROOT（源结构检查）。
- 双包（REUSE_PAYLOAD，增量构建目录 anchor1228 /
  anchor1227-noribbon；新建构建目录因 VM 替换后 llvm-18
  clang 二进制缺失 hpk gen 失败，离线缓存 restore 后
  头文件/libclang 已回、clang 二进制仍缺，登记环境残差）：
  - debug `TieHuxer-fix1228-debug-82e860e8.apk`
    34,578,459 B，SHA256 `304d521c…c1c4a`
  - noribbon `TieHuxer-fix1228-noribbon-225e53ba.apk`
    31,068,187 B，SHA256 `58c5547d…0fc7`
  - 签名 v2/v3 true、v1 false（minSdk 26 既有口径），
    包名 com.inanib.aster，载荷 aster=506715d。
  - debug 包 classes.dex 含 `install_prompt_degraded`
    字符串，Java 修复真进包。

## 建议真机判定面（待报批）

1. 虚拟屏安卓构建：安装确认不崩宿主；确认在默认屏弹出
   或具名降级 Toast + probe `install_prompt_degraded`；
   主屏构建确认照常。
2. 整数设置：dex_budget_bytes 直接改 1 保存（具名保存
   提示）→ 重新启用 → 构建超预算停链；改非法值具名
   错误；步进器大步长可见。
3. 同 id 覆盖：同版本改默认值/源码重导入（批准卡显示
   覆盖重装）→ 新值生效、数据/设置/启用状态保留；
   同包重复导入具名拒绝；调试运行改源码重跑真生效。
