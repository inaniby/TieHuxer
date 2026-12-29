# 同槽崩溃连带构造验证（2026-12-26，主机备包，未真机）

PluginKit 4 个 worker Service 槽（`:hpk_worker_0..3`），多包共享
进程，一包崩溃连带同槽全部包报 `WorkerExited`、下次调用重拉。
此前 `vd-pluginkit3.py` stage_c 只有 hello+crash 两包，可能不同
槽，只登记未真构造。本项把构造做成不可能落空，并备好判定束；
**真机判定须用户确认，本报告不含任何真机结论。**

## 产物

- 变体构建：`TieHuxer/tools/build-slotcrash1226-variants.sh`
  （范式同 `build-pluginkit3-variants.sh`：typed hello、bundle
  `.rmx`、`HOST_BUILD` SDK 的 cpp_abi 绑定；单 src/build 目录
  复用、每包校验 plugin.json id+cpp_abi 防陈旧包）。
- 判定脚本：`TieHuxer/tools/vd-slotcrash1226.py`（助手范式复用
  `vd-pluginkit3.py` 的 import/approve/enable/test_call/
  uninstall；UI 导出选择器复用 2026-12-25 drawn 导出判定；
  依赖链 `vd-tree1221.py` 须与脚本同目录或在 `$VD_TOOLS` /
  `~/vd-verify/tools`，缺失具名 `SLOTCRASH_NO_VD_TOOLS` 停）。
- 包目录：`TieHuxer/dist/slotcrash1226-bundle/`
  - `slotmate-01.rmx` … `slotmate-12.rmx`：
    `example.slotmate-01..12`，typed ping 回 pong JSON
    `{"pong":true,"id":"<自身 id>","pid":<worker pid>}`。
  - `slotcrash.rmx`：`example.slotcrash`，任一调用 `abort()`。
  - `tiehuxer.ui-designer.rmx`：UI 设计插件原生档原样副本
    （engine native、worker_process，导出走 project.toolchain
    长调用、`export_dir` 设置），来源与哈希见包内 `SOURCE.txt`。
- 判定束：`TieHuxer/dist/slotcrash1226.tgz`（包目录 + 判定脚本
  + `SHA256SUMS`）。大小/SHA256 见文末主机验证节。
- cpp_abi identity：`android-8c0fa42115ba2a033d15f1ae-29.0-arm64-v8a-debug:libc++=1`
  （`HOST_BUILD=build-android-leaf1226` 的 sdk，与任务给定的现
  identity 一致；判定用现装宿主、不重装，见判定步骤台账核对）。

## 构造原理

宿主不能强制槽位（PluginKit 最少负载分配），所以不赌 crash 落
哪槽，而是先把 4 个槽全部占满可观测的 mate：

1. 12 个 mate 逐个导入/启用/test_call，pong 带自身 id+pid；
   pid 归属要求 pong id 与被调 id 一致，陈旧横幅不误读。
2. 硬断言分布：恰 4 个不同 pid 且每 pid ≥2 个 mate。4 个 pid
   即 4 个槽全被 mate 覆盖，每槽 ≥2 个 mate。
3. crash 最后导入/启用。无论最少负载把它分到哪个槽，该槽必有
   ≥2 个 mate——同槽连带必然可观测，不存在「可能不同槽」。
4. 分布不成立（既有插件占槽使 mate 聚集、槽未全覆盖等）：
   具名 `NOT_CONSTRUCTED` 停在 crash 之前，清理后汇报，不假
   PASS。UI 导出长调用之后、crash 调用之前再逐 mate 刷新 pid
   图并复断言分布（`d0`），防空闲回收/长调用使 pid 图过期。
5. crash 后逐 mate 再调用：同槽组首个调用可能报
   `WorkerExited` 并触发重拉，后续同槽 mate 回新 pid——两者都
   算受影响，故断言「受影响集合恰为一个完整的 before-pid 组、
   其余三组 pid 不变」。受影响组再调用须 pong 成功（重拉）。

## 判定项清单（脚本 ITEM，默认全跑）

| 项 | 断言 |
|---|---|
| a0_launch | 宿主虚拟屏启动到主页 |
| a0_baseline_recorded | 记录基线插件 present/enabled 集合（开关标签扫描） |
| a0_preclean_residuals | 清理判定 id（mate/crash）残留 |
| b1_mates_installed_enabled | 12/12 mate 导入批准安装+启用 |
| b2_mates_pong_pid | 12/12 pong 且 id 自洽、pid 在 |
| b3_distribution_4pid_ge2 | 4 pid、每组 ≥2；否则 NOT_CONSTRUCTED 停 |
| c1_ui_import_enable | UI 设计插件导入（完全信任卡）+启用（基线已有则跳过导入、不记此项） |
| c2_ui_project_created | 建 UI设计工程（示例组件库模板）落盘 |
| c3_ui_export_before | 导出绳包成功+耗时+lib.json 产出（导出目录先删） |
| d1_crash_approval / d1_crash_installed_enabled | crash 批准卡+安装启用 |
| d0_mates_refresh_distribution | crash 调用前 pid 图刷新、分布复断言 |
| d2_crash_named_worker_exited | crash 调用具名 WorkerExited/已退出 |
| d3_host_alive | 宿主存活（插件页在） |
| e1_exactly_one_group_affected | 受影响集合恰一个完整 before-pid 组 |
| e2_other_groups_pid_unchanged | 其余三组 pid 不变、无 exited |
| f1_affected_respawn_pong | 受影响组再调用 pong 成功（重拉） |
| g1_ui_export_after | UI 导出再跑成功（工具链类恢复；c3 未成则具名 SKIP） |
| h1_cleanup_uninstalled | mate/crash 卸载删数据、UI 插件恢复基线态 |
| h3_judge_project_deleted | 判定工程删除 |
| h2_baseline_restored | 判定 id 无残留、基线 enabled 集合仍启用 |

`SLOTCRASH_SKIP_UI=1` 可跳过 c/g UI 腿（具名 SKIP，不计
FAIL）——仅当 UI 路径在判定现场不可用时用，核心同槽构造不
依赖它；默认不跳。

## 未验 / 风险

- **未真机**：以上全部判定项均未跑；主机只验了脚本编译与包
  结构（见下）。槽位分配、WorkerExited 文案、重拉 pid 形态都
  以真机为准。
- 既有用户 kit 插件占槽：基线先记录 present/enabled；既有
  插件参与最少负载分配，可能使 mate 分布不满足 4 pid/≥2
  （此时 NOT_CONSTRUCTED 停，不 crash）。若分布成立，crash
  所在槽的既有插件也会被连带 WorkerExited、下次调用重拉——
  这是被测语义本身，不删其数据；判定后 h2 核对基线 enabled
  集合仍启用。判定前建议用户知悉：同槽既有插件会经历一次
  worker 重启。
- UI 导出腿可靠性：选择器来自 2026-12-25 导出判定（示例
  组件库、导出绳包 sheet、产物已产出/probe toolchain_build）。
  当前 UI 插件已是 drawlib/1.3、12 组件示例，模板名/文案若
  变，c2/c3 会 FAIL 并留证据，核心腿继续；g1 在 c3 未成时
  SKIP。半自动兜底：判定者手动在虚拟屏建 UI设计工程→运行
  配置导出绳包，记录成功与耗时，crash 后同工程再导出一次，
  其余腿仍脚本跑（`SLOTCRASH_SKIP_UI=1`）。
- deadline/时长：12 次导入批准 + 约 50 次 test_call（每
  次含导航/滚动/横幅等待），整轮预计 20–40 分钟量级（主机
  估算，未真机计时）；手机侧命令 timeout 建议 ≥3600s。worker
  空闲回收若存在，d0 刷新把 pid 图年龄压到 crash 前一轮
  调用内；e 腿逐 mate 调用本身也可能触发重拉，已按
  「exited 或 pid 变化」统一计受影响。
- pid 复用：重拉后 pid 理论上可与旧 pid 相同（极低概率），
  此时同槽 mate 可能被误判未受影响、e1 FAIL 并留 pid 图
  证据，复判即可，不会假 PASS。
- 判定 id 残留预清理会卸载同名 mate/crash 并删数据——这两组
  id 是本判定专用，正常不应是用户插件。

## 判定步骤（用户确认后）

1. SSH 包锁排队：`device-judge-lock.py run --owner TieHuxer
   --purpose "slotcrash1226 同槽崩溃连带判定" --class install
   -- <手机侧命令>`，整轮（下载、解包、判定、清理）在锁内。
2. 现装包台账：本判定**不重装宿主**、用现装包；锁内先三方
   核对（声称/台账/手机回读）：
   `device-judge-lock.py check-installed --package
   com.inanib.aster --sha256 <声称> --actual-sha256 <pm path
   回读 sha256sum>`，rc 76 停、不判错包。若必须装/恢复宿主，
   装后锁内 `record-install` 登记（以为现装某版带
   `--expect-sha256`），恢复后同样登记。
3. 手机侧下载 `slotcrash1226.tgz`、核 SHA256、解包、
   `sha256sum -c SHA256SUMS`；判定脚本与 `vd-tree1221.py`
   依赖链同目录（或设 `VD_TOOLS`），包目录经
   `SLOTCRASH_BUNDLE` 或脚本同级 `../slotcrash1226-bundle`
   发现。`scrcpy-server.jar` 放 `~/phone-verify-inbox/`。
4. 临时 adbd tcp 5555 只在判定轮内开，完后恢复
   `service.adb.tcp.port=-1` 并重启 adbd（trap 兜底，
   无论成败）。
5. 虚拟屏跑 `vd-slotcrash1226.py`，不抢主屏；记录
   main_before/main_after。脚本内清理：卸载 mate/crash、
   UI 插件恢复基线、删判定工程与导入残留、恢复主题；
   轮后核对工程列表与插件页。FAIL 修后复判。

## 主机验证（2026-12-26 实跑）

- 变体构建实际跑通：`build-slotcrash1226-variants.sh`
  （`HOST_BUILD=build-android-leaf1226`）7m06s，13 包产出；
  mate 各约 308.9 KB、crash 304,352 B、UI 副本 162,060 B。
- `python3 -m py_compile tools/vd-slotcrash1226.py` 通过；
  构建脚本 `sh -n` 通过（shellcheck 仅 SC2015 info，同
  pluginkit3 范式写法）。
- 逐包校验 14/14 OK：bundle.json id/version/targets digest
  重算一致，`targets/android-arm64-v8a/plugin.json` id 与
  包名对应、cpp_abi 均为上述 identity、execution_modes
  `["worker_process"]`，plugin.so 为 ELF；mate .so 内嵌自身
  id 字符串（抽查 01–03）。UI 副本 sha256
  `894030586956debef3a96b5cdb0460405974f21aff666bb56767ad01a5081f58`
  与来源及 `SOURCE.txt` 一致，program.json id
  `tiehuxer.ui-designer`、engine native、worker_process。
- e1/e2 分组判定逻辑主机模拟四情形：整组受影响（首个
  exited+其余新 pid）判 PASS，部分受影响/两组受影响/无
  受影响均判 FAIL——不会假 PASS。
- `tools/run-tests.sh` 未跑：纯 tools 新增、无宿主产品代码
  改动，该套件覆盖宿主 C++ 核心，与本改动无关；主机验证
  以 py_compile + 逐包校验为准。
- 判定束 `TieHuxer/dist/slotcrash1226.tgz`：4,158,310 B，
  sha256
  `2ebe923d79a5308061511f740d9f7ea9c3055f8f0757c6f9892421d2b1ea3b73`
  （含 `slotcrash1226-bundle/` 14 文件 +
  `tools/vd-slotcrash1226.py` + `SHA256SUMS`）。
