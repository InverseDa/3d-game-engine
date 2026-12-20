# Proposal

## Why

编辑器目前只能切换内置样例和重载。未保存的场景会在切换或关窗时被丢弃，直接保存样例还可能改写生成目录。2.2 让用户可以新建、独立保存并重新打开场景。

## What Changes

- 增加新建、打开和另存为入口及快捷键，显示当前文档名称、路径和未保存状态。新场景提供活动相机和基础光照。
- 样例和未命名场景的首次保存使用另存为。成功后后续保存、重载及资产刷新使用独立文件，沿用当前资产目录。
- 新建、打开、切换样例、重载、刷新及退出前保护未保存的场景。保存失败、取消或候选加载失败时保留工作现场。

## Capabilities

### New Capabilities

无。

### Modified Capabilities

- `editor-workspace` 增加场景文档生命周期、文件选择、保存目标及放弃修改确认。

## Impact

涉及 EditorCore、EditorView、Platform 的 Win64 文件选择及关闭请求、BuilderTests 与使用说明。复用 Scene JSON 和当前资产加载流程，保持 Game 退出行为、材质预览范围及原有文件格式。
