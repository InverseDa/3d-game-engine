# Design: Editor Viewport Interaction (Stage 2B)

## Context

`editor-foundation`（Stage 2A）已经建立了三层清晰边界：`Renderer::FCanvasPass`（2D 画布通道）、`EditorCore`（零 ImGui 依赖的纯 C++ 领域状态）与 `EditorView`（唯一允许 `#include <imgui.h>` 的薄视图层）。详见 [proposal.md](proposal.md) 中的动机与范围界定。

当前 `FRHIPipelineDesc_Graphics` 仅固定使用 `VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST`，`FSceneRenderPipeline` 按 `ShadowDepth → BasePass → PostProcessPass → CanvasPass` 编排；`WorldRenderer` 使用右手系、局部 `-Z` 前向、Vulkan `[0, 1]` 深度与负 Y 缩放投影矩阵，且每个 `FMeshAsset` 已在加载时计算并持有准确的 `LocalBounds`。

## Goals / Non-Goals

**Goals:**
- 通过最小、向后兼容的 RHI 拓扑扩展与 `Renderer::FOverlayPass`，实现可复用于 Editor Gizmo 与未来运行时调试绘制的 3D 叠加通道。
- 将 3D Picking、3D Gizmo 交互数学、世界参考网格/包围盒几何构建与 Undo/Redo 命令栈全部沉淀在零 ImGui 依赖的 `EditorCore` 中，保证可在无窗口 `LimitlessTests` 中全覆盖单元测试，且未来替换自研 UI 时零重写。
- 在不破坏 `LimitlessGame` 渲染路径与既有 F5/F6/F7/`Ctrl+S` 契约的前提下，补齐 `W/E/R`、`F`、`Ctrl+Z`/`Ctrl+Y` 与滚轮调速体验。

**Non-Goals:**
- 不引入 `ImGuizmo` 或任何额外第三方库。
- 不做 GPU ObjectID RenderTarget 回读（避免同步停顿与额外 Pass/带宽开销，纯 CPU OBB 射线求交在数千实体以内为微秒级）。
- 不做多实体选择与磁盘材质资产编辑。

## Decisions

### 1. RHI `EPrimitiveTopology` 扩展（而非仅用屏幕空间四边形模拟线）
- **决策**：在 [RHIDescription.h](../../../Engine/Source/Runtime/RHI/Public/RHI/RHIDescription.h) 的 `FRHIPipelineDesc_Graphics` 中新增 `EPrimitiveTopology Topology = EPrimitiveTopology::TriangleList;`（支持 `TriangleList` 与 `LineList`），并在 [VulkanPipeline.cpp](../../../Engine/Source/Runtime/RHI/Private/Vulkan/VulkanPipeline.cpp) 映射为 `VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST` / `VK_PRIMITIVE_TOPOLOGY_LINE_LIST`。
- **理由**：默认值为 `TriangleList`，对全部现有管线零破坏；`LineList` 让参考网格、选中包围盒与轴线实现极其简洁，而 `TriangleList` 用于渲染 Gizmo 箭头圆锥、缩放立方块、旋转圆环带与平面拖拽方块，二者共享同一套 `OverlayVS/OverlayPS` Shader 与顶点布局（`FOverlayVertex` = `float3 Position + uint32 ColorRGBA8` = 16 字节）。
- **备选方案**：在 CPU 侧将每条 3D 线段展开为屏幕对齐三角形带——复杂度高且网格密集时顶点数翻 6 倍，暂不必要。

### 2. `FOverlayPass` 置于 `PostProcessPass` 之后、直接写入 `ViewportColor`
- **决策**：RFG 帧图扩展为 `ShadowDepth → BasePass (SceneColor + SceneDepth) → PostProcessPass (ViewportColor) → OverlayPass (ViewportColor Load + SceneDepth DepthStencilRead) → CanvasPass (BackBuffer)`。
- **理由**：
  1. 放在 `PostProcessPass` 之后，Gizmo 与网格颜色**不经过 ACESFit 色调映射**，红/绿/蓝坐标轴与高亮黄始终保持锐利辨识度；
  2. `SceneDepth` 与 `ViewportColor` 分辨率天然一致，同一动态渲染作用域内可先绑定深度测试管线（`bDepthTestEnable = true, bDepthWriteEnable = false, DepthFunc = LessEqual`）绘制参考网格与选中实体包围盒，再切换为无深度测试管线（`bDepthTestEnable = false`）绘制始终置顶的 3D Transform Gizmo 手柄；
  3. 与 `CanvasPS.lsf` 一致，`OverlayPS.lsf` 通过 `SRGBToLinear` 将 SRGB 顶点色解码到线性空间后写入 `R8G8B8A8_SRGB` 目标，避免双重 Gamma 泛白。
- **注意（RFG 深度只读屏障）**：`OverlayPass::Setup` 对 `ViewportColor` 声明 `ReadWrite`（或 `Write` 接续 `PostProcessPass` 的输出，使用 `EAttachmentLoadOp::Load`），对 `SceneDepth` 声明 `Read`（`ERHIResourceState::DepthStencilRead`）。`VulkanCommandList::BeginRenderPass` 在 `bHasDepthStencil` 且 `DepthStencilAttachment` 为 `LoadOp::Load / StoreOp::DontCare`（或 `Store`）时使用 `VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL`——需确保 RFG 屏障与 `BeginRenderPass` 布局完全一致（使用 `DepthStencilWrite` 或统一检查 `VulkanCommandList` 期望的布局），避免任何 Vulkan layout mismatch 验证错误！
  - 核对已有 `VulkanCommandList.cpp:640`：`DepthStencilAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;`！因此 `OverlayPass::Setup` 对 `SceneDepth` 声明 `ERHIResourceState::DepthStencilWrite`（与 `BasePass` 保持同一布局、但管线 `bDepthWriteEnable = false` 且 `LoadOp::Load` + `StoreOp::Store`），零多余布局切换且 100% 匹配动态渲染的 `VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL`！

### 3. 引擎原生射线反投影与 OBB Picking（零 GPU 回读）
- **决策**：在 `EditorCore` 新增 `EditorViewportInteraction.h/.cpp`：
  - **屏幕射线生成**：给定视口内归一化坐标 `(u, v) ∈ [0, 1]²`，转换至 Vulkan NDC `x = 2u - 1, y = 2v - 1`（因为 `WorldRenderer` 投影矩阵已含 `Projection(1,1) = -1/tan(fov/2)`，NDC `y = -1` 为屏幕上沿、`y = +1` 为屏幕下沿！）。由相机基向量直接解析构造射线（比矩阵求逆更稳健无奇异点）：
    - `ndcX = 2u - 1`, `ndcY = 1 - 2v`（屏幕向上为正）
    - `RayDirCamera = normalize(float3(ndcX * Aspect * TanHalfFov, ndcY * TanHalfFov, -1.0f))`
    - `RayOrigin = CameraPos`, `RayDir = normalize(CameraRight * RayDirCamera.x + CameraUp * RayDirCamera.y + CameraBack * (-RayDirCamera.z))`（与 `WorldRenderer::TryBuildProjectionMatrix` 和 `TryBuildViewMatrix` 严格等价，并在单元测试中交叉验证投影-反投影误差 `< 1e-5`！）。
  - **实体求交**：遍历 `FScene` 所有存活实体：
    - 拥有 `FWorldMeshComponent` 且可解析出 `FMeshAsset::LocalBounds` 的实体：将世界射线乘以 `Inverse(WorldMatrix)` 变换到实体局部空间后执行 Slab Ray-AABB 求交，返回世界空间最近交点距离 `t`。
    - 仅有 `DirectionalLight` 或 `Camera`（非当前正在观察的编辑相机重合位置）的实体：与以实体世界位置为球心、半径按相机距离自适应的小标记球求交，使得场景里的灯光等非网格实体也可在 3D 视口内点选。

### 4. 引擎原生 3D Transform Gizmo 交互算法
- **决策**：支持 3 种模式与 2 种空间：
  - `EEditorGizmoMode`：`Select (Q)`、`Translate (W)`、`Rotate (E)`、`Scale (R)`。
  - `EEditorGizmoSpace`：`World`、`Local`。
  - **屏幕恒定尺寸**：`GizmoScale = Distance(CameraPos, PivotPos) * 0.14f`（钳制在 `[0.05f, 100.0f]`）。
  - **句柄命中检测**：按屏幕投影距离（点到 2D 线段/圆环折线/中心矩形的像素距离 ≤ 10 px）进行命中测试，优先于背景实体 Picking，命中轴悬停高亮为金黄色。
  - **拖拽数学**：
    - **Translate（单轴）**：求当前射线与目标世界轴线的最近点参数 `s`，相对拖拽起始 `s0` 的位移 `(s - s0) * AxisDir` 转换回父空间（若实体有父节点则乘以 `Inverse(ParentWorldMatrix)`）叠加到 `StartLocalTransform.Translation`。
    - **Translate（双轴平面 XY/XZ/YZ）**：射线与过 `Pivot` 且法线为第三轴的平面求交，位移转换回父空间。
    - **Rotate（单轴）**：射线与过 `Pivot` 且法线为旋转轴的平面求交，计算起始向量与当前向量绕该轴的有符号夹角 `DeltaAngle`，按 World 空间（左乘）或 Local 空间（右乘）更新四元数并归一化。
    - **Scale（单轴 / 中心均匀）**：沿局部轴投影位移映射为比例因子 `Max(0.001f, StartScale * (1 + Delta / GizmoScale))`。

### 5. `FEditorCommandHistory` 命令模式 Undo / Redo 栈（`EditorCore`）
- **决策**：在 `EditorCore` 实现不依赖 UI 的有界命令栈（默认上限 128 步），采用轻量数据驱动事务记录（`FEditorUndoAction`，包含修改类型、实体 `FSceneEntityId`、执行前/后快照数据），避免复杂多态堆分配并保持确定性内存清理：
  - `Transform`：`BeforeTransform` / `AfterTransform`
  - `DirectionalLight`：`BeforeLight` / `AfterLight`
  - `Camera`：`BeforeCamera` / `AfterCamera`
  - `CreateEntity` / `DeleteEntity`：完整保存实体 `FSceneEntityId`、父节点 `FSceneEntityId`、`FTransform` 及各可选组件（Mesh/Camera/DirectionalLight 句柄与属性），Undo 删除时按原 UUID 完整重建并恢复层级与选中！
  - `MaterialPBR`：`BeforeFactors` / `AfterFactors`（执行 Undo/Redo 时经帧边界更新材质 UBO）。
- **连续拖拽合并**：
  - 3D Gizmo 在 `BeginDrag` 时记录 `DragStartTransform`，拖拽过程中直接实时调用 `SetEntityTransform` 预览（不推历史栈），在 `EndDrag` 时若最终变换与起始变换不同则提交**单条** `Transform` 事务。
  - Inspector 控件（`DragFloat3` / `SliderFloat` / `ColorEdit3`）通过 `ImGui::IsItemActivated()` 记录起始值、`ImGui::IsItemDeactivatedAfterEdit()` 提交单条合并事务。
- **生命周期**：调用 `OpenSample` / `ReloadActiveScene` / `RefreshPublishedGeneration` / `Shutdown` 时清空命令栈，防止持有旧场景失效句柄。

### 6. 视口聚焦（`F`）与飞行调速
- **决策**：
  - 在 `FEditorCameraNavigation` 新增 `MoveSpeed` 可调属性（默认 `3.0f`，范围 `[0.25f, 50.0f]`，滚轮每格按 `1.15x` 指数缩放）与 `FocusPoint(TargetCenter, BoundingRadius)`：保持当前观察方向或默认斜俯视角，将相机定位到 `TargetCenter - Forward * Distance`（`Distance = Clamp(Radius * 2.8f, 1.5f, 50.0f)`）。
  - 快捷键防冲突：`W/E/R/Q/F` 仅在 `!IO.WantTextInput && !bViewportNavigating` 时触发；`Ctrl+Z` / `Ctrl+Y` / `Ctrl+Shift+Z` 仅在 `!IO.WantTextInput` 时触发。

## Risks / Trade-offs

- **[Risk] `OverlayPass` 与 `BasePass` 共享 `SceneDepth` 产生 Vulkan 布局或同步验证错误** → Mitigation：`OverlayPass::Setup` 使用与 `BasePass` 及 `VulkanCommandList::BeginRenderPass` 一致的 `ERHIResourceState::DepthStencilWrite` 布局声明，但将深度管线设为 `bDepthWriteEnable = false`、`LoadOp = Load`、`StoreOp = Store`，并通过 Win64 Khronos Validation 端到端实测确保 0 错误。
- **[Risk] 带父节点的子节点在 World 空间拖拽 Gizmo 时，直接修改 Local Translation 会偏离世界轴方向** → Mitigation：Gizmo 拖拽在世界空间计算位移/旋转增量后，显式通过 `Inverse(ParentWorldMatrix)` 变换回局部空间再写回 `SetLocalTransform`，并在 `EditorCoreTests` 中覆盖父子层级拖拽单测。
- **[Risk] `DeleteEntity` 后再 `Undo` 若实体带有 `Mesh` 句柄，在场景未重载期间句柄有效，但场景重载后句柄失效** → Mitigation：场景重载/切换/刷新时立即 `CommandHistory.Clear()`，确保命令栈内记录的资产句柄生命周期严格受当前场景资产会话约束。
- **[Risk] `FSceneRenderer::RecordFrameWithCanvas` 签名变更影响既有单测** → Mitigation：为 `RecordFrameWithCanvas` 的 `const FOverlayDrawList* Overlay = nullptr` 参数提供默认值 `nullptr`（或新增重载），保持现有 `CanvasPassTests` 与调用点零破坏。
