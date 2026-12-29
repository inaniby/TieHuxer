# 原版结绳 APK 静态对照差异清单（STATIC-DIFF）

- 对象：原版 `~/workspace/user/files/host_develop_5_ushs.apk`
  （`com.tiecode.develop` 4.7-alpha2）vs TieHuxer
  `TieHuxer/src/app.cpp`（2465 行，行号为 2026-12-17 现状）。
- 方法（只读）：`aapt2 dump resources`（37,060 行，833 string /
  285 layout / 1,021 color / 1,061 dimen）+ `aapt2 dump xmltree`
  解关键 layout/menu/drawable（主页、底栏、中央菜单及
  `widget_menu_*` 卡内、 新建、模板、设置行、编辑器顶栏/抽屉/
  符号栏/查找条/标签、欢迎、启动、`activity_user_scheme`、
  `dialog_bottom*`、`item_editor_config_*`），资源 id 全部解析回
  名字与 zh 文案；与 `reference/INVENTORY.md`、
  `research/P1-CALIBRATION.md` 交叉，未重复登记已修且无新证据项。
- 约定：`visibility=1/2`=invisible/gone；`16777166dp`=-50dp、
  `16777156dp`=-60dp（aapt2 负尺寸显示 bug）；未声明 textSize
  的原版文本按主题默认约 14sp 记（推断，标「约」）。
  静态 layout 与真机截图冲突处（主页标题「项目」、项目 2 列网格、
  底栏图标-only、FAB 在右端）以截图为准，只登记冲突本身，
  不建议按静态回退。
- **差异共 54 项**（SD-01…SD-54）。严重度：★刺眼（形态/文案
  一眼可辨）/ ●明显 / ○细节。修复建议给具体数值；原版素材
  D-3 已授权，建议直接引用的 drawable 在 §10 汇总。

## 0. 最刺眼的 10 项

1. **SD-19/20 中央菜单**：原版根本没有「新建项目」卡，也没有
   副文案；卡是半透明灰 `bac_card_trans`（浅
   `#99E8E8E8`/深 `#70222222` + 1px `#70E8E8E8` 边）、图标
   45dp 不染色、标题 14sp 粗体 `TransMainTextColor`
   （浅 `#FFA4A3A4`/深 `#FFE0E0E0`）。现状是自创新建卡 +
   不透明白卡 + 32dp 主色图标 + 15/12sp 双行文案，整页形态错。
2. **SD-41 编辑器顶栏中央**：原版是运行配置箭头钮
   `QiTextArrowButton#code_top_run_config`（文案「运行配置」/
   无配置时「无」，`text_project_run_config(_null)`），现状是
   项目名 15sp 粗 + 文件名 11sp 两行标题。
3. **SD-31/32 设置清单**：原版分组为「主题相关 / 项目管理器 /
   权限 / 平台 / 工具」（`setting_group_*`），项含软件主题、
   夜间模式、单机模式、编辑器、导出/导入编辑器主题（.reh）、
   项目展示列数、授权访问 QQ 私有目录、软件相关等；现状
   「外观/编辑器/存储/其他」+ 深色三档 Chip/行号/符号栏/
   存储位置/欢迎页/关于，几乎全是自创清单。
4. **SD-06 使用须知页缺失**：原版首启有 `activity_user_scheme`
   （90dp 图标、「使用须知」28sp 粗、协议说明、48dp
   「开始探索」按钮、两行 36dp 勾选「我已阅读并同意用户协议」
   /「并知悉隐私政策」），现状 Splash 后直接进 Welcome。
5. **SD-42 顶栏右侧构成**：原版只有 run/undo/edit/dots 四钮
   （保存、查找、重做等在 dots/edit 菜单里，`menu_domain_*`
   有完整文案表）；现状多出保存钮 + 「返回」文字钮，
   edit 被改成查找开关、dots 被改成日志开关。
6. **SD-45 符号栏**：原版是覆盖在编辑区底部的 37dp 浮层
   （`layout_gravity=bottom`），符号按钮代码生成、底色
   `background_light/dark`、字色黑/白；strings/array/assets
   里**没有符号清单**。现状是占流式 Material Chip 横滚 +
   自创 16 符号（类/方法/事件/…），会把编辑区顶上去。
7. **SD-46 抽屉**：原版左右双抽屉全高（盖顶栏）、卡面
   `bac_card_no_left/right`、标题栏 45dp「左侧工具页」+
   ViewPager2 工具页 + 底栏 50dp 工具切换；现状单左抽屉只盖
   编辑区、标题「项目文件」+ 关闭钮、底栏是新建文件/文件夹。
   抽屉宽度 layout 写 match_parent、代码控制，**无 dimen**
   （`m3_comp_navigation_drawer_container_width=360dp` 是
   Material 库值，非原版自有）。
8. **SD-40 编辑器主题颜色表**：原版是可展开分组（组行 50dp、
   子行 42dp、色块 180dp 宽满高贴右 marginEnd 15、名 15sp
   marginStart 20）；现状是扁平列表 + 28x28 圆角 4 色块 +
   英文常量名 + hex 值，一眼不同。
9. **SD-44 查找条**：原版覆盖在编辑区顶部，图标钮为
   `ic_ignore_case/ic_regex/ic_find_prev/ic_find_next`
   （32x32、padding 8、margin 2）+ 1px 竖分隔 + 无底输入框；
   现状占流式、文字钮「上一个/下一个」、无大小写/正则钮、
   输入框是带框 TextField。
10. **SD-24 中央菜单呈现方式**：原版是全屏底部对齐弹窗
    （根 gravity=bottom，卡区 padding 左右 20，关闭区 56dp
    内 50x55 触区 + 24dp compass 图标靠左）；现状是把菜单
    塞进主页纵向流里（顶起内容、无遮罩、关闭图标居中）。

## 1. 全局 / 二级页返回栏 / Palette

| ID | 页 | 原版（layout+实测） | TieHuxer 现状 | 差异与修复建议 |
|---|---|---|---|---|
| SD-01 ● | 返回栏 | `local_top_back_bar`：返回区 paddingStart 8，`#top_bar_back_text` 16sp 次色、`fontFamily=@font/icon_back`（图标字体字形，非文字）；2dp 分隔 `bac_card_grey`，margin 上下 17、左右 8；标题 16sp 粗（预览硬编码「书契」，代码填充）；右 18x18 进度 gone marginEnd 10 | `BackBar` app.cpp:389：文字「返回」16sp 次色、padding 左 15；分隔 2x11 无左右 margin；右占位宽 64 | 返回应是图标字形不是「返回」二字：引原版 `font/icon_back` 或等价箭头图标，左距改 8；分隔补左右 margin 8；右占位与返回区等宽以便真居中（见 SD-02） |
| SD-02 ● | 返回栏 | `QiToolBar` `titleCentered=true`，标题真居中 | 标题左排 + Grow + 64 占位，未居中（P1 剩余已记） | 改 Stack 居中，标题 16sp 粗居中；此项无证据缺口，可直接改 |
| SD-03 ○ | Palette | `TransMain*` 五色：面 `#99E8E8E8`/`#70222222`、边 `#FFE8E8E8`/`#FFE0E0E0`、分隔 `#70E8E8E8`/`#703E3E3E`、字 `#FFA4A3A4`/`#FFE0E0E0`、触摸 `#99D3D3D3`/`#70212121`（浅/深） | Palette 无 TransMain 系列（app.cpp:141-183） | 补五色进 Palette，中央菜单（SD-20）与半透明卡面统一引用；`light_red_bright=#FFFFE6E6` 一并补 |
| SD-04 ● | 默认主题 | strings：`item_appearance_theme_default`「默认暗色主题」、`item_editor_theme_default`「默认黑色主题」；真机原版系统夜模式关时仍深色（P1 证据） | 默认跟随系统（D-8 三档） | 原版默认是暗色而非跟随系统：首次默认改深色，设置里保留切换；与 D-8 冲突需用户拍板，不要默默改 |
| SD-05 ○ | 字体 | `font/ali`、`font/pang`、`font/icon_back` 三个 ttf + `assets/fonts/consolas.ttf`（编辑器） | 全系统字体，编辑器等宽/系统二选 | 编辑器默认字体建议引 consolas.ttf（D-3 授权内）；标题/返回字形分别核 ali/pang/icon_back 用途后再引，勿全量替换 |

## 2. 启动 / 使用须知 / 欢迎

| ID | 页 | 原版 | 现状 | 差异与修复建议 |
|---|---|---|---|---|
| SD-06 ★ | 使用须知 | `activity_user_scheme`：上半 weight 1 居中：`ic_launcher` 90x90 fitCenter、「使用须知」28sp 粗 marginTop 40、说明 14sp marginTop 20 marginStart 18/marginEnd 20「在使用软件之前，请您仔细阅读本软件的用户协议和隐私政策」；下半 weight 1：160dp 区内 `QiButton#user_scheme_enter_cloud` 高 48、margin 左右 20、「开始探索」；两行勾选各高 36、marginTop 20（首行）：`QiCheckView` 36x36 + 链接文 15sp 高 40 marginStart 4（文案代码拼：`text_me_read_start`「我已阅读」+`text_me_read_agree`「并同意」+`text_me_read_schema`「用户协议」/ `text_me_read_known`「并知悉」+`text_me_read_privacy`「隐私政策」）；未勾选提示 `tip_agree_schema`「请先勾选协议」 | 无此页，Splash→Welcome（app.cpp:965-1088） | 整页缺失。按左侧数值补页，顺序 Splash→使用须知→欢迎→主页（顺序为推断，待真机首启截图确认）；按钮样式 QiUI.ButtonPrimary（全圆角主色白字 16sp） |
| SD-07 ● | 启动 | `activity_splash`：`ic_splash` 全屏 centerCrop + `#splash_icp_code` 13sp 主文字色、贴底 marginBottom 10、文案代码填充（ICP 号，静态量不到）；无点按跳过声明 | 文案「AsterIDE · com.inanib.aster」（app.cpp:969）、点按跳过、1.2s 自动跳转 | 文案与时长仍缺原版证据（另一子任务真机截图补）；在拿到前保留自有标识但不要把 1.2s 写成原版值 |
| SD-08 ● | 欢迎底栏 | `activity_welcome` 底栏高 50、elevation 10：`#skip`「跳过」14sp 次色宽 100 marginLeft 5、初始 invisible；`#point_layout` 指示点容器 gone weight 8；`#welcome_tips`「右划以继续」次色 weight 8、无 textSize（约 14sp）；`#start`「开始」18sp 粗白宽 100 marginRight 5、初始 invisible。无「下一页」文案 | 「跳过」14sp `#BDBDBD` 宽 100 padding 10 常显；中「右划以继续」13sp；右「下一页/开始」18sp 粗白宽 100 padding 10 常显（app.cpp:1063-1088） | 删「下一页」，右钮恒为「开始」且仅末页出现（跳过同理按代码逻辑显隐，静态只能定初始 invisible）；提示字号改约 14；左右 margin 改 5、去掉 padding 10 的额外内缩；次色用 textColorSecondary 深色值 `#FFE0E0E0` 而非硬编码 `#BDBDBD`（标题区介绍文同） |
| SD-09 ● | 欢迎结构 | 黑底 Frame 叠层：顶部 `welcome.json` 高 200 靠上 centerCrop、底部 `welcome2.json` 高 300 靠下 invisible；内容层 gravity=bottom：ViewPager 高 400 + 标题区高 100 marginBottom 80（标题 18sp 粗主色、介绍 16sp 粗次色，均居中）+ 底栏 50。每页 fragment 全屏居中 Lottie 高 300，p5 叠 launcher 80x80 marginBottom 30 | 纵向流：顶部动画 200 + 页动画 300x300 + 标题区 100 + 80 空行 + Spacer + 底栏 50（app.cpp:1036-1088） | 原版页动画区是 400 高全宽 ViewPager、标题区贴底（底栏上方 80），现状总高多出约 200+ 且随屏高漂移。改叠层：页动画区固定 400 全宽居中（动画 300 高），标题区 100+marginBottom 80 贴底栏上方；指示点 `bac_welcome_dot_t/f`（主色实心/白底）按需补，静态为 gone |
| SD-10 ○ | 欢迎文案 | 5 页标题/介绍 strings 与现状一致（`start_title_*`/`start_intro_*`） | 同左 | 无差异，仅登记：文案已对齐，不要再改 |

## 3. 主页 / 底栏

| ID | 页 | 原版 | 现状 | 差异与修复建议 |
|---|---|---|---|---|
| SD-11 ○ | 主页顶栏 | `local_main_top_view`：高 56，标题 18sp 粗主色 marginStart 15、marginBottom 2、weight 1，layout 文案 `app_name`「结绳」（真机截图为「项目」=`title_project`，代码改写）；进度 24x24 gone marginEnd 8；话题/热榜 30x30 marginBottom 2 marginEnd 8，话题带 `bac_ripple` 背景、热榜无 | 标题「项目」18sp 粗、左距 15；话题/热榜 30、右距各 8（app.cpp:1105-1130） | 标题保持截图「项目」；补 marginBottom 2 的基线微调可忽略；话题钮补 ripple 底。land 变体高 35、标题硬编码「书契」未做（SD-54） |
| SD-12 ● | 顶栏图标 | `ic_main_top_topic` 是 selector：selected=`ic_main_top_topic_new`、未选=`ic_main_top_topic_common`（PNG）；热榜同构（`ic_main_top_hot`→`_new/_common`） | 只用 `_common` 两张（app.cpp:1108,1117） | 有新话题/热榜时应切 `_new` 图：引 `ic_main_top_topic_new`、`ic_main_top_hot_new` 做状态切换；无后端时至少保留接口位 |
| SD-13 ● | 搜索条 | `fragment_main_project`：外距 padding 10/10/5（上/左右/下），条高 30、`bac_main_search_bar`（圆角 15、fill `?colorButtonNormal`），居中图标 14 + 「搜索」次色 marginStart 8、无 textSize（约 14sp）；点按进 Search 页，提示 `tip_search_input`「输入命令、工程等名称进行搜索」 | 条高 30 圆角 15 居中图标 14 + 「搜索」13sp；点按切原地编辑态高 38 + 「取消」13sp（app.cpp:1136-1181） | 字号改约 14；编辑态是自创形态：要么做 Search 页（标题「搜索」、提示文案如左），要么编辑态保持高 30 不跳高、「取消」改原版无此钮需标注偏差 |
| SD-14 ● | 项目卡 | 静态 `item_main_project`：横排高 100、margin 5、`bac_card`（圆角 15、fill surface、ripple divider）；左竖排 paddingLeft 10：名 15sp 单行省略 marginBottom 6、次行 marginTop 5：时间 10sp 次色 marginRight 10（预览「下午3：30」）+ 类型盒子 14；右 60 宽居中圆角图 40x40（src 预览 `ic_launcher`，代码按工程图标填）。真机为 2 列网格（代码改列数，`item_setting_project_column`） | 2 列卡 188x114 padding 12：名 15、次行时间绝对格式 `YYYY-MM-DD HH:MM` 10sp + 盒子 14 间距 6、右下盒子图 40（app.cpp:1196-1220） | 网格形态按截图保留；差异在细节：时间原版是相对/当日时刻格式（`desc_project_modify`「修改:%s前」+ 年/月/周/天/小时/分钟/秒单位 strings），改相对时间；名补单行省略；次行间距改 10、名下距 6；右图原版是工程图标（launcher 占位）不是类型盒子放大，盒子只在次行 14——右下 40 应换工程图标 |
| SD-15 ○ | 空状态 | paddingTop 50，图 300x300 `ic_main_project_empty`，「当前无项目」14sp `mainDividerColor` marginTop -50（压进图区） | Stack 300x300，文案贴底 marginBottom 20（app.cpp:1223-1240） | 文案位置差约 30dp：改 marginTop -50 等效（距图顶 250） |
| SD-16 ● | 项目长按菜单 | strings：`menu_project_rename`「重命名项目」、`menu_project_share`「分享项目」、`menu_project_backup`「备份项目」、`menu_project_delete`「删除项目」；重命名弹窗标题 `dialog_rename_bottom_title`「重命名工程」、提示「请输入新的项目名称」；删除确认 `dialog_title_delete`「确定删除？」。形态推断 `dialog_bottom_list`（见 SD-52） | 自创卡片菜单：重命名/导出 zip/删除/取消，标题为项目名（app.cpp:1246-1293） | 菜单项改原版四项文案与顺序（重命名项目/分享项目/备份项目/删除项目），「导出 zip」对应「备份项目」改名；删「取消」项（点遮罩关）；重命名/删除文案按左 |
| SD-17 ● | 底栏 | `fragment_main_bottom_bar`：容器 minHeight 90，`QiBottomAppBar` elevation 4、fabAlignmentMode=center（静态）、fabCradleRoundedCornerRadius 15、hideOnScroll=true、menu 5 项 showAsAction=always（功能/文档/插件/设置/登录，图标 `ic_main_bottom_menu_*`）；FAB elevation 2、maxImageSize 36、`ic_main_bottom_menu_add`、tooltip「点击创建项目」、红底白图。真机截图：图标-only、FAB 在右端 | 容器 90、栏 58、Canvas cradle 右移、5 目的地各宽 56 左排图标 24、FAB 56 红圆图标 36 右端（app.cpp:557-640） | 保留截图形态；未做 hideOnScroll（滚动隐藏底栏+FAB）；目的地原版是 BottomAppBar 菜单均分（扣除 cradle），现状 56 固定左排在宽屏会偏左，改均分剩余宽度；选中态原版 tint 静态量不到，保留主色/次色推断并标注 |
| SD-18 ○ | 底栏文案 | menu title：功能/文档/插件/设置/登录；另有 `title_compass`「发现」、`title_me`「我」、`title_user_center`「个人中心」（默认 zh 值直接写在默认 string 里） | 语义标签同 menu 五项，登录页标题「登录」 | 登录后目的地应变「个人中心」；「发现/我」可能是目的地页内标题，待真机截图定，不要先改标签 |

## 4. 中央菜单弹窗（重点，已 dump 卡内）

原版结构 `local_main_bar_menu_popup`：全屏根 gravity=bottom →
底部竖排 → 卡区 padding 左右 20：
①行：`#menu_web` 官方网站（MenuCenterItemView，高 140、
marginTop 15、图标 `ic_main_bottom_menu_web`）+
`#menu_web2` 同图标同文案高 105 gone（备用/云版位）；
②行高 140：`#menu_plugin_import` 安装插件（Center，宽 120、
高满、marginTop 15、图标 `ic_main_bottom_menu_plugin_install`）
+ `#menu_project_import` 导入工程（MenuStartItemView，weight 5、
marginTop 15、marginStart 10、图标
**`ic_main_bottom_menu_ticket`**）；
③行高 120：`#menu_donate` 捐赠通道（MenuEndItemView，高 80、
marginTop 15、marginBottom 10、图标
`ic_main_bottom_menu_donate`）；
关闭区高 56 gravity 左+垂直居中，内 50x55 触区居中放
24x24 `ic_main_bottom_menu_compass`。
各卡初始 visibility=invisible（代码入场动画显现）。
卡内三型（`widget_menu_center/start/end_item`）：
底 `bac_card_trans`（圆角 15、fill TransMainColor、1px
TransMainDividerColor 边、ripple TransMainTouchColor）；
图标 45x45 不染色；标题 14sp 粗体 TransMainTextColor、无副文案。
Center 型：竖排 gravity 底部居中，图标 marginBottom 6，
标题 paddingBottom 20；Start 型：图标居中，标题贴左上
（marginStart 10、高 35、居中对齐）；End 型：图标居中，
标题贴右下（paddingEnd 20、paddingBottom 10）。

| ID | 页 | 原版 | 现状 | 差异与修复建议 |
|---|---|---|---|---|
| SD-19 ★ | 中央菜单构成 | 只有官方网站/安装插件/导入工程/捐赠通道四卡（+gone 的 web2），**无新建项目卡**；创建入口不在此弹窗（FAB tooltip「点击创建项目」，创建方式 strings `option_create_project_direct`「创建工程」/`option_create_project_clone_git`「克隆Git项目」/`option_create_project_open_folder`「打开文件夹」，推断为底部列表弹窗，标题 `dialog_title_create_option`「选择方式」） | 自创新建项目卡 80 高置顶（app.cpp:689-695） | 删新建卡；创建改走「选择方式」底部列表（创建工程/克隆Git项目/打开文件夹），形态按 SD-52。FAB 点按到底开中央菜单还是创建列表，静态定不了，待真机确认——但卡构成以静态为准 |
| SD-20 ★ | 中央菜单卡面 | 见上：半透明灰卡、图标 45 不染色、标题 14sp 粗 TransMainTextColor、无副文案，三型标题位置各异 | 白卡 surface 圆角 15、图标 32 主色 tint、标题 15 + 副文案 12 次色（「从模板创建结绳工程」「inanib.com（浏览器接入后置）」「从 AsterIDE/import 导入 zip」「本地占位，未接入支付」），安装插件卡竖排图标 32+14sp（app.cpp:645-752） | 整卡重做：底色浅 `#99E8E8E8`/深 `#70222222` + 1px 边 `#70E8E8E8`/`#703E3E3E`、圆角 15；图标 45 原色；只留标题 14sp 粗、色浅 `#FFA4A3A4`/深 `#FFE0E0E0`；删全部副文案；官方网站/安装插件用 Center 型（图标下距 6、标题下 padding 20），导入工程 Start 型（标题左上 marginStart 10 高 35），捐赠 End 型（标题右下 paddingEnd 20/paddingBottom 10） |
| SD-21 ● | 中央菜单尺寸 | 卡区间距靠 marginTop 15（每卡），行高 140/140/120，捐赠卡 80 marginBottom 10，安装插件宽 120 高满（125），导入 weight 5 marginStart 10，卡区 padding 左右 20 | Spacing 10 + padding 20；新建 80+15 空行，官网 140，安装/导入行高自适应（约 86），捐赠 80（app.cpp:688-752） | 按原版：官网 140、第二行 140（安装 120 宽、导入 Grow、间距 10）、第三行 120 内捐赠 80，卡间距统一 15，底部 margin 10 后接关闭区 |
| SD-22 ● | 中央菜单图标 | 导入工程=`ic_main_bottom_menu_ticket`；官网/安装/捐赠各专用图，均不染色 | 导入用 `ic_directory`；其余专用图但主色 tint（app.cpp:697-734） | 导入换 `ic_main_bottom_menu_ticket`（直接引用）；四卡图标全部去 tint 用原色 |
| SD-23 ○ | 关闭区 | 高 56，触区 50x55 靠左（gravity=0x13 左+垂直居中），图标 24 compass 不染色 | 高 56 全宽居中，图标 24 次色 tint（app.cpp:737-745） | 触区改 50x55 靠左、图标去 tint；靠左与 FAB 右端截图是否矛盾待真机弹窗截图确认（land 变体同样靠左） |
| SD-24 ★ | 弹窗呈现 | 全屏弹窗 gravity=bottom，卡区贴底，背景为弹窗遮罩（静态量不到透明度） | 菜单塞进主页 Column 流，顶起列表、无遮罩（app.cpp:1380） | 改 overlay 层底部对齐 + 遮罩，点遮罩/关闭区收起；不要占流 |

## 5. 新建 / 模板

| ID | 页 | 原版 | 现状 | 差异与修复建议 |
|---|---|---|---|---|
| SD-25 ● | 新建表单卡 | `activity_create_project`：图标卡区 translationZ 100 居中，卡 80x85 `bac_card` paddingTop 5，内圆角图 60x60 fitCenter `ic_project_type_default`；表单卡全宽无左右 margin，`bac_card_no_bottom`（上圆角 15、下直角、fill surface），marginTop -60 与图标卡重叠、paddingTop 65、paddingBottom 5，高度撑满 | 外层 padding 12，表单卡圆角 15 四角、padding 5，顶部空行 25+65 模拟重叠（app.cpp:1430-1520） | 表单卡改全宽贴边、上圆角 15 下直角、撑满剩余高；图标卡只 paddingTop 5；重叠量按 -60/+65 等效，不要四周留 12 |
| SD-26 ● | 工程类型行 | 高 48、margin 15/15/5/5（左右/上下）：「工程类型」14sp 粗次色 weight 1 + `QiSpinner` 14sp weight 1（下拉选择，行项 `item_project_type` 高 60、图标 60 padding 10、标题 14） | 「工程类型」14sp 粗次色 Grow + 静态文「安卓应用」14sp（app.cpp:1446-1455） | 右侧应是可点下拉（weight 1 左对齐），不是右对齐静态文；类型清单静态无 strings，待真机/插件清单，至少做成箭头行形态 |
| SD-27 ● | 输入字段 | `widget_text_input` 总高 80：标题行 30（14sp 粗次色 marginStart 15）+ 输入框 40 margin 左右 15、`QiUI.EditorDefault`（16sp、`bac_input_editor` 圆角 2、1px divider 边、内 padding 8/左 5）；模板字段 `SelectionInputField` 不可编辑、标题「工程模板」；工程名称无 hint（layout 未声明） | 标题行 30 无左距（容器 padding 15），模板值行高 40 padding 10 + 箭头图标 18，名称 TextField 高 40 placeholder「例如：我的应用」（app.cpp:1456-1485） | 字段按总高 80/标题 marginStart 15/输入 margin 15/字 16 还原；删自创 placeholder（或标注偏差）；模板字段箭头静态量不到（SelectionInputField 内部），保留但尺寸核 18→待截图 |
| SD-28 ○ | 创建按钮 | 按钮区高 80 居中，钮高 45、margin 左右 20、文「创建」，`QiUI.ButtonPrimary` 全圆角 360、主色底白字 16sp、ripple primaryDark | 钮高 45、容器 padding 20、圆角 23、Material Button（app.cpp:1486-1505） | 圆角改全圆（高/2=22.5 现状接近）、字号定 16 白字；错误文案原版走 toast 类提示（`tip_project_name_empty`「工程名称不能为空」等），现状表单内红字，改提示形态并用原版文案表 |
| SD-29 ● | 模板卡 | `item_project_template`：宽 match_parent（网格格宽）、高 300、margin 2、padding 1、`bac_project_template`（圆角 2、1px textColorPrimary 边），预览 weight 1 fitCenter、1px 线 textColorPrimary、标题 12sp 居中高 30；列表 padding 3/3/70、clipToPadding=false | 卡宽固定 168、高 300、间距 4、padding 1、标题 padding 6、选中主色 2px 边+主色字（app.cpp:1540-1575） | 卡宽改格宽自适应（2 列时 (屏宽-6-8)/2），margin 2 等效间距 4 现状可；标题去 padding 6 改高 30 居中；选中态原版静态无（点选即返回推断），删主色边或标注自创 |

## 6. 设置 / 编辑器主题

设置项证据（strings，顺序为代码填充、静态定不了先后，
分组名与项名是实测）：分组 `setting_group_theme`「主题相关」、
`setting_group_project_manager`「项目管理器」、
`setting_group_permission`「权限」、`setting_group_platform`
「平台」、`setting_group_tools`「工具」。项（标题/副标题）：
`item_appearance_title/desc`「外观」、`item_appearance_theme`
「软件主题」/「设置软件的主题」（值「默认暗色主题」）、
`item_appearance_theme_dark`「夜间模式」、
`item_appearance_standalone`「单机模式」/「是否开启单机模式」、
`item_editor`「编辑器」/「更改编辑器属性或管理主题」、
`item_editor_theme`「编辑器主题」/「设置代码编辑器的主题」
（值「默认黑色主题」）、`item_editor_theme_export`
「导出编辑器主题」/「导出当前编辑器主题为.reh文件」、
`item_editor_theme_import`「导入编辑器主题」/「导入.reh文件
为编辑器主题」、`item_setting_project_column`
「项目展示列数」/「设置主页展示工程的分列数」
（弹窗标题「项目展示分列数」，改后提示「设置成功，下次启动
生效」）、`item_setting_permission_qq`「授权访问QQ私有目录」/
「申请QQ私有目录的访问权限」、`item_about`「软件相关」/
「查看APP的相关信息或权限」、`item_about_us`「关于我们」/
「关于移动IPE联合成员」、`item_about_user_schema`「用户协议」、
`item_about_user_privacy`「隐私政策」、`item_about_open_source`
「开源相关」、`item_about_thanks`「特别鸣谢」。

| ID | 页 | 原版 | 现状 | 差异与修复建议 |
|---|---|---|---|---|
| SD-30 ● | 设置头部卡 | `local_setting_top`：高 120、margin 左右 8 下 8、padding 左右 10 下 10、`bac_card_no_bottom_small`（下小圆角）；内左区 margin 8：图标 60x60 圆角 8 centerCrop + 文区 paddingLeft 10：「结绳」16sp 粗、「Tiecode」14sp 次色 marginTop 5；右版本卡 120x80 padding 15 `bac_card_border`（圆角 15、1px divider 边）：「当前版本」16sp 粗、版本号次色 marginTop 5（无 textSize 约 14） | 高 120 padding 10 圆角 15 四角、间距 12，版本卡 120x80 padding 15 圆角 15、文距 4，版本文「0.1.0 P1 完善」（app.cpp:1600-1620） | 头部卡 margin 改 8/8/8、下圆角改小圆角 3（bac_card_no_bottom_small 推断）、内左距按 margin 8+paddingLeft 10、文距改 5；版本号文案保留自有但格式对齐原版（纯版本号） |
| SD-31 ★ | 设置分组 | 五组：主题相关/项目管理器/权限/平台/工具（`setting_group_*`），组卡 `widget_setting_item`：`bac_card_small_radius` 圆角 3、margin 左右 8 上 8、paddingBottom 5；组标题行高 40（minHeight 80 与高 40 冲突，实际以截图为准）、标题 14sp 粗次色 paddingLeft 15 | 四组自创：外观/编辑器/存储/其他，组卡圆角 3、整体 padding 8 间距 8，标题高 40 paddingTop 10 左 15（app.cpp:1621-1745） | 分组名换原版五组（功能未接的组可先占位但文案对齐）；组卡 margin 改左右 8 上 8、paddingBottom 5，不要四周 padding 8 |
| SD-32 ★ | 设置项清单 | 见本节首清单：软件主题/夜间模式/单机模式/编辑器/编辑器主题/导出·导入主题/项目展示列数/授权QQ目录/软件相关族 | 深色模式三档/显示行号/符号栏/编辑器主题/编辑器字号 A-/A+/项目存储位置/重新检测存储/欢迎页/关于 | 按原版清单重排：主题相关组放软件主题（箭头行，值「默认暗色主题」）+夜间模式（开关行）+单机模式（开关行）；编辑器项进「工具」或「平台」组（归属待截图）；项目展示列数、授权QQ、软件相关族补齐；行号/符号栏/字号/存储/欢迎页是自有功能，保留须标注非原版并后置 |
| SD-33 ● | 设置行规格 | 开关行 `widget_text_switch_item` 高 60 `bac_card_no_radius`：左 paddingLeft 15、标题 16sp 粗主色、副 14sp 次色；右容器宽 100 paddingRight 10 右对齐，`QiSwitchButton` 55x35、底 `?windowBackground`、开色 `?colorPrimary`。箭头行 `widget_text_arrow_item` 高 60：左同上（副单行省略），右容器宽 160 paddingRight 10：值文次色 marginRight 2 + 箭头 24x24 `ic_arrow_to_right` | 行高 60、左距 15、右 padding 10；开关为 Material Switch 默认尺寸/配色；箭头行无固定右容器、值与箭头无 2 间距定值（app.cpp:1585-1600,1660-1675） | 开关改 55x35、开色主色、关底 windowBackground；箭头行右容器定宽 160、值 marginRight 2、箭头 24；副标题单行省略 |
| SD-34 ● | 深色切换形态 | 软件主题箭头行 + 夜间模式开关 + `dialog_dark_mode`（Lottie `anim/day2night.json`）推断切换动画；主题名「默认暗色/亮色主题」 | 三档 Chip「跟随/浅色/深色」（app.cpp:1626-1638） | 删 Chip，改箭头行选主题 + 夜间模式开关；跟随系统档原版静态无证据，保留须标注自创 |
| SD-35 ○ | 设置底部 | `#setting_bottom_icp_code` 13sp 次色居中高 50、链接文、代码填充 ICP | 「AsterIDE · com.inanib.aster」13sp 次色高 50（app.cpp:1738） | 形态已对齐，文案待原版截图；同 SD-07 |
| SD-36 ● | 编辑器主题页头 | `activity_editor_adjust`：字体箭头行（标题「字体」、值「默认字体」、**无副标题**）+ 行距箭头行（「行距」/副「编辑器文本行间距」/值「1」），行高 60（TextArrowItemView 同 SD-33）；下方颜色列表 marginTop 10、底 `?colorButtonNormal` | 字体行带副「编辑器文本字体」、值默认/系统字体点按切换；行距步进器 -/值/+（app.cpp:1800-1838） | 字体行删副标题，点按应进字体选择（`text_font_show`「我是字体」预览文）；行距改箭头行 + 输入弹窗（`dialog_title_input_linespacing`「输入行距」、`dialog_content_input_linespacing`「输入编辑器文本行间距」），值格式「1」不是「1.0」 |
| SD-37 ★ | 颜色列表 | ExpandableListView 分组：组行 `item_editor_config_group` 高 50、箭头 50x50 padding 10、组名 16sp 粗主色高 45 marginStart 10；子行 `item_editor_config_child` 高 42、名区 marginStart 20 weight 1、名 15sp、描述 12sp 次色 gone、色块区宽 180 满高 marginEnd 15（色块形态代码填充） | 扁平 16 行：28x28 圆角 4 色块 + 「背景 WHOLE_BACKGROUND」类名 14sp + hex 13sp，padding 12（app.cpp:1781-1860） | 改分组展开形态与左侧数值；色块改 180 宽满高贴右；名改中文名 15sp（英文常量名与 hex 是自创展示，删）；分组归属（编辑器/语言）静态量不到，待截图 |
| SD-38 ● | 颜色调整弹窗 | `dialog_editor_color_adjust` 高 360 minHeight 200：输入行高 40 marginTop 20（输入框 weight 1 带 `ic_domain_menu_color` 动作图标、标题隐藏 + 色块预览宽 120 marginEnd 10）+ 1px 线次色 marginTop 10 + 代码预览区 weight 1；保存确认文案「是否保存当前主题？」/「直接退出」/「保存」；另有创建/修改主题弹窗文案族 | 无，颜色只读 | 按左侧数值补弹窗；这是编辑器主题页主功能，缺失属明显差异 |

## 7. 编辑器（顶栏 / 标签 / 查找 / 符号 / 抽屉 / 底栏）

| ID | 页 | 原版 | 现状 | 差异与修复建议 |
|---|---|---|---|---|
| SD-39 ● | 顶栏钮规格 | `local_domain_top_bar` 高 50 底 `?colorButtonNormal` elevation 0；钮一律 42x50、padding 8、背景 borderless ripple；run/undo/edit 带 marginEnd 4，menu/dots 无；run 区 42x50 内叠进度（gone，tint 主色） | 钮 42x50 图标 26、每钮额外右 padding 4（含 menu/save/dots）（app.cpp:1905-1990） | marginEnd 4 只给 run/undo/edit；图标在 42x50 padding 8 下显示区 26x34，现状 26x26 偏小，改按框内 fit；运行中进度态补齐 |
| SD-40 ○ | 顶栏左图标 | `#top_left_menu` `ic_domain_menu` + `#top_left_title_icon` gone（launcher，代码显隐） | 只有 menu 钮 | 标题图标位保留接口即可，静态 gone 不必显示 |
| SD-41 ★ | 顶栏中央 | `QiTextArrowButton#code_top_run_config` 宽 0 约束填充于 menu 与 run 之间、高满，运行配置选择（文案「运行配置」/「无」，弹窗标题同） | 项目名+文件名两行标题 Grow（app.cpp:1925-1936） | 中央改运行配置箭头钮：文案当前配置名或「无」，点开配置列表；项目/文件名移走（抽屉标题或标签已承载） |
| SD-42 ★ | 顶栏右侧构成 | 只有 run（`ic_domain_run`）/undo（`ic_edit_operation_undo`）/edit（`ic_domain_edit`）/dots（`ic_domain_dots`）。菜单文案表：edit→「编辑操作」族（撤销/重做/复制一行/删除一行/粘贴/查找/替换/对齐代码/跳转）、dots→「项目操作」（保存/备份项目/分享源码/打开工程）+「小工具」（颜色选择/路径选择）+「日志」+模式切换（编辑模式/导航模式），行项 `item_domain_menu_binder` 高 48、图标区 48 padding 12、标题 15sp 主色单行省略 | run/undo/edit(=查找开关)/save 钮/dots(=日志开关)/「返回」文字钮（app.cpp:1937-1990） | 删 save 钮与「返回」文字钮（返回走系统返回/抽屉）；edit 改开编辑操作菜单、dots 改开项目/工具菜单，菜单行按 48/图标 48 padding 12/标题 15 还原，文案用 `menu_domain_*` 全表；查找入口进 edit 菜单「查找」 |
| SD-43 ● | 标签栏 | `widget_multiple_window` 底 surface：1px 线 divider + TabLayout 高 40；标签 `widget_tab_view` 底 `?colorBackground`：标题 14sp 次色居中单行省略 weight 1 padding 左右 2、关闭 24x24 padding 4 marginEnd 5 borderless ripple、指示条高 2 主色、未选 gone；空状态图 300 + 「当前没有打开任何东西」14sp marginTop -50 paddingTop 50；Banner 高 56 marginTop 40 gone | 标签左排、标题+「 *」脏标记、关闭 24、指示条未选画 background 色、栏底 surface、标签间距 2（app.cpp:1995-2050） | 标题改居中 weight 1 省略；脏标记原版静态无「 *」，改法待截图（先删或标注）；指示条未选不画；空状态文案位置同 SD-15 改 -50；Banner 位预留 |
| SD-44 ★ | 查找条 | `widget_finding_operation_bar` 覆盖编辑区顶部（gravity=top、gone 初始）：顶 1px 线；查找行高 36：输入 14sp hint「搜索」无底 paddingStart 4 weight 1 + 1px 竖线 + 四图标钮 32x32 padding 8 margin 2（`ic_ignore_case`/`ic_regex`/`ic_find_prev`/`ic_find_next`，prev/next 带 selectable 背景）；1px 线；替换行高 36：输入 hint「替换」+ 1px 竖线 + 「替换」「全部」各宽 54 高满 13sp 居中 selectable 背景；底 1px 线 | 占流式两行 36：带框 TextField 高 32 + 查找图标钮 + 文字钮「上一个/下一个」；替换行同 +「替换/全部」宽 54 padding 6（app.cpp:2075-2145） | 改覆盖层贴编辑区顶；图标钮换四张原版图（直接引用）32/padding 8/margin 2；输入改无底 paddingStart 4；补 1px 竖分隔与上下线；替换钮高满 36 |
| SD-45 ★ | 符号栏 | `fragment_domain_content_body` 内 `QiOperatorInputBar` 高 37、gravity=bottom **覆盖**编辑区；`widget_operator_input_bar`：1px 线 divider + 横滚区底 `?colorButtonNormal`，按钮代码生成；符号色 `defaultSymbolInputBackgroundColor`=background_light（深 background_dark）、`defaultSymbolInputTextColor`=black（深 white）。**符号清单不在 strings/array/assets/layout 任何一处**（已全查） | 占流式：1px 线 + 横滚 Chip 高 36 padding 4 间距 6 底 surface，符号自创 16 个（类/方法/事件/结束/如果/变量/括号/冒号/等号/[[ ]]/. , 引号 //）（app.cpp:2378-2398） | 改覆盖层高 37 贴底（1px 线+36 内容）；按钮改扁平文本钮、底/字色按左（浅白底黑字、深黑底白字），删 Material Chip 形态；清单只能等真机截图，现状 16 个标注自创、不要当原版 |
| SD-46 ★ | 抽屉骨架 | `activity_domain` QiDrawerLayout 全屏：主区顶栏+编辑区+底部 BottomSheet；左抽屉 gravity=start、右抽屉 gravity=end，均 match×match（宽度代码控制、无 dimen）；抽屉内 `fragment_domain_left/right`：外透明、内卡 `bac_card_no_left/right`（ripple+surface，一侧直角）→ 标题栏 `ToolPageTitleBar` 高 45（layout 预览文案三处都写「右侧工具页」，左抽屉代码应改「左侧工具页」=`title_domain_left`）+ ViewPager2 weight 1 底 windowBackground + 底栏高 50 工具页切换钮（代码填充） | 单左抽屉只盖编辑区（顶栏/标签下），标题「项目文件」15sp 粗 + 关闭钮 36，底栏高 50「新建文件/新建文件夹」+项目名，底 background（app.cpp:2255-2295,2355-2375） | 抽屉改全高覆盖（含顶栏）；标题改「左侧工具页」形态（ToolPageTitleBar 内部规格静态量不到，待截图）；底栏改工具页切换（文件/结构等，`title_domain_left_structure`「结构」）；补右抽屉（Git「Git」/AI 页，`fragment_domain_right_git`）；宽度等真机量，不要用 Material 360 冒充 |
| SD-47 ● | 文件树行 | `item_tree_view_file` 高 36：箭头 36x36 padding 5 `ic_arrow_right`（fill 白、tint 代码处理）、文件图标 40x40 padding 6（代码按类型填 `ic_file_*`）、名 marginStart 2、字号/色未声明（默认约 16sp 主色）；树底 surface marginBottom 1；加载遮罩「加载中...」/「取消」 | 高 36、箭头 36 padding 5 次色、图标 40 padding 6、名 14sp marginStart 2、选中主色、缩进 18/级（app.cpp:405-480） | 名改默认字号（约 16）主色，选中态原版静态无主色证据；箭头 tint 待截图；`ic_file_*` 全集含 apk/csml/excel/form2/html/kotlin/layout2 等，现状映射只覆盖子集，补映射表 |
| SD-48 ● | 底部日志 | `code_fragment_bottom` BottomSheet：minHeight 300、底 windowBackground、覆盖编辑区；内同抽屉结构（1px 线+标题栏 45+ViewPager2+底栏 50），页名「构建」`title_domain_bottom_build_log`/「日志」`title_domain_bottom_debug_log`、「清除日志」 | 占流式高 300 面板（标题「日志」+「补全」钮+「收起」）或常显 slim 行（补全+状态文+「日志」）（app.cpp:2400-2455） | 改 BottomSheet 覆盖形态、标题栏 45+底栏 50、双页构建/日志；删常显 slim 行与「补全」钮占位（补全入口原版位置静态无证据）；状态文「就绪」自创 |
| SD-49 ○ | 浮动通知 | `NotificationFloatView` 宽 250、高 wrap、maxHeight 400、gravity 右下、marginBottom 20 | 宽 250、右距 12、下距 20、圆角 8、「关闭」文字钮（app.cpp:2325-2350） | 尺寸已对齐；关闭形态与圆角静态量不到，待截图，不要把圆角 8 当原版值 |
| SD-50 ● | 编辑器菜单文案 | 长按/代码菜单 strings 全表：转到定义/转到实现/查找符号/代码重构/查找引用/重命名/代码生成；复制/剪切/粘贴/全选；标签菜单关闭当前/关闭其他/关闭所有；文件菜单新建文件/新建文件夹/导入文件/打开文件/刷新文件夹/重命名/删除文件 | 树长按菜单：新建文件/新建文件夹/重命名/删除/取消；标签无长按菜单 | 菜单文案与项按 strings 表补齐（删除文件≠删除、加导入/打开/刷新）；标签长按菜单补三项 |

## 8. 底栏目的地页 / 弹窗形态 / 横屏

| ID | 页 | 原版 | 现状 | 差异与修复建议 |
|---|---|---|---|---|
| SD-51 ● | 功能/文档/插件/登录页 | 目的地 fragment 名静态未确认；相关 strings：`title_compass`「发现」、`title_me`「我」、插件页 `activity_program_manage`+`item_plugin` 族、登录 `activity_login`（含登录/注册 fragment）、云版文案族（`tip_cloud1-3`、`text_start_cloud`「开启云书契」） | 四页全自创占位文案（功能六项分期表、文档占位、插件拍板说明、登录未接入说明）（app.cpp:1300-1390） | 静态只能定文案碎片，整页形态等真机截图；占位文案里的分期/拍板说明是开发语言，不应出现在产品界面，至少换成原版语气文案 |
| SD-52 ● | 底部弹窗形态 | `dialog_bottom(_list)`：全屏 elevation 10，底部卡 `bac_card`（上圆角 15），内容区 minHeight 150 paddingBottom 50，标题 20sp 主色居中 padding 12/12/12/5，列表/内容区 weight 1；按钮区：主钮高 50 margin 左右 15 下 10 `QiUI.ButtonPrimary`、次钮 ButtonExtra、取消区 `bac_card_no_radius` 内 ButtonNegative 高 50 同 margin，文案「确定/取消」 | 确认/重命名为居中卡片 sheet：标题 16sp 粗、文 14sp、Material 按钮右排、圆角 15、padding 16（app.cpp:755-895） | 所有确认/重命名/选择类弹窗改底部弹窗形态与左侧数值；标题 20sp 居中是显著特征 |
| SD-53 ○ | 项目类型图标 | `ic_box_blue/green/light_blue/pink/red` 五色盒子 + `ic_project_type_default` | 只用 blue/green/pink 按模板映射（app.cpp:1188-1195） | 盒子色应按工程类型而非模板，补 light_blue/red 映射位 |
| SD-54 ● | 横屏 land | 10 个 land layout：主页顶栏+底栏并排高 56、顶栏高 35 标题「书契」、底栏高 35 纯文字菜单、FAB 35 gone、中央菜单 450x260 靠右、启动/须知 land 版 | 无横屏适配（竖屏布局拉伸） | 横屏整套未做，P1 已记；数值见 INVENTORY §3.3 与本表 SD-19 注，待真机横屏截图后实施 |

## 9. 静态定不了、必须等真机截图的项（不要猜）

1. 设置项**顺序与分组归属**、开关/箭头类型逐项对应
   （strings 只给文案池）；软件主题选择弹窗形态。
2. 符号栏**符号清单与按钮尺寸/间距**（资源里不存在）。
3. 抽屉**宽度**、ToolPageTitleBar 内部构成、左右抽屉工具页
   清单与底栏切换钮形态；右抽屉 Git/AI 页构成。
4. 运行配置弹窗构成与默认配置名；edit/dots 菜单实际分组。
5. 中央菜单 FAB 触发关系（菜单 vs 创建方式列表）、遮罩
   透明度、关闭区靠左是否与截图 FAB 右端矛盾、web2 卡用途。
6. Splash ICP 文案与时长、设置底部 ICP 文案、欢迎跳过/开始
   显隐时机、指示点是否显示。
7. 模板网格列数、项目网格列数默认值、搜索页构成、
   功能/文档/插件/登录四目的地页构成。
8. 编辑器默认字号/字体、文件树名号与箭头 tint、标签脏标记
   形态、通知卡圆角与关闭形态、颜色分组归属与色块形态。

## 10. 建议直接引用的原版 drawable（D-3 已授权，只建议未提取）

- 中央菜单：`ic_main_bottom_menu_ticket`（导入工程，现状误用
  `ic_directory`）、`bac_card_trans` 的色值（TransMain 四色，
  见 SD-03/20）。
- 查找条：`ic_ignore_case`、`ic_regex`、`ic_find_prev`、
  `ic_find_next`。
- 顶栏状态：`ic_main_top_topic_new`、`ic_main_top_hot_new`。
- 编辑器菜单图标族：`ic_domain_menu_*`（save/backup/share/
  open/git/logcat/build_log/color/path/toolbox/delete）、
  `ic_edit_operation_*`（copy/delete/find/format/paste/redo/
  replace/undo）、`ic_domain_config`、`ic_domain_layer`、
  `ic_domain_switch_to_nav`、`ic_domain_toolpage_log_clear`。
- 文件图标全集：`ic_file_*`（apk/csml/excel/form2/gitignore/
  html/html2/jar/java/json/kotlin/layout/layout2/…）+
  `ic_directory`。
- 欢迎指示点：`bac_welcome_dot_t`、`bac_welcome_dot_f`；
  字体：`font/icon_back`（返回字形）、`assets/fonts/consolas.ttf`
  （编辑器默认字体候选）。
- 卡面色值：`bac_card_no_bottom(_small)`、`bac_card_no_left/
  right`、`bac_card_border`、`bac_main_search_bar` 的圆角/边
  规格（数值已在各条给出，HuxerUI 侧按数值复刻即可，
  不必搬 shape XML）。
