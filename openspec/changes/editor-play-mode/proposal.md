# Proposal

## Why

第二阶段 2.6 要从正在制作的场景直接试运行。当前编辑器在作者世界执行游戏更新，试运行可能改变待保存内容，也没有独立的运行时钟和退出路径。

## What Changes

- 在工作区提供 Play、Stop 和运行状态，从内存中的作者场景进入独立的运行世界。
- 仅在运行世界推进游戏逻辑。使用场景主相机和独立的漫游视角，隐藏编辑辅助图形。
- 运行期间保护编辑命令和文档。停止或模拟失败后恢复选择、视角、历史、保存点与未保存内容。

## Capabilities

### New Capabilities

无。

### Modified Capabilities

- `editor-workspace` 增加隔离的 Play / Stop 生命周期和文档保护。

## Impact

涉及 EditorCore、EditorView、BuilderTests 和说明文档。复用 Scene、World、WorldRenderer 与已加载的资产，保持 Game 依赖和场景格式兼容。
