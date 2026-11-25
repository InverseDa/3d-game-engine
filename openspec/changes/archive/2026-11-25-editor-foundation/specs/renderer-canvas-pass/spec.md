# Renderer Canvas Pass Specification Delta

## Purpose

在 Renderer 与 RFG 中提供与具体 UI 框架解耦的通用 2D 裁剪图元画布渲染通道（`CanvasPass`），将带纹理采样、Alpha 混合与每批次 Scissor 裁剪的 2D 图元直接渲染到目标渲染附件，同时服务当前 Editor UI 与未来自研 UI / Game HUD。

## ADDED Requirements

### Requirement: Render backend-neutral clipped 2D canvas draw lists via RHI and RFG

Renderer SHALL 提供不依赖任何第三方 UI 库的 `CanvasPass` 渲染通道，接受通用的 2D 顶点、索引、每批次裁剪矩形（Scissor）、绑定纹理视图与 Alpha 混合状态，通过自有 RHI 命令列表与 RFG 依赖图执行绘制，禁止上层视图层直接操作底层 Vulkan 句柄。

#### Scenario: Composite textured 2D quads with alpha blending and per-batch scissor

- **WHEN** 调用方提交包含多个裁剪区域、不同纹理（如字体图集与离屏视口纹理）及半透明图元的画布绘制列表
- **THEN** `CanvasPass` 通过 RHI Alpha Blend 与动态 Scissor 按提交顺序绘制各批次，裁剪区外不发生绘制越界，且每帧动态顶点/索引上传缓冲按帧槽隔离

#### Scenario: Handle empty or clipped-out canvas draw commands safely

- **WHEN** 提交的画布绘制列表为空，或某绘制批次的裁剪矩形宽高为零或完全位于目标区域之外
- **THEN** `CanvasPass` 跳过无效绘制命令而不产生 RHI/Vulkan 验证错误或设备崩溃

### Requirement: Preserve linear/SRGB color parity when sampling offscreen viewports and UI textures

`CanvasPass` SHALL 正确区分已在渲染管线中完成硬件 SRGB 编码的离屏视口纹理与以 SRGB 顶点色提交的界面图元，使输出到 SRGB Swapchain 的 3D 视口色彩与直接呈现模式一致且界面不发生双重 Gamma 泛白。

#### Scenario: Present an offscreen SRGB viewport texture inside a UI panel

- **WHEN** `PostProcessPass` 将 HDR `SceneColor` 映射输出到 `R8G8B8A8_SRGB` 离屏 `ViewportColor`，随后 `CanvasPass` 将其绘制到 SRGB Swapchain 内的视口区域
- **THEN** 视口内的像素颜色与直接输出到 Swapchain 的 Game 模式保持一致（每通道误差 ≤ 1），且叠加其上的半透明 UI 控件颜色准确
