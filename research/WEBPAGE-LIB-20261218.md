# 网页基本库（2026-12-18）

用户 21:11 定先做网页基本库。

## 原版实物

- 模板 `webpage_default.zip`：`.gitignore` + 空 `绳包/` + `源代码/初始代码.t`；
  入口 `类 启动页 : 网页`，`@布局配置([[根布局=真,布局方向="横向"]]) 变量 弹性布局1 : 弹性布局`，
  两按钮 `内容="测试"/"测试2"`，`事件 启动页:创建完毕()`。原版 .gitignore 误写
  `/绳包/安卓基本库`，我们写 `/绳包/网页基本库`。
- `网页基本库.tlb` 3,118 B：lib.json（网页运行时基本库 1.0 书契项目团队）+
  `源代码/结绳_基本类型.t` + `源代码/网页_基本组件.t` + mapping base/flex/form.prm。
  API 参考其名，不抄其 code 嵌入 JS 实现。

## 编译器侧

分支 `stdlib-t-webpage` @ `b8fb8c1`（基底 main fe4f4d5，worktree
`~/workspace/aster-adapt-t/p1-work/webpage`，未推送，未合 main）。
`stdlib-t-webpage/`：基本类型.t / 基本组件.t / 工具.t + README。
`aster build-t --web <file.t>... -o build/index.html` 单文件 HTML/JS，
不支持形态 fail-closed 具名。`tools/check-t-web.sh` 全 PASS（node 假 DOM 实跑、
5 负例、旧二进制拒绝 --web 旧败新过）。

API：对象/文本/逻辑型/整数/长整数/小数/单精度小数/字符；组件（内容/ID/样式/
外边距系/内边距系/宽度/高度/被单击/单击/改变/输入/焦点事件）、区域布局 div、
段落布局 p、弹性布局 flex（布局方向）、表单布局 form（提交地址/方式/提交）、
按钮、一至六级标题、水平线、图片框（图片地址）、超链接（链接地址）、
文本框/密码框/单选框/多选框（选中）/文件上传框/重置按钮/提交按钮、网页
（创建完毕/弹出提示/标题）；扩展：控制台.输出/输出行/输出错误/输出错误行、
网页工具.弹出提示。

语义差（README 明示）：整数除法为 JS 浮点；控制台输出无换行语义差。

## 宿主侧

- 网页模板创建接通（原先未知模板拒绝），入口为原版形态。
- 打开网页工程后台物化 `绳包/网页基本库/源代码` + lib.json 登记启用；
  构建优先工程副本、无副本回退载荷，工程副本不重复进文件清单。
- 运行：网页工程走 BuildTarget::Webpage，`aster build-t --web` 产
  `build/index.html`，成功后 WebView 预览 file:// 产物。
- 载荷守卫：stdlib-t-webpage 缺失/无 .t/无 ASTER-READY 拒绝打包，
  REUSE_PAYLOAD 同守卫；`ASTER_WEB_SRC` 可指分支 worktree。
  本轮载荷 aster=b8fb8c1，网页库 3 个 .t。

## 包与测试

- 主机 514 checks 0 failures（182+206+28+69+29）。
- debug `TieHuxer-debug-16f5fc42.apk` 24,795,810 B
  sha256 ba34a3182bbc0be791de708fef054581964522fcd4dfd6ccdbf71e70a213a6a1
- 无缎带 `TieHuxer-noribbon-cc95a48e.apk` 22,772,386 B
  sha256 2849a2b9e9c348fd3b7dccaaac99d2d1f28af51d57865dd3812a567b58296d9f
- v1+v2+v3 全签（apksigner --min-sdk-version 18 三项 true）。

真机判定见下（补记）。

## 收尾补记（23:44）

- 真机两轮修复：UI 创建守卫放行 tiecode.web；工程绳包副本
  基本库识别（编译器 b2ee741，check-t-web 新增绳包副本用例）。
  新建/物化/构建真机 PASS（index.html 4,156 B）。
- 预览 file:// 两路（/sdcard、私有目录）均 ERR_ACCESS_DENIED，
  改 LoadHtml 直载；预览两按钮真机未判定（gadget 失联，
  vd-web2.py 已备，恢复重跑）。
- 创建表单字段全部插件声明（用户 23:09/23:12）：ProjectTypeDecl
  create_fields[] schema（key/label/kind text|template/default/
  required），manifest 解析+序列化+校验，宿主零硬编码字段只渲染；
  内置安卓/网页/Linux 同声明。PUBLIC-API §3.1 已同步。
  真机三类型字段 PASS（安卓模板+三字段、网页两字段预填我的网页、
  Linux 单字段预填我的Linux工程）。
- 主机 515 checks 0 failures。现行双包 debug-3044701e
  sha256 f86f669a…、noribbon-3af1c45a sha256 e63eb02d…（已装机）。
- SweetLine 2.0.0 评估见 SWEETLINE-2.0.0-EVAL.md：建议单独分支
  升级、provider 改写，横滑不修；新版代码编译探针待用户批准。
