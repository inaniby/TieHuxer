# P5 原生插件探针与设计稿

- 日期：2026-12-22。用户定做 P5 原生插件探针；探针不做全量实施，决策 P5-N 待拍。
- 前提：Lib-PluginKit 用户 2026-12-21 定**不接入、只学习架构思想**（worker 进程池/契约授权/包管理）；本稿按自研原生档设计，借思想不引依赖。
- 材料：`research/PLUGIN-KIT-MIGRATION-DESIGN.md`（PluginKit 996cf5e 核实）；`~/workspace/tiehuxer-plugin-design/` THP-1–12（已批准）；TieHuxer 源码 `src/core/plugin_*`；组织生态本地克隆（`~/workspace/projects/huxerui-org/` 44 Lib + 本地原有 17 Lib）；探针 `research/p5-native-probe/`。

## 0. 结论先行

1. **生态无现成件可用**：组织 61 Lib 中只有 Lib-PluginKit 做原生插件加载/隔离（尖仍 `996cf5e`，与 12-21 核实一致，无新版）；其余 Lib 的 "plugin" 字样均为各自领域（相机/媒体/支付等），无 worker/dlopen 插件骨干。用户已定不接入 PluginKit，故原生档自研，借其三思想：worker 进程隔离、契约授权绑批准、包 digest 治理。
2. **自研可以避开 PluginKit 的全部四项集成代价**：纯 C ABI 契约（不碰 C++ STL，宿主维持 `c++_static`）；worker 不链 HuxerUI SDK（无 WHOLE_ARCHIVE、无 `libhpk_runtime.so`）；包解包用现有自研 ZIP 导入器（不引 Lib-Archive，无许可问题）；契约指纹用现有自有指纹（THP-4 已批，不引 libclang）。代价是契约表达力弱于 C++ 接口（只有 C 函数+JSON 载荷），但与声明层/脚本档的 JSON 数据面正好同构。
3. **worker 形态推荐 exec PIE**（非 Service 进程池）：宿主已有两处先例——aster 载荷 PIE 从 nativeLibraryDir exec（D-2）、终端真 PTY 后端。worker 作 `libtiehuxer_worker.so`（PIE）随包进 jniLibs、extractNativeLibs=true，宿主 fork/exec 后经 socketpair 双向通信；一插件一 worker 进程（隔离粒度=包，优于 PluginKit 共享槽），按需拉起、空闲回收，上限并发数封顶。免 Java Service/manifest 改动、免 Binder bootstrap。
4. **最小探针主机已过**（§3）：示例原生插件 C ABI 加载/调用/崩溃隔离/重拉全 PASS，worker+插件 stripped 合计约 10.6 KB。真机 app 上下文 dlopen 位置（私有目录路径 vs fd vs /sdcard）是唯一未证硬风险，须真机探针定（§3.2）。
5. **信任模型不变**：原生插件同 UID 全权限，故障隔离不是安全沙箱（与 PluginKit 同档）；批准卡明示完全信任、与脚本档分开（沿 THP-6/PK-3 推荐）。in-process 不对第三方开放。

## 1. 生态核实（本地实证）

- Lib-PluginKit 本地尖 `996cf5e`（2026-12-14，v0.1.0），与迁移设计稿核实版本一致，无更新。能力/代价见迁移稿 §1/§4，不重复。
- 组织克隆 44 Lib（`huxerui-org/`）+ 本地原有 Lib 全扫 README：无第二个原生插件/worker 隔离实现；Lib-JSRuntime 是 JS 引擎（THP-8 已定脚本档替代 JS，不并存）；Lib-RemoteRender 只管远程 View 渲染（原生自绘页二期选项，见 P5-N6）。
- HuxerUI SDK 本身无插件加载 API（semantics.h 是语义帧，与插件无关）。

## 2. 现状：原生档骨架已在

- 清单层已支持原生档声明：`engine: "native"`、`target`（一包一 ABI）、`page_size`、`execution_modes`、`main` 默认 `plugin.so`（`plugin_manifest.h`）；契约指纹覆盖 target/modes/services/settings，inspect/install/activate 三处验。
- 扩展点表已有 `allow_native` 门控；`Capabilities()` 明示原生档未开放（文案仍写「须先过 PluginKit 五项探针」，实施时改自研口径）。
- 声明层（15 扩展点/UI 条目/when/注册表/批准卡/设置表单）与脚本沙箱（27 host_call/7 服务词表）已闭环，原生档只需补执行层，与 THP-1 三档一套治理一致。
- 包形态：`.rmx`（minSupport=3）目录/ZIP bundle、Programs 落盘、registry 批准、data 目录——原生包直接复用，不新发明 `.hpk`（避后缀冲突，PK-10 自动消解）。

## 3. 探针实证

### 3.1 主机探针（已过）

`research/p5-native-probe/`：`plugin.c`（纯 C ABI：`tiehuxer_native_query_v1` + `tiehuxer_native_call_v1(op, arg, out, cap)`）、`worker.c`（一进程一插件，stdin/stdout 行协议 LOAD/CALL/PING/QUIT）、`host_probe.py`（宿主 harness）。

- aarch64 构建：NDK 29 `aarch64-linux-android26-clang`，plugin.so stripped 4,832 B，worker PIE stripped 5,840 B（探针极简版；真实 worker 含 JSON/IPC/host-service 转发，见 §5 体积估）。
- 主机 x86_64 同源码运行 **7/7 PASS**：ping、load（id/abi 回报）、echo、add、100 次往返 0.015 ms/次（管道行协议）、插件 abort 崩溃只死 worker（rc=-6）宿主存活、新 worker 重拉再调用成功。冷 spawn+ping 1.6 ms、load 0.2 ms（主机数，真机待测）。
- 证明：C ABI 契约+进程隔离+崩溃不拖宿主的骨架成立，无 STL/SDK 耦合。

### 3.2 真机探针（待确认执行）

未证项只有一个硬问题：**targetSdk 36、TieHuxer app 上下文里，worker 进程 dlopen 插件 .so 的可行位置**——私有目录路径、`/sdcard/AsterIDE/Programs/...` 路径、`android_dlopen_ext` fd 三选一。shell/root 上下文跑通不算数（W^X/SELinux 域不同），必须在 app 上下文证。两条路：

- (a) 临时 debug 钩子进 TieHuxer debug 包（桥命令触发 worker 拉起+三位置 dlopen 逐个报 errno/dlerror），判定后撤钩子。证据最真，动产品代码一小处（debug-only）。
- (b) 独立 scratch APK（同 targetSdk 36/minSdk 26、extractNativeLibs）复刻 worker exec+dlopen。零动产品，但与真宿主仍有差（权限集/MANAGE_EXTERNAL_STORAGE 不同）。

推荐 (a)：与语义桥同法（debug-only、正式包零注入），一次判定同时证冷拉起延迟、worker 内存、崩溃隔离、dlopen 位置。bundle 已备（worker/plugin aarch64 二进制+判定脚本骨架），执行须用户确认解包/装机（包锁）。

## 4. 设计（推荐形态）

```
声明层（现有，不动）            执行层
15 扩展点/UI 条目/when  ─┬─ 脚本档：.t 沙箱（现有）
注册表/批准卡/设置表单   ├─ 组件档：ViewSpec（未做，P2）
                         └─ 原生档：自研 worker（本稿）← 工具链/语言引擎/重活
                              exec PIE + socketpair + C ABI + JSON 载荷
```

- **包**：`.rmx` minSupport=3，`engine:"native"`，包内 `plugin.so`（arm64 一包一 ABI，`target` 声明）+ 声明清单同现有字段（扩展点/UI 条目/services 申请/settings）。安装落 Programs 现路径；启用时把 `plugin.so` 拷贝到 app 私有目录（digest 校验后只读），worker 只从私有副本 dlopen（位置待 §3.2 定，fd 形态则传 fd）。
- **契约**：C ABI v1 两入口（query 回报 id/abi/契约指纹、call 按 op 分发）；载荷 JSON（与声明层同数据面），限额沿 THP-5（参数 ≤128 KiB、结果 ≤220 KiB、帧 ≤8 MiB、流块 1 MiB、deadline 默认 5 s、交互面 300 ms 超时弃权）。契约版本支持当前+上一版（THP-6），指纹不符 inspect 即拒。
- **IPC**：socketpair 长度前缀帧；宿主→插件调用与插件→宿主 host-service 回调同通道双向（借 PluginKit 契约授权思想：7 服务词表映射为回调 op，批准卡授权子集逐次校验；原生代码可绕过，授权只作 UX 与误用防护，明示）。effects 落笔纪律不变：删除确认/编辑版本校验由宿主执行，插件返回 effect 描述。
- **生命周期**：惰性拉起（首次调用）、一插件一进程、并发上限（建议 4，超限排队具名报）、空闲超时回收、崩溃报具名错误不自动重启（下次调用重拉）、禁用/卸载先杀 worker 再删私有副本、升级全量重新批准（现有治理）。
- **高频面约束**：菜单可见性走声明缓存零 IPC；动态补全原生源冷 worker 大概率超 300 ms，超时弃权+静态兜底（与沙箱同策略）；原生档定位重活（工具链执行、语言引擎、导入导出大文件），不承诺高频交互。
- **安全边界（诚实）**：同 UID、同 SELinux 域，可读写宿主私有目录与 /sdcard 授权范围、可联网——批准即完全信任，批准卡与脚本档分开文案；插件不新增宿主权限声明。签名沿现有 digest 批准模型，不新引验签格式。
- **开发形态**：桌面 NDK 编 `plugin.so`（C 或 C++ 均可，C ABI 出口；插件自带 STL 静态链，不与宿主共享 libc++——与 PluginKit 的 c++_shared 硬约束根本不同，ABI 脆弱性只剩 C ABI 版本一层）；SDK 发布 = 契约头 + 示例工程 + 打包说明，与脚本 SDK 绳包并列。宿主内不提供原生构建（无 NDK 载荷）。

## 5. 体积估算

| 分项 | raw 估算 | 依据 |
|---|---|---|
| worker PIE（JSON 帧+host-service 转发+dlopen 管理） | +80~250 KB | 探针极简版 5.8 KB；真实版含 JSON 解析（复用 core plugin_json 思路）、帧编解码、回调分发 |
| 宿主侧原生档执行层（进程管理/IPC/注册表接线） | +50~150 KB | 对照 plugin_exec 现有量级 |
| Java/manifest | 0 | exec PIE 路线无 Service |
| STL/SDK/Lib-Archive | 0 | C ABI 自研避开三项 |

合计 raw 约 +0.13~0.4 MB，APK deflate 后约 **+0.05~0.2 MB**（对照 PluginKit 路线 +0.7~2.5 MB）。无插件用户也付 worker 二进制体积（随包），不可选装——这是唯一常驻代价。

## 6. 分期（拍板后）

- 阶段 0：真机 dlopen 探针（§3.2a debug 钩子）——红灯则回决策重议（fd 形态/私有副本策略）。
- 阶段 1：worker+IPC+契约 v1+安装/启停/卸载接插件页（信任文案分开）；示例原生插件（菜单动作+设置）真机通，脚本档/内置管理器零回归。
- 阶段 2：host-service 回调七词表+effects 落笔；工具链契约（非 aster toolchain 从具名拒绝变可执行）。
- 阶段 3：SDK 发布（契约头/示例/文档 PUBLIC-API 原生章）；语言引擎原生补全源（超时弃权登记延迟）。
- 每阶段：主机 checks 不回归+新增、双包全签、包锁真机判定、偏差登记。

## 7. 决策清单 P5-N（待拍，附推荐）

- **P5-N1 路线**：自研原生档（C ABI+exec worker，借 PluginKit 思想）/ 重议接入 PluginKit。推荐自研（用户已定不接入；四项代价全避，契约表达力够用）。
- **P5-N2 worker 形态**：exec PIE 一插件一进程 / Service 进程池共享槽。推荐 exec PIE（先例在、零 Java、隔离粒度=包）。
- **P5-N3 真机探针方式**：debug 钩子进 TieHuxer debug 包 / 独立 scratch APK。推荐 debug 钩子（证据最真，判定后撤）。
- **P5-N4 契约载荷**：JSON 帧（与声明层同构）/ CBOR（PluginKit 同款，二进制紧凑但多一编解码）。推荐 JSON，重活大载荷走流块文件路径不走帧。
- **P5-N5 并发上限**：4 个 worker 封顶排队 / 不限。推荐 4（内存有界，工具链类独占由调度保证）。
- **P5-N6 原生自绘页**：一期不做（先重活契约）/ 一期引 Lib-RemoteRender。推荐一期不做（同 PK-8 推荐）。
- **P5-N7 SDK 发布时机**：阶段 3 随工具链契约 / 阶段 1 先发最小 SDK。推荐阶段 1 先发最小（示例插件即验收物，作者面早暴露问题）。
- **P5-N8 排期**：探针真机轮立即（确认后包锁）/ 排组件档之后。推荐真机探针先行（dlopen 是唯一硬风险，先定生死再排实施）。

## 8. 真机探针结论（2026-12-22 晚，P5-N1~8 全按推荐，用户拍板）

debug 钩子（语义桥文件通道 `native.probe`，debug-only）+ worker PIE 作
`libtiehuxer_worker.so` 暂入 jniLibs，探针包 debug-2f68e506
（30,302,712 B，SHA256 `51e9a817…2bf`），包锁整轮判定两轮
（首轮 7/8，唯一 FAIL 为判定脚本读错字段名 spawnMs；修后 b 轮
**8/8 PASS**，bundle vd-p5-native-1222b）。targetSdk 36 app 上下文实证：

- **exec**：nativeLibraryDir 可 exec（fork→PONG 31.3 ms 首拉）；
  私有目录副本与 /sdcard 副本均 EACCES（13，W^X）。worker 必须随包
  jniLibs 进 nativeLibraryDir，设计 §4 形态成立且为唯一路。
- **dlopen 生**：私有目录路径（`files/p5probe/plugin.so`）与私有文件
  fd（android_dlopen_ext USE_LIBRARY_FD）均可加载+调用
  （echo/add 正确）；/sdcard 路径与 /sdcard fd 均被 linker namespace
  拒（"not accessible for the namespace (default)"）。实施策略：
  安装/启用时把 plugin.so 拷贝到 app 私有目录（digest 校验后只读），
  worker 按私有路径 dlopen（fd 形态可作备选，无需传 fd）。
- **冷拉起**：fork→PONG 5 样本 26.3/28.9/32.9/31.0/27.6 ms，
  中位 28.9 ms（首轮中位 27.5 ms）。动态补全 300 ms 预算内冷拉起
  本身不构成障碍，插件自身初始化另计。
- **worker 内存**：空载 RSS 2,860 kB，加载示例插件后 3,232 kB
  （HWM 同）。4 worker 并发上限内存代价约 13 MB 量级（真实插件另计）。
- **崩溃隔离**：插件 abort → worker SIGABRT（signal=6），宿主存活
  （桥 ping 正常），重拉 worker 再调用成功（30.7 ms）。

判定后钩子与 build-apk.sh 探针门已撤，app.cpp/build-apk.sh 回到
探针前逐字节一致；干净双包重建核零注入（见汇报）。下一步按 §6
阶段 1 实施：worker+IPC+契约 v1+安装/启停/卸载接插件页+最小 SDK，
私有副本 dlopen 路线已定，无需 fd 传参复杂度。
