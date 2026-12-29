# 绳包（.tlb）格式与管理实证

2026-12-17，任务线4（绳包管理完善）。证据来源：原版 APK
`~/workspace/user/files/host_develop_5_ushs.apk` 只读分析（zip 条目清单、
嵌套 .tlb 条目清单、DEX 字符串表），未运行原版、未改 APK。
查不清的细节在 §6 明说，不猜。

## 1. .tlb 是 ZIP，根目录 lib.json 清单

原版 APK 内有且只有 3 个 .tlb，均为标准 ZIP（PK 头、deflate 条目、
UTF-8 条目名、无注释）：

| APK 内路径 | 字节 | sha256（前 16） | 条目 | 解压后 |
|---|---|---|---|---|
| `assets/tiecode-toolchain/android/安卓基本库.tlb` | 7,151,279 | `537330ef094d2378` | 145 | 8,396,628 |
| `assets/tiecode-toolchain/linux/Linux基本库.tlb` | 5,285 | `63ae7c4c546509d9` | 8 | 11,333 |
| `assets/tiecode-toolchain/webpage/网页基本库.tlb` | 3,118 | `e3db26786c7cdb06` | 8 | 5,006 |

三者根目录都有 `lib.json`（单行 JSON，字段全为字符串）：

- 安卓基本库（184 B）：`name=安卓基本库`、
  `description=安卓基本库-v4.7.0`、`project=cn.tiecode.android`、
  `version=4.7.0-beta2`、`author=IPE项目联合成员`、
  `contact=qiplat@foxmail.com`。
- Linux基本库（110 B）：`name=Linux基本库`、`description=提供基本功能`、
  `version=1.0.0-alpha9`、`author=""`、`contact=""`（无 `project`）。
- 网页基本库（126 B）：`name=网页基本库`、`description=网页运行时基本库`、
  `version=1.0`、`author=书契项目团队`、`contact=""`（无 `project`）。

即清单字段集 = `name / description / project? / version / author /
contact`，`project` 可缺。无签名、无校验和字段（三个样本均无）。

包内布局（顶层目录计数）：

- 安卓基本库：`源代码/` 79 个 .t、`依赖库/` 48 个（43 aar + 5 jar，
  含 `依赖库/androidx/*`、`依赖库/material/material-1.6.1.aar`、
  `依赖库/others/flexbox-2.0.1.aar`）、`extra_java/` 16 个 .java、
  `extra_xml/accessibility_config.xml`、`lib.json`。
  与 Aster 载荷 `stdlib-t`（79 .t）+ `extra_java`（16）+ `extra_xml` +
  `依赖库` 的相对布局一一对应——载荷就是这只绳包的解开形态。
- Linux基本库：见 §3。
- 网页基本库：`源代码/` 2 个 .t + `源代码/mapping/` 3 个 .prm
  （base/flex/form）+ `lib.json`。

## 2. 工程侧约定：`绳包/` 目录 + 基本库物化

四个工程模板 zip（安卓新/旧/MD、Linux）条目均为
`.gitignore` + `源代码/初始代码.t` + 空目录 `绳包/`（网页模板同形，
条目名 GBK 乱码，见 INVENTORY）。`.gitignore` 末行安卓为
`/绳包/安卓基本库`、Linux 为 `/绳包/Linux基本库`——基本库运行时
物化到工程 `绳包/<基本库名>/` 且不进版本库。用户绳包同理落在
`绳包/` 下（DEX 字符串「正在将绳包链接到当前工程...」）。

## 3. Linux 基本库绳包（供 Linux 载荷线引用）

用户 2026-12-17 补充「Linux 基本库结绳自带有」属实：
`assets/tiecode-toolchain/linux/Linux基本库.tlb`（5,285 B，
sha256 `63ae7c4c546509d93a19ff3a752b9ede5292ee0c513ce559aef6eaafaed4eb63`，
条目时间戳 2022-12-20）。清单见 §1。全部 8 条目：

| 条目 | 字节 | 内容要点 |
|---|---|---|
| `lib.json` | 110 | name=Linux基本库，version=1.0.0-alpha9 |
| `cpp/tie_base.h` | 406 | TieVoid/TieBool/TieInt/TieLong/TieDouble/TieFloat/TieChar/TieString 别名 + `TieObject`（className） |
| `cpp/tie_base.cpp` | 165 | TieObject 的 Set/GetClassName |
| `源代码/Linux_基本类型.t` | 4,158（175 行） | 包名 结绳.基本；类 对象/文本/逻辑型/整数/长整数/小数/单精度小数/字符 |
| `源代码/Linux_数据结构.t` | 2,659（113 行） | 包名 结绳.Linux；整数数组/数组模板类/整数集合/集合模板类/文本到文本哈希表/哈希表模板类 |
| `源代码/Linux_工具类.t` | 1,995（88 行） | 包名 结绳.Linux；控制台/类型转换/数组操作 |
| `源代码/结绳_工具类.t` | 1,564（89 行） | 包名 结绳.Linux；@全局类 杂类操作 |
| `源代码/Linux_多线程.t` | 276（15 行） | 包名 结绳.Linux；@引入头文件("<thread>")；类 线程 |

形态结论：Linux 基本库 = 5 个 .t（共 10,652 B）+ 一对 C++ 基础头/源，
**没有** `依赖库/`、没有预编 .a/.so；原版 Linux 工具链另有
`assets/tiecode-toolchain/linux/linux-arm-gxx.zip`（27,352,550 B，
g++ 工具链，与绳包分开）。即原版 Linux 路线是 .t → C++ → g++，
基本库 .t 是旧形态前端源码（与 2026-12-17 主机探针结论一致：
Aster 前端解析不了这 5 文件、无 `启动类.启动方法` 入口约定、
无原生 `控制台`）。宿主侧现可把用户装入的 Linux基本库.tlb
引用进工程 `绳包/Linux基本库/` 并进构建文件清单；能否编过
取决于编译器侧 stdlib-t-linux，宿主不假装已通。

## 4. 管理界面线索（DEX 字符串/类名）

类（classes3.dex，classes6.dex 有同名副本）：
`cn.tiecode.foundation.menu.code.InstallShengLibMenuAction`、
`ManageShengLibMenuAction`、`MakeShengLibMenuAction`（制作绳包）、
`menu.file.ManageShengLibMenuAction`、
`project.option.ImportLibOption`；标识符 `installShengLib /
manageShengLib / makeShengLib / libInstallDir / libStorageDir /
libConflict / libReloading / libConfigChanged / tlbFile / lib.json /
.tlb`。即：有全局绳包存储目录与安装目录、冲突与重载状态。

文案字符串（原文）：安装绳包 / 安装绳包... / 安装绳包失败！ /
成功安装绳包！ / 导入绳包 / 选择绳包 / 管理绳包 / 绳包列表 /
绳包管理 / 绳包配置 / 可查看绳包信息以及删除绳包等 / 删除绳包 /
基本库不支持删除 / 当前没有安装任何绳包 / 绳包名称冲突！ /
「1. 覆盖安装\n2. 更名绳包」/ 覆盖安装 / 更名绳包 / 非法绳包! /
绳包取消安装 / 正在将绳包链接到当前工程... / 制作绳包 /
输入绳包信息 / 绳包名称 / 绳包描述 / 绳包版本 / 绳包作者 /
绳包输出的名称 / 绳包的相关描述信息 / 绳包的版本名称 /
绳包的作者信息 / 您的联系方式 / 绳包已生成至 / 绳包制作完毕 /
绳包制作失败。

由此可定：安装 = 选 .tlb 文件 → 校验（非法绳包!）→ 名称冲突时
二选一覆盖/更名；管理页 = 绳包列表 + 查看信息 + 删除，基本库
不支持删除；制作绳包 = 输入名称/描述/版本/作者/联系方式后生成
.tlb（与 lib.json 字段对应）。**未见**启用/停用开关文案——原版
大概率没有全局启用开关，工程引用靠「链接到当前工程」。

## 5. TieHuxer 落地形态（本轮实现，与原版的对应与偏差）

- 全局存储 `<storage_root>/libs/<绳包名>/`（解开的 .tlb 内容，
  含 lib.json）；安装候选与插件同走 `<storage_root>/import/`
  并另接系统 FilePicker 选 .tlb（原版「选择绳包」）。
- 冲突二选一覆盖安装/更名安装（更名自动加「（副本）」并改写
  lib.json 的 name；原版更名应为手输名，偏差登记）。
- 基本库：安卓基本库已由编译载荷提供（stdlib-t），列表中作内置
  行展示、不支持删除/覆盖安装同名包（可更名装入）；Linux/网页
  基本库当前载荷未包含，列表明示，用户可自行安装同名 .tlb
  （装入后可删除，那是用户副本）。
- 工程引用：引用 = 复制到工程 `绳包/<名>/` 并登记
  `.tiecode/libs.txt`（启用标志）；停用保留副本但构建文件清单
  排除其 .t；取消引用删副本与登记。构建侧另排除
  `绳包/安卓基本库/**`（APK 目标，载荷已提供，防原版工程导入
  后 79 文件重复进清单）。
- 制作绳包（MakeShengLib）本轮未做，见 §6。

## 6. 未查清（不猜）

- 全局存储/安装目录的真实路径（只有 `libStorageDir/libInstallDir`
  标识符）；「链接到当前工程」是复制还是软链、链接后改动是否
  回写全局副本，未实证。
- 工程引用是否另有登记文件（project.json 里是否有绳包字段），
  未实证；本轮 `.tiecode/libs.txt` 是宿主自有登记。
- lib.json 是否允许未知字段、name 的合法字符集、version 比较/
  升级语义、制作绳包的输出命名与打包细节，未实证。
- 管理页原版视觉形态（无页面 dump），本轮沿用插件页卡片语言，
  不宣称像素还原。
