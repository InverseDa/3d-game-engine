# Renderer Overlay Pass Specification Delta

## Purpose

在 Renderer 与 RFG 中提供后端无关的 3D 世界空间辅助线框与着色几何覆盖通道（`OverlayPass`），在离屏视口色调映射之后叠加渲染场景辅助网格、选中实体包围盒及引擎原生 3D Transform Gizmo，同时与任何第三方 UI 框架保持解耦。

## ADDED Requirements

### Requirement: Render depth-tested and always-on-top 3D overlay geometry via RHI and RFG

Renderer SHALL 提供后端无关的 3D 辅助绘制通道（`OverlayPass`），支持以世界空间 3D 顶点提交线段列表与着色三角形列表，并区分为尊重场景深度的遮挡层与始终可见的顶层覆盖层，通过自有 RHI 管线与 RFG 依赖图执行绘制。

#### Scenario: Composite depth-tested grid and always-on-top Gizmo onto ViewportColor

- **WHEN** 调用方提交包含世界参考网格与选中包围盒（深度测试层）以及 3D Transform Gizmo 手柄（顶层覆盖层）的叠加绘制列表
- **THEN** `OverlayPass` 在保留 `ViewportColor` 既有画面内容的前提下，使用 `SceneDepth` 正确遮挡被实体挡住的网格与辅助线，同时确保顶层 Gizmo 手柄不被场景网格遮挡，且每帧动态上传缓冲按帧槽隔离

#### Scenario: Skip empty overlay draw lists without altering ViewportColor

- **WHEN** 提交的 3D 叠加绘制列表不包含任何线段或三角形顶点
- **THEN** `OverlayPass` 安全跳过绘制而不清空既有 `ViewportColor` 内容，且不产生 RHI 或 Vulkan 验证错误

### Requirement: Preserve accurate un-tonemapped SRGB overlay colors on ViewportColor

`OverlayPass` SHALL 在 `PostProcessPass` 色调映射之后绘制叠加图元，并对输入顶点 SRGB 颜色执行正确的线性解码后写入 `R8G8B8A8_SRGB` 离屏视口纹理，确保坐标轴与选中高亮色泽清晰准确、不发生双重 Gamma 泛白或被 HDR 色调映射扭曲。

#### Scenario: Render primary RGB Gizmo axes onto an SRGB ViewportColor target

- **WHEN** 以纯红、纯绿、纯蓝及高亮黄的 SRGB 顶点色提交 3D 坐标轴与悬停手柄并输出到 `R8G8B8A8_SRGB` 目标
- **THEN** 叠加图元经线性解码并写入 SRGB 目标后颜色与预期轴色一致，且不破坏下方已色调映射的 PBR 场景像素
