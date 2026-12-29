# 基本库载荷位置（Linux / 网页）与编译器侧契约

2026-12-17 任务线2。用户定：Linux 基本库由「Aster 彻底改适配 .t」
边聊开分支自己实现，**不用结绳自带的**（原版多 C++ 文件、Aster
不支持）。宿主侧只备接法，不等编译器侧交付、不阻塞其他线。

## 查清的原版实物（仅记录，不进包）

原版 APK `~/workspace/user/files/host_develop_5_ushs.apk` 内：

| 库 | 原版路径 | .tlb 大小 | .tlb sha256 |
|---|---|---:|---|
| Linux基本库 | `assets/tiecode-toolchain/linux/Linux基本库.tlb` | 5,285 B | `63ae7c4c546509d93a19ff3a752b9ede5292ee0c513ce559aef6eaafaed4eb63` |
| 网页基本库 | `assets/tiecode-toolchain/webpage/网页基本库.tlb` | 3,118 B | `e3db26786c7cdb064a0fe4a3164e072440ff5f6148c588ab444c4806a45f8b35` |
| 安卓基本库 | `assets/tiecode-toolchain/android/安卓基本库.tlb` | 7,151,279 B | —（载荷用 Aster 树适配版 stdlib-t 79 文件） |

`.tlb` 即 zip（绳包）。Linux基本库解包：`lib.json`（版本
`1.0.0-alpha9`）+ `源代码/` 5 个 `.t` 共 10,652 B +
`cpp/tie_base.{h,cpp}`；另有 `linux-arm-gxx.zip`（27,352,550 B，
结绳 .t→C++→g++ 工具链），不进包。

原版形态 Aster 用不了（2026-12-17 主机逐文件实测，aster
build-t/diagnose-t）：C++ 嵌入代码（`code std::cout << #内容`）、
`@指代类`/`@外部源文件`/`@引入头文件`、`方法 输出(内容 为 变体型)`
的 `为` 参数形、`#<类型>` 引用——5 文件分别报 `# 后须跟引用名` /
`期望)，遇到“为”` / `语句后缺少 ;`。且 Aster 树无 Linux 基本库、
`build-t` 无「启动类.启动方法」入口约定（合成空 main）、无原生
`控制台` 写 stdout 路径。模板单独编译报 `控制台` 未解析（TD-F-301）
后链接失败。

## 宿主接法（已备，等编译器分支）

- 载荷位置：`assets/compiler/stdlib-t-linux/`、
  `assets/compiler/stdlib-t-webpage/`（与安卓 `stdlib-t/` 并存；
  首次运行随 `assets/compiler/` 递归解压，VERSION 含两库内容哈希，
  内容变化自动重解压）。
- 打包：`tools/package-payload.sh` 优先取 Aster 树
  `stdlib-t-linux/` / `stdlib-t-webpage/`（编译器分支适配库落点）；
  树里还没有时只建空目录占位，**不塞原版文件**。
- 选库：`core::BasicLibraryDir` 按工程类型选目录（安卓
  `stdlib-t`、Linux `stdlib-t-linux`、网页 `stdlib-t-webpage`）；
  文件清单排序与安卓一致：基本库 `.t` 排序在前、项目文件次之、
  入口最后，喂 `aster build-t`。
- 门控：Linux/网页库目录带 `ASTER-READY` 标记文件才喂 aster；
  无标记时构建 fail-closed 并具名报「等编译器侧」，不冒充修复。
  编译器分支交付适配库时在库根放 `ASTER-READY`（内容任意，
  建议写库版本），宿主零改动自动接通。

## 编译器分支需交付（宿主视角清单）

1. Aster 树 `stdlib-t-linux/`：适配版 Linux 基本库（至少
   `控制台.输出/输出行/读入`、基本类型、工具类），根目录
   `ASTER-READY`。
2. `build-t` 入口约定：`启动类.启动方法` 为程序入口。
3. 原生 `控制台` 写 stdout 路径（模板
   `控制台.输出("你好，结绳！")` 出 ELF 且终端可见输出）。
4. 网页同理（`stdlib-t-webpage/` + 网页后端）后置，宿主选库与
   门控已备。

## Linux 已交付并接入（2026-12-17 任务线2续）

编译器侧分支 `stdlib-t-linux` 尖 `73ba161`（未推送，worktree
`~/workspace/worktrees/stdlib-t-linux`；该分支 = aster-t
`d82ee17` + 一个 Linux 提交，安卓载荷数据逐文件不变）。
交付：`stdlib-t-linux/控制台.t`（`控制台.输出/输出行/输出错误/
输出错误行`，经内建 `Linux写文本(fd, 文本)` 走原生 write）、
`build-t --linux`（自动带入 `控制台.t` + 入口约定
`启动类.启动方法`，实例/`@静态` 均可，`整数` 返回作退出码）、
`examples/t-linux/main.t`、`tools/check-t-linux.sh`。
分支库根**无** `ASTER-READY`。

宿主接入（本轮）：

- `tools/package-payload.sh`：`ASTER_SRC` 未设时默认取上述
  worktree（分支合入主树后删此默认）；暂存 `stdlib-t-linux/`
  后若无标记则生成 `ASTER-READY`（标记内注明分支尖与
  「宿主打包生成」）；库目录存在但缺 `控制台.t` 时拒绝暂存
  （fail-closed，不开门）。对象缓存加 `源树@尖` 戳，切源树
  自动清缓存，防链到另一棵树的旧对象。VERSION 随尖/库哈希
  变化，首次运行自动重解压。
- 构建：Linux 工程走 `aster build-t --linux <文件...> -o <elf>`，
  文件清单既有约定不变（基本库 `.t` 排序在前、项目文件次之、
  入口 `初始代码.t` 最后）。宿主已显式列出
  `stdlib-t-linux/控制台.t`，aster 见清单已有该文件便不再
  按 cwd/编译器目录向上查找、不重复带入——载荷布局
  （libaster.so 在 nativeLibraryDir、库在 `<data>/compiler/`）
  因此不依赖查找路径。
- 门控不变：无 `ASTER-READY`（旧载荷）仍具名 fail-closed；
  网页仍占位、无后端，具名 fail-closed。
- 主机验证（本轮）：载荷同款 aster（arm64 PIE）+ 载荷库
  编 Linux 模板（宿主 `tieapp_linux` 入口原文）出 ELF，
  qemu-aarch64 输出「你好，结绳！」退出码 0。真机（宿主内
  编译 + 终端运行 ELF）等收口统一双包时验，本轮未碰真机。
- 实测数字（2026-12-17 本轮）：载荷 VERSION
  `aster=73ba161+libaster=142d92080252c3f1+tlb=540897834b2870fc`；
  libaster.so 8,680,184 → 8,699,688 B（+19,504），
  stdlib-t-linux 161 → 2,374 B（+2,213，含生成的 ASTER-READY
  211 B），载荷合计约 +21,717 B。主机同款 aster 编模板
  7 ms、ELF 17,112 B、qemu-aarch64 22 ms 输出
  「你好，结绳！」退出码 0；`check-t-linux.sh` 三项全过。
  主机测试 437 → 440 checks 全过。

## 五线统一出包（2026-12-17 21:30 CST）

- 载荷源：编译器 worktree `~/workspace/worktrees/stdlib-t-linux`
  尖 `d83e19e`（PT_TLS p_align 64），`package-payload.sh`
  以 `ASTER_SRC` 显式指向该树、`FORCE=1` 重链 libaster.so；
  包内 VERSION `aster=d83e19e+libaster=5ab50ceef3c091fe+tlb=8be13105427c8ccb`，
  libaster.so 8,710,840 B，stdlib-t 79 文件、stdlib-t-linux
  1 文件（控制台.t）+ 生成的 ASTER-READY，网页仍占位 fail-closed。
- 构建日志：`TieHuxer/dist/unified-20261217/`（payload.log、
  build-debug.log、build-noribbon.log、apksigner.log）。
- 双包（SDK 0.8.0 构建目录，v1+v2+v3 全签，
  `apksigner verify --min-sdk-version 21` 通过）：
  debug 24,098,691 B sha256
  `be5a1f00b262ce1b570667da3989daf51a25de5e4dda92967ff255e229a2f61f`；
  noribbon 22,112,131 B sha256
  `a1fdba6831eecae5412830107cc9aa6b82028c6d8e311b7b0bf40cf09f693048`。
- 主机 `tools/run-tests.sh`：463 checks（152+203+28+51+29），
  0 failures。
