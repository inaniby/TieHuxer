# TieHuxer P4 设计：布局设计器 + Git

日期：2026-12-21。状态：探针+设计完成，待用户拍板决策清单后实施。
底稿：`P4-LIBGIT-PROBE.md`（Lib-Git 探针）、`P4-DESIGNER-RESEARCH.md`（设计器调研，312 行）。
现状基线：主机 971 checks，载荷编译器 `28d0c73`，双包 debug-2baf2fd2（26,505,201 B）/noribbon-ecd16785。

## 1. Git（Lib-Git 接入）

### 1.1 探针结论

- **可接**。Lib-Git 本地尖 `fafac0d`（2026-12-14，MIT，无 tag 以 SHA 钉版）；libgit2 v1.9.7（GPLv2+linking exception）、mbedTLS 3.6.7（Apache-2.0）。
- API 齐全：init/clone/发现、历史分页/blame、status、diff（worktree/staged/commit）、文件/hunk/行三级暂存、commit/amend（评审令牌防 stale）、switch/reset/merge/线性 rebase/cherry-pick/revert/冲突三方解决、分支/标签/remotes/stash/submodule/worktree、fetch/pull/push 带进度+协作停止+AnswerAuth。Android 无交互 rebase/LFS。
- **主机四件套实证 PASS**：init→status(untracked)→stage→staged diff(1 hunk/2 行)→commit→status→history，系统 git 交叉核对一致。
- **Android 交叉探针**（同 TieHuxer 参数 c++_static/arm64/android-26/NDK29）：无 STL 冲突、无新增 NEEDED；`HTTPS using mbedTLS` 开箱，SSH 默认关。text wrapper 1.39 MB + libgit2 1.60 MB + mbedTLS 0.73 MB；**APK 增量估算 +1.1~1.4 MB 压缩后（约 +4~6%）**，接入后双包差分实测。冷构建多约 2~2.5 分钟。
- HTTPS/CA：运行时设 CA 目录 `/apex/com.android.conscrypt/cacerts` 回退 `/system/etc/security/cacerts`，验链+主机名，证书错误→TrustFailed；构建机 CA 路径被烘为默认值靠运行时覆盖，真机首验须含证书错误用例。manifest 零新增（INTERNET 已有）。企业自签 CA 无公开配置口。
- 凭据配套：Lib-SecureStorage（`2143fac`/MIT）生物识别要求 FragmentActivity，TieHuxer MainActivity 不满足，`UserVerification::None` 纯存储档可用（Git token 用此档）；Lib-WebAuth（`845e897`/MIT）OAuth 浏览器流。两库 androidx AAR 须预置并扩手动 dex 管线+manifest 手工合并。Lib-Git 凭据回调同步、SecureStorage 异步，须预载缓存或 AnswerAuth 补答。
- 接入活：现 CMake `FETCHCONTENT_FULLY_DISCONNECTED=ON` 须按现有形预置 `toolchains/libgit2-src`+`mbedtls-src` 并设 SOURCE_DIR（哈希在探针报告）；许可证进 assets/licenses；/sdcard 原地仓库 FUSE 锁/rename/mtime/权限位/大小写、.git 与构建产物 untracked 过滤、文件树跳 .git 均须真机验。
- 未验：真机一切（HTTPS 实连、CA 覆盖、/sdcard 行为）、Lib-Git 自带测试 GCC ICE 未定位、SecureStorage/WebAuth 编译与 dex 增量、原版 Git 界面对照。

### 1.2 Git 功能面分期（推荐）

- **P4-G1 本地**：仓库发现/init、status、diff 查看、暂存（文件级起步，hunk/行二期）、commit、历史列表、分支查看/切换。UI 对照原版（原版 Git 界面待真机对照提取）。
- **P4-G2 远程**：clone/fetch/pull/push、HTTPS token 凭据（SecureStorage None 档预载）、进度与冲突提示。
- **P4-G3 高级**：merge/rebase/cherry-pick/revert/冲突三方解决 UI、stash、标签、blame、hunk/行暂存。
- 状态层按评审令牌设计「先评审后执行」，与 Lib-Git 语义对齐不绕过。

## 2. 布局设计器

### 2.1 调研结论

- **生态无现成设计器**：SDK 0.8.0 官方 Lib 约 51 个无 designer 类。Lib-ColorPicker（`1198dde`/MIT/无依赖）颜色编辑现成，接入前 0.8.0+arm64 探针；Lib-NodeEditor 形态不对口只借模式；Lib-Interaction 不可用。壳零件 SDK 全有（DrawerLayout/TreeView/Canvas/Drag·Drop/TransformGesture/Dialog/SpinBox·Slider·Select·Switch）。
- **原版形态**：独立 Activity `TieAppLayoutDesign`，全屏画布+左右红悬浮钮双抽屉；左=组件面板+布局结构树+前移/后移/复制/粘贴/删除+标题栏/状态栏开关，右=属性配置分组+专用编辑弹窗（宽高文本+SeekBar、颜色 ColorPickerLayout）。入口「设计布局」长按菜单+运行配置「更新到设计器」，TieHuxer 两处已留位未接。首次须知四条布局约束（自适应不嵌布局/滚动单子/侧滑仅根/分页调序走 TLY）。
- **原版编译器背书双向同步**：生成变量+属性配置进代码（类内 `@组件配置(根布局/父布局, {属性表})` 声明区），源码唯一持久化、模型为投影、不另存私有文件。同步引擎宿主 C++ 自研。
- core 设计稿（tiedirect-designer-core）思想高复用（唯一真相/注册表+schema 自动面板/失败占位/往返校验），形态换宿主 C++ 模型+单画布；S4-DES-1–13 逐项推荐见调研 §4.3，S4-DES-3 宽高 −1/−2 沿用，11/13 已 supersede。
- **预览推荐 A1**：自研 Android 布局语义 measure + Canvas 场景绘制 + chrome 开关模拟标题栏/状态栏，真验收走现有打包运行；否决双载体真预览与嵌入真 View（原版亦自绘模拟）。PUBLIC-API §6.5 双载体口径同步修订。
- **回写**：只替换 `@组件配置` 声明区、段外逐字节不动、未动节点复用原文 span、发射→重解析往返一致才落盘、未知属性保留只读、显式保存+模型撤销栈、外部改冲突弹选。事件只做添加桩+跳编辑器，与「添加事件/方法」共用生成器。
- **一期范围**：约 20 组件（5 布局+15 控件）、属性 schema 扫描基本库生成（202 可写属性名/约 79 虚拟事件，分组+搜索）、自定义/插件组件一期占位明说、二期 P3 沙箱渲染（`designer.component` 声明面已存在）。

### 2.2 设计器分期（推荐）

- **P4a 核心**：纯 C++ 模型（ViewSpec/注册表/schema/解析发射往返）+主机测试，不接 UI。
- **P4b 画布壳**：双抽屉形态、组件面板、结构树、拖拽放置、A1 预览绘制、入口接通。
- **P4c 属性/事件**：属性面板（分组/搜索/专用编辑器/ColorPicker）、事件桩、保存回写、冲突处理。

## 3. 总分期与体积预算

推荐顺序：**P4-G1（Git 本地）与 P4a（设计器核心）可并行**（一管线一纯逻辑）；其后 P4b/P4c 设计器壳，P4-G2 远程，P4-G3 高级按需。
体积：Git +1.1~1.4 MB（压缩后估算）；设计器纯宿主代码+ColorPicker 小增量；双包差分实测为准，noribbon 同步。

## 4. 决策清单（待拍板，均附推荐）

| 编号 | 决策 | 推荐 |
|---|---|---|
| P4-1 | Git 接入 Lib-Git（SHA 钉 fafac0d） | 接，探针已证 |
| P4-2 | Git 功能面分期 G1 本地→G2 远程→G3 高级 | 按 §1.2 |
| P4-3 | 凭据：SecureStorage None 档存 token（无生物识别） | 用此档，WebAuth OAuth 二期 |
| P4-4 | 体积预算接受 +1.1~1.4 MB | 接受，差分实测 |
| P4-5 | 设计器预览路线 A1 自绘模拟（非双载体真预览） | A1 |
| P4-6 | 一期组件集约 20（5 布局+15 控件） | 按此，清单实施时呈报 |
| P4-7 | 自定义/插件组件一期占位、二期沙箱渲染 | 占位明说差距 |
| P4-8 | 属性可删（优于原版）vs 对齐原版不可删 | 可删（回写段外不动保底） |
| P4-9 | 保存时机：显式保存+撤销栈（非自动落盘） | 显式 |
| P4-10 | Lib-ColorPicker 接入（先探针） | 接 |
| P4-11 | 分期顺序：G1+P4a 并行→P4b/c→G2→G3 | 按 §3 |
| P4-12 | 颜色字面量形态 | 先查基本库签名再定（实施前呈报） |

未核实不阻塞拍板：原版 Git/设计器界面真机对照细节、载荷命令面、ColorPicker 探针、Lib-Git 自带测试 ICE、真机 HTTPS/CA/sdcard 行为——实施各期首验关闭。
