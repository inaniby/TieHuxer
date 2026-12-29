# UI 修复轮 2026-12-18 14:01–14:06 用户截图五项

主机 467 checks 0 failures（156+203+28+51+29）。双包 v1+v2+v3 全签：
- TieHuxer-debug-8d3c0989.apk 24,344,228 B md5 8d3c098993607874e0ccfad52fb7232b
  sha256 34b724f9e91e288137f66d4508756602ed9904fcb0f9b93fe79174b593f5c29c
- TieHuxer-noribbon-3ccc7204.apk 22,353,572 B md5 3ccc72045ff66dcbb131ae8937d316dc
  sha256 ed02c0c1097120f08b1a636c15bf8dd43366ffc82dd305321c650e1129f40578
载荷 REUSE_PAYLOAD 复用已发货 c1430c4 二进制。

## 1. 选择方式三项居中
原版帧 r1_fab_menu 像素量测：三项文字中心 ~205dp（411.4 宽），确为居中；
UI-019「左排 x91」是缩放帧误读。三行改回居中 SheetRow，删 SheetRowLeft；
同族底部表（主题/分列数/未保存）本就 SheetRow 居中。UI-ALIGN-AUDIT UI-019 已更正。

## 2. FAB/波浪深色白边
用户帧边缘亮度 ~33 对底栏 surface 17，线沿凹口弧。深色去掉底栏
DrawPathShadow（黑影在黑底不可见），FillPath 后以 surface 色 1.5dp
StrokePath 盖 AA 毛边。待真机像素复验。

## 3. 中央菜单图标统一红 + 浅色卡片对比
web/plugin_install/donate 图标 currentColor 未染色（浅黑/深灰黑）。
红色 #ff000b 烘进 SVG（Tint 会压平多色调：plugin_install 粉插头、
web 浅盘），ticket 保留自有配色，关闭罗盘染主色。
浅色：背景压暗 0.08 黑使底 229、卡 230 不可分；改白 0.08 提亮，
trans_main alpha 0x99→0xB8（卡 ~237 对底 ~248，原版 r4 卡 237/底 249），
边框 0x99D9D9D9。深色 trans_main alpha 0x70→0xE6（卡 ~32，原版 r2 32-35，
原 15）。

## 4. 顶栏左间距
BackBar：左 pad 8→10.65，箭头墨迹对齐 14.9 页面边距（原 13.8）；
分隔线 Padding 挂 2 宽 frame 被吞、标题 x~64（原版 73.9），改显式
spacer 8+2+8。创建流 create_back_bar 重复实现统一到 BackBar。
主页标题本就 14.9；编辑器汉堡槽 [0,41.9] 居中与原版一致，未动。

## 5. 底栏设置齿轮字形
齿轮 SVG 内有不透明黑盘盖住内圈/辐条，且底栏 Tint 压平成实心。
删黑盘（环内透背景，原版形态）、红色烘进 SVG，底栏设置/登录
（自带红）不再 Tint。五图标其余：罗盘/问号/拼图单色字形与原版一致，
头像自带红。

## 待真机判定（阻塞）
remote-storage 上传无缎带包审批超时未执行，未擅自重试。
批准后：上传 TieHuxer-noribbon-3ccc7204.apk → file.fetch 核 sha 装机 →
虚拟屏深浅两档判：选择方式三项中心、波浪边缘亮度、中央菜单图标红
像素+卡/底色差、顶栏墨迹 x、齿轮环内透底。只动自建项目不抢主屏。
