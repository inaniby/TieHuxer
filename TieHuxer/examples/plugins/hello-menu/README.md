# 示例插件：你好菜单（example.hello-menu）

脚本档插件包的最小合法形态（THP-12 第一示例，P3 沙箱真执行）：

- `META-INF/program.json` —— 清单，实物 .rmx 格式（字段对照
  aster-0.13.rmx 与宿主内置 Javac8.rmx）：`minSupport: 3`（只接受 3，
  1/2 旧包明确拒绝）、`engine: "script"`（新档位值；实物旧值
  `plugin`/`js` 明确拒绝）、`versionCode`/`versionName`、`vendor`、
  扩展点 `domain.menu`（实物点名）+ `class`；`services`/`settings`
  为新体系新增声明（实物插件无清单设置 schema，设置走
  `platform.settingsBuilder` 类）；扩展声明上的 `ui` 字段是新体系
  界面贡献数据形态（菜单标题/顺序/分组，宿主不执行插件代码即可
  列进三点菜单，见 `research/PLUGIN-INTERFACES.md` §1/§3）。
- `main.t` —— 入口源码：菜单动作读设置 greeting/repeat/verbose，
  经诊断服务上报（沙箱 .t 子集，规格见 plugin-sdk/SCRIPT-SUBSET.md）。

验证路径（主机测试 `tests/plugin_tests.cpp` 覆盖）：inspect → 批准
（绑摘要+档位+授权）→ install → 列表可见 → 启用（激活校验）→
禁用 → 卸载。目录形态与 ZIP bundle 形态摘要相同，一份批准两边通用。

手动导入：把本目录或其 .rmx/.zip 放到 `<storage_root>/import/`，插件页
「导入插件」扫描候选，点选后走 inspect → 批准 → 安装。
