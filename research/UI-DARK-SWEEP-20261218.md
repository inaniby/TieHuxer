# 深色逐页像素扫查（2026-12-18）

包：TieHuxer-noribbon-f37492b2.apk（已装真机）。虚拟屏
1080x2400/420，脚本 tools/vd-dark-sweep.py 分 A/B/C 三段
+ D 段补判（编辑菜单/运行配置）+ E 段（文件树长按 adb
swipe）。判定一律像素证据（mean/nonbg/bright/red + 覆盖层
下层区域 std + 帧差），不只看 bounds。扫查前 App 为深色
（home lum 9.2），结束切回深色；自建 DarkProbeB 已清理，
用户项目（1、我的应用2）未动，主屏 Aura 未抢占。

## 像素数据

| 帧 | bg | mean | nonbg% | bright% | red | 备注 |
|---|---|---|---|---|---|---|
| dark_home | (0,0,0) | 7.1 | 2.78 | 0.98 | 3193 | |
| dark_sheet 选择方式 | (0,0,0) | 8.2 | 7.05 | 0.41 | 0 | 上层区 std 17.2，下层主页透出 |
| dark_create 创建工程 | (16,16,16) | 23.3 | 7.49 | 1.74 | 14507 | 表单+红钮绘制 |
| dark_type_dropdown | (16,16,16) | 25.3 | 8.59 | 2.60 | 14507 | 左侧表单区 std 46.6 |
| dark_templates 选择模板 | (24,24,24) | 81.6 | 84.31 | 30.36 | 0 | 白色名称条为原版形态 |
| dark_center_menu 中央菜单 | (0,0,0) | 12.0 | 11.89 | 0.49 | 303 | backdrop std 14.1 |
| dark_settings 设置 | (0,0,0) | 19.4 | 5.62 | 2.80 | 2760 | |
| dark_docs 文档 | (0,0,0) | 2.2 | 0.49 | 0.21 | 0 | body 空白为 UI-022 登记（WebView 未接入），顶/底栏有像素 |
| dark_plugins 插件 | (0,0,0) | 19.3 | 6.10 | 3.46 | 218 | |
| dark_project_menu 项目长按 | (0,0,0) | 18.7 | 7.89 | 5.66 | 3189 | |
| dark_editor 编辑器 | (37,37,37) | 35.1 | 16.43 | 0.39 | 210 | |
| dark_drawer 抽屉 | (16,16,16) | 18.1 | 1.20 | 0.56 | 72 | scrim 区 mean 22.1 std 0.7（压暗编辑器，非不透明盖） |
| dark_edit_menu2 编辑菜单 | (37,37,37) | 34.4 | 27.55 | 1.13 | 210 | D 段，dump 有「重做」 |
| dark_dots_menu 三点菜单 | (37,38,35) | 34.2 | 30.46 | 1.32 | 210 | 与编辑器帧差 14.19% |
| dark_runconfig2 运行配置 | (19,19,19) | 19.9 | 2.27 | 0.59 | 0 | D 段，dump 有「正式打包运行」 |

## 探针修正记录

- C 段首轮 edit_menu/runconfig 帧与编辑器帧差 0.00/0.01%：
  抽屉 scrim 点按未关抽屉，后续点按被 scrim 吃掉，菜单
  实际未打开——探针问题，非产品。D 段在干净编辑器状态
  重判，两菜单均打开且像素/dump 双证。
- 文件树长按：scrcpy hold（1.4s/1.8s，多行多 x）与
  adb input swipe 1600ms 长按均打不开菜单
  （TREE_MENU_UNJUDGED）。探针注入方式问题或产品长按
  手势未触发，未定性；新建文件弹窗随之未判定。

## 同族 Stack 覆盖审计

创建页图标层已修（Background Transparent，
UI-CREATE-PAINT-FIX.md）。其余覆盖层像素证据：选择方式
表上层区 std 17.2、中央菜单 backdrop std 14.1、类型
下拉左侧 std 46.6、抽屉 scrim 为压暗均匀层、编辑/三点
菜单与运行配置表均绘制且下层帧差合理。静态核对：
BottomSheetOverlay scrim 与中央菜单 backdrop 均带 alpha
Background。未发现第二处不透明盖下层，无代码改动。

## 未判定

- 文件树长按菜单 / 新建文件弹窗：两种注入长按均未打开，
  未判定（同前轮）。其余页面深色像素全部判定。
