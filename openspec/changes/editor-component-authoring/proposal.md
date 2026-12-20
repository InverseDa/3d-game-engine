# Proposal

## Why

2.2 已经能创建和保存场景。空实体仍只能编辑变换，无法在编辑器里放入网格、相机或新的光源。

## What Changes

- 在 Inspector 中为已有实体添加和移除相机、方向光、天空大气、天光及网格组件。
- 从当前目录按类型挑选网格和材质，按需加载，允许替换已有绑定。
- 复用场景命令历史和保存点，保护活动相机、光照约束和渲染可用性。失败时保留原有组件。

## Capabilities

### New Capabilities

无。

### Modified Capabilities

- `editor-workspace` 支持组件增删、资产绑定和可撤销的场景搭建。

## Impact

涉及 EditorCore、EditorView、BuilderTests 和编辑器说明。复用 World、现有资产加载会话和场景 JSON。
