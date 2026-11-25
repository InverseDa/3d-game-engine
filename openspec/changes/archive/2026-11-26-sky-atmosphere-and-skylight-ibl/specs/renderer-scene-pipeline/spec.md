# Renderer Scene Pipeline Specification Delta

## ADDED Requirements

### Requirement: Support optional SkyPass between BasePass and PostProcessPass

当场景快照包含启用的 `SkyAtmosphere` 时，内置场景渲染管线 SHALL 在 `BasePass` 与 `PostProcessPass` 之间插入 `SkyPass`（`ShadowDepth → BasePass → SkyPass → PostProcessPass → [OverlayPass] → [CanvasPass]`），复用 `SceneColor`（`LoadOp::Load`）与 `SceneDepth`（深度比较 `LessOrEqual`、关闭深度写入）绘制天空背景；当场景无启用 `SkyAtmosphere` 时 SHALL 完全省略 `SkyPass`。

#### Scenario: Execute SkyPass in HDR pipeline before PostProcessPass

- **WHEN** Game 或 Editor 渲染包含启用 `SkyAtmosphere` 的 PBR 场景（如 `Lantern`）
- **THEN** RFG 在 `BasePass` 之后与 `PostProcessPass` 之前自动编排 `SkyPass`，HDR 天空随前景几何一同进入 `PostProcessPass` 的 ACESFit 色调映射，全程 Vulkan 验证错误为零

#### Scenario: Omit SkyPass when no active SkyAtmosphere exists

- **WHEN** 渲染不含 `SkyAtmosphere` 或大气停用的场景（如 `DemoContent` 回归场景）
- **THEN** RFG 帧图不包含 `SkyPass`，既有像素验收基准保持完全一致
