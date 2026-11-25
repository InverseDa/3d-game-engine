# renderer-scene-pipeline Specification

## Purpose

Provide a reusable rendering path from a scene snapshot to the application output, with backend-specific handles confined to the graphics backend and a staged solid-geometry scene for verification.

## Requirements

### Requirement: Own built-in scene pass resources in Renderer

The Renderer SHALL support recording the built-in scene pipeline from the frame's execution inputs and a scene snapshot containing pass-independent mesh and material references. The graphics backend SHALL retain ownership of native Vulkan objects and descriptors.

#### Scenario: Render a logical scene and resize its output
- **WHEN** the application records frames and resizes its presentation target
- **THEN** Renderer selects its pass pipelines and rebuilds the relevant attachments without requiring per-pass configuration by the application

### Requirement: Stage an editable three-dimensional sample

The Win64 Game and Editor build SHALL stage the textured box, pillar and ground scene through the existing asset pipeline.

#### Scenario: Inspect the same object from multiple angles
- **WHEN** the developer opens the solid sample and navigates around the box
- **THEN** the visible faces, occlusion and lighting change according to the 3D geometry, and SceneTool can validate the sample references

### Requirement: Support offscreen viewport rendering and optional CanvasPass composition

内置场景渲染管线 SHALL 支持两种输出模式：Game 模式维持 `ShadowDepth → BasePass → PostProcessPass` 直接写入 Swapchain；Editor / UI 模式支持将 `PostProcessPass` 输出到可独立缩放的离屏 LDR `ViewportColor`（`R8G8B8A8_SRGB`），并由尾随 `CanvasPass` 在同一 RFG 帧图中将 `ViewportColor` 与 2D 界面图元合成到 Swapchain。

#### Scenario: Execute offscreen viewport and CanvasPass in one RFG graph

- **WHEN** 应用向场景渲染器提交本帧场景快照与有效的 `FCanvasDrawList` 及独立视口尺寸
- **THEN** RFG 编译并按 `ShadowDepth → BasePass → PostProcessPass → CanvasPass` 顺序执行，自动插入 `ViewportColor` 从渲染目标到着色器只读资源的屏障转换，且视口尺寸变化仅重建场景与视口离屏附件而不影响主 Swapchain 与场景纹理资产

#### Scenario: Keep Game swapchain path unchanged when no canvas is submitted

- **WHEN** Game 应用不提交画布绘制列表直接录制场景帧
- **THEN** 管线按原 `ShadowDepth → BasePass → PostProcessPass` 直接写入 Swapchain，像素输出与历史验收基准一致
