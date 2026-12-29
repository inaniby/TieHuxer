# 项目打开慢 + 卡片右边距（2026-12-18 20:49/20:51）

## 打开慢根因
`OpenProject` 在 UI 线程同步：ensurePayload（首跑解包整个编译载荷）+ `EnsureBuiltinBasicLib` 把 79 .t + extra_java + 依赖库 aar 拷贝到 /sdcard FUSE。之前懒加载只省了树扫描，物化仍同步阻塞——新建工程自动打开即卡数秒（用户视频 16.9s）。

## 修复
- 编辑器立即打开；基本库物化移 worker 线程，完成后刷新文件树（保留折叠态、库子目录默认折叠）。构建在物化完成前走载荷副本回退，不等待。
- 启动 Splash 阶段后台预热 ensurePayload，首开不再付解包。
- ProbeLog：`open_stage total_ms`（打开耗时）、`builtin_lib_async_done ms`（后台物化耗时）、`payload_prewarm`。

## 卡片右边距
截图量测（926px 宽）：左距 20px、右距 119px。卡宽公式按 Frame+Padding 相加减了 20dp，实际 Padding 在 Frame 内，每卡窄 20dp、右距多 ~44dp。改 Frame 宽 = card_width。

## 验证状态
- 主机 509 checks 0 failures；双包全签 debug-17bb2c9c / noribbon-6786b558。
- 真机判定脚本 `tools/vd-openfast.py`（新工程打开计时<1s、异步物化完成、抽屉、主页边距帧）已 fetch 到手机，解包运行被系统执行风险检查拦，待用户批准后跑。

## 真机判定（2026-12-18 21:03–21:04，debug-17bb2c9c 装机 21:02:36，虚拟屏两轮）
- open_stage total_ms=4 / 5（<1s PASS），materialize_ms=0 async=1，listfiles_ms=3/4。
- builtin_lib_async_done ok=1 ms=2346 / 2201，lib_on_disk、drawer_lib PASS。
- 主页帧 home_margins 1080×2400：卡行白区 (21,525)/(553,1058)，左距=右距=21px。
- editor_visible_ms 4856/4763 为 dump 轮询口径，探针 state page=Editor 与 open 同毫秒。
- OpenFastVerify 已清理，用户项目（1、我的应用2）未动，主屏 Aura 未变，scrcpy jar 已删。
