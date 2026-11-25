# Design: Editor Foundation (`editor-foundation`)

## Context

参见 [proposal.md](proposal.md) 中的动机。当前仓库状态：
- `LimitlessEditor.exe` 与 `LimitlessGame.exe` 共用 `Launch` → `DemoApplication`（仅通过 `TargetType.Editor` 编译宏启用 F6/F7），尚无独立 `Editor` 模块与 GUI 界面。
- `Engine/Builder/Source/Discovery/ModuleLoader.ts` 会自动递归扫描 `Engine/Source/` 下的全部 `Build.ts`，因此在 `Engine/Source/Editor/` 与 `Engine/Source/ThirdParty/ImGui/` 新增模块可被自动发现；`APIMacro.ts` 会在 Win64 Editor 构建时自动为非入口模块生成 `<MODULE>_API` DLL 导出宏（`ThirdParty` 模块可保持 `Output = OutputType.Lib` 静态链接入唯一消费方 `EditorView`）。
- `FRHICommandList` 已经具备 `SetViewport`、`SetScissorRect`、`SetVertexBuffer`、`SetIndexBuffer`、`SetBindGroup`、`SetPushConstants` 与 `DrawIndexed`；仅需在 `FRHIBlendStateDesc`（`RHIDescription.h` + `VulkanPipeline.cpp`）补齐 Alpha Blend 支持。
- `EditorDllLinkGraph.test.ts` 对 `DemoApplication.cpp` 的帧生命周期与模块单向依赖做了严格断言，因此保留 `DemoApplication` 服务 `LimitlessGame.exe` 不动，将 Editor 独立拆入 `Engine/Source/Editor/{EditorCore,EditorView}` 风险最低且边界最清晰。

## Goals / Non-Goals

**Goals:**
1. 建立面向未来自研 AI-Native UI 系统的严格分层边界：所有编辑器领域模型、状态与服务位于零 ImGui 依赖的 `EditorCore`，当前 ImGui 仅作为 `EditorView` 的薄视图实现。
2. 在 `Renderer` 层落地与 UI 框架无关的通用 2D 画布通道 `FCanvasPass`（RFG 节点 `CanvasPass`）及离屏 `ViewportColor` 支持，使 Editor 3D 视口与 Game 直接输出保持色彩一致且不重传场景纹理。
3. 提供真正可用的第一版 Win64 Editor（Dockspace + Viewport / Scene Outliner / Inspector + PBR 实时调参 / Content / Console + 样例切换 + 安全保存 + F5/F6/F7 全联动）。
4. 保持 `LimitlessGame.exe` 零 Editor/ImGui 依赖、零行为回归。

**Non-Goals:**
- 不在本变更中实现引擎原生 3D Picking、3D Transform Gizmo、`FEditorOverlayPass` 与 Undo/Redo 命令栈（归属后续阶段 2B `editor-viewport-interaction`）。
- 不在本变更中实现自研 UI 布局/控件引擎（本变更通过 `EditorCore` + `FCanvasPass` 隔离契约为其铺路）。
- 不在本变更中支持多视口/多窗口 OS Platform Viewports（ImGui 多窗口拖出主窗口外），第一版固定单主窗口 Dockspace。

## Decisions

### 1. 模块分层与目标入口：`EditorCore` + `EditorView` + `ThirdParty/ImGui`

- **决定**：
  - `Engine/Source/ThirdParty/ImGui`：纳入 Dear ImGui 稳定 `docking` release tag（例如 `v1.91.9-docking`）的最小核心源码（`imgui.cpp`、`imgui_draw.cpp`、`imgui_tables.cpp`、`imgui_widgets.cpp`、`imgui.h`、`imgui_internal.h`、`imconfig.h`、`imstb_*.h`、`LICENSE.txt`），配置 `ThirdParty = true`、`Output = OutputType.Lib`，不引入 `imgui_impl_vulkan` 或 `imgui_impl_win32`。
  - `Engine/Source/Editor/EditorCore`（`EDITORCORE_API`）：依赖 `Core`、`FileSystem`、`Platform`、`Asset`、`AssetFormat`、`AssetLoading`、`Reflection`、`World`、`Scene`、`RHI`、`Renderer`、`WorldRenderer`、`Spdlog`（通过 `Core/Logger/Log.h` 监听日志），**严禁依赖 `ImGui`**。包含：
    - `FEditorLogBuffer`：通过 `LE::Log::AddListener` 订阅引擎日志，维护线程安全有界环形缓冲（支持按 `LogLevel` 过滤、文本筛选与清空）。
    - `FEditorContentService`：统一管理样例目录解析（`Lantern`、`SolidGeometry`、`DirectionalLight`、`Demo`）、发布代挂载与 F6 刷新、作者场景加载与预检安全保存（`Ctrl+S`：先验证 `World` → `Scene` 序列化与引用合法性，再通过临时文件原子替换目标 `Scene.json`）、以及 F7 `FEditorShaderPreview` 后台编译与诊断回执。
    - `FEditorSession`：持有当前 `FWorld`、已加载 `FAssetRegistry`、`FRenderAssetProvider`、当前选中实体 `FEntity`、脏标记、相机漫游状态，以及实体 CRUD（创建空实体、删除实体、修改 `Transform`/`Camera`/`DirectionalLight`）与材质实时 PBR 参数更新接口。
  - `Engine/Source/Editor/EditorView`（`EDITORVIEW_API`）：唯一允许 `#include <imgui.h>` 的模块。依赖 `Application`、`EditorCore`、`ImGui`、`Platform`、`RHI`、`Renderer`、`WorldRenderer`。提供 `CreateEditorApplication()` 实现 `IApplication`，包含：
    - `FImGuiPlatformBridge`：将 `FPlatformEvent` 映射到 `ImGuiIO`（零 Win32 头文件依赖）。
    - `FImGuiCanvasTranslator`：创建字体图集 `FRHITexture`（`R8G8B8A8_UNORM`）并将每帧 `ImDrawData` 翻译为后端无关的 `FCanvasDrawList`。
    - 五大停靠面板与菜单栏（Viewport / Outliner / Inspector / Content / Console）。
  - `Launch`：`Launch/Build.ts` 按 `Target.TargetType` 分支：`Game` 仅依赖 `Core` + `DemoApplication`，`Editor` 仅依赖 `Core` + `EditorView`（`Launch.cpp` 以 `LIMITLESS_EDITOR_TARGET` 宏切换 `CreateDemoApplication()` 与 `CreateEditorApplication()`）。
- **替代方案**：在 `DemoApplication` 内部用 `#ifdef` 混入 ImGui。缺点是把 Game 与 Editor 逻辑耦合、破坏 `EditorDllLinkGraph.test.ts` 边界，也难以在未来平滑替换 UI 层。

### 2. 后端无关 2D 渲染通道：`FCanvasPass`（RFG 节点 `CanvasPass`）

- **决定**：
  - 在 `Renderer` 新增 `Public/Renderer/CanvasPass.h` 与 `Private/Renderer/Passes/CanvasPass.cpp`，配套着色器 `Engine/Shaders/Passes/CanvasVS.lsf` 与 `Engine/Shaders/Passes/CanvasPS.lsf`。
  - 数据契约（完全不含 ImGui 类型）：
    - `FCanvasVertex`（20 字节）：`Math::Vector2f Position`（屏幕像素坐标）、`Math::Vector2f UV`、`uint32 ColorRGBA8`（`R8G8B8A8_UNORM` 顶点输入，硬件解包至 `[0, 1]`）。
    - `FCanvasDrawCommand`：`uint32 IndexCount`、`uint32 IndexOffset`、`int32 VertexOffset`、`FRHIScissorRect ClipRect`、`FRHITextureView* TextureView`、`bool bTextureIsSRGB`（用于区分 `ViewportColor` 与线性字体图集）。
    - `FCanvasDrawList`：`Array<FCanvasVertex> Vertices`、`Array<uint16> Indices`、`Array<FCanvasDrawCommand> Commands`、`Math::Vector2f DisplaySize`、`bool bDecodeVertexSRGB = true`。
  - **色彩空间一致性**：
    - `ViewportColor` 采用 `EPixelFormat::R8G8B8A8_SRGB`（`bIsRenderTarget = true, bIsShaderResource = true`）。`PostProcessPass` 将线性 ACESFit 输出写入 `ViewportColor`（硬件 SRGB 编码）；`CanvasPass` 采样 `ViewportColor` 时硬件自动解码回线性，以白色顶点色输出到 SRGB Swapchain 再硬件编码回 SRGB，与 Game 直接输出逐像素一致。
    - ImGui 界面顶点色为 SRGB 空间编码；`CanvasPS.lsf` 通过 20 字节 PushConstant 标志（`float2 Scale, float2 Translate, uint Flags`）在绘制 UI 图元时对顶点 RGB 执行精确 `SRGBToLinear` 转换，确保 UI 在 SRGB Swapchain 上观感准确无泛白。
  - **动态缓冲与描述符**：按在途帧槽（`MaxFramesInFlight`）维护可自动扩容的 HostVisible 顶点/索引缓冲（仅在容量不足且该帧槽空闲时重建）与每帧轻量的 `FRHITextureView* → FRHIBindGroup*` 绑定缓存，零每帧 Vulkan 管线重建，零全局 `WaitIdle`。
- **替代方案**：使用 `imgui_impl_vulkan`。缺点是需从 RHI 泄漏原生 `VkInstance`/`VkDevice`/`VkCommandBuffer`/`VkDescriptorPool`，破坏 RFG 屏障管理且未来自研 UI 无法复用。

### 3. 离屏 Viewport 独立缩放与 RFG 依赖同步

- **决定**：
  - `FSceneRenderer` 新增 `ResizeViewport(Scheduler, Width, Height)` 与 `RecordFrameWithCanvas(Frame, Swapchain, Scene, Canvas)`：
    - Game 继续调用原 `RecordFrame(Frame, Swapchain, Scene)`（零签名破坏），`PostProcessPass` 直写 Swapchain。
    - Editor 调用 `RecordFrameWithCanvas`：`FSceneTargets` 额外维护 `ViewportColor`（`R8G8B8A8_SRGB`），`PostProcessPass` 渲染至 `ViewportColor`，`CanvasPass` 在同一 RFG 图中声明 `ViewportColor` 为 `ShaderResource` 读依赖、`Swapchain` 为 `RenderTarget` 写目标。RFG 自动编排 `ShadowDepth → BasePass → PostProcessPass → CanvasPass` 并插入正确图像布局屏障。
  - 当 Viewport 面板尺寸改变（延迟到帧边界生效，防抖避免拖动期间每像素重建）时，仅调用 `ResizeViewport` 重建 `SceneColor`、`SceneDepth` 与 `ViewportColor`，完全不重建 Swapchain 或重传场景纹理。

### 4. RHI BlendState、Platform 输入与 Core 日志监听

- **决定**：
  - **RHI**：`FRHIBlendStateDesc` 扩展 `EBlendFactor`（`Zero`/`One`/`SrcAlpha`/`OneMinusSrcAlpha` 等）、`EBlendOp`（`Add` 等）与 `ColorWriteMask`（默认 `0xF`）；当 `bEnable = true` 时默认配置标准 Alpha Blend（`SrcAlpha / OneMinusSrcAlpha / Add`，Alpha 通道 `One / OneMinusSrcAlpha / Add`），并在 `VulkanPipeline.cpp` 完整翻译到 `VkPipelineColorBlendAttachmentState`。
  - **Platform**：向 `EPlatformEventType` 追加 `MouseButtonPressed`、`MouseButtonReleased`、`MousePosition`、`MouseScrolled`、`TextInput`、`FocusChanged`；扩展 `EPlatformKey` 与 `FPlatformEvent` 字段（客户端 `MouseX`/`MouseY`、`MouseButton`、`WheelDeltaX`/`WheelDeltaY`、`Codepoint`、`bFocused`），保持原 `FPlatformWindowInput` 对 `W/A/S/D`、`F5/F6/F7` 及右键捕获的行为 100% 兼容。
  - **Core**：`LE::Log` 新增 `AddListener` / `RemoveListener`（受内部互斥锁保护，通过自定义 `spdlog::sinks::base_sink<std::mutex>` 转发到引擎回调），不向调用方暴露任何 `spdlog` 内部 Sink 类型。

### 5. 材质 PBR 因子实时调参

- **决定**：
  - 在 `FMaterialAsset` 缓存其当前可编辑 PBR 标量参数（`BaseColor`、`MetallicFactor`、`RoughnessFactor`、`NormalScale`、`OcclusionStrength`、`EmissiveFactor`），并在 `FRenderAssetProvider` 提供 `UpdateMaterialPBRFactors(FMaterialAsset& Material, const FMaterialPBRFactors& Factors)`：在帧边界（写入前确保对应帧安全，或直接更新 HostVisible `MaterialUniformBuffer`）同步写回 48 字节 `FMaterialUniforms`，不触碰 5 张纹理与 Set 1 `MaterialBindGroup`。
  - Inspector 中选中带 `FWorldMeshComponent` 的实体时，提供 PBR 滑块与色盘实时修改当前会话的 GPU 材质参数，并支持“Reset to Asset Defaults”恢复资产默认值（不修改离线 `.leasset` 文件）。

## Risks / Trade-offs

- **[Risk] Win64 Editor DLL 模式下跨 DLL 边界传递 ImGui 上下文或 STL 容器** → **Mitigation**: `ThirdParty/ImGui` 设为静态库且仅由 `EditorView` 私有链接，所有 `ImGui` 调用收敛在 `EditorView.dll` 单个模块内；`EditorCore` 与 `EditorView` 之间仅通过 `LE::` 引擎容器与值类型通信。
- **[Risk] ImGui 字体或 2D 控件在 SRGB Swapchain 上发灰/泛白** → **Mitigation**: `CanvasPS.lsf` 对 `bDecodeVertexSRGB` 标志为真的图元显式执行精确 `SRGBToLinear`，而对已硬件编码的 `ViewportColor`（`R8G8B8A8_SRGB`）依靠硬件采样解码 + 白色顶点色保持逐像素准确。
- **[Risk] 拖动 Viewport 面板边界时每帧频繁重建离屏附件导致卡顿或旧 `ViewportColorView` 悬空** → **Mitigation**: `EditorView` 在每帧开始前（提交渲染之前）先检测上一帧记录的 Viewport 目标尺寸并在帧边界执行 `ResizeViewport`（内部 `WaitForAllFrames` 后替换 `ViewportColor`），确保本帧 ImGui 引用的 `ViewportColorView` 始终指向当前有效视图，杜绝悬空描述符。
- **[Risk] `EditorView` 中 F5/F6/F7 行为与既有 `editor-content-preview` / `editor-shader-preview` 契约产生分歧** → **Mitigation**: `EditorCore` 复用并封装既有生成代刷新、SceneTool 预检与 Shader 预览状态机，保持相同的 `Firefly.log` 结构化 JSON 输出格式与环境变量（`LIMITLESS_EDITOR_CONTENT`、`LIMITLESS_DEMO_SCENE`、`LIMITLESS_EDITOR_SHADER_ROOT`），确保既有自动化验收流程继续通过。
