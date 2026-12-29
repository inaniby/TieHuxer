# example.my-plugin（SDK v3 执行闭环示例）

演示 2026-12-21 插件执行闭环三件套，四项各一：

1. **编辑器长按菜单** `domain.menu.editor.code`「选中加引号（插件）」：
   `when` 限 `.t` 文件且有选区；点击执行 `菜单动作()`，按
   `宿主.取动作标识()` 分发，`编辑器.替换选中文本` 经宿主文档
   版本校验落笔。
2. **文件树菜单** `project.event.fileUi`「删除此文件（插件）」：
   `when.target=file`；`文件树.取目标路径()` 取长按目标，
   `工作区.请求删除` 只登记 effect，宿主弹「确定删除？」确认，
   插件不能绕过。
3. **工程模板随包拷贝** `project.manager` 工程类型「示例工程」：
   模板 `empty` 声明 `files[]`（包内 `resources/templates/empty/`
   下两文件），创建工程时真拷贝到新工程，`{{app_name}}` /
   `{{project_name}}` 等占位按创建字段替换。
4. **动态补全** `project.language.engine` `language.dynamic=true`：
   编辑器补全时宿主在沙箱调用 `补全()`（300ms deadline），
   `补全.添加候选` 收集候选，与静态 `symbols`/内置补全合并
   排序去重；超时/报错静默降级。

安装：插件页导入本目录打包的 `.rmx`（或开发模式）→ 批准
services（diagnostics/editor/workspace/complete/project）→ 启用。
契约细节见 `research/PUBLIC-API.md` §3.1/§4.1/§5.2/§7。
