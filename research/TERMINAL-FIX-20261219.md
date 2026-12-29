# 终端修复 2026-12-19

- Linux 运行命令改短：shellrc 新增 runelf() 助手（cd ~/linux-bin && linker64 ./<名>），回显一行 runelf '<工程名>'，不再全路径折行；助手尾 echo，程序输出无换行时提示符另起行。
- Linux 调试构建运行改底部面板终端页签执行，每次新开会话（QueueTerminalCommandInNewSession），不新开页面。
- 终端字体默认 14sp（Settings.terminal_font_size 持久化），双指 TransformGesture 缩放 8–32sp，松手持久化；状态行显示当前 sp。
- 整页终端顶栏去「返回」字样，只留 ‹ 箭头 + 终端标题间距。
- 主机 540 checks 0 failures（191+222+29+69+29）。
- 双包 v1+v2+v3 全签：debug-a2f33572 24,832,674 B sha256 d3f05e1f…e316；noribbon-fdedc24f 22,813,346 B sha256 76e08894…b71f。载荷 ASTER_SRC=p1-work/webpage (b2ee741)。
- 真机判定待补：上传 debug 包时服务重启、结果未知未重试；批准重新上传后跑 tools/vd-terminal.py（底部面板/新会话×2/14sp 状态行）。双指缩放 adb 注入不了，待用户实机捏合验证或探针 terminal_font 日志。

## 三真 bug 修复（2026-12-19 判定发现）
- runelf 相对路径被 linker64 拒（expected absolute path "./TermFixLinux"）：改 `linker64 "$HOME/linux-bin/$1"` 绝对路径。
- 命令回显两行（裸行+提示符行）：命令抢在首个提示符前写入，tty ECHO 裸回显 + mksh 重绘。PtyProcess 记录输出静默（OutputQuietFor），新会话命令等首提示符输出后静默 200ms 再写。
- 面板终端开着时整页打不开（already has interactive view / recomposition failed）：单会话单交互视图仲裁，面板/整页一方持有、另一方占位，卸载释放+唤醒对方认领；notify/tasks 只由持有方清理。
- 主机 594 checks 0 failures（191+235+39+31+69+29，含 runelf 绝对路径/输出静默新检查）。
- 双包：debug-a250cb25 24,914,594 B sha256 09d8717e…ef2a；noribbon-96a85c8c 22,878,882 B sha256 1a81636b…6a7a。apksigner verify v2/v3 true、v1 false（与上一包 a2f33572 同口径）。
- 真机虚拟屏（debug 包装机，tools/vd-terminal.py）：9/9 PASS。面板新会话执行，语义树 `TermFixLinux $ runelf 'TermFixLinux'` 单行回显、`你好，结绳！`、提示符 `TermFixLinux $` 另起行；面板开着经菜单开整页终端 PASS、无 interactive view 错误、返回编辑器面板 PASS。判定中与 P3 线 vd 并发同 scid 撞车两轮（探针问题），独占后全过。自建 TermFixLinux 已清理。
