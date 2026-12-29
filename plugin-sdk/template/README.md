# 插件模板工程

脚本档插件模板（`.rmx` 形态不变、不进 PluginKit）。
包后缀统一 `.rmx`、按内容识别：本模板认
`META-INF/program.json`（脚本/旧原生），根 `bundle.json`
+ `targets/` 是 PluginKit 原生包。

1. 改 `META-INF/program.json` 的 id/name/vendor 与扩展点声明。
2. 在 `源代码/初始代码.t` 写菜单动作（.t 子集，见 ../SCRIPT-SUBSET.md；
   清单 `main` 已指此文件）。
3. 开发模式热重载：插件页开启开发模式，入口同步到
   `<存储>/plugins/dev/<插件id>/main.t`，保存即生效。
4. 打包：`python3 ../tools/pack-plugin.py .` 生成 `.rmx`，
   插件页导入批准安装。或在宿主内用「插件工程」类型新建同形
   工程，运行配置「调试运行」直接安装启用+热重载、「打包插件」
   产出 `build/<插件标识>.rmx`。
5. SDK 随宿主迭代：清单 `sdkVersion` 记录所用 SDK 版（宿主
   当前 7，本模板清单为旧值示例；新建工程写入宿主当前版，
   原生 SDK v8 是 PluginKit 发布包版本、与此不同计数）；
   旧工程在宿主内打包时自动升级写入当前版并提示，高于宿主
   的版本具名拒绝。
