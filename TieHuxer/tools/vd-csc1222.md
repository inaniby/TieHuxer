# vd-csc1222 判定说明（编译式控屏 P0 语义/状态桥）

脚本 `tools/vd-csc1222.py`：新桥路径（bridge.ping / screen.snapshot /
screen.action / state.read / state.propose→commit→rollback / toast
事件 / 20 次延迟分布）与旧 uiautomator dump 路径同集双跑对照
（identifier、placeholder、Toast 捕获窗），虚拟屏判定，主题经
rollback 恢复（兜底 set_theme），桥 req/resp 文件清理，用户工程不动。

## 真机判定互斥锁（用户 2026-12-22 采用）

整轮判定（装机/启动/注入/双跑对照，即运行本脚本）必须经判定锁
串行，一台真机同时只许一个判定租约：

```sh
~/workspace/proactivity/device-judge-lock-20261222/device-judge-lock.py \
  run --owner CSC-P0 --purpose "语义桥双跑对照" \
  --class judge -- <判定命令>
```

- 只读语义读取（`bridge.ping` / `screen.snapshot` / `state.read`）
  不拿锁，可与其它线并行。
- `screen.action` / `state.commit` / `state.rollback` 涉状态变更，
  归判定轮次包锁，不得在锁外单独跑。
- 锁与用法细节见
  `~/workspace/proactivity/device-judge-lock-20261222/README.md`。
