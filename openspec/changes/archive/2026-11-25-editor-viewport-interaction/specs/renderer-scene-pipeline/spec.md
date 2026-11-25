# Renderer Scene Pipeline Delta

## ADDED Requirements

### Requirement: Support optional 3D OverlayPass between PostProcessPass and CanvasPass

当应用在 Editor / UI 模式下同时提交 3D 叠加绘制列表时，内置场景渲染管线 SHALL 在 `PostProcessPass` 与 `CanvasPass` 之间插入 `OverlayPass`，按 `ShadowDepth → BasePass → PostProcessPass → OverlayPass → CanvasPass` 顺序在单一 RFG 帧图中编排执行，并在未提交叠加列表或处于 Game 模式时完全省略该 Pass。

#### Scenario: Execute full Editor 5-pass RFG frame graph with OverlayPass

- **WHEN** Editor 应用在单帧内提交场景快照、非空 `FOverlayDrawList` 与 `FCanvasDrawList`
- **THEN** RFG 自动插入 `ViewportColor` 写入衔接与 `SceneDepth` 只读深度测试所需屏障，依次执行 `ShadowDepth → BasePass → PostProcessPass → OverlayPass → CanvasPass`，全程 Vulkan 验证错误为零

#### Scenario: Omit OverlayPass for Game frames and empty overlays

- **WHEN** Game 应用录制标准场景帧，或 Editor 未传入 `OverlayDrawList`
- **THEN** RFG 帧图不包含 `OverlayPass`，Game 像素输出与历史验收基准完全一致
