# Proposal: Editor Foundation (`editor-foundation`)

## Why

目前 `LimitlessEditor.exe` 仍只是无 UI 的 `DemoApplication` 快捷键预览壳，开发者和渲染调试流程无法直观浏览场景层级、实时调整变换/灯光/PBR 材质参数、观察日志与 Shader 编译诊断，或在同一窗口内切换样例并安全保存场景。在完成完整 glTF 2.0 PBR 管线之后，建立真正可交互、架构解耦的第一版 Editor 是进入产品化迭代和后续动态链接热重载（阶段 3）的前提。

## What Changes

- **补齐通用底层能力**：
  - `Core`：`Log` 新增线程安全日志监听回调接口，避免上层直接依赖 `spdlog` Sink 实现。
  - `Platform`：向后兼容地扩展桌面输入事件，支持鼠标按键、客户端光标位置、滚轮、UTF-32 文本输入（`WM_CHAR`）、焦点变化与常用编辑按键，同时保持 Game 既有右键漫游与取消契约不变。
  - `RHI`：补全 `FRHIBlendStateDesc`（混合因子、混合操作与颜色写掩码）并在 Vulkan 后端启用标准 Alpha Blend。
- **渲染器新增离屏 Viewport 与后端无关 `FCanvasPass`**：
  - `FSceneRenderer` 支持可选离屏 LDR `ViewportColor`（`R8G8B8A8_SRGB`，独立于 Swapchain 动态调整尺寸且不触发场景纹理重传），并与内置 `ShadowDepth → BasePass → PostProcessPass` 保持 Game 模式行为完全一致。
  - 在 `Renderer` 中新增完全不依赖任何 UI 库的通用 2D 裁剪图元渲染通道 `FCanvasPass`（RFG 节点名 `CanvasPass`，配套 `Engine/Shaders/Passes/CanvasVS.lsf` / `CanvasPS.lsf`），供当前 Editor UI 与未来自研 UI/Game HUD 复用。
  - `FRenderAssetProvider` 支持在帧边界轻量更新已加载材质的 PBR Uniform 缓冲区，支撑实时材质调参。
- **建立解耦的 `EditorCore` + `EditorView` 模块体系**：
  - 新建 `Engine/Source/Editor/EditorCore`（纯 C++，**零 ImGui 依赖**）：承载编辑器文档与选择状态、场景/样例加载与预检安全保存（`Ctrl+S`）、F5/F6/F7 会话控制、日志环形缓冲与材质实时调参状态，为未来替换为自研 AI-Native UI 系统预留清晰边界。
  - 新建 `Engine/Source/ThirdParty/ImGui`（固定稳定 `docking` release 版本核心源码，仅限 Editor 视图层依赖，Game 构建零引入）。
  - 新建 `Engine/Source/Editor/EditorView`（薄视图适配层）：封装 Dear ImGui Dockspace、输入桥接、`ImDrawData → FCanvasDrawList` 翻译与 5 个核心面板（**Viewport**、**Scene Outliner**、**Inspector**、**Content/Assets**、**Console**）及顶部菜单栏（含 `File → Open Sample`）。
  - `Launch` 在 `TargetType.Editor` 下切换至 `EditorView` 入口（默认打开 `Lantern` 完整 PBR 场景），`TargetType.Game` 继续沿用 `DemoApplication` 保持零 Editor/ImGui 依赖。

## Capabilities

### New Capabilities

- `renderer-canvas-pass`: 在 Renderer/RFG 中提供与 UI 库解耦的通用 2D 裁剪图元画布渲染通道（`CanvasPass`）与离屏场景视口合成路径。
- `editor-workspace`: 提供面向未来自研 UI 解耦的 `EditorCore` + `EditorView` 桌面编辑器工作区，包含停靠布局、3D 视口、场景大纲、属性与 PBR 材质实时检查器、内容批次面板、控制台日志与安全保存/样例切换工作流。

### Modified Capabilities

- `window-input`: 在不破坏既有右键捕获与 WASD 漫游语义的前提下，扩展桌面窗口事件以支持 GUI 鼠标按键、光标位置、滚轮、文本字符输入与焦点变化。
- `renderer-scene-pipeline`: 扩展内置场景管线以支持离屏 `ViewportColor` 渲染目标与可选尾随 `CanvasPass` 合成，同时保持直接输出到 Swapchain 的 Game 路径不变。

## Impact

- **Affected modules**: `Core`, `Platform`, `RHI`, `Renderer`, `Launch`, `Builder`（Shader 编译与目标配置）；新增 `ThirdParty/ImGui`, `Editor/EditorCore`, `Editor/EditorView`。
- **Unaffected / Isolated**: `LimitlessGame.exe`（`DemoApplication`）完全不链接 `ImGui`、`EditorCore` 或 `EditorView`，既有 `DemoContent` / `DirectionalLightContent` / `SolidGeometryContent` / `LanternContent` 渲染基准保持不变；阶段 2B（引擎原生 3D Picking、Gizmo、`FEditorOverlayPass` 与 Undo/Redo）明确不在本提案范围内，将在 2A 完成后独立推进。
