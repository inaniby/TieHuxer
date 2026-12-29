# 示例构建任务插件：细锚点（example.build-anchors）

原生档 `.t` 插件，演示构建任务细锚点（2026-12-27）：

- `dex-gate`（`after_dex`）：最终 DEX 发射后暂停，读
  `任务.Dex字节数/Dex文件数量/类数量` 写 `build/dex-report.txt`，
  超设置 `dex_budget_bytes`（默认 1 MiB）返回失败停链——此时
  还没打包签名，门禁失败不产包。
- `inject-build-info`（`before_package`）：DEX + `.so` + 资源
  定版、打包签名前暂停，写
  `build/stage-assets/build-info.txt`，宿主 ack 时该目录文件
  进 APK `assets/`（`assets/build-info.txt`）。staging 目录
  每次构建前由宿主清空，细锚点任务不走 inputs 哈希跳过。

锚点全表（管线顺序）：`before_compile`（aster 调用前）→
`after_lower`（解析+降低+绑定消费后，源文件/类/函数计数）→
`after_resources`（清单与资源编译后，资源/权限/组件计数）→
`after_dex` → `before_package`（含原生库字节数）→
`after_package`（产物生成后、安装前）。细锚点仅 APK 目标；
Linux/网页工程声明细锚点任务会在构建开始前具名拒绝。
`depends_on` 只定序同锚点，跨锚点顺序由管线本身保证。
失败语义与旧锚点一致：`fail_build` 停链具名、`warn_only`
警告继续。声明形态见 `research/PUBLIC-API.md` 构建任务节，
设计与取舍见 `research/BUILD-ANCHORS-20261227.md`。
