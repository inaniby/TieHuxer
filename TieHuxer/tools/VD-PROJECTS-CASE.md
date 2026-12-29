# vd 判定脚本 projects 路径大小写（2026-12-20）

项目目录已由 `<root>/projects/` 改为大写 `<root>/Projects/`
（原版形态；旧目录启动/扫描时逐项目复制迁移、不删除，迁移后
只认大写，见 `src/core/project_store.cpp`
`MigrateLegacyProjectsDir`）。

- 本目录既有 `vd-*.py` 判定脚本写的是旧小写
  `/sdcard/AsterIDE/projects/...`，是当时轮次的历史脚本，
  **原样保留、不要直接复用判定新包**：新项目建在大写
  `Projects/` 下，旧脚本的 `ls`/`rm -rf`/读文件会落到保留的
  旧目录上（名字还在、内容已分叉），判定结果不可信。
- 新写的判定脚本一律用 `/sdcard/AsterIDE/Projects/...`；
  需要验迁移本身时才同时查小写旧目录（应保留、不再新增）。
