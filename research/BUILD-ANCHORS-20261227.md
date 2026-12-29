# 构建任务细锚点（残差计划第 6 项，2026-12-27）

主机收口，真机判定待另行报批。TieHuxer 改动未提交未推送
（无 git 仓，共享工作树文件改动）；aster 侧独立分支
`build-anchors-20261227` 已提交 `506715d`（基于 main
`c12bd82`，载荷现装 `59bf96a` 之后 main 已推进 5 提交），
未合 main、未推送。

## 审计结论（旧两锚点 + aster 管线真实阶段）

- 旧形态：`before_compile`/`after_package` 两宿主边界，aster
  一次调用不可打断（PUBLIC-API §3.4 明写细锚点等编译器阶段
  钩子二期）。任务图计划/depends_on/批准指纹/outputs 守卫/
  inputs 哈希跳过均已成立，本项只扩锚点词表与分发。
- aster `build-t-apk` 管线真实阶段（timing mark 实证）：
  parse-t → lower-t → binding-consume → archive/extra-java →
  manifest-resources → reach/degrade/derive/d8 → bootstrap →
  codegen → joint-link（原生链接，条件迭代）→ dex-prune →
  dex-emit → package+sign。选锚点原则：阶段产物定版、任务
  失败能省后续工、上下文可读数真实，不造假阶段。
- `build-t`（Linux/Web）管线无对应阶段（merge→lower→emit），
  细锚点不硬套。

## 锚点词表（管线顺序六锚点）

| 锚点 | 触发时机 | 阶段上下文（只读） | 任务可写 |
|---|---|---|---|
| `before_compile` | aster 调用前（旧） | — | outputs；写源码/生成文件被本次编译读到 |
| `after_lower` | 解析+降低+绑定消费后 | 源文件/类/函数计数、包名、载体 | outputs（报告/门禁；改源码不重读） |
| `after_resources` | 清单声明与应用资源编译后 | 资源/权限/组件计数 | outputs（报告/门禁） |
| `after_dex` | 最终 DEX 发射后 | DEX 文件数/字节数/类数 | outputs（体积门禁，失败不打包） |
| `before_package` | DEX+.so+资源定版、打包签名前 | DEX 字节、.so 字节+sha256、资源数 | outputs；`build/stage-assets/` 下文件进 APK `assets/` |
| `after_package` | 产物生成后、安装前（旧） | — | outputs |

取舍：不设 `after_native_link`——joint-link 条件迭代且
dex-prune 在其后，.so 定版值在 `before_package` 上下文里
已是最终值，单设锚点只多一次暂停无新信息。不设
`before_sign` 改包面——签名完整性不开放插件改写，注入走
`before_package` assets 正道。

## 协议与失败语义

- aster `--stage-hooks <anchor,...>`：只声明的锚点暂停；
  stderr 事件行 `aster stage-hook: {"anchor":...,"context":{...}}`
  后阻塞读 stdin 一行 ack：`continue` /
  `continue {"assets_dir":"<abs>"}`（仅 before_package）/
  `fail <msg>`。EOF/畸形 ack/未知锚点/`--patch-so-only` 配
  after_dex·before_package 全部具名中止，不静默继续。
  无 `--stage-hooks` 管线逐字节不变（套件断言 hooks
  continue 包与无 hooks 包 sha 相同）。
- 宿主：计划按锚点分表（depends_on 仍只定序同锚点，跨
  锚点顺序由管线保证，跨锚点 depends_on 具名拒绝不变）；
  细锚点任务在 Linux/网页目标构建开始前具名拒绝；编译
  worker 线程停在阶段行等 ack，阶段泵任务在应用任务域
  串行跑该锚点任务后回决策；`fail_build` ack fail，aster
  具名中止不产包，`warn_only` 警告继续 ack continue；
  取消构建 ack fail 并杀 aster（既有取消路）。
- 细锚点任务不走 inputs 哈希跳过：阶段上下文逐构建为真，
  且 `before_package` staging（`build/stage-assets/`）每
  构建前宿主清空，跳过会丢注入。旧两锚点跳过语义不变。
- assets 注入上限 256 文件/16 MiB，路径拒绝 `..`/反斜杠，
  与已打包条目同名具名拒绝；注入条目进包缓存键
  （extraEntries 哈希），不串包。
- 作者面：params 新增 `stage{}`；.t `构建任务参数` 新增
  `源文件数量/类数量/函数数量/资源数量/权限数量/
  Dex文件数量/Dex字节数/原生库字节数`（对应锚点才有值，
  其余 0；SDK 接口源与 aster 垫片同步）。旧插件零动作：
  旧两锚点声明/params 不变，新字段缺省 0。

## 实现落点

- aster（分支 `build-anchors-20261227`）：`src/aster.cpp`
  StageHooks 助手 + 四触发点 + assets 收集校验 + 构建任务
  参数阶段字段；新套件 `tools/check-t-stage-hooks.sh`
  （顺序/上下文/逐字节不变/assets 注入+verify/fail·EOF
  中止/未知锚点与 patch-so-only 拒绝）。
- 宿主：`plugin_manifest` 锚点词表+校验、`plugin_build_task`
  细锚点不跳过+staging 常量、`compiler` 阶段行解析/stdin
  ack 通道/`--stage-hooks` argv/桩载荷具名拒绝、`app`
  按锚点计划+阶段泵+staging 清理、SDK 接口源阶段字段。
- 示例插件 `examples/plugins/build-anchors/`
  （example.build-anchors：after_dex DEX 体积门禁+报告、
  before_package 注入 assets/build-info.txt，设置
  dex_budget_bytes）。
- PUBLIC-API §3.4 与扩展点表同步六锚点。

## 数字

- 宿主全量 `run-tests.sh` rc=0：2,769 checks, 0 failures
  （上项 2,743；core 380、plugin 434 含本项新增）。
- aster `tools/check-t-stage-hooks.sh` ALL PASS（7 项：
  usage、无 hooks 基线、四锚点顺序+上下文+APK 逐字节不变、
  assets 注入+verify、fail 中止无包、EOF 中止、未知锚点/
  patch-so-only 拒绝）。示例插件源码用新 aster
  `build-t --so --native-plugin` 编译成立（plugin.so
  61,904 B）。
- 双包（REUSE_PAYLOAD，载荷 aster=59bf96a 不含阶段钩子）：
  debug `TieHuxer-anchor1227-debug-465836be.apk`
  34,533,403 B，SHA256 `143389e3…a0ee7`；noribbon
  `TieHuxer-anchor1227-noribbon-7eb306ce.apk`
  31,027,227 B，SHA256 `2d71ff98…321e`。签名 v2/v3 true、
  v1 false（minSdk 26 既有口径），包名 com.inanib.aster。
  构建注：llvm-18 无 clang 二进制，HPK_LLVM_ROOT 须指 NDK
  llvm（build-apk 回退判定只看 libclang.so 存在，本轮手动
  指定，未改脚本）。

## 建议真机判定面（待报批）

前置：同步含 `506715d` 的 aster 载荷（合 main 与否待定；
或判定包临时换载荷并明示）。判定面：示例插件两任务
（after_dex 报告落盘+预算内继续、before_package
assets/build-info.txt 进包可读）、调小 dex_budget_bytes
超预算停链不产包具名错误、Linux 工程挂细锚点任务具名
拒绝、旧 before_compile/after_package 任务不回归、
取消构建中途停在锚点不挂死。

## 边界登记

- 细锚点仅 APK 双载体；Linux/网页具名拒绝（非静默跳过）。
- after_lower/after_resources 改源码/资源不被本次构建重读
  （生成类任务仍用 before_compile）。
- 阶段暂停期间 aster 其他线程 stderr 写满管道会阻塞至
  ack（timing 行量级，任务 deadline 10 分钟同旧锚点）。
- 载荷 aster 仍 `59bf96a`（无 --stage-hooks）：细锚点任务
  在现装载荷上构建会由 aster 以未知参数具名失败——真机
  判定须先同步含本分支的载荷（合 main 与否待用户/编译器
  线定），不得称现装包已可跑细锚点。

## 真机判定收口（2026-12-28，anchor1228）

判定包 TieHuxer-anchor1228-debug-74fd16dd.apk（sha256
ef17bc3a…b767b，载荷 aster=506715d），判定束 anchor1228.tgz
（722ef2bb…d63c3c）文件存储中转、手机侧下载核 SHA 一致、
束内 SHA256SUMS 全 OK；包锁排队、台账三方一致
（2bc15323…f719）后装机登记，虚拟屏判定，判后恢复 C4
主屏包并登记三方核对 OK，adbd 恢复 -1，主屏未抢，
判定工程/插件清理干净（Projects 只剩用户/他线项目，
插件基线 我的插件/TNativeHostPlugin/UI库绘制设计器 不变）。

六项全 PASS：
- after_dex 报告落盘+预算内继续：dex-report.txt
  「工程：AnchorApp1228 DEX文件：1 DEX字节：22300 类：14」
- before_package assets 进包：APK 内 assets/build-info.txt
  含包名/DEX字节/原生库字节
- 超预算停链具名不产包：DEX 超预算：22300 > 1，
  stage hook after_dex refused by host，构建失败无新 APK、
  报告重写（预算经清单 default=1 判定，见下残差）
- Linux 细锚点具名拒绝：构建具名拒绝标签成立
- 旧 before_compile/after_package 不回归：两文件均落盘
- 取消停锚点不挂死：慢锚点暂停期点取消构建，
  slow-done.txt 未产、宿主存活

过程如实与残差登记：
- 构建产物安装确认 Intent 在虚拟屏 launchDisplayId=597
  触发 SecurityException，宿主进程崩溃（InstallResultReceiver
  startOnDisplay 未捕获）；每次安卓构建后宿主死、靠 vd 重拉
  继续判定。细锚点本身不受影响，但这是真 bug 待修：
  安装确认在非主屏/无权限时应具名降级不崩宿主。
- 整数设置 UI 是步进器且步长 1、数值不可文本编辑，
  dex_budget_bytes 从 1048576 调到 <22300 经 UI 不可达；
  且设置保存提示「重新启用后生效」。预算腿改清单
  default=1（卸载后重装）判定门禁本身；整数设置大范围
  可达性登记残差。
- 同 id 插件覆盖重装（调试运行）不生效/无具名错误标签，
  须先卸载再装；登记残差。
- VM 运行时重启一次杀判定锁持有进程，锁短暂丢失，
  手机侧判定未中断，清理段重新拿锁；期间无他线判定记录。
- 日志 dist/anchor1228-judge.log，判定脚本
  tools/vd-anchor1228-judge.py / vd-anchor1228-budget3.py，
  改动未提交未推送。
