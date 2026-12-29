# 深色 FAB 白边 + 全页沉浸式 + 绳包默认加载（2026-12-18）

用户三指：14:53 深色圆形按钮边缘还是有白边；15:19 检查所有页面
沉浸式；15:35 四截图定内置/安装基本库在项目 `绳包` 目录、新建
默认加载内置 `安卓基本库.tlb`。

## 1. FAB 白边

基线（noribbon-3ccc7204，深色虚拟屏逐 5° 环扫，脚本
`TieHuxer/tools/vd-fab-edge.py`）：红盘外 dr1–4px 粉/灰环
（G p95 37–53、pink 最多 11/72），上缘灰 (49,52,51)。用户截图
红盘外 G/B 高达 51，非黑影——深色 FAB 的 Shadow（黑 0.18
blur3）在黑底上经光栅/视频呈现为浅色光晕环。

迭代（每轮装机环扫）：去阴影+描边→dr≥1 基本干净但上缘灰更亮；
只去阴影→dr≥1 pink 全 0；Canvas 自绘圆→逐像素相同；半径
28.5→更糟（pink 18/72）退回；描边弧→AA 同样灰；现行：深色先
垫不透明黑圆 r28.7 再画红圆 r28、浅色保留 DrawShadow
（`src/app.cpp` BottomBar）。

现行判定（noribbon-32206178 起）：dr≥1 pink 全 0（dr1 G p95 8
max20、dr2 G max5、dr3 G max3），阴影环消除。残留上缘 1px 灰弧
（270° (52,49,51)）与圆盘绘制方式无关（Background/CornerRadius/
Shadow/Canvas/描边/垫黑六形态逐像素不变），且底栏五红盘图标
同帧边缘均有同类灰 AA（50–77），疑框架光栅 AA 或 h264 4:2:0
色度伪影。未定性：未与原版深色帧同法对照、未请用户实机确认
现行包是否还见白边。若实机不见/原版同有，登记 HUXERUI-ISSUES。

## 2. 全页沉浸式核查

根层单 Activity edge-to-edge：`SystemBarsAppearance` 按页背景、
非 splash 页 SafeAreaPadding、splash 全出血、overlay 在根
Stack 内。虚拟屏深浅两档逐页帧（home/sheet/create/templates/
center/settings/docs/plugins/editor/drawer，15:34–15:35）顶带
1–44dp 与底带剖面：顶栏区与页面/surface 色一致（深 home 0、
create/editor 16、浅 247/253；选择方式表 backdrop 延伸到顶
134），无异色条；底导航区深 0/浅 247 与原版截图形态一致
（底栏下手势区）。结论：已全沉浸，无代码改动。未采样页
Splash/Scheme/Welcome/Search/Terminal/TieLibs/设置子页走同一
根层，未逐页像素判定。

## 3. 绳包默认加载

原版帧：结构树 绳包（红盒）/安卓基本库（黄立方体）/
extra_java、extra_xml、依赖库、源代码（子目录折叠）；选择绳包
后 WebSocket通讯库（优化）同列。`.tlb` 布局与载荷对应见
TIE-LIB-TLB.md。

实施：
- `core/tie_lib` 新增 `EnsureBuiltinBasicLib`：从已解包载荷
  物化 `绳包/安卓基本库/{源代码←stdlib-t,extra_java,extra_xml,
  依赖库}` + lib.json（内置清单），登记 `.tiecode/libs.txt`
  启用；staging+rename、幂等保留工程副本、载荷缺失 fail-closed。
  Linux 模板物化 `绳包/Linux基本库/源代码←stdlib-t-linux`。
- `app.cpp OpenProject`：打开工程（含新建）时默认加载，
  载荷未解包先 ensurePayload；树默认展开 绳包/库目录、折叠
  库子目录；绳包下库目录黄立方体图标
  （ic_project_framework_lib）。
- `core/compiler`：构建基本库优先取工程
  `绳包/安卓基本库/源代码`（`../../依赖库` 落工程副本内），
  无副本回退载荷 stdlib-t；工程副本源码仍不重复进文件清单。

主机 473 checks 0 failures（156+203+28+57+29，tie_lib 新增
6 项物化/布局/lib.json/登记/幂等/fail-closed）。

真机（noribbon-8adfc144，虚拟屏，脚本 `tools/vd-rope.py`，
自建 RopeVerify 空绳包工程、验后删除）：物化目录五项齐、
源代码 .t 79、登记 `1\t安卓基本库`、抽屉 绳包/安卓基本库/
extra_java/extra_xml/依赖库/源代码/初始代码.t 全在、构建
6.3s 出 APK 并弹安装框（未安装测试包）。`构建成功` 文本未进
dump（安装框覆盖），以 APK 产物+安装框为据。

双包 v1+v2+v3 全签：debug TieHuxer-debug-fb2b7708.apk
24,352,420 B md5 fb2b7708f5a235082b05ec7f710cbc63 sha256
1710f01aab3fa40373d5abf3c8a85c9ddb07ee4301f00626105585e29b7cf13f；
无缎带 TieHuxer-noribbon-8adfc144.apk 22,361,764 B md5
8adfc1440003524d4dc75f7bdbe69bd7 sha256
1638ce8784cf9ebeb99555396b3be4315f6acca2e6345dc15479f88c0e4d6ab2
（已装真机 15:52:39）。载荷复用已发货 c1430c4 二进制
（REUSE_PAYLOAD=1）。
