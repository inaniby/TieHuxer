# 调试输出日志页收不到（2026-12-19）

根因：产物 DEX 内注入 token 与 `/sdcard/AsterIDE/logs/token.txt` 不一致。共享目录存在但宿主 uid 写不进，编译器只写私有 fallback，接收器却读共享旧 token，广播全被 token mismatch 丢弃。调试输出本身 Log.i + 广播双写正常，注入 provider 在产物内。

修：编译器 token 双写共享+私有；接收器双读任一匹配接受；app.log 共享写失败回退私有；日志页合并读两处；清除删两处。

真机（debug-64560103）：debug_final 调试输出/控制台/崩溃三标记 app.log + 日志页全 PASS，FGS PASS。buildlog tail/expand 两项 FAIL（既有探针/布局，未在本轮处理）。

本批判定（同包）：文件树行高 32、运行配置无勾、插件页禁用/卸载+无开发模式卡、设置页项目管理器组、插件初始代码.t 迁移、终端 + 新会话 PASS；安装插件选择器/插件设置开发模式 dump 错屏未判定；终端 10sp/快捷栏黑底未直接像素判定。
