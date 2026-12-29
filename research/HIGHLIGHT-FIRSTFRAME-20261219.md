# 高亮首帧 + 渲染错误修复（2026-12-19 用户视频）

帧证据：`research/highlight-firstframe-20261219/`（sheet0–7 为 10fps
全片，crop-*.png 为原尺寸顶部裁剪）。

## 视频定位

| 现象 | 证据 |
|---|---|
| 首开无色 ~200ms | 安卓模板 1.6s/1.7s 全黑（crop-1.6/1.7），1.8s 有色（crop-1.8）；后续打开即有色 → 冷启动语法编译在装饰 worker 上 |
| 渲染错误（跨工程串色） | 网页模板只有 1–6 行有色、7–14 行全黑且同构行着色不一致（crop-8.2/9.5/10.3，+2.4s 仍如此，非 kick 时序）；Linux 模板末行「结束 类」无色（crop-12.0） |

## 根因（渲染错误）

provider 在 Model 里跨会话存活；离开编辑器后重开工程会新建
EditorController（app.cpp editor_attached 复位），新会话的
document_generation/text_revision 计数从头开始，与上一会话
恰好相等时 provider 误判同一文档，复用上一文件的 analyzer，
把上一工程的 span 画到当前文件上（ReplaceRange 只裁 visible，
故表现为前几行有色、后面全黑、同构行不一致）。与示例
preview provider 的三段投递/ReplaceRange 形态无关，未回退。

## 修法

1. 文档指纹（core/highlight.h DocumentFingerprint：行数+字节数+
   首/三等分/末行采样哈希）；generation+revision 声称同一文档
   但指纹不同且无 text_changes 时强制重建 analyzer。
   core_tests 新增 3 checks。
2. 首帧：启动时创建 provider 并后台 WarmUp 编译语法；
   ≤2000 行且 ≤512KiB 的文档装饰分析走内联快路（不再等
   worker 往返），大文件仍走 worker 窗口化。Analysis 加
   mutex 串行化内联/worker/WarmUp 三路。400/1500ms kick 与
   横滑 workaround 保留不动。
3. 连带 bug（真机首跑崩溃，logcat 符号化定位）：预热后
   decoration_provider 已存在，编辑器页 `if (!decoration)`
   连带跳过 completion_provider 创建 → SetRegistry 空指针
   SIGSEGV（app.cpp:4818）。已拆为独立 guard。

## 判定

| 项 | 结果 |
|---|---|
| 主机 checks | ✅ 659（core 207+plugin 265+script 44+terminal 31+tie_lib 83+build_log 29，0 failures） |
| 双包全签 md5 名 | ✅ debug TieHuxer-debug-ecfaeb83.apk 25,119,394B sha256 e75d53d5…；无缎带 TieHuxer-noribbon-05ac32c2.apk 23,030,434B sha256 d02fc7c4…；apksigner v1/v2/v3 全 true |
| 真机虚拟屏跨工程串色 | ✅ 安卓工程→返回→网页工程（新会话）：网页 10 个文本行带饱和像素 70–1243 全 ≥15（旧包同场景 7 行起全黑） |
| 真机首帧有色 | ✅ 点开网页工程 ~0.45s 帧全行有色（sat 70–1193）；旧路径同点全黑 |
| 滚动/编辑不丢色 | ✅ 虚拟屏 swipe/输入 abc 后全行仍有色 |
| 清理 | ✅ 自建 HLFFA/HLFFW 已删，scrcpy jar 已删，主屏前台未变 |

未验：大文件（>2000 行）首帧仍走 worker，未测；用户实机
手感（打开一瞬间）待用户确认。判定脚本
TieHuxer/tools/vd-highlight-ff.py（hlff 场景）。
