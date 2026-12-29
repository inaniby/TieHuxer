# P5 探针：.t 能否编原生插件 .so（2026-12-22）

结论：**能，且地基大半已在**。aster-t 已有 `build-t --so`，自写 ELF
链接器产 ET_DYN .so；缺的是把 .t 方法导出成契约的两个 C 符号名
（`tiehuxer_native_query_v1` / `tiehuxer_native_call_v1`，可选
`tiehuxer_native_set_host_v1`）的最后一公里：导出命名、C 字符串/字节
缓冲衔接、JSON 与基本库随包、宿主插件工程构建接线。不是从零加库目标。

## 实证（主机，aster 28d0c73 同代二进制 v0.24.0-dev）

1. `aster build-t --so` 现存：.t 源码 → lowering → AArch64 后端 →
   PIC 对象 → 自写链接器 `linkSharedObjects`。最小 .t 类
   （`@静态 方法 tiehuxer_native_call_v1(op: 文本): 整数`）编出
   18,408 B .so，0 DT_NEEDED（零 libc）、INIT_ARRAY 有
   `__aster_init`、RELATIVE 重定位齐。
2. 但导出名全 mangled：方法符号
   `__aster_cn_method_<类名hex>_<方法名hex>@@aster`，契约名不存在，
   worker `dlsym` 找不到。运行时符号（`__aster_cn_t_*`、1 MiB arena
   BSS、事件表、TLS 异常槽）也全 GLOBAL 导出。
3. `.ast` 层契约已通：手写 .ast 实现两符号（`ptr` 参数、
   `load_u8/store_u8` 写 out 缓冲、info 结构 ptr[2] 填 abi/id），
   `aster build-so --soname plugin.so` 产 18,136 B .so，
   qemu-aarch64 下 C 宿主 dlopen+dlsym+调用全过：
   `abi=1 id=example.t-native`、`rc=0 out={"message":...}`。
   证明后端/链接器/重定位/版本符号（`@@aster`，无版本 dlsym 可达）
   对契约形态无障碍。

## 现状盘点

- ELF .so 能力：ET_DYN、SysV+GNU hash、RELATIVE/PLT/GOT 重定位、
  DT_NEEDED 派生、SONAME、INIT_ARRAY、PT_TLS（TLSDESC，minSdk 26
  满足）、16KB 页对齐、gc-sections + `--gc-keep`（link-so 有，
  build-t --so 未暴露）。
- .t 类型面：`指针` 已映射 Ty::Ptr（t_lowering.cpp:181），
  `整数/长整数/文本` 齐；字节级读写在 .ast 有 load_u8/store_u8，
  .t 表面无对应原语（字节数组语义是长度头数组，非裸缓冲）。
- 文本表示：.t 文本是运行时对象（长度头），与 C NUL 结尾字符串
  不同构，params_json/out 衔接须转换层。
- 基本库：`build-t --so` 只编给定 .t 文件，不带绳包；JSON
  （结绳_JSON.t 在安卓基本库、Linux 绳包另有）不随包，
  插件作者今天拿不到 JSON/文件等基本库。
- 体积：空插件 .t .so 18.4 KB（运行时 ~839 条指令常驻，
  arena 1 MiB BSS 不占文件）；对照 C 示例插件 4,832 B。
  可接受，gc-sections+只导出两符号可再压。

## 差距清单（按工作量）

1. **导出命名**（小）：lowering 支持 `@导出("tiehuxer_native_call_v1")`
   注解或契约模板类约定，把指定静态方法符号名改为原样 C 名；
   其余符号转 LOCAL/隐藏（链接器已有版本表，扩可见性控制）。
   校验签名与契约一致（指针/整数参数、整数返回），不符具名报错。
2. **C 衔接层**（中）：契约模板（.t 绳包或编译器合成 shim）：
   query 填 info 结构、call 把 op/params C 字符串转 .t 文本、
   结果文本拷入 out 并查 cap、异常转非零返回+错误文本；
   set_host 可选导出同法。作者只写 .t 方法收发文本/JSON 对象。
3. **基本库随包**（中）：插件构建带 Linux 基本库子集（JSON/文本/
   集合/文件，零 libc 已满足 dlopen 环境），绳包发现与缺文件
   fail-closed 沿用现有纪律；裁剪按可达性，gc-keep 两契约符号。
4. **宿主接线**（中）：TieHuxer 插件工程新增原生 .t 形态——
   工程模板、构建调 `build-t --so`（补 --soname plugin.so、
   --gc-keep、strip 选项透传）、产物进 .rmx（engine:"native"
   不变）、调试运行/打包/安装启用复用现有插件链。
5. **真机判定**（小）：.t 编的示例原生插件装机，worker dlopen
   私有副本、菜单动作/补全/host 回调全链，崩溃隔离不回归。

估算：编译器侧 1+2 约一轮，基本库随包一轮，宿主接线一轮，
判定收口一轮；无硬风险（dlopen 位置、TLS、重定位均已证）。

## 决策建议

- **做**。理由：原生档今天只能 C/C++ 写，与用户「能用 .t 实现
  别用 C/C++」原则相悖；地基已在，增量是命名+衔接+接线，
  不是新后端。做完插件三档全可 .t  authoring（脚本沙箱、
  声明层、原生 .t），C ABI 仍开放给真 C 插件。
- 形态推荐：**契约模板 + `@导出` 注解兜底**。模板类
  （绳包 `原生插件` 基类/约定方法名 查询/调用）作者零 C 概念；
  `@导出("name")` 给通用 .so 库目标留口（将来 .t 编任意共享库）。
- 排期：P5 阶段 3 收口后开，或与组件档插件并行评估；
  编译器改动走 aster-t 线分支+套件，宿主接线走 TieHuxer 线。
