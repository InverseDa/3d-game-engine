# Proposal: Editor Viewport Interaction (Stage 2B)

## Why

Stage 2A（`editor-foundation`）已经交付了基于 `FCanvasPass`、`EditorCore` 与 `EditorView` 的停靠式编辑器工作区，但用户仍只能在左侧树中点选实体、在右侧 Inspector 里键入数值，且所有编辑均不可撤销。在推进 IBL/多光源等更复杂渲染特性前，需要补齐**直接在 3D Viewport 内点选、使用引擎原生 3D Gizmo 直观操控变换、并支持安全 Undo/Redo** 的完整编辑闭环，同时保持零 `ImGuizmo` / 零 ImGui 泄漏到核心层的设计边界。

## What Changes

- **RHI 线框图元拓扑扩展**：在 `FRHIPipelineDesc_Graphics` 中向后兼容地新增 `EPrimitiveTopology`（默认 `TriangleList`，新增 `LineList`），并在 Vulkan 管线构建中支持线段列表绘制。
- **后端无关 3D 辅助绘制通道（`FOverlayPass`）**：在 `Renderer` 新增 `OverlayVS.lsf` / `OverlayPS.lsf` 与 RFG 节点 `OverlayPass`，支持提交世界空间 3D 线段与着色三角形列表（分“深度测试层”与“顶层覆盖层”两层），在 `PostProcessPass` 之后直接叠加写入离屏 `ViewportColor`（读取 `SceneDepth` 实现真实遮挡），且不改变 `LimitlessGame` 渲染路径。
- **引擎原生 3D Picking 与 3D Transform Gizmo（`EditorCore`）**：在零 ImGui 依赖的 `EditorCore` 中实现屏幕射线反投影、实体 OBB（本地空间 Ray-AABB）与灯光/相机标记点选、屏幕恒定尺寸的 **Translate（W）/ Rotate（E）/ Scale（R）** 3D Gizmo（支持 World/Local 空间、悬停高亮、平面/单轴拖拽），输出 `FOverlayDrawList` 交由 `FOverlayPass` 渲染，绝不引入 `ImGuizmo`。
- **命令模式 Undo / Redo 历史栈（`EditorCore`）**：新增有界事务历史栈 `FEditorCommandHistory`，支持 `Ctrl+Z` / `Ctrl+Y`（及 `Ctrl+Shift+Z`），覆盖实体新建/删除（完整恢复原 UUID 与组件）、Transform（连续 Gizmo/Inspector 拖拽自动合并为单次事务）、DirectionalLight、Camera 与 PBR 材质调参。
- **视口体验打磨（`EditorCore` + `EditorView`）**：新增 `F` 键聚焦选中物体、右键漫游期间滚轮调节飞行速度、Viewport 顶部紧凑工具栏（Gizmo 模式/空间/网格开关）及 `Edit` 菜单（`Undo` / `Redo` / `Focus Selected`）。

### Out of Scope

- 不引入 `ImGuizmo` 或任何第三方 3D Gizmo 库。
- 不实现多选（框选/Shift 批量变换）、资产拖拽实例化、Prefab 嵌套或材质球磁盘资产回写（仍为实时会话 UBO 调参）。
- 不实现 IBL / Skybox / 多光源（留待下一阶段路线 B）或自研 UI 系统（留待路线 C）。

## Capabilities

### New Capabilities
- `renderer-overlay-pass`: 后端无关的 3D 世界空间辅助线框与 Gizmo 几何绘制通道（`OverlayPass`），支持基于场景深度的遮挡层与无深度测试顶层覆盖层绘制。

### Modified Capabilities
- `editor-workspace`: 在既有编辑器工作区中新增 3D 视口点选、引擎原生 3D Transform Gizmo 操控、`EditorCore` Undo/Redo 命令栈、`F` 键聚焦与漫游调速能力。
- `renderer-scene-pipeline`: 在 Editor 离屏渲染管线中支持于 `PostProcessPass` 与 `CanvasPass` 之间插入可选 `OverlayPass`，同时保持 Game 直写 Swapchain 路径不变。

## Impact

- **RHI**：`RHIDescription.h`、`VulkanPipeline.cpp` 新增向后兼容 `EPrimitiveTopology`。
- **Shaders & Builder**：新增 `Engine/Shaders/Contracts/OverlayBindings.lsi`、`Engine/Shaders/Passes/OverlayVS.lsf`、`OverlayPS.lsf`，并接入 `VulkanShaders.ts` 离线编译列表。
- **Renderer**：新增 `OverlayPass.h/.cpp`、`FOverlayDrawList`，扩展 `FSceneRenderPipeline` 与 `FSceneRenderer` 支持可选 `FOverlayDrawList` 录制。
- **EditorCore**：新增 `EditorCommandHistory.h/.cpp`、`EditorViewportInteraction.h/.cpp`（Ray Picking、3D Gizmo、Grid/Selection Overlay 构建），扩展 `EditorSession` 与 `EditorCameraNavigation`（聚焦与调速）。
- **EditorView**：扩展 `ImGuiPlatformBridge`（`Ctrl+Z` / `Ctrl+Y` / `W/E/R/Q/F` / 视口内鼠标事件）与 `EditorApplication`（Viewport 工具栏、`Edit` 菜单、拖拽事务合并）。
- **Tests & Docs**：在 `BuilderTests` 新增 OverlayPass、Picking/Gizmo 数学、Undo/Redo 单元测试；更新 `Docs/Editor.md` 与 `Docs/Renderer.md`。
