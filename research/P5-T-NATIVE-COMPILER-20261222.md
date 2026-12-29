# P5 .t 写原生插件 — 编译器侧实施报告（2026-12-22）

## 结论

接口按已定形落地，主机 qemu-aarch64 + readelf 外部工具实证通过。
**未做真机判定**（宿主线打包 .rmx 后在真机验）；全量 CI 未跑（用户定先不跑）。

- 分支：`t-native-plugin-20261222`，尖 commit `96e470a`
  （`feat(t): .t native plugin contract template + @导出 exports for build-t --so`），
  基 `main=28d0c73`。未合 main、未推送、未动其他 worktree。
- worktree：`~/workspace/worktrees/t-native-plugin-20261222`
- 主机 aster 二进制（供宿主线打包示例 .rmx）：
  `/home/hatch/workspace/worktrees/t-native-plugin-20261222/build-linux/aster`
  （CMake 空 build type + `-O1`，`TMPDIR` 指向 worktree 内 `tmp-build/`；
  与尖 commit 源码一致，commit 后源码未再改）
- 示例：`examples/t-native-plugin/main.t`（id `example.t-native-hello`）+
  `examples/t-native-plugin/rope/JSON.t`（纯 .t JSON 绳包）+ `README.md`
- 示例 plugin.so 体积：**50,528 B**（`--strip`，双 rope：JSON + Linux 基本库十文件；
  0 DT_NEEDED，dynsym 恰契约三符号）

## 接口实现清单

### 1. CLI

```
aster build-t --so [--soname <name>] [--gc-keep <sym>]... [--strip]
              [--native-plugin <id>] [--rope <dir>]... <file.t>... -o <out.so>
```

- `--soname/--gc-keep/--strip` 透传自写链接器已有能力；`--gc-keep` 可重复、
  逗号分隔亦可；`--soname=/--gc-keep=/--native-plugin=/--rope=` 等号形亦认。
- `--rope <dir>`：目录内 `.t` **递归**收集、按路径排序、排在入口文件之前带入
  （库在前，与 `--linux/--web` 同序）；与显式列出的同一文件按绝对规范化路径去重；
  目录不存在/不是目录/无 `.t` 一律 fail-closed 具名报错（含建议）。
  这是新增显式绳包机制，**未复用** `--linux` 的绳包发现（那套是按入口目录向上找
  `绳包/Linux基本库/源代码/` 或编译器树 `stdlib-t-linux/` 并自动前置十文件）；
  差异：`--rope` 由调用方显式给目录、可多个、任意内容，不做向上搜索。
- 上述五旗只对 `--so` 有效，非 `--so` 使用具名报错（`--rope` 亦然，按已定 CLI 形）。
- `--native-plugin <id>` 的 id 字符集限字母/数字/`.`/`-`/`_`，不符具名报错。
- 无 `@导出` 且无 `--gc-keep` 的普通 `--so` 保持历史整面链接行为；
  与旧二进制 `28d0c73` 同输入同输出路径逐字节一致（实证：
  `examples/t-async/main.t` 两边 sha256 同为 `0f2ab17a…`）。
- SONAME 缺省仍是历史行为（输出路径字符串），`--native-plugin` 不自动改
  `plugin.so`；宿主线打包请显式 `--soname plugin.so`（示例/套件即如此）。

### 2. `@导出("name")`

- 加在 `@静态` 方法上，符号原样导出为 C 名（驱动在 lowering 后把
  `__aster_cn_method_<hex>_<hex>` 定义与全部引用改名，改名前核定义存在、
  目标名无冲突，缺失具名报错拒绝出缺符号包）。
- 存在任一 `@导出`（含契约模板合成的三个）时，`.dynsym` 只含导出集
  （链接器既有 export-restriction），其余符号不进 dynsym；
  gc-sections 以导出符号 + `--gc-keep` 为根（`__aster_init` 仍为链接器根）。
- 版本符号：导出带 `@@aster` 版本（链接器既有形），qemu glibc `dlsym`
  无版本查找实证可达（契约三符号 + 通用 `aster_add/aster_answer` 均已调通）。
- 签名校验（具名报错 + 建议）：参数限 `指针/整数/长整数`，
  返回限 `整数/长整数/指针/空`；实现另认别名 `整型/int/长整型/long/void`
  （超集，报告在此）。默认值参数、泛型类方法、运算符方法、非 `@静态`、
  类/字段/属性/事件上 `@导出`、与 `@外部函数` 同加、参数非单个字符串字面量、
  符号名非合法 C 标识符、重复导出名（报两处出处）——全部具名报错。
- `@导出` 只在 `build-t --so` 有效；`lower-t`/APK/其他载体具名拒绝
  （注解表 `src/ir/T-ANNOTATION-TABLE.md` §8 已登记为超集注解）。

### 3. `--native-plugin <id>` 契约模板

- 自动导出 `tiehuxer_native_query_v1/call_v1/set_host_v1`。
- 作者约定：类 `原生插件` 必填，`@静态 方法 调用(操作: 文本, 参数: 文本): 文本`
  必填，`@静态 方法 标识(): 文本` 可选（缺省用 `<id>`）。
  缺类/缺方法/重复/签名不符全部具名报错并给出模板形。
  保留类名 `原生宿主`、`原生插件契约`，作者自写同名类具名报错。
  作者手动 `@导出` 契约名会与合成 shim 重复导出、具名报错。
- shim 实现：合成 `.t` 源码（`原生宿主` + `原生插件契约` 两类）经同一前端解析带入，
  底层是 lowering 合成原语（classic AST，**无 C shim**）：
  C 字符串↔文本拷贝（arena 拷贝，作者文本活过宿主调用帧）、out 缓冲 cap 检查
  （结果 ≥ cap 时 rc=2 + 错误文案 `原生插件结果超出输出缓冲容量`，
  绝不截断冒充成功；out 为空/cap≤0 时 rc=2 不碰内存；返回空文本 rc=3）、
  异常转 rc!=0 + 错误文本、未知 op 由作者返回/抛错处理（示例抛 `未知操作：…`）。
- query：abi=1，id 指针存入 arena 一次性分配的 16 B 结构（进程/插件生命周期，
  arena 不释放）；作者 `标识()` 每次 query 重新取。id 为空文本时原样给宿主判，
  不崩。
- 抛错语义（偏差说明）：原生形无栈展开，`原生宿主.抛出异常(信息)` 是记录
  待处理异常，作者应立即返回；shim 在作者返回后检查待处理异常，
  即使作者返回了结果也转 rc!=0，不会把抛错吞成成功。

### 4. host 回调

- 作者写 `原生宿主.调用(操作: 文本, 参数: 文本): 文本`，零指针概念。
- 经 `set_host` 存的 host 表回调；out 缓冲 220 KiB arena（契约 result 上限）。
- host 返回非零 → 抛 .t 异常带宿主文案（文案为空时合成具名文案）；
  未 `set_host` → 具名异常（含 `tiehuxer_native_set_host_v1` 字样）；
  host 表 abi!=1 或 call 槽为空 → 清槽/具名异常，后续回调按未设置报错。

### 5. 基本库随包实证

- `stdlib-t-linux` 十文件无 JSON；安卓 JSON（`stdlib-t/数据存储/结绳_JSON.t`）
  是 `@指代类("org.json.JSONObject")` + `@code` Java 体，进不了原生 .so。
  故示例自带纯 .t JSON 绳包 `examples/t-native-plugin/rope/JSON.t`
  （递归下降解析 + 生成，`\uXXXX`/代理对/转义，数字保原始文本，
  解析失败走 `是否有效()/取错误()` 不抛）。
- 示例构建双 rope：`--rope examples/t-native-plugin/rope --rope stdlib-t-linux`，
  `menu_action` 解析入参 JSON、回调 host、生成结果 JSON 全跑通；
  gc 后 Linux 基本库几乎全裁（仅 JSON rope 构建与双 rope 构建同为 50,528 B）。
- 构建有 5 条既有 TD-F-301 note（Linux 基本库 `变体型` 跨文件占位，
  `--linux` 构建同样有，非本轮引入）。

### 6. 链接器一处改动（compact 布局 opt-out）

- 链接器既有 compact 布局（export-restriction + strip 时 APS2
  `DT_ANDROID_RELA` 打包重定位）是 APK 包内 .so 的发布形，bionic 可载，
  但主机 glibc `dlopen` 不认 APS2、重定位不应用、调用即崩（实证定位：
  同一示例 `--strip` 崩、去 `--strip` 过；动态段对照确认）。
- `linkSharedObjects` 加尾参 `compactLayoutAllowed=true`（默认不变，
  APK/link-so 字节不受影响）；`build-t --so` 传 `false`，
  使插件/库 .so 用普通 RELA、非 bionic 加载器也可载。
- 代价：示例 plugin.so 37,976 B（compact）→ 50,528 B（普通 RELA + 版本段 +
  页填充），+12,552 B。真机 bionic 两形都可载；若宿主线要 compact 体积，
  需另加旗标并放弃主机 qemu 直载实证——本轮按验收要求（主机 dlopen 实证）取可载形。

## 实证（套件与计数）

新套件 `tools/check-t-native-plugin.sh`（永久留仓，含旧包 FAIL 腿）：

```
ASTER_OLD=<28d0c73 旧二进制> sh tools/check-t-native-plugin.sh build-linux/aster
→ check-t-native-plugin: 23 PASS
```

- 示例插件构建（双 rope + `--strip` + `--soname plugin.so`）、构建 note 点名契约导出、
  readelf 核 DT_SONAME、无 `.symtab`、dynsym 定义集恰契约三符号；
  打印 `plugin.so size: 50528 B`。
- qemu-aarch64 C 宿主 dlopen：16 项 host 检查全过——dlsym 三符号、query abi/id、
  未 set_host 回调具名失败、menu_action rc=0 + message + host 回调结果进 message、
  JSON `\u` 解码与引号转义往返、异常转 rc!=0+文案、host 非零转 rc!=0+宿主文案、
  未知 op 失败、坏 JSON 失败、cap=16 超限 rc!=0 + cap 内 NUL + 错误文案非截断结果。
- 通用 `@导出`：dynsym 恰导出集；`--gc-keep` 内部方法体留在 `.text`
  （与无 keep 构建 .text 大小对照，readelf 外部证据）且不进 dynsym；
  qemu 宿主调 `aster_add/aster_answer` 得 42。
- 具名报错腿 11 项：重复 `@导出`、文本参数、非 `@静态`、缺 `原生插件`、
  缺 `调用`、rope 目录缺失、rope 空目录、非 `--so` 用 `--native-plugin`、
  `标识` 签名错、契约原语裸用、`lower-t` 用 `@导出`。
- JSON 绳包单独静态 PIE qemu 往返：嵌套对象/数组/小数/布尔/null/转义/中文
  解析+生成逐字一致。
- 缺省 id（无 `标识`）+ `--strip` 插件 qemu 可调、query 答 `--native-plugin` id。
- 旧包 FAIL 腿：旧二进制（28d0c73）help 无 `--native-plugin` 且编示例失败；
  `ASTER_OLD` 未设时 SKIP 不计 PASS。

既有套件防回归（同二进制，未跑全量 CI）：

- `tools/check-t-linux.sh`：46 PASS，`ALL PASS check-t-linux`
- `tools/check-diagnostics-json.sh`：15 PASS，`PASS check-diagnostics-json all`
- `tools/check-t-lowering.sh`：21 PASS
- 普通 `--so` 与旧二进制逐字节一致（见上 sha256）

## 未做 / 偏差

- **真机未判定**：bionic 加载、worker 进程 dlopen、.rmx 打包、16 KB 页
  （`build-t --so` 页大小保持既有 4096，未改）均待宿主线真机验。
- SONAME 缺省不自动 `plugin.so`（见上，宿主线显式传）。
- `--rope` 只对 `--so`、递归带入、显式新机制未复用 `--linux` 发现（见上）。
- `@导出` 类型别名超集（`整型/int/长整型/long/void`）。
- 抛错无栈展开（记录 + shim 转换，见上）；作者抛错后继续跑的代码仍会执行，
  但最终结果必被 shim 转失败。
- query info 结构为 arena 一次性分配而非真静态全局（生命周期等价：插件进程期）。
- JSON 绳包在示例目录而非基本库：是否升为正式绳包/进 `stdlib-t-linux`
  待用户定；本轮只保证示例随包跑通。
- 重载 `@导出` 的改名后缀复制了 lowering 的同名计数规则；
  `@编译条件` 跳过等异常形下定义核对会具名报错而非静默缺符号。
- 示例体积 50,528 B 含普通 RELA 形代价（见 compact 一节）；
  与结绳体积轴无关（插件 .so 非模板包）。
