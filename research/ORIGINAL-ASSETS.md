# 原版界面素材来源表（D-3 授权）

- 授权：用户 2026-12-17 转述结绳作者允许使用原版资源。范围以
  界面素材为限：图标、启动图、模板预览图、欢迎 Lottie、编辑器
  主题 `.ref`。不搬原版代码/DEX/`libtiec_shared.so`。
- 来源：原版 APK `~/workspace/user/files/host_develop_5_ushs.apk`
  （`com.tiecode.develop` 4.7-alpha2）。
- 提取：`TieHuxer/tools/extract-original-assets.py <apk> <aapt2>`。
  矢量 drawable 经 aapt2 xmltree 转 SVG（主题填充转
  `currentColor` 供 tint，`@color` 解析色值）；栅格取最高密度
  变体；Lottie/模板/`.ref` 字节复制。
- 共 58 个文件，未压缩 2,168,282 B；其中
  `welcome_page2.png` 出包前由 1311px 原图缩放至 788px 宽
  （227,957 -> 97,401 B），实际进包素材约 2,037,726 B 未压缩。
- 启动图标另复制一份到
  `platform/android/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png`
  （同 `resources/images/ic_launcher.png`，26,162 B）。

## 未提取项及理由

- `assets/anim/welcome2.json`（1,010,485 B）：原版 layout 中
  `visibility=invisible`，代码是否切换未知；免 1MB 死重暂不进包。
- `assets/anim/day2night.json`（196,692 B）：深色切换弹窗未实现。
- 话题/热榜 selector 的 selected（`_new`）PNG：3471x3471、两张
  合计约 612KB，只为 30dp 槽位；只留 common 态。
- `welcome_selfmade.json` 为 P1 自制欢迎动画，保留作回退，不进
  原版来源表（仍在 resources/raw/anim/，2.2K）。

## Lottie 兼容性（Lib-Lottie：矢量关键帧；表达式/外置图片/字体不支持）

- `welcome.json`、page1、page3、page4：纯矢量，真机帧差证明在播
  （page1 diff 4.07、page3 4.34、page4 1.10，0.7s 间隔灰度均差）。
- `welcome_page2.json`：9 层全为内嵌图片层，真机黑帧（Lib-Lottie
  忽略图片层）；改为提取其内嵌 PNG 静态显示，不再打包该 JSON。
- `welcome_page5.json`：含 1 处 `loopIn()` 表达式，预计被忽略，
  靠 iterations=0 整段循环；真机画面为红色块面+图标叠加，
  帧差 0.48（小幅变化），与原版逐帧一致性未判定。
- 顶部 `welcome.json` 真机仅右上角小图形可见，是否与原版一致
  未判定（原版欢迎页未截到对照）。

## 来源表

| 工程内路径 | 原版来源 | 字节 | sha256 前12 |
|---|---|---:|---|
| `resources/images/ic_search.svg` | drawable/ic_search (res/W81.xml, vector->SVG) | 388 | 802fb102cd61 |
| `resources/images/ic_arrow_right.svg` | drawable/ic_arrow_right (res/FN.xml, vector->SVG) | 150 | 3c486957abc2 |
| `resources/images/ic_arrow_down.svg` | drawable/ic_arrow_down (res/2d.xml, vector->SVG) | 162 | 76205b4ad923 |
| `resources/images/ic_arrow_to_right.svg` | drawable/ic_arrow_to_right (res/CA.xml, vector->SVG) | 481 | 01960f153c46 |
| `resources/images/ic_main_bottom_menu_add.svg` | drawable/ic_main_bottom_menu_add (res/BO.xml, vector->SVG) | 341 | 44fb6288f1bb |
| `resources/images/ic_main_bottom_menu_compass.svg` | drawable/ic_main_bottom_menu_compass (res/Wr.xml, vector->SVG) | 523 | d6df3d403178 |
| `resources/images/ic_main_bottom_menu_help.svg` | drawable/ic_main_bottom_menu_help (res/79.xml, vector->SVG) | 936 | fc07305bed21 |
| `resources/images/ic_main_bottom_menu_plugin.svg` | drawable/ic_main_bottom_menu_plugin (res/Jf.xml, vector->SVG) | 1608 | 5bacd17d2e47 |
| `resources/images/ic_main_bottom_menu_setting.svg` | drawable/ic_main_bottom_menu_setting (res/yW.xml, vector->SVG) | 2366 | 4f563eeef089 |
| `resources/images/ic_main_bottom_menu_user.svg` | drawable/ic_main_bottom_menu_user (res/XM.xml, vector->SVG) | 688 | e00cfcf6dd0c |
| `resources/images/ic_main_bottom_menu_web.svg` | drawable/ic_main_bottom_menu_web (res/AT.xml, vector->SVG) | 3044 | 7f300d6ac348 |
| `resources/images/ic_main_bottom_menu_donate.svg` | drawable/ic_main_bottom_menu_donate (res/-n.xml, vector->SVG) | 1086 | 0c967255dd87 |
| `resources/images/ic_main_bottom_menu_plugin_install.svg` | drawable/ic_main_bottom_menu_plugin_install (res/l-.xml, vector->SVG) | 2720 | 1a1e417e0fbd |
| `resources/images/ic_domain_menu.svg` | drawable/ic_domain_menu (res/NO.xml, vector->SVG) | 594 | 7d1bf634d8b6 |
| `resources/images/ic_domain_run.svg` | drawable/ic_domain_run (res/DU.xml, vector->SVG) | 135 | 9e3e770808f0 |
| `resources/images/ic_domain_edit.svg` | drawable/ic_domain_edit (res/WJ.xml, vector->SVG) | 245 | bc6858052d36 |
| `resources/images/ic_domain_dots.svg` | drawable/ic_domain_dots (res/jf.xml, vector->SVG) | 470 | d0177a8ffbd9 |
| `resources/images/ic_domain_config.svg` | drawable/ic_domain_config (res/hL.xml, vector->SVG) | 566 | 36f9d7c80309 |
| `resources/images/ic_domain_menu_save.svg` | drawable/ic_domain_menu_save (res/uy.xml, vector->SVG) | 316 | c278562d24d8 |
| `resources/images/ic_edit_operation_undo.svg` | drawable/ic_edit_operation_undo (res/rV.xml, vector->SVG) | 326 | 787f29191976 |
| `resources/images/ic_edit_operation_find.svg` | drawable/ic_edit_operation_find (res/7P.xml, vector->SVG) | 610 | eb5f995d4bab |
| `resources/images/ic_tab_close.svg` | drawable/ic_tab_close (res/Gk.xml, vector->SVG) | 274 | 7e70e87d7b1e |
| `resources/images/ic_project_type_default.svg` | drawable/ic_project_type_default (res/-j.xml, vector->SVG) | 1100 | 868d2ecddf6c |
| `resources/images/ic_directory.svg` | drawable/ic_directory (res/3q.xml, vector->SVG) | 536 | 6146958aa168 |
| `resources/images/ic_file_text.svg` | drawable/ic_file_text (res/eQ.xml, vector->SVG) | 446 | e8fa16a8f15f |
| `resources/images/ic_file_unknown.svg` | drawable/ic_file_unknown (res/xn1.xml, vector->SVG) | 517 | 8bc2f52e35f3 |
| `resources/images/ic_file_layout.svg` | drawable/ic_file_layout (res/Ge.xml, vector->SVG) | 1711 | aba3265bc220 |
| `resources/images/ic_file_json.svg` | drawable/ic_file_json (res/F7.xml, vector->SVG) | 2560 | 5ef6a9f53a56 |
| `resources/images/ic_file_xml.svg` | drawable/ic_file_xml (res/sz.xml, vector->SVG) | 2159 | 391fe133ad7e |
| `resources/images/ic_file_zip.svg` | drawable/ic_file_zip (res/R7.xml, vector->SVG) | 860 | fc908dfdae72 |
| `resources/images/ic_file_png.svg` | drawable/ic_file_png (res/fH.xml, vector->SVG) | 795 | 7402d2b86cea |
| `resources/images/ic_file_markdown.svg` | drawable/ic_file_markdown (res/e7.xml, vector->SVG) | 424 | d39c82946e14 |
| `resources/images/ic_file_java.svg` | drawable/ic_file_java (res/aB.xml, vector->SVG) | 2557 | 4217e6d07214 |
| `resources/images/ic_file_gitignore.svg` | drawable/ic_file_gitignore (res/rj.xml, vector->SVG) | 679 | e7adef69eef0 |
| `resources/images/ic_splash.png` | drawable/ic_splash (xxxhdpi res/At.png) | 24995 | 74f80f450212 |
| `resources/images/ic_splash_land.png` | drawable/ic_splash_land (xxxhdpi res/b8.png) | 16272 | a6445c0500f2 |
| `resources/images/ic_main_project_empty.png` | drawable/ic_main_project_empty ( res/pi.png) | 22495 | 2d66c7449967 |
| `resources/images/ic_content_no_file.png` | drawable/ic_content_no_file ( res/vx.png) | 16796 | 16aa9ae4d90a |
| `resources/images/ic_box_blue.png` | drawable/ic_box_blue ( res/-Y.png) | 1038 | 9b6dca7ac1dd |
| `resources/images/ic_box_green.png` | drawable/ic_box_green ( res/cW.png) | 2810 | 83c28149bc27 |
| `resources/images/ic_box_light_blue.png` | drawable/ic_box_light_blue ( res/dR.png) | 1038 | 03d42b899fe3 |
| `resources/images/ic_box_pink.png` | drawable/ic_box_pink ( res/Dg.png) | 1038 | af8ca4e880d4 |
| `resources/images/ic_box_red.png` | drawable/ic_box_red ( res/1d.png) | 1038 | b4a326bedf13 |
| `resources/images/ic_main_top_topic_common.png` | drawable/ic_main_top_topic_common ( res/oN.png) | 228623 | dedbc6e2b1d9 |
| `resources/images/ic_main_top_hot_common.png` | drawable/ic_main_top_hot_common ( res/VA.png) | 241141 | ee3131d97bc3 |
| `resources/images/ic_launcher.png` | mipmap/ic_launcher (xxxhdpi res/o-.png) | 26162 | 84e6c8e9ec6e |
| `resources/raw/anim/welcome.json` | assets/anim/welcome.json | 7944 | 0dc3d421159c |
| `resources/raw/anim/welcome_page1.json` | assets/anim/welcome_page1.json | 697026 | cf5b70dc5be2 |
| `resources/raw/anim/welcome_page3.json` | assets/anim/welcome_page3.json | 186442 | 34349c1b6bb2 |
| `resources/raw/anim/welcome_page4.json` | assets/anim/welcome_page4.json | 122106 | 3cf0395dc6f7 |
| `resources/raw/anim/welcome_page5.json` | assets/anim/welcome_page5.json | 273117 | 9101ceb7365c |
| `resources/raw/themes/editor-light.ref` | assets/themes/editor-light.ref | 1766 | 2b1020e560cb |
| `resources/raw/themes/editor-dark.ref` | assets/themes/editor-dark.ref | 1764 | 9ab60678b1d2 |
| `resources/images/tieapp_default.png` | assets/templates/project/android/tieapp_default.png | 2051 | 29c76bf89847 |
| `resources/images/tieapp_new_default.png` | assets/templates/project/android/tieapp_newuser_default/tieapp_new_default.png | 9352 | 1cf5fb5b327e |
| `resources/images/tieapp_old_default.png` | assets/templates/project/android/tieapp_olduser_default/tieapp_old_default.png | 9352 | 1cf5fb5b327e |
| `resources/images/tieapp_old_md.png` | assets/templates/project/android/tieapp_olduser_md/tieapp_old_md.png | 13586 | ad2721af9c15 |
| `resources/images/welcome_page2.png` | assets/anim/welcome_page2.json embedded image asset（788px 宽缩放） | 76057 | 96598989dff1 |

共 58 个文件，2168282 B（未压缩）。

## P1 对比轮新增（2026-12-17，STATIC-DIFF §10）

提取脚本 VECTORS 扩展 19 张：中央菜单导入票据、查找条四图标、
编辑器菜单图标族、长按菜单图标。`welcome_page2.png` 本轮重提取后
再次缩放至 788px 宽（76,057 B，上表已更新）。

| `resources/images/ic_main_bottom_menu_ticket.svg` | drawable/ic_main_bottom_menu_ticket (vector->SVG) | 2114 | 3ffb5c2d502f |
| `resources/images/ic_ignore_case.svg` | drawable/ic_ignore_case (vector->SVG) | 933 | bdd8ec7e5aee |
| `resources/images/ic_regex.svg` | drawable/ic_regex (vector->SVG) | 466 | bf3ea5670e18 |
| `resources/images/ic_find_prev.svg` | drawable/ic_find_prev (vector->SVG) | 159 | d463ec8bb774 |
| `resources/images/ic_find_next.svg` | drawable/ic_find_next (vector->SVG) | 163 | b69fcb757fd0 |
| `resources/images/ic_domain_menu_backup.svg` | drawable/ic_domain_menu_backup (vector->SVG) | 1095 | 206d9c6d835f |
| `resources/images/ic_domain_menu_share.svg` | drawable/ic_domain_menu_share (vector->SVG) | 1054 | 45351c924d76 |
| `resources/images/ic_domain_menu_open.svg` | drawable/ic_domain_menu_open (vector->SVG) | 670 | 8a4d4480f8e7 |
| `resources/images/ic_domain_menu_color.svg` | drawable/ic_domain_menu_color (vector->SVG) | 680 | 8505a9d89f02 |
| `resources/images/ic_domain_menu_path.svg` | drawable/ic_domain_menu_path (vector->SVG) | 663 | 11c402d7fdc2 |
| `resources/images/ic_domain_menu_logcat.svg` | drawable/ic_domain_menu_logcat (vector->SVG) | 489 | 96df58a425d7 |
| `resources/images/ic_domain_menu_delete.svg` | drawable/ic_domain_menu_delete (vector->SVG) | 404 | fbdf5d336092 |
| `resources/images/ic_edit_operation_redo.svg` | drawable/ic_edit_operation_redo (vector->SVG) | 317 | b410074d8867 |
| `resources/images/ic_edit_operation_copy.svg` | drawable/ic_edit_operation_copy (vector->SVG) | 352 | f6c362efef91 |
| `resources/images/ic_edit_operation_delete.svg` | drawable/ic_edit_operation_delete (vector->SVG) | 324 | 061ec41700c0 |
| `resources/images/ic_edit_operation_paste.svg` | drawable/ic_edit_operation_paste (vector->SVG) | 530 | bf256f44be69 |
| `resources/images/ic_edit_operation_replace.svg` | drawable/ic_edit_operation_replace (vector->SVG) | 848 | 959dd243cbfc |
| `resources/images/ic_edit_operation_format.svg` | drawable/ic_edit_operation_format (vector->SVG) | 526 | f1c681f13e84 |
| `resources/images/ic_editor_action_rename.svg` | drawable/ic_editor_action_rename (vector->SVG) | 2813 | d1b27f520317 |

新增 19 个文件；工程内素材共 77 个文件（提取脚本口径 2,182,882 B
未压缩，welcome_page2 缩放后实际进包约 2,031,000 B）。

## 界面校准轮新增（2026-12-17）

提取脚本 VECTORS 扩展 20 张：编辑器三点菜单、结构抽屉、项目卡
APP 徽标、日志扫帚、插件 ⋮、编辑器长按菜单、补全类型菱形。
`ic_domain_toolpage_log_clear` 原字面黑，加入 TINTABLE 改
currentColor。补全方法/属性/成员立方体用已有
`ic_box_light_blue/ic_box_pink/ic_box_green`。

| `resources/images/ic_domain_switch_to_nav.svg` | drawable/ic_domain_switch_to_nav (vector->SVG) | 598 | 84ac888b9bc1 |
| `resources/images/ic_domain_menu_build_log.svg` | drawable/ic_domain_menu_build_log (vector->SVG) | 605 | f99b06c47ac0 |
| `resources/images/ic_domain_menu_git.svg` | drawable/ic_domain_menu_git (vector->SVG) | 741 | 1d2484be5757 |
| `resources/images/ic_domain_menu_pctrl.svg` | drawable/ic_domain_menu_pctrl (vector->SVG) | 540 | 8f9ab95cdbb7 |
| `resources/images/ic_domain_menu_toolbox.svg` | drawable/ic_domain_menu_toolbox (vector->SVG) | 559 | 4c1ec2b57b81 |
| `resources/images/ic_project_framework_lib.svg` | drawable/ic_project_framework_lib (vector->SVG) | 461 | a5fc57988c58 |
| `resources/images/ic_menu_tiecode_lib_gen.svg` | drawable/ic_menu_tiecode_lib_gen (vector->SVG) | 763 | 3dcb3408ec84 |
| `resources/images/ic_project_framework_console.svg` | drawable/ic_project_framework_console (vector->SVG) | 487 | aa93fb9fa9a1 |
| `resources/images/ic_project_framework_app.svg` | drawable/ic_project_framework_app (vector->SVG) | 1942 | a8bb4d3e11e9 |
| `resources/images/ic_tiecode_file_source.svg` | drawable/ic_tiecode_file_source (vector->SVG) | 1857 | d65b4a10f239 |
| `resources/images/ic_tiecode_lib_dir.svg` | drawable/ic_tiecode_lib_dir (vector->SVG) | 479 | f9735b3ad0dc |
| `resources/images/ic_domain_toolpage_log_clear.svg` | drawable/ic_domain_toolpage_log_clear (vector->SVG, currentColor) | - | 59c50842aa6d |
| `resources/images/ic_menu_plugin_dots.svg` | drawable/ic_menu_plugin_dots (vector->SVG) | 470 | d0177a8ffbd9 |
| `resources/images/ic_editor_action_gotodef.svg` | drawable/ic_editor_action_gotodef (vector->SVG) | 527 | 684a5725bcb5 |
| `resources/images/ic_editor_action_reference.svg` | drawable/ic_editor_action_reference (vector->SVG) | 481 | 5602171d0d2c |
| `resources/images/ic_editor_action_symbol.svg` | drawable/ic_editor_action_symbol (vector->SVG) | 665 | b233e92642d1 |
| `resources/images/ic_editor_action_source.svg` | drawable/ic_editor_action_source (vector->SVG) | 305 | 3d4c41c04934 |
| `resources/images/ic_menu_tiecode_layout_design.svg` | drawable/ic_menu_tiecode_layout_design (vector->SVG) | 497 | 6152c93d8356 |
| `resources/images/ic_menu_tiecode_event_add.svg` | drawable/ic_menu_tiecode_event_add (vector->SVG) | 442 | db3775d643fc |
| `resources/images/ic_class_symbol.svg` | drawable/ic_class_symbol (vector->SVG) | 591 | 04451c4e87c6 |

## 创建工程页校准新增（2026-12-17）

原版无 `ic_back` drawable：返回标记是图标字体 `@font/icon_back`
（res/5Q.ttf，1,596 B，单字形 `back` U+E679，upm 1024，
advance 1024，轮廓 x272–720/y−16–784）。按 D-3 授权把该字形
轮廓转 SVG（fontTools SVGPathPen，viewBox 裁至墨迹 448x800，
fill=currentColor 供 tint），不引字体文件本身。提取脚本尚未
覆盖字体字形转换，重提取时此文件需保留/手工再生（见
research/CREATE-PAGE-CALIBRATION.md）。

| `resources/images/ic_back.svg` | font/icon_back 字形 U+E679 轮廓转 SVG | 368 | 1ae69cf28d3d |
