# 创建工程页表单不绘制修复（2026-12-18）

用户截图：创建工程页深色（1000554685）与浅色（1000554686）
都只有粉色立方体，工程类型/字段/创建钮全看不见。不是颜色
问题，是内容未绘制；上一轮 bounds 判定误报（semantics 正确
不等于像素绘制）。

## 复现（虚拟屏，1307fbea 包）

`tools/vd-create-probe.py`：bounds 全部正确（工程类型
[39,419][273,469]、创建 [53,1445][1028,1563] 等），但帧像素
表单区非背景像素 0、红色像素 0。布局/语义对，绘制空。

## 二分（SKIP_PAYLOAD 探针包，像素判定）

| 变体 | 改动 | 结果 |
|---|---|---|
| A | 恢复中间层 Column Grow | ❌ 仍空 |
| B | 去图标覆盖层 + 去表单圆角 + 去尾 Spacer | ✅ 绘制恢复（红 32354） |
| C | 加回图标层+圆角，只去 Spacer | ❌ 空（Spacer 无辜） |
| D | 保留图标层，去圆角 | ❌ 空（圆角无辜） |
| E | 全部恢复 + 图标层加 Background Transparent | ✅ 绘制恢复（红 32349） |

根因：Stack 上层图标 Column 无 Background 时不透明绘制
surface，盖住下层表单。已记 HUXERUI-ISSUES.md。

## 修复

`src/app.cpp` 创建页图标覆盖层 Column 加
`Background{Color::Transparent()}`（注释标明承重，勿删）；
中间层 Grow 保留（变体 A 形态，无害且与修复前一致）。
同族审计：其余 Stack 覆盖层（底部表/中央菜单/菜单族）由
深浅两档像素扫查覆盖（tools/vd-darklight-sweep.py），
判定须像素证据，不再只看 bounds。

## 判定

（双包与深浅扫查结果见交付汇报）

- 主机 467 checks 0 failures（156+203+28+51+29）。
- 双包 v1+v2+v3 全签：debug TieHuxer-debug-850613de.apk
  24,344,228 B md5 850613ded2c78bc5a735a95b67bdae39 sha256
  f6b8c7ee…；无缎带 TieHuxer-noribbon-f37492b2.apk
  22,353,572 B md5 f37492b2f39dd26db380a8535562d653 sha256
  29580bad…（已装真机，载荷复用 c1430c4 暂存，
  build-apk.sh 新增 REUSE_PAYLOAD）。
- 浅色全页像素扫查（vd-darklight-sweep 浅色段）：主页/选择
  方式/创建（nonbg 7.93% 红 14218）/类型下拉/模板/中央菜单/
  设置/文档/插件/编辑器/抽屉/三点菜单均有绘制像素。
- 深色：扫查脚本主题入口写错（软件主题表无入口 UI-034，
  实际是夜间模式开关）且 300s 超时截断，深色段帧实为浅色，
  不作数。改聚焦探针 vd-dark-create.py 点开关本体：
  dark_create form_bg (16,16,16) form_nonbg 42345 红 32348；
  light_create form_bg (253,253,253) form_nonbg 44161
  红 32349。深浅创建页均恢复。主题已切回浅色，
  DLProbeA 已清理，用户项目（1、我的应用2）未动，
  主屏 Aura 未抢占。
- 未判定：深色其余页面逐页像素（浅色已扫、深色只验创建页
  + 设置切换帧）；文件树长按/新建文件弹窗仍未判定（同前）。
