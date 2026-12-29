# 决策清单

状态：已定 = 用户已拍板；待批 = 带推荐等用户点头。P0 按推荐先行、
可回退的已在工程中落地并注明。

## 已定

- **D-1 包名 `com.inanib.aster`**（用户 2026-12-16 定，取代短暂定的
  cn.aster.ide）。依据：用户自有域名 inanib.com 倒写。工程/manifest/
  Java 壳/BuildConfig/数据目录已全部切换，与原版 com.tiecode.develop
  可共存对照。
- **D-2 Aster .t 编译器接入形态**（用户 2026-12-16 23:58 全按推荐
  批准）：推荐 (b) aster 作 arm64 PIE 可执行文件以 lib*.so 打进
  jniLibs、extractNativeLibs=true、nativeLibraryDir exec，
  CompilerService 封装 one-shot→常驻子进程（评估见
  research/COMPILER-ASSESSMENT.md）。连带批准：约 24MB 级载荷预算
  （android.jar 9.5MB 为大头，是否瘦身/首启下载）、extractNativeLibs
  代价、aster 侧增量（release 签名参数、结构化诊断、complete-t、
  格式化）排期。P0 接口桩不推翻骨架。
- **D-3 原版资源复用范围**（2026-12-16 先定授权前只作 reference；
  **2026-12-17 用户转述结绳作者允许使用原版资源，授权已拿到**）：
  原版图标、启动图、模板预览图、欢迎 Lottie 动画、编辑器主题
  `.ref` 可直接进 APK 做像素级还原，P1 完善轮已实施（来源表见
  research/ORIGINAL-ASSETS.md，提取脚本
  TieHuxer/tools/extract-original-assets.py）。范围以界面素材为限：
  仍不搬原版代码/DEX/`libtiec_shared.so`；超出界面素材须先停下
  报告。SweetLine tiecode.json 继续用上游版（与原版逐字节一致）。
- **D-4 工程元数据格式**（用户 2026-12-16 23:58 全按推荐批准）：
  原版 project.json 位置/格式未证实。推荐：P0 用自有 project.meta
  占位；拿到原版新建工程真机样本后对齐格式，保证工程目录互读。
- **D-5 项目存储位置**（用户 2026-12-16 23:58 全按推荐批准）：
  应用私有目录（P0 现状）vs 共享外部目录（原版行为，需
  MANAGE_EXTERNAL_STORAGE）。推荐：P1 迁共享目录（如
  /sdcard/Tiecode 或自有目录名待定）以便与原版互读、用户可备份；
  权限申请流程照原版。**P1 实施定为 /sdcard/AsterIDE。**
- **D-6 产品名与签名**（用户 2026-12-16 23:58 全按推荐批准）：
  应用显示名 P0 暂用「结绳」（与原版一致便于对照）；正式产品名、
  图标、release keystore、渠道待定。推荐：对照期保持同名，发布前
  再定；签名沿用 v1+v2+v3 全签红线。
- **D-7 编辑器路线：HuxerUI 官方 Lib-CodeEditor + SweetLine 高亮**
  （用户 2026-12-16 定，取代原自绘推荐）。Lib-CodeEditor
  （org.huxerui.lib.codeeditor，本地克隆 ~/workspace/projects/Lib-CodeEditor
  HEAD 238c0cd）以 huxerui_use_library 本地路径接入；SweetLine 1.3.2
  （MIT，本地克隆 d4b0d08）以 FetchContent SOURCE_DIR 本地接入、静态库
  链接，构建不联网。语法规则用上游 syntaxes/tiecode.json（与原版 APK
  assets/sweetline/tiecode.json 逐字节一致，sha256 89dca728…），随包
  resources/raw/syntaxes/，不从 APK 提取。登记两项未定/缺口：
  ① Lib-CodeEditor README 写 "Component code license is pending"，
  组件许可未定，正式发布前须向作者确认（SweetLine 上游 MIT 无此问题）；
  ② .tly 布局语法规则上游 SweetLine 没有（原版 APK 有 tly.json），
  .tly 文件暂无高亮，后补自写规则或等上游。
- **D-8 深色模式触发**（用户 2026-12-16 23:58 全按推荐批准；
  **2026-12-17 P1 对比轮修订**）：原版实测自有「夜间模式」开关为开、
  系统夜模式关时仍深色，默认是暗色而非跟随系统。修订：首次默认
  深色，设置「外观」组夜间模式开关接深/浅，软件主题选择里保留
  「跟随系统（自有）」档。用户本轮要求一比一，此项按原版。
- **D-9 工程目录名**（用户 2026-12-16 23:58 全按推荐批准）：
  工作区 tiecode-huxerui/、工程 TieHuxer 为占位名。推荐：产品名
  定后一并改名，P0 不折腾。

## 待批（带推荐）

（无）
