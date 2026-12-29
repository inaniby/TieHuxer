# 你好原生（原生档示例插件）

P5 阶段 1 验收物，源码与清单同 `plugin-sdk/native/example.native-hello/`
（SDK 最小发布）。这是旧原生 `.rmx`（C ABI，SDK v7 作者面）：
安装时宿主自动桥转换进 PluginKit worker（4 槽共享进程、
崩溃连带同槽包），不用重打包。构建 plugin.so 并打包 .rmx
的命令见 `plugin-sdk/native/README.md`；契约见
`plugin-sdk/native/tiehuxer_native.h`。新 C++ 插件不要按此
形态新建，对 SDK v8 构建 `.hpk`，见
`plugin-sdk/native/pluginkit/README.md` 与
`TieHuxer/examples/pluginkit-hello/`（typed 示例）。
