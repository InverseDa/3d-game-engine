# Limitless Engine 现阶段架构

本图以 2026-12-13 的源码 `4205fd8` 为基础，已更新反射 Inspector、场景材质实例和 Play / Stop 流程。当前引擎已经贯通桌面 Editor、场景与资产持久化、World 更新、PBR 直接光与方向光阴影、物理天空和 Split-Sum IBL。运行主线由应用层装配，CPU 侧同步更新与录制，通过两个 frame slot 向 Vulkan graphics queue 提交。

[可切换视角的架构图](Architecture/current-architecture.html) 与下面的 Mermaid 图描述同一实现。阅读顺序建议为：整体 → 一帧 → World 快照 → 渲染 → Editor → 内容工具链 → 所有权。文末提供完整模块依赖表和下一轮 review 的切入点。

图例：流程图的实线箭头表示调用或数据流，虚线表示借用或辅助输入；**只有第 8 节的箭头表示模块编译依赖**。方括号“可选”表示按当前场景或配置启用。图中不包含尚未接入主线的规划能力。

## 1. 整体分层与应用装配

```mermaid
flowchart TB
    Launch["Launch<br/>WinMain / main → GuardedMain"]
    Loop["Application<br/>FEngineLoop / IApplication<br/>生命周期、模块启动与三阶段 Tick"]
    Launch --> Loop
    Launch -->|Editor 构建选择| Editor["EditorView::FEditorApplication<br/>窗口、设备、UI 与 Editor 运行时装配"]
    Launch -->|Game 构建选择| Game["DemoApplication::FDemoApplication<br/>窗口、设备与样例运行时装配"]
    Loop -->|驱动所选应用| Editor
    Loop -->|驱动所选应用| Game

    subgraph Editing[仅 Editor]
        Editor --> Session["EditorCore::FEditorSession<br/>选择、命令历史、场景操作、相机与 Gizmo"]
        Editor --> ImGui["ImGui<br/>停靠布局与五大面板"]
        ImGui --> UI["ImGuiCanvasTranslator<br/>ImDrawData → FCanvasDrawList"]
        Session --> Overlay["FOverlayDrawList<br/>参考网格、选中框、Gizmo"]
    end

    Session --> Scene["Scene::FScene<br/>持久实体 UUID、场景加载与保存"]
    Game --> Scene
    Scene --> World["World::FWorld<br/>Entity / 组件 / Transform 层级<br/>Fixed + Variable native systems"]
    Session --> Assets["AssetLoading + Asset<br/>Catalog / LoadSession / Registry"]
    Game --> Assets
    World --> Bridge["WorldRenderer::BuildSnapshot<br/>相机选择、验证、视锥剔除与排序"]
    Assets -.解析 typed handles.-> Bridge
    Bridge --> Snapshot["FWorldRenderSnapshot / FRenderScene<br/>拥有 CPU 代理数据，借用资产 payload"]
    Snapshot --> Renderer["Renderer::FSceneRenderer<br/>渲染目标、Shader、Pipeline、Pass 与 IBL"]
    UI --> Renderer
    Overlay --> Renderer
    Renderer --> RFG["RFG<br/>依赖分析、裁剪、整资源屏障与录制"]
    RFG --> RHI["RHI → Vulkan backend<br/>Buffer / Texture / Pipeline / CommandList"]
    Editor --> Scheduler["FRenderFrameScheduler<br/>两个槽：Acquire / Submit / Present / 回收"]
    Game --> Scheduler
    Scheduler --> RHI
    RHI --> GPU["Vulkan graphics queue → Swapchain → 窗口"]
    Platform["Platform<br/>Win32 / macOS 窗口、事件、输入、时间与 Surface"] -.平台边界.-> Editor
    Platform -.平台边界.-> Game
    Core["Core 基础层<br/>LE 类型、容器、内存、所有权、数学、UUID、日志"] -.由上层模块复用.-> World
```

这里有三个不同的边界：

- **应用装配边界**：Launch 按 target 选择 EditorView 或 DemoApplication；Application kernel 本身不拥有渲染器或 World。`Editor.Window → Editor.Runtime`、`Demo.Window → Demo.Render` 是显式注册的运行时服务依赖，并不是每个 `Build.ts` 模块自动对应一个服务。
- **逻辑到渲染边界**：World 保存逻辑组件和资产句柄；WorldRenderer 同时理解 World 与 Renderer，执行单向转换。World 与 Renderer 不相互依赖。
- **UI 边界**：ImGui 仅由 EditorView 适配。EditorCore 不包含 ImGui，但当前直接使用 Scene、World、AssetLoading、Renderer 和 RHI，承担了会话与资源协调。

源码：[Launch](../Engine/Source/Runtime/Launch/Private/Launch.cpp)、[EngineLoop](../Engine/Source/Runtime/Application/Private/EngineLoop.cpp)、[EditorApplication](../Engine/Source/Editor/EditorView/Private/EditorApplication.cpp)、[DemoApplication](../Engine/Source/Runtime/DemoApplication/Private/DemoApplication.cpp)。

## 2. 启动与一帧执行顺序

启动顺序是日志初始化 → 创建应用 owner → 注册 runtime services → 验证依赖并启动服务 → Application Initialize。Editor 先创建窗口，再加载离线 Shader、创建 Device / Swapchain / SceneRenderer / FrameScheduler / ImGui，并启动 Session 加载场景。启动失败按服务生命周期回滚；应用对象由创建它的模块销毁。

```mermaid
sequenceDiagram
    participant L as FEngineLoop
    participant A as FEditorApplication
    participant S as FEditorSession / World
    participant F as FRenderFrameScheduler
    participant W as WorldRenderer
    participant R as FSceneRenderer / RFG
    participant G as RHI / Vulkan queue

    L->>L: 采样一次时间，生成 Application TickContext
    L->>A: ProcessPlatformEvents
    A->>A: PumpEvents → Input + ImGuiPlatformBridge
    L->>A: Update
    A->>S: 处理场景操作、Undo/Redo、Shader 预览
    opt Play 模式
        A->>S: 运行副本 BeginTick → Native systems → EndTick
    end
    Note over S: Fixed 子步 → Variable；EndTick 发布 deferred commands
    A->>S: 更新会话相机姿态
    A->>A: 检查 resize；构建五面板与 ImDrawData
    A->>A: Translate → FCanvasDrawList
    L->>A: Render
    A->>F: ExecuteFrame(record callback)
    F->>G: Wait slot fence → 释放 deferred resources → Reset allocator
    F->>G: AcquireNextImage(acquire semaphore)
    F->>A: 同步调用 record callback，借出 FRenderFrameScope
    A->>W: 从 Idle World + Registry 构建当前快照
    W-->>A: FWorldRenderSnapshot
    A->>S: 生成网格 / 选中框 / Gizmo OverlayDrawList
    A->>R: RecordFrameWithCanvas(snapshot, canvas, overlay)
    opt SkyLight 首次使用或当前槽的烘焙键变化
        R->>G: 独立 IBL CommandList Submit → BakeFence Wait
    end
    R->>R: 准备 View / Shadow / IBL 绑定
    R->>R: BuildPasses → Setup → Compile / cache → Record
    R-->>F: 录制结果；RFG transient 转交当前槽
    F->>G: Reset completion fence → Submit
    Note over F,G: 等待 acquire semaphore，发出 render-finished semaphore 与 fence
    F->>G: Present(render-finished semaphore)
    F->>F: 切换到下一个 slot
```

主线程按顺序执行 Update 与 Render，没有独立 render thread 或 job system。两个 slot 允许已提交的 GPU 帧在 CPU 录制后续帧时继续执行；它们不代表两个 CPU 渲染线程。Application 的 Tick index 与 Scheduler 的提交帧 index 独立推进，窗口暂停或 Acquire 失败时不要求两者相等。

正常主帧路径不调用每帧 Queue WaitIdle。资源加载、IBL 变化、resize、内容/Shader 替换和材质修改仍有同步等待，详见第 7 节。

源码：[EngineLoop::Tick](../Engine/Source/Runtime/Application/Private/EngineLoop.cpp)、[Editor Update / Render](../Engine/Source/Editor/EditorView/Private/EditorApplication.cpp)、[TickWorld](../Engine/Source/Editor/EditorCore/Private/EditorPlayMode.cpp)、[ExecuteFrame](../Engine/Source/Runtime/Renderer/Private/Renderer/RenderFrameScheduler.cpp)。

## 3. World 如何变成可渲染数据

```mermaid
flowchart TB
    Scene["FScene<br/>持久 SceneEntity UUID ↔ FEntity"] --> World
    subgraph World[World 的 committed Idle 状态]
        Entity["FEntity<br/>World domain + index + generation"]
        Storage["TComponentStorage<br/>稠密组件数组 + Entity 数组 + 稀疏索引"]
        Transform["Local TRS + 父子关系<br/>dirty-aware world matrix cache"]
        Logical["Mesh / Material typed handles<br/>Camera / DirectionalLight / SkyAtmosphere / SkyLight"]
        Entity --> Storage
        Storage --> Transform
        Storage --> Logical
    end
    Logical --> Extract["FWorldRenderer::BuildSnapshot<br/>同步构建候选，全部成功后发布"]
    Transform --> Extract
    Registry["FAssetRegistry<br/>runtime handle → Mesh / Material payload"] -.解析与验证.-> Extract
    CameraOverride["Editor 会话相机 override<br/>仅匹配所选相机 PrimitiveId 时生效"] -.视图输入.-> Extract
    Extract --> Camera["选择一个 primary camera<br/>Priority 降序，稳定 ID 决胜<br/>计算 View / Projection / 视锥"]
    Extract --> Lighting["验证并提取<br/>最多一个活动方向光、天空、SkyLight"]
    Extract --> Mesh["验证 Mesh / Material / UV / bounds<br/>LocalToWorld + inverse-transpose normals"]
    Mesh --> Casters["ShadowCasters<br/>主相机剔除前收集，保留屏幕外投影体"]
    Mesh --> Visible["CPU AABB 视锥剔除<br/>按 SortKey / MaterialId / PrimitiveId 排序"]
    Camera --> Snapshot["FWorldRenderSnapshot<br/>const FRenderScene + authored camera seed"]
    Lighting --> Snapshot
    Casters --> Snapshot
    Visible --> Snapshot
    Snapshot --> Record["Renderer 同步读取并录制<br/>离开 callback 后 CPU 快照即可销毁"]
```

快照拥有数组、矩阵、bounds 与 debug name；`FRenderMeshProxy` 和 shadow caster 中的 Mesh / Material 指针仍借用资源会话。**快照不可变不等于资产 payload 自包含**，GPU 使用结束前必须保持资产与 provider 存活。构建失败会使输出为空且未发布。

相机采用右手系、`-Z` 前向、`+Y` 向上、Vulkan `[0,1]` 深度，并显式翻转投影 Y。Editor 漫游保存在会话姿态里，覆盖渲染和剔除使用的 View，不写回作者相机 Transform。

源码：[World](../Engine/Source/Runtime/World/Public/World/World.h)、[WorldRenderer](../Engine/Source/Runtime/WorldRenderer/Private/WorldRenderer/WorldRenderer.cpp)、[Snapshot](../Engine/Source/Runtime/WorldRenderer/Public/WorldRenderer/WorldRenderSnapshot.h)、[RenderScene](../Engine/Source/Runtime/Renderer/Public/Renderer/RenderScene.h)。

## 4. 当前渲染管线

### 4.1 主帧图及输出分支

```mermaid
flowchart TB
    Scene["FRenderScene<br/>visible meshes / shadow casters / camera / sun / sky"]
    Scene --> Prepare["FSceneRenderer<br/>准备当前槽 View / Shadow / Sky / IBL 资源"]
    Prepare --> Shadow["DirectionalShadowPass<br/>单方向光，1024×1024 D32_FLOAT<br/>无启用阴影时使用禁用/回退路径"]
    Shadow -->|ShadowDepth| Base["BasePass<br/>不透明 indexed meshes<br/>PBR 直接光 + 3×3 PCF + IBL + Emissive"]
    Base -->|HDR SceneColor + SceneDepth| Sky["SkyPass 可选<br/>单次 Rayleigh / Mie + 太阳盘<br/>远平面三角形，保留已有场景几何体"]
    Sky -->|HDR SceneColor| Post["PostProcessPass<br/>ACESFit tone mapping"]
    Base -.无天空时直达.-> Post
    Post -->|Game| Back["Swapchain BackBuffer"]
    Post -->|Editor| Viewport["ViewportColor<br/>R8G8B8A8_SRGB 离屏视口"]
    Viewport --> Overlay["OverlayPass 可选<br/>Grid / 选中框：DepthTested<br/>Gizmo：AlwaysOnTop"]
    Overlay --> Canvas["CanvasPass<br/>采样视口 + 绘制 ImGui 转译图元<br/>scissor / alpha blend"]
    Viewport -.无 overlay 时.-> Canvas
    Canvas --> Back
    Back --> Present["Scheduler Submit / Present"]

    subgraph Outside[主 RFG 之外的同步 GPU 工作]
        Sun["太阳 + SkyAtmosphere + SkyLight"] --> Bake["FSkyEnvironmentBaker<br/>每槽首次使用或 BakeKey 变化时烘焙"]
        Bake --> Env["环境 Cube 128²×6"]
        Env --> Irr["Irradiance Cube 32²×6"]
        Env --> Pref["GGX Prefilter Cube 128²×6，5 mip"]
        LUT["初始化时一次烘焙<br/>BRDF LUT 256²，R16G16_FLOAT"]
    end
    Irr -.Set 0.-> Base
    Pref -.Set 0.-> Base
    LUT -.Set 0.-> Base
```

`SceneColor` 为 `R16G16B16A16_FLOAT`，`SceneDepth` 为 `D32_FLOAT`。BasePass 直接输出已光照的 HDR 颜色，没有 GBuffer 和独立 deferred lighting pass；`GetShadingPath()` 当前虽然返回 `Deferred`，该枚举并没有改变这一实际渲染路径。SkyPass 是场景背景，IBL 烘焙器为物体提供环境光，两者使用相同大气求值代码，但执行与资源职责不同。

SkyLight 支持 `CaptureAtmosphere` 与 `SpecifiedColor`。烘焙缓存按 frame slot 保存，静态参数在槽完成首次烘焙后复用。当前烘焙通过独立 graphics CommandList 提交并等待专用 fence，资源转换在烘焙器内显式完成。主 RFG 并不调度这些烘焙子 Pass。

### 4.2 Shader 绑定与材质

| 频率 | C++ / Shader 契约 | 当前内容 |
|---|---|---|
| 每视图 / 每槽 | Set 0 `FViewUniforms` | 相机、单方向光、阴影矩阵/参数、SkyLight 与 IBL 参数；ShadowDepth、比较采样器、Irradiance、PrefilteredEnv、BRDF LUT、IBL sampler |
| 每材质 | Set 1 `FMaterialUniforms`，48 字节 | BaseColor、Metallic / Roughness / NormalScale / OcclusionStrength、Emissive；五个纹理槽和一个 sampler |
| 每 Draw | Push constants `FObjectConstants`，112 字节 | LocalToWorld、NormalToWorld 与 authored normal / tangent 标记 |

BaseColor / Emissive 使用 sRGB 纹理；MetallicRoughness / Normal / Occlusion 使用线性纹理。Provider 在 CPU 生成符合颜色/数据/法线语义的 mip 链，通过 staging 上传，按 `(AssetId, UploadSemantic)` 缓存；缺省槽绑定白图或平法线图。当前材质为不透明 metallic-roughness 模型，缺少法线或缺少启用光照的输入有显式 unlit / emissive 回退路径。

### 4.3 Renderer 与 RFG 的职责分工

```mermaid
flowchart LR
    SceneRenderer["FSceneRenderer<br/>拥有持久附件、Pipeline、Sky/Shadow 资源"] --> Plan["FSceneRenderPipeline::BuildPasses<br/>选择并排序当前 Pass"]
    Plan --> Front["FRenderer<br/>IRenderPass::Setup 声明资源读写<br/>绑定 IRenderPass::Record callback"]
    Front --> Builder["FRFGBuilder<br/>RecordedGraph + 结构签名"]
    Builder --> Cache{"Plan cache 命中?"}
    Cache -->|否| Compile["依赖分析 → Pass 裁剪<br/>资源生命期 → 整资源屏障"]
    Cache -->|是| Execute["FRFGExecutor<br/>Begin / barriers / callbacks / End"]
    Compile --> Execute
    Execute --> RHI["RHI CommandList<br/>录制到所借用的当前 frame slot"]
    Execute -.RFG-owned transient ownership.-> Slot["FrameScope::DeferRelease<br/>当前槽 fence 完成后回收"]
```

主线设置 `bSubmitImmediately=false`、`bWaitForCompletion=false`；Submit 和 Present 由 FrameScheduler 统一负责。SceneColor、depth、shadow map 和 Editor 视口等持久附件由 Renderer 导入 RFG，不会因一次 Execute 结束而销毁。IBL 纹理由图外烘焙器管理状态，通过 Set 0 提供给 BasePass，当前没有逐一声明为主 RFG 的采样依赖。

RFG 当前支持 graphics 单 CommandList、整资源状态跟踪。Compute / Transfer 枚举、Authoring 模板和生命周期信息已有接口，但没有接入主线的多队列执行、子资源屏障、显存 aliasing 或 transient 跨帧复用池。不能把接口预留画成已实现调度能力。

源码：[SceneRenderer](../Engine/Source/Runtime/Renderer/Private/Renderer/SceneRenderer.cpp)、[SceneRenderPipeline](../Engine/Source/Runtime/Renderer/Private/Renderer/Pipelines/SceneRenderPipeline.cpp)、[Renderer](../Engine/Source/Runtime/Renderer/Private/Renderer/Renderer.cpp)、[SkyPass / Baker](../Engine/Source/Runtime/Renderer/Private/Renderer/Passes/SkyPass.cpp)、[RFGCompiler](../Engine/Source/Runtime/RFG/Private/Compile/RFGCompiler.cpp)、[RFGExecutor](../Engine/Source/Runtime/RFG/Private/Execute/RFGExecutor.cpp)、[BasePassPS](../Engine/Shaders/Passes/BasePassPS.lsf)、[Lighting](../Engine/Shaders/Shading/Lighting.lsi)、[ShaderContracts](../Engine/Source/Runtime/Renderer/Public/Renderer/ShaderContracts.h)。

## 5. Editor 交互与编辑闭环

```mermaid
flowchart TB
    Event["Platform events"] --> Bridge["EditorView::ImGuiPlatformBridge<br/>输入 → ImGuiIO / 快捷键 / 捕获状态"]
    Bridge --> View["FEditorApplication<br/>Viewport / Outliner / Inspector<br/>Content / Console + 菜单"]
    View -->|选择 / 拖拽 / 修改| Session["EditorCore::FEditorSession<br/>持久选择 ID、脏标记、服务协调"]
    Session --> History["FEditorCommandHistory<br/>最多 128 步 Undo / Redo<br/>连续拖动合并为一次编辑事务"]
    History -->|撤销 / 重做| Session
    Session --> World["Scene / World<br/>实体创建删除、Transform、Camera<br/>DirectionalLight、SkyAtmosphere、SkyLight"]
    Session --> Interaction["FEditorViewportInteraction<br/>Ray Picking、World/Local Gizmo<br/>生成 OverlayDrawList"]
    Session --> Nav["FEditorCameraNavigation<br/>独立会话姿态、漫游与聚焦"]
    World -->|编辑| Snapshot["WorldRenderer → RenderSnapshot"]
    World -->|Play 内存捕获与恢复| Runtime["独立运行世界、时钟和相机"]
    Runtime -->|运行| Snapshot
    Nav -.CameraOverride.-> Snapshot
    Snapshot --> Draw["SceneRenderer<br/>3D 场景 + Overlay + Canvas"]
    Interaction --> Draw
    View --> ImDraw["ImGui::Render → ImDrawData<br/>ImGuiCanvasTranslator → CanvasDrawList"]
    ImDraw --> Draw

    Session -->|放置、换绑、参数覆盖| World
    Snapshot --> Material["FMaterialInstanceBindings<br/>按帧槽创建或复用实例 UBO 和绑定组<br/>沿用基础材质纹理"]
    Material --> Draw
    Session -->|Save Scene| Save["CaptureScene → Validate<br/>Encode JSON → FileSystem 原子写入"]
    Log["Core Log listener"] -.FEditorLogBuffer.-> View
```

Inspector 通过反射注册表读取和编辑变换、相机、方向光、天空大气、天光和材质参数。层级操作和资产绑定由专用面板处理。Gizmo 由 EditorCore 实现。

[Play / Stop](../Engine/Source/Editor/EditorCore/Private/EditorPlayMode.cpp) 保留作者世界及其命令历史。Play 使用 `CaptureScene` 和 `RestoreScene` 在内存中复制可持久化组件，复用当前注册表和材质纹理。只有运行副本推进游戏系统。原生系统可通过 `StartPlay` 传入描述符，调用方须为每次运行提供独立的上下文并保持其生命周期至 Stop。场景文件不存储原生回调。运行镜头跟随主相机，漫游后覆盖该镜头，切换主相机时重新跟随。Stop 丢弃运行副本，编辑器无需重新读盘。

场景保存实体 UUID、名称、组件、父子关系和资产 ID。网格的 `FMaterialOverrides` 按字段覆盖基础材质，复制实体时按值复制。场景中存在覆盖时写入 [Scene v5](SceneFormat.md)。共享同一 Material ID 的其他网格和源 `.leasset` 保持原样。

源码：[EditorApplication](../Engine/Source/Editor/EditorView/Private/EditorApplication.cpp)、[Session](../Engine/Source/Editor/EditorCore/Public/EditorCore/EditorSession.h)、[Session 编辑与保存](../Engine/Source/Editor/EditorCore/Private/EditorSession.cpp)、[CommandHistory](../Engine/Source/Editor/EditorCore/Public/EditorCore/EditorCommandHistory.h)、[ViewportInteraction](../Engine/Source/Editor/EditorCore/Private/EditorViewportInteraction.cpp)、[CanvasTranslator](../Engine/Source/Editor/EditorView/Private/ImGuiCanvasTranslator.cpp)、[CaptureScene](../Engine/Source/Runtime/Scene/Private/Scene.cpp)。

## 6. 内容、Shader 与构建工具链

### 6.1 资产导入、发布和加载

```mermaid
flowchart TB
    Source["离线源数据<br/>.gltf + 外置 BIN / PNG<br/>或 OBJ / .material / PPM"]
    Source --> Import["Programs/AssetImport<br/>解析、校验、坐标/顶点转换、编码"]
    Codec["GltfSourceCodecs<br/>glTF / 图像第三方互操作，仅 Program"] -.专用适配.-> Import
    Import --> Cooked["AssetFormat<br/>版本化 .leasset<br/>持久 Asset UUID + 逻辑路径 + payload"]
    Cooked --> Check["SceneTool / Builder ImportGltf<br/>场景和资产检查、候选代验证"]
    Check --> Generation["发布 generations/UUID<br/>Assets + Scene.json<br/>原子更新 current.json"]
    Generation -->|启动 / F6| Catalog["AssetLoading::FAssetCatalog<br/>Mount → 路径与持久 ID 索引"]
    Catalog --> Load["FAssetLoadSession<br/>同步读盘 / AssetFormat 解码 / 缓存"]
    Load --> Provider["Renderer::FRenderAssetProvider<br/>创建 Mesh / Material GPU payload<br/>语义 mip、staging 上传与 fence 等待"]
    Provider --> Registry["Asset::FAssetRegistry<br/>持久 ID ↔ typed runtime handle<br/>通过 provider 回调销毁 payload"]
    SceneFile["Scene JSON<br/>持久实体 UUID、组件与资产 ID"] --> Restore["Scene::LoadScene / RestoreScene<br/>候选 World + 资产解析回调"]
    Load --> Restore
    Registry --> Restore
    Restore --> Validate["编译 native system schedule<br/>构建预览 RenderSnapshot 验证"]
    Validate --> Publish["等待旧 GPU 帧 → 一起切换<br/>Scene + 资源会话<br/>失败保留当前发布状态"]
```

`Asset` 只依赖 Core，声明身份、typed handles、registry 和 Mesh/Material 逻辑类型，不依赖 Renderer 或 RHI。GPU payload 的完整定义与 provider 在 Renderer；AssetLoading 借助成对 create/destroy 回调连接两者。Scene 通过 resolver 回调解析资源，因而不直接依赖 AssetLoading / Renderer。

上述发布代路径适用于 glTF 发布工作流；直接使用样例目录也可以建立 Catalog 并加载 Scene，不要求所有内容都经过 `current.json`。F5 重载活动场景，F6 刷新已发布资产代，二者都采用候选构建再发布。

### 6.2 Shader 与代码构建

```mermaid
flowchart TB
    Build["LimitlessBuilder<br/>TypeScript / Node → Build.ts 模块图<br/>Ninja actions / VS、Xcode 工程"]
    Build --> Cpp["C++17 编译与链接<br/>Editor Win64 模块 DLL<br/>Game 静态库；Launch 静态库"]
    Build --> Refl["ReflectionGenerator<br/>声明宏 → generated C++ provider"]
    Refl --> Cpp
    ShaderSource["Engine/Shaders<br/>Passes .lsf + Common / Contracts / Shading .lsi"] --> Offline["Builder CustomActions<br/>glslangValidator → SPIR-V .spv"]
    Build --> Offline
    Offline --> Bundle["可执行目录 Shader 包<br/>FEditorShaderBundle / Game 读取"]
    Bundle --> Renderer["SceneRenderer → RHI Shader / Pipeline"]

    ShaderSource -->|F7：仅 BasePassPS 及递归 include| Worker["EditorShaderPreviewService<br/>Win64 后台 Node 子进程"]
    Worker --> ABI["编译 + spirv-val<br/>spirv-cross / spirv-dis 接口比对<br/>源码快照一致性检查"]
    ABI --> Install["候选 Shader / Pipeline 创建成功<br/>等待在途帧 → 安装<br/>失败保留当前版本"]
    Install --> Renderer
    Renderer --> Confirm["成功 Present 后确认 presented<br/>当前会话生效"]
```

F7 的后台工作是外部编译子进程，不是引擎 render thread，也不等于通用 Shader 热重载。它要求候选与启动时 BasePass pixel Shader 接口兼容；绑定布局变更仍走正常构建。离线 Shader 和内容 actions 当前声明在 `DemoApplication/Build.ts` 中，Editor 的产品装配实际从 EditorView 进入，构建与运行时装配应分别理解。

源码：[AssetImport](../Engine/Source/Programs/AssetImport/Private/AssetImport.cpp)、[glTF 导入命令](../Engine/Source/Programs/AssetImport/Private/GltfImportCommand.cpp)、[ImportGltf](../Engine/Builder/Source/Content/ImportGltf.ts)、[AssetLoading](../Engine/Source/Runtime/AssetLoading/Private/AssetLoading/AssetLoading.cpp)、[RenderAssetProvider](../Engine/Source/Runtime/Renderer/Private/Renderer/RenderAssetProvider.cpp)、[Scene](../Engine/Source/Runtime/Scene/Private/Scene.cpp)、[Shader actions](../Engine/Builder/Source/Content/VulkanShaders.ts)、[F7 service](../Engine/Source/Editor/EditorCore/Private/EditorShaderPreviewService.cpp)、[F7 ABI 检查](../Engine/Builder/Source/Content/PreviewVulkanShader.ts)、[APIMacro 构建规则](../Engine/Builder/Source/Build/APIMacro.ts)。

## 7. 所有权、帧槽与替换边界

```mermaid
flowchart TB
    App["EditorApplication / Demo Render runtime<br/>拥有平台窗口、Device、Swapchain<br/>FrameScheduler、SceneRenderer、资源会话"]
    App --> Session["EditorSession / Game 场景 owner"]
    Session --> Scene["FScene → FWorld<br/>先于旧资源会话销毁"]
    Session --> Assets["FSceneAssets"]
    Assets --> Catalog["Shared Catalog<br/>会话期间索引保持固定"]
    Assets --> Load["FAssetLoadSession → Registry<br/>销毁时调用对应 provider thunk"]
    Assets --> Provider["FRenderAssetProvider<br/>GPU payload / 纹理缓存<br/>比 LoadSession 活得更久"]
    Load -.借用.-> Catalog
    Load -.借用 create/destroy callbacks.-> Provider
    App --> Renderer["FSceneRenderer<br/>持久附件、Shader / Pipeline<br/>Shadow / Sky / IBL 与 UI 每槽缓冲"]
    App --> Scheduler["FRenderFrameScheduler<br/>slot 0 / slot 1"]
    Scheduler --> Slot["每槽独占<br/>allocator / command list<br/>acquire + finished semaphores<br/>completion fence / deferred release 队列"]
    RFG["RFG-created transient<br/>录制完成、Submit 之前"] -->|ownership 转移| Slot
    Slot --> Fence["该槽 fence 完成<br/>creator-side destroy → Reset allocator"]
    Snapshot["callback 栈上 Snapshot<br/>拥有 CPU 副本"] -.借用 Mesh/Material payload.-> Provider
    Renderer -.导入持久附件，无 ownership 转移.-> Imported["RFG imported resources<br/>与 RFG-created transient 分开管理"]
```

| 对象 / 操作 | 当前生命周期或同步边界 |
|---|---|
| CPU RenderSnapshot | record callback 内构建并同步消费；callback 返回后销毁 |
| Mesh / Material payload | Registry 接管 provider 创建的对象；至少活过使用它的 GPU 提交 |
| Shader / Pipeline / 视口附件替换 | 先创建完整候选，再等待在途帧，成功后发布并退役旧资源 |
| Scene / 资产代替换 | 候选资源会话 + Scene + 快照验证通过，等待旧帧后一起发布；先释放旧 Scene，再释放旧资产会话 |
| 材质因子交互修改 | 仅改网格组件。渲染时在已回收的帧槽中更新 48 字节常量，基础材质句柄变化时重建绑定 |
| 首次纹理上传 | 独立上传命令、staging 与 fence；确认完成后加入 provider 缓存 |
| IBL 缓存失效 | 当前安全槽独立烘焙并等待 BakeFence；静态帧复用 |
| RFG transient | 只把 RFG-owned 资源转交精确的 frame slot；该槽 fence 完成后回收 |
| imported resources | 始终由外部 owner 管理，RFG 只做图内访问和状态转换 |
| Shutdown | 排空 FrameScheduler → Session / Scene / 资产 → Renderer → UI 资源 → Swapchain / Device → Window；失败路径有幂等兜底 |

跨 DLL 的 owned 类型使用 creator-side destruction；RHI 资源通过 `RHI::DestroyResource` 回到创建模块释放。FrameScope 是带 slot generation 检查的借用视图，callback 结束后不能继续向旧槽投递资源。这里存在两种不同的完成信号：GPU completion fence 保护资源回收，成功调用 Present 的状态用于确认 Editor 内容/Shader 已进入显示提交路径。

源码：[FrameScheduler](../Engine/Source/Runtime/Renderer/Private/Renderer/RenderFrameScheduler.cpp)、[SceneRenderer 替换](../Engine/Source/Runtime/Renderer/Private/Renderer/SceneRenderer.cpp)、[Session 发布与 Shutdown](../Engine/Source/Editor/EditorCore/Private/EditorSession.cpp)、[Snapshot 契约](../Engine/Source/Runtime/WorldRenderer/Public/WorldRenderer/WorldRenderSnapshot.h)、[Core ownership](CoreOwnership.md)。

## 8. 模块编译依赖

此节统一采用 **`A → B` 表示 A 依赖 B**。这是 Build.ts 的直接依赖，不是函数调用图，也不是资源所有权图。上层应用的 public link dependencies 比其公共 C++ API 更宽，部分用于静态 Game 链接可达性。

```mermaid
flowchart TB
    Launch -->|Editor| EditorView
    Launch -->|Game| DemoApplication
    EditorView --> EditorCore
    EditorView --> Application
    DemoApplication --> Application
    Application --> Platform
    EditorView -.private.-> ImGui
    EditorCore --> Scene
    EditorCore --> AssetLoading
    EditorCore --> WorldRenderer
    DemoApplication --> Scene
    DemoApplication --> AssetLoading
    DemoApplication --> WorldRenderer
    WorldRenderer --> World
    WorldRenderer --> Renderer
    Scene --> World
    Scene --> FileSystem
    World --> Asset
    World --> Reflection
    AssetLoading --> AssetFormat
    AssetLoading --> Asset
    AssetLoading --> FileSystem
    AssetFormat --> Asset
    Renderer --> Asset
    Renderer -.private.-> AssetFormat
    Renderer --> RFG
    Renderer --> RHI
    RFG --> RHI
    RHI --> Platform
    RHI -.private.-> Vulkan
    Asset --> Core
    Reflection --> Core
    FileSystem --> Core
    Platform --> Core
    Core --> Spdlog
```

上图省略了重复的 Core / 日志边，以及 EditorCore / EditorView / DemoApplication 的部分直接渲染依赖，完整集合以下表为准。

| 模块 | 当前职责 | public dependencies | private dependencies / 启用条件 |
|---|---|---|---|
| Core | 类型、内存、容器、数学、UUID、日志与 owned/callable 边界 | Spdlog | 系统库依平台选择 |
| Platform | 窗口、事件/输入、Surface、单调时间 | Core | Win32 / macOS 实现 |
| Application | EngineLoop、runtime service registry、Tick 上下文 | Core, Platform | — |
| Asset | 持久身份、逻辑类型、typed handles、registry | Core | — |
| Reflection | metadata registry、property bag、二进制序列化 | Core | — |
| FileSystem | 有界读、受限挂载路径、同目录原子写 | Core | — |
| AssetFormat | Mesh / Material / CPU Texture 的版本化编解码 | Core, Asset | — |
| AssetLoading | Catalog、同步 LoadSession、provider 生命周期 | Core, Asset, AssetFormat, FileSystem | — |
| World | Entity、组件、Transform、native systems、deferred commands | Core, Asset, Reflection | World Reflection generated action |
| Scene | 场景 UUID、JSON、捕获/保存、候选 World 恢复 | Core, World, Asset, FileSystem | — |
| RHI | 图形硬件接口与 Vulkan 实现 | Core, Platform, Spdlog | Vulkan |
| RFG | 资源读写图、依赖/裁剪、屏障、录制与 plan cache | Core, Spdlog, RHI | — |
| Renderer | GPU payload/provider、场景渲染、Pass、帧槽调度 | Core, Asset, RHI, RFG | AssetFormat |
| WorldRenderer | World → immutable render snapshot | Core, Asset, Renderer, World | — |
| EditorCore | Editor Session、命令、交互、内容代与 Shader 预览 | Asset, AssetFormat, AssetLoading, Core, FileSystem, Platform, Reflection, RHI, Renderer, Scene, Spdlog, World, WorldRenderer | Editor / Test |
| EditorView | 应用装配、面板、ImGui 输入和图元适配 | Application, Asset, AssetLoading, Core, EditorCore, FileSystem, Platform, RHI, Renderer, Scene, Spdlog, World, WorldRenderer | ImGui；仅 Editor |
| DemoApplication | Game 样例装配、内容/Shader 构建 actions | Application, Asset, AssetLoading, Core, FileSystem, Platform, Spdlog, RHI, Reflection, Renderer, Scene, World, WorldRenderer | 公共 API 仅暴露 Application 契约 |
| Launch | OS 入口和应用 factory 选择 | Editor: Core, EditorView；其他产品: Core, DemoApplication | Launch 编译为静态库 |
| AssetImport | 离线源资产校验、cook 与 glTF 发布 | — | Core, Asset, AssetFormat, FileSystem, Scene, GltfSourceCodecs；Program |
| SceneTool | 无窗口场景和资产检查 | — | Core, AssetLoading, Scene；Program |
| BuilderTests | C++ 契约测试可执行程序 | Application, Asset, AssetFormat, AssetLoading, EditorCore, FileSystem, Core, Platform, RHI, Reflection, Renderer, Scene, World, WorldRenderer | Test |

第三方模块：Spdlog 用于日志；Vulkan 是 RHI 的私有图形依赖；ImGui 仅在 Editor 启用；GltfSourceCodecs 仅在 Program 启用。Glm 的模块声明仍存在，但当前各引擎模块的 Build.ts 不依赖它，数学公共接口沿用 `LE::Math`。

源码：各模块目录的 `Build.ts`。这是直接依赖集合；“仅私有依赖”不意味着静态产品最终无需链接该依赖。

## 9. 当前实现边界与下一轮 review 顺序

以下是图对应的能力边界，不是重构结论：

- 单主相机、单活动方向光、单活动 SkyAtmosphere / SkyLight；单视图消费，当前没有多视口渲染、CSM 或多光源调度。
- CPU AABB 视锥剔除与确定性排序已实现；LOD、occlusion culling、异步资产加载、render thread 和 job system 尚未接入。
- PBR、不透明材质、方向光阴影、HDR / tone mapping、大气与 IBL 已接通；GBuffer Deferred、Forward+、透明管线和通用后处理链尚未接入。
- Editor 支持场景编辑、Gizmo、Undo/Redo、反射 Inspector、资产放置、实体材质参数持久化和 F5/F6/F7。插件卸载和模块热重启仍待完善。

下一轮可以依次讨论这些边界，先明确职责与生命周期，再决定是否拆分模块：

1. **应用与 Editor 装配**：EditorApplication 同时承担资源创建、帧阶段、输入和五面板；EditorSession 同时协调场景、GPU provider 与编辑命令，目标边界应在哪里。
2. **World → RenderSnapshot**：同步提取与 borrowed payload 是否满足后续多视口、异步资源和并行录制需求。
3. **Renderer / RFG / Scheduler**：持久资源、主帧图、图外 IBL/上传、提交及退役各由谁统一协调。
4. **资产与编辑持久化** 后续可评估如何把多个实体共用的参数组合提取成独立材质资产。
5. **模块与基础设施**：public/private 链接面、creator-side ownership、Reflection 接入和文档与实现的一致性。

在 Win64 Debug 中加载 Lantern，Game 依次执行 ShadowDepth、BasePass、SkyPass、PostProcessPass。Editor 在此基础上再执行 OverlayPass 和 CanvasPass。其他样例的通道数量随场景和视图而变。复现步骤见[项目总览](ProjectOverview.md)和[静态 glTF 预览](GltfImport.md)。
