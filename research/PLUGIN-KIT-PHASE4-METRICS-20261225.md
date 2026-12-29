# PluginKit 迁移四期收尾之三：体积登记与延迟登记（2026-12-25）

只读分析：解 APK 条目表 + `readelf`/`nm -D` 拆 `.so`，未改 src、未真机、未提交。
对照包均在 `TieHuxer/dist/`，同日构建、编译器载荷近乎逐字节相同
（条目级 diff 只有 HUI 绳包 `主题.t` +31 B 压缩量等 11 个条目变化），
体积差可归因于 PluginKit 迁移本身，不掺载荷漂移。

## 1. 体积总账

| 阶段 | debug 包 | 大小 B | Δ | noribbon（Release）包 | 大小 B | Δ |
|---|---|---:|---:|---|---:|---:|
| 迁移前 | TieHuxer-debug-62e6daf9 | 31,096,547 | — | TieHuxer-noribbon-f95acad0 | 27,627,235 | — |
| 一期管线骨干 | TieHuxer-debug-6ff3e1a4 | 33,873,937 | +2,777,390 | TieHuxer-noribbon-e4ef9c69 | 30,543,889 | +2,916,654 |
| 二期桥与业务面 | pluginkit2-debug-82852b99 | 34,410,523 | +536,586 | pluginkit2-noribbon-d76ebb7c | 30,765,083 | +221,194 |
| 三期类型化契约 | pluginkit3-debug-52ff91c7 | 34,553,883 | +143,360 | pluginkit3-noribbon-c384dd64 | 30,867,483 | +102,400 |
| **迁移净增** | | | **+3,457,336（+11.12%，3.30 MiB）** | | | **+3,240,248（+11.73%，3.09 MiB）** |

- 增量几乎全在一期（骨干 .so 入包）；二期桥 .so + 宿主业务面接线
  debug +0.51 MiB / noribbon +0.21 MiB；三期类型化契约只 +0.10~0.14 MiB。
- 解压后总大小（安装占用量级）：debug 71,855,183 → 88,026,142 B
  （+16,170,959）；noribbon 51,496,895 → 62,293,542 B（+10,796,647）。
  APK 压缩差远小于解压差，因为新增 .so 压缩率好（见下），但
  extractNativeLibs 下磁盘与映射占用按解压量算。
- 条目数 306 → 309：新增 4 个 .so、删除旧 `libtiehuxer_worker.so`，
  其余条目不变（dex +3,438 B 压缩量 = Java bootstrap + manifest
  4 个 worker Service，AndroidManifest.xml +180 B）。

## 2. .so 构成拆解（迁移前 → 三期，压缩量/原始量，B）

### noribbon（Release，用户面口径）

| .so | 迁移前 压缩/原始 | 三期 压缩/原始 | Δ压缩 |
|---|---|---|---:|
| libtiehuxer.so（宿主） | 6,678,105 / 16,059,808 | 6,558,596 / 17,052,592 | −119,509 |
| libaster.so（编译器载荷） | 5,439,840 / 12,967,856 | 同左（逐字节未变） | 0 |
| libhpk_runtime.so | — | 2,746,275 / 7,868,632 | +2,746,275 |
| libc++_shared.so | —（原 c++_static 静态链） | 454,402 / 1,373,744 | +454,402 |
| libtiehuxer_pluginkit_bridge.so | — | 102,199 / 429,208 | +102,199 |
| libhpk_android.so | — | 57,732 / 134,888 | +57,732 |
| libtiehuxer_worker.so（自研，退役） | 5,790 / 12,576 | — | −5,790 |
| **lib/ 合计** | **12,123,735 / 29,040,240** | **15,359,044 / 39,826,920** | **+3,235,309** |

### debug

| .so | 迁移前 压缩/原始 | 三期 压缩/原始 | Δ压缩 |
|---|---|---|---:|
| libtiehuxer.so | 10,144,696 / 36,418,096 | 9,980,277 / 41,357,408 | −164,419 |
| libaster.so | 5,439,840 / 12,967,856 | 同左 | 0 |
| libhpk_runtime.so | — | 2,754,962 / 7,909,448 | +2,754,962 |
| libc++_shared.so | — | 454,402 / 1,373,744 | +454,402 |
| libtiehuxer_pluginkit_bridge.so | — | 285,875 / 1,480,192 | +285,875 |
| libhpk_android.so | — | 129,452 / 470,872 | +129,452 |
| libtiehuxer_worker.so | 5,790 / 12,576 | — | −5,790 |
| **lib/ 合计** | **15,590,326 / 49,398,528** | **19,044,808 / 65,559,520** | **+3,454,482** |

读法：

- **净增 ≈ libhpk_runtime（+2.75 MB 压缩）+ libc++_shared（+0.45 MB）**，
  两项占 noribbon 净增的 98.8%。桥与 android 桥合计只有 +0.16 MB。
- 宿主 libtiehuxer.so 压缩量反而**变小**（noribbon −119,509 /
  debug −164,419）：HuxerUI 框架代码与 STL 从宿主静态链挪到
  runtime/shared 后宿主 `.text` 缩小（noribbon 11,872,260 →
  11,376,288，−495,972；debug 24,259,504 → 23,191,576，−1,067,928），
  `.rodata`/`.eh_frame` 同步缩小。但宿主原始量变大
  （noribbon +992,784 / debug +4,939,312），原因是符号全导出（§3），
  压缩后被 .text 缩小盖过——**APK 体积没因此涨，安装/映射体积涨了**。
- libhpk_runtime debug 与 noribbon 几乎同体积（原始量差仅 40,816 B，
  `.text` 4,429,088 vs 4,426,680）：runtime 由 SDK 静态档
  WHOLE_ARCHIVE 吞入，基本不随宿主配置优化。`.text` 4.43 MB、
  导出符号 8,030 个（`nm -D --defined-only`），含整套无窗口
  HuxerUI Runtime——worker 进程需要它，但宿主进程也 NEEDED 它。
- libc++_shared 是 STL 切 shared 的固定税：宿主、runtime、桥、
  插件四方共用一份，换来插件 .so 不再各自带 STL；单看宿主包是纯增。
- 桥 .so 随包常驻 nativeLibraryDir（无旧插件时也占
  noribbon 102,199 B 压缩量），是旧包零动作兼容的固定成本。

## 3. 宿主符号全导出（集成层问题，已记 HUXERUI-ISSUES）

迁移前宿主链接带 SDK 的 version script
（`HuxerUIAndroid.exports`：只导出 `Java_*`/`JNI_On*`，其余 local），
`nm -D --defined-only` 仅 67 个导出符号。PluginKit 构建
（build-android-pluginkit* 的 link.txt）中 version script 消失，
宿主全部符号导出：

| 口径 | 迁移前 | 三期 |
|---|---:|---:|
| libtiehuxer.so 导出符号（noribbon） | 67 | 11,067（huxerui 3,104 + std 1,028 + tiehuxer 870 + sweetline 323 + nlohmann 122 + typeinfo/vtable 等） |
| `.dynstr`（noribbon / debug） | 7,482 / 8,217 B | 1,091,575 / 4,584,996 B |
| `.dynsym`+`.gnu.hash`（noribbon） | 10,172 B | 372,540 B |
| `.plt`+`.got.plt`+`.rela.plt`（noribbon） | 16,040 B | 333,176 B |

插件 .so 只链接 libhpk_runtime + libc++_shared（桥 .so 的 NEEDED
可证），不链接宿主库，宿主全导出对插件无用，纯属
`hpk_use_worker` 重定向 HuxerUI 链接时把 SDK 的 version script
弄丢。代价：原始量 +1.76 MB（noribbon 上述四节合计增量）、
符号 interposition 面扩大、宿主内部符号名进包（逆向面）。
宿主侧可自加 version script 绕开，但根因在集成层，已登记
HUXERUI-ISSUES 请作者确认；本轮只读未修。修后预计 noribbon
原始量回落约 1.7 MB、APK 压缩量回落量级待实测（dynstr 压缩率
高，不预估数字）。

## 4. 延迟登记（只记已有真机实测，无实测标待测）

| 项 | 数值 | 出处与口径 |
|---|---|---|
| 探针期冷首呼（最小宿主） | 进程内中位 40.88 ms；worker 中位 141.41 ms | 2026-12-24 探针期真机判定，PluginKitProbe-debug-534d87b7 包锁判定（记忆 2026-12-24 日记）。**最小宿主、非 TieHuxer 本体**，只作量级参照 |
| 二期补全热 worker | 4–8 ms | 2026-12-24 二期真机判定第 5 项，probe `native_completion elapsed_ms`（判定脚本 TieHuxer/tools/vd-pluginkit2-1224.py item5；数值见二期判定汇报，仓库内无落盘日志） |
| 旧自研 worker 补全（对照，非 PluginKit） | 28.9 ms | research/PUBLIC-API.md §补全：v7 自研 worker 时期实测。口径（冷/热）原文未明，只作历史对照 |
| 补全冷 worker（TieHuxer 本体） | **待真机测** | 设计预期 300 ms deadline 大概率超时弃权 + 静态兜底（PLUGIN-KIT-MIGRATION-DESIGN-20261224.md）；二期判定记录了冷/热两次结果但冷值未落盘到仓库，本轮不编数 |
| TieHuxer 冷启（迁移前 vs 三期） | **待真机测** | 设计上 PluginManager 延后构造、不进冷启路径，但无实测。P0 时期虚拟屏冷启 213 ms 是 2.5 MB 骨架包，与现包不可比，不登记为基线 |
| 一期首呼/首同步（TieHuxer 本体） | **待真机测** | 仓库 research/、tools/、dist 日志与记忆中均无落盘数值；只有上行探针期最小宿主中位数 |
| 菜单/工具链热调用延迟、worker PSS | **待真机测** | 设计稿估算 worker 数十 MB PSS 量级，未测，不作登记数 |

待真机测清单（建议一轮包锁判定内做完，noribbon 三期包 vs
迁移前 noribbon-f95acad0 同机对照）：冷启首帧（force-stop 后
am start -W + 语义 dump 首屏）、补全冷/热各 5 次 elapsed_ms
中位、菜单动作冷/热、worker 进程 PSS（dumpsys meminfo）。
本轮按任务约束未真机。

## 5. 问题归属判定（逐项）

| 项 | 归属 | 依据 |
|---|---|---|
| Lib-Archive 无 LICENSE、自写 ZIP 垫片绕开 | **框架/生态问题**，已记 HUXERUI-ISSUES | 本地 Lib-Archive 仓无 LICENSE 文件（README 只列第三方 zlib/zstd 许可）；Lib-PluginKit 本身 MIT 却依赖它，下游不链接就得自写垫片（TieHuxer/tools/pluginkit-archive-shim，主机 61/61 checks） |
| 垫片 ExtractEntries 只认精确条目、不提取目录子树 | **自家 bug，已修，不记 issues** | 上游 Lib-Archive 头文件明文规定「Directory paths recursively include descendants, even without an explicit directory entry」；垫片初版没按此实现，一期判定暴露后已修（archive_zip.cpp 子树匹配 + 测试覆盖）。残差：垫片头文件 ExtractEntries 注释仍未写子树语义（只有 .cpp 注释写了），属自家文档欠账 |
| cpp_abi 绑定（SDK 档哈希+NDK+ABI+debug/release+STL） | **框架设计税**，已记 HUXERUI-ISSUES 待作者确认 | debug 与 noribbon 宿主 cpp_abi 不同，同一 .hpk 不能双装；对外 SDK 只能从 release 宿主发布（publish-pluginkit-sdk.sh 拒绝 debug 身份）；宿主换 SDK/NDK 第三方 C++ 插件须重编。旧包靠宿主自动重转换兜底，新包无此兜底 |
| 共享槽连带（4 槽多包共享进程、一包崩溃连带同槽） | **框架设计语义**，已记 HUXERUI-ISSUES 待作者确认 | 批准卡已明示、WorkerExited 后下次调用重拉；但无单包独占槽/槽位分配控制面。三期判定同槽连带未真构造，不得称已判定（记忆 2026-12-25） |
| 宿主符号全导出（version script 丢失） | **集成层问题**，已记 HUXERUI-ISSUES | §3 证据链：迁移前 link.txt 有 version-script，PluginKit 构建无；插件不链接宿主库，全导出无用途 |
| libhpk_runtime 体积（WHOLE_ARCHIVE、debug/release 同体积） | **集成观察**，已记 HUXERUI-ISSUES | §2：+2.75 MB 压缩量为净增主项；runtime 不随配置缩小，请作者确认可否拆分宿主侧/worker 侧或 gc-sections |
| 一期导入卡 show_import 无入口置 true | 自家 bug，已修，不记 | 记忆 2026-12-24 一期条 |
