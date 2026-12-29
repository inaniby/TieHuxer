# SweetLine 2.0 升级 + 高亮完整性 + 编辑器双指 + 插件 SDK 绳包（2026-12-19）

极简判定表。非 git 仓库，未建分支、未推送；旧克隆
`~/workspace/projects/SweetLine` 未动。

## 判定表

| 项 | 结果 | 证据 |
|---|---|---|
| 主机探针新引擎+新 tiecode.json | ✅ | compile OK name=tiecode；坏 JSON 抛 SyntaxCompileError（已捕获） |
| 旧 JSON 在新引擎 | ✅ 能编 | 仍成对换新 JSON（delimited 原语） |
| 高亮差分旧 vs 新（样本+网页模板） | ✅ | 逐 token 一致；唯一差异 emoji 行：新 UTF16 字符串长 8 vs 旧码点 7，后续列 +1（修正） |
| 100 万行计时（主机 x86-64 -O2，50.8MB） | ✅ | 旧：跳尾 12.1s、首行 patch 62ms；新：跳尾 APPROXIMATE 2.0ms、EXACT 19.1s、patch 1.1ms、建文档 205ms |
| provider 改写 2.0 API | ✅ | Engine/registerStyle/compileJson+catch、createDocumentAnalyzerByName、analyzeRange/patchAndAnalyzeRange/analyzeIndentGuides/analyzeBracketPairs 值语义、显式 UTF16、max_line_bytes=0、APPROXIMATE 首帧（settled 且窗口化/小文件 EXACT） |
| CMake/资源 | ✅ | TIEHUXER_SWEETLINE_DIR 指 research 新克隆（非 CACHE，防旧 build 目录静默指旧版）；resources tiecode.json 换新（md5 7dafe644…，包内同） |
| 窗口化/横滑/首帧 workaround | ✅ 保留 | large_file 策略、app.cpp ScrollChanged 守卫、400ms kick（另加 1500ms 第二 kick） |
| 高亮只前几行（视频）根因 | ⚠️ 定性 | 引擎新旧全行 token 齐（主机差分）；首请求 visible 仅几行时 CE ReplaceRange 批次把 visible 外 span 全丢，视口长大无 resize/scroll/edit 不再请求。修：分析扩到 visible±128 行（≤1024 行全文件）+ syntax/overlay 等改 ReplaceAll（批次不按 visible 裁剪）+ 第二 kick |
| 主机 checks | ✅ 643 | core 199 + plugin 260 + script 44 + terminal 31 + tie_lib 80 + build_log 29，0 failures（原 624，新增 pinch 路由 8 + SDK 绳包 11） |
| 双包全签 md5 名 | ✅ | debug TieHuxer-debug-637c40fd.apk 25,107,106B；无缎带 TieHuxer-noribbon-5aa10415.apk 23,018,146B；apksigner --min-sdk-version 18 v1/v2/v3 全 true |
| 真机虚拟屏高亮逐行 | ✅（2f939382 包） | 网页模板 10 个可见文本行带饱和像素 509–3813 全 ≥15，含最深可见行；编辑后仍全行有色。注：637c40fd 包（含 SDK 绳包）判定待 gadget 恢复后补跑，见下 |
| 真机补全 | ⚠️ 部分 | 输入 x. 后编辑器存活、无崩溃；补全弹窗未在 dump 中证实，不冒充通过 |
| 真机大文件跳尾/横滑 | ⏳ 待补 | gadget-6032cf 判定中途掉线（offline），脚本 vd-sl2.py sl2big + vd-hscroll.py 已备，恢复后跑 |
| Lib-CodeEditor 上游 | ✅ 有更新 | fa275be → origin/main 2465fc4（2026-12-18，8 提交）；含 preview 升 SweetLine v2（a20bfb5，LineSource+APPROXIMATE+三段投递）、decoration/layout 优化；公开 API 仅新增 FromFileReference。横滑/首帧无明确修复提交，workaround 不撤。探针：worktree /tmp/sl2/Lib-CodeEditor-new 独立 build 目录编译 ✅ 出包 TieHuxer-debug-cenew-a8eaf31b.apk 25,143,970B（未装真机）；本地克隆仍停 fa275be 未切换 |
| 编辑器双指缩放 | ✅ 代码+主机探针 | Java nativePinch(scale,ended,中心Y比例) → app.cpp 路由：终端页/终端面板区→终端字体，编辑器区→编辑器字体，clamp 8–32sp，松手持久化 Settings，探针 editor_pinch/editor_font。注入验不了双指，**需实机捏合确认** |
| 插件 SDK 绳包 | ✅ 代码+主机探针 | 打开插件工程同步物化 绳包/插件SDK/{lib.json,源代码/宿主接口.t,文档/公开接口.md,文档/脚本子集.md,示例/main.t,README.md} 并登记启用（.tiecode/libs.txt）；lib.json version=sdkVersion，版本不符自动刷新内容；打包时亦刷新，绳包不进 .rmx。真机判定脚本 sl2sdk 已备，待 gadget 恢复 |

## 改动文件

- TieHuxer/src/editor/sweetline_provider.cpp（2.0 改写+扩范围/ReplaceAll）
- TieHuxer/CMakeLists.txt、resources/raw/syntaxes/tiecode.json
- TieHuxer/src/app.cpp（第二 kick、pinch 路由/JNI、插件 SDK 物化）
- TieHuxer/platform/.../MainActivity.java（nativePinch）
- TieHuxer/src/terminal/terminal_page.{h,cpp}（ApplyTerminalPinch 出口）
- TieHuxer/src/core/pinch_routing.h（新）、project_store.cpp（字号 clamp）
- TieHuxer/src/core/tie_lib.{h,cpp}（EnsurePluginSdkLib）、
  plugin_sdk_content.h（新，生成自 plugin-sdk/+PUBLIC-API.md）、
  plugin_project.cpp（打包刷新 SDK 绳包）
- tests：core_tests +8、tie_lib_tests +11；tools/run-tests.sh 补 tie_lib 链接
- TieHuxer/tools/vd-sl2.py（新判定脚本：sl2/sl2big/sl2sdk，逐行像素）

## 待办（明说）

1. gadget 恢复后：装 637c40fd，跑 vd-sl2.py sl2（复核）/sl2big/sl2sdk +
   vd-hscroll.py，清理自建项目（脚本 finally 已清）。
2. 编辑器/终端双指实机捏合各一次（看 editor_font/terminal_font 探针）。
3. Lib-CodeEditor 是否切到 2465fc4：探针编译过后再定，未擅自切换共享克隆。
4. 第二步 LineSource 去窗口化未做（按评估分两步）。
