# TieHuxer P4-G1 Git 本地实施报告（2026-12-21，主机侧）

状态：落码完成、主机 checks 全过、双包重建；**真机判定未跑**（协调者安排，
脚本 `TieHuxer/tools/vd-git1221.py` + bundle `vd-git1221.tgz` 已备）。

## 接入

- 引擎：官方 Lib-Git 本地尖 `fafac0d`（MIT），`huxerui_use_library(HuxerUI::Git)`，
  `git::Install` 进 application_hooks；不自研 git。
- 离线预置：libgit2 v1.9.7 / mbedTLS 3.6.7 源码预置
  `~/workspace/toolchains/libgit2-src`、`mbedtls-src`，tarball SHA256 与
  Lib-Git CMake 钉版一致（`1a4fbe75…` / `a7e8bcbe…`）；CMake 设
  `FETCHCONTENT_SOURCE_DIR_LIBGIT2/MBEDTLS`，`FETCHCONTENT_FULLY_DISCONNECTED`
  下不下载。SSH 关（库默认），HTTPS 走 bundled mbedTLS。
- 许可证进 `assets/licenses/`：`libgit2-COPYING`、`mbedtls-LICENSE`、
  `Lib-Git-LICENSE`（build-apk.sh 从预置源拷贝，双包内已核）。
- 载荷编译器不动：`REUSE_PAYLOAD=1`，双包 `libaster.so` 与前包同哈希
  （sha256 前缀 `392e39b4ce6c`，12,513,608 B）。
- 签名：apksigner v1+v2+v3 全开；minSdk 26 下 v1 如实为 false、v2/v3 true
  （与前包一致）。

## 功能（右抽屉 Git 页，dots 菜单 Git 入口打开即刷新）

原版形态（原版 APK `fragment_domain_right_git` 实测 dump）：初始化 /
Git账号信息 / 远程仓库地址 / 本地分支 / 远程分支箭头行 + 提交·推送·拉取
105dp 卡 + Git-知识学习行；其下 G1 三段（深浅主题走 Palette）：

- 变更：仓库发现（限定工程目录，父仓不串入）/ 初始化（无 .gitignore 时写
  原版模板行，不覆盖已有）/ status 分组（已暂存/未暂存，build/.cache/
  .tiecode/.git 过滤）/ 文件级暂存·取消暂存·全部暂存·全部取消暂存 /
  点文件看工作区或已暂存 diff（等宽、增删着色、截断标注）/ 提交
  （评审令牌 CommitPrecondition，stale 明示刷新；无身份先设账号信息）。
- Git账号信息：名称/邮箱校验后 `SetIdentityAsync` 写本仓配置。
- 历史：分页 30/页 + 加载更多；点提交看变更文件，点文件看提交 diff。
- 分支：本地分支列表（当前 ●）、切换（带观测 HEAD，本地修改会被覆盖时
  库拒绝并明示）、新建 / 新建并切换（分支名校验）。
- 远程仓库地址/远程分支只读显示；推送/拉取明示「将在远程阶段开放」（G2），
  不假成功。Git-知识学习暂未接入明示。

代码：`src/git/git_page.{h,cpp}`（UI+Lib-Git 胶水）、`src/git/git_core.{h,cpp}`
（纯逻辑：分类/计数/分组/校验/格式化，host 测试）、app.cpp 接线
（include/alias/Model 状态/右抽屉/dots 刷新/hooks，均标 Git G1）。

## Checks

`tools/run-tests.sh` 全过（基线 1,150 + 新增 git 88 = 1,238，0 failures；
含 git_core 逻辑与接线断言：Lib-Git 链接、离线预置、许可证 staging、
v1 签名保留、入口与占位清除、推送/拉取诚实文案）。

## 双包与体积（同载荷、同构建类型差分）

| 包 | 大小 B | 前包 B | 增量 B |
|---|---|---|---|
| TieHuxer-debug-381de53c.apk | 29,053,216 | 27,054,065（52b182c7） | +1,999,151 |
| TieHuxer-noribbon-256bdae0.apk | 25,633,056 | 24,772,593（6080af4a） | +860,463 |

noribbon（Release）增量约 0.82 MiB，低于探针估算 1.1~1.4 MB；
debug 增量约 1.91 MiB（未优化 .so）。libtiehuxer.so 压缩增量：
debug +1,967,496 B、noribbon +830,612 B，余为许可证约 31 KB 压缩。

- debug sha256 `12243bdf03efce8ac9a776358b8c57223c3e26c0597c823de45812b7edd83b5e`，
  md5 `381de53cd44a9e9e992f81376c521b68`。
- noribbon sha256 `9a1f4dcc54a44673ce564d41a9cc882ce3fdfb63b05a24c2c79a451cadadd66d`，
  md5 `256bdae02ad1653e4dea6e622c8e99cf`。

## 构建注记

- 两构建目录 CMake 缓存里 `TIEHUXER_SWEETLINE_DIR` 曾指向旧 1.3.2 克隆，
  CMake 变更触发重编后 sweetline 头缺失；已按 CMakeLists 注释纠正到
  research SweetLine-2.0.0 并清 FetchContent 缓存项（既有问题，非 Git 引入）。
- javac 须 `PATH=~/workspace/toolchains/jdk21/bin:$PATH`。

## 未验（真机判定清单，脚本已备未跑）

- /sdcard 原地仓库：init/status/暂存/commit/历史/分支切换全流程、
  FUSE 锁/rename/mtime、外部修改后 status、index.lock 残留。
- 深浅帧像素、右抽屉内文本字段焦点/键盘、diff 长行横向溢出。
- HTTPS/CA（G2 远程时验，含证书错误拒绝）；SSH 关、交互 rebase/LFS 无。
- Lib-Git 自带测试 GCC ICE 未定位（探针登记项，未变）。
