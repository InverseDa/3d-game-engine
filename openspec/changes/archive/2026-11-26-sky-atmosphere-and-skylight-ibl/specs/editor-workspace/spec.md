# Editor Workspace Specification Delta

## ADDED Requirements

### Requirement: Inspect, edit, and undo peer SkyAtmosphere and SkyLight entities

Editor SHALL 将 `SkyAtmosphere` 与 `SkyLight` 作为与 `DirectionalLight` 平级的场景实体一等支持：在 Scene Outliner 中展示类型标签、支持 3D Viewport 标记球点选、在 Inspector 中实时编辑全部大气与天光参数并纳入 `Ctrl+Z` / `Ctrl+Y` 撤销重做事务及 `Ctrl+S` 安全保存。

#### Scenario: Edit SkyAtmosphere and SkyLight live in the Editor with Undo/Redo

- **WHEN** 用户在默认 `Lantern` 场景的 Outliner 中分别选中 `[SkyAtmosphere]`、`[SkyLight]` 或 `[DirectionalLight]` 实体，在 Inspector 中调整太阳方向、大气亮度系数、天光强度/色调或切换启用状态，并执行 `Ctrl+Z` / `Ctrl+Y` 与 `Ctrl+S`
- **THEN** Viewport 中的天空盒与金属 PBR IBL 反射实时同步变化，单次 `Ctrl+Z` / `Ctrl+Y` 精确撤销与重做拖拽后的参数变更，`Ctrl+S` 将修改经 Scene v3 校验后安全写回磁盘
