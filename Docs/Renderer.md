# Renderer 模块设计文档

## 1. 模块职责

Renderer 是引擎的高层渲染模块，基于 **RFG（Render Frame Graph）** + **RHI（Render Hardware Interface）** 构建可扩展的渲染管线。

World 持有 Mesh 和 Material 的类型化资产句柄。WorldRenderer 将句柄解析成帧级
`FRenderScene`，其中的网格代理借用 Renderer 的资产 payload。Renderer 的各个 Pass
从 payload 取得绘制所需的 RHI 资源，并选择各自的管线。

其主要职责包括：

- 接收游戏线程提交的场景描述（`FRenderScene`）和视图参数（`FRenderView`）。
- 通过可插拔的 `IRenderPipeline` 将高层渲染意图转换为有序的 `IRenderPass` 序列。
- 借助 `FRenderGraphBuilderBridge` 将 Pass 的资源依赖声明转译为 RFG 的图节点与边。
- 驱动 RFG 编译图并录制命令。帧调度器负责 Acquire、Submit 和 Present。

简而言之，Renderer 是 **场景逻辑 → 渲染指令 → GPU 提交** 之间的 orchestration 层。

---

## 2. 核心概念

### 2.1 RenderScene

`FRenderScene` 是帧渲染时的一帧场景快照，仅包含渲染代理（Proxy），不含游戏逻辑对象：

| 成员 | 类型 | 说明 |
|------|------|------|
| `Meshes` | `LE::Array<FRenderMeshProxy>` | 经主相机剔除并确定性排序的绘制代理，携带实体标识、变换、包围盒、材质 UUID 和借用的 Mesh/Material 引用 |
| `ShadowCasters` | `LE::Array<FRenderShadowCaster>` | 启用方向光时从相机剔除前的几何收集 Mesh 引用、世界变换和包围盒 |
| `Lights` | `LE::Array<FRenderLightProxy>` | 零或一个方向光，携带世界空间朝光方向与线性 RGB 强度 |
| `SkyAtmosphere` / `bHasSkyAtmosphere` | `FRenderSkyAtmosphereProxy` | 零或一个物理大气散射配置（Rayleigh/Mie 系数、各向异性、大气高度、太阳盘强度、天空亮度、地面反照率） |
| `SkyLight` / `bHasSkyLight` | `FRenderSkyLightProxy` | 零或一个环境天光 IBL 配置（`CaptureAtmosphere` / `SpecifiedColor`、色调、强度、下半球亮度） |
| `Cameras` | `LE::Array<FRenderCameraProxy>` | 恰好一个 primary camera，复制 View/Projection/ViewProjection、primitive ID 与 viewport |

`FMaterialAsset` 包含 `ERenderMeshPassMask`，用于判断网格能否参与相应的颜色 Pass。

### 2.2 RenderView

`FRenderView` 描述一个相机视角的渲染参数；`FRenderViewFamily` 则将多个视图及共享的渲染目标绑定在一起：

| 结构/成员 | 说明 |
|-----------|------|
| `FRenderView::Viewport` | `FRHIViewport`，视口矩形与深度范围 |
| `FRenderView::Profile` | `ERenderPlatformProfile`（`Desktop` / `Mobile`） |
| `FRenderView::ShadingPath` | `EShadingPath`（`Deferred` / `Forward`） |
| `FRenderView::bIsEditorView` | 是否为编辑器视图 |
| `FRenderTargetBinding` | BackBuffer、SceneColor、DepthStencil 的 `FRHITextureView*` 绑定 |
| `FRenderViewFamily` | 视图数组 + 主 Swapchain + 渲染目标绑定 |

### 2.3 RenderPass

`IRenderPass` 是渲染通道的最小可执行单元，采用 **两阶段模型**：

- **Setup 阶段**：声明资源读写依赖（通过 `FRenderGraphBuilderBridge`），RFG 据此构建依赖图。
- **Record 阶段**：在 RFG 执行回调中录制具体的 RHI 命令（`FRHICommandList`）。

```cpp
class IRenderPass {
    virtual const char* GetPassName() const = 0;
    virtual ERFGQueueType GetQueueType() const = 0;
    virtual void Setup(FRenderPassSetupContext& Context) = 0;
    virtual void Record(FRenderPassRecordContext& Context) = 0;
};
```

`FSimpleRenderPass` 提供了基于 `LE::Function` 的便捷实现，用于快速原型。

### 2.4 RenderPipeline

`IRenderPipeline` 负责根据场景、视图和帧上下文 **动态规划 Pass 序列**：

```cpp
class IRenderPipeline {
    virtual const char* GetName() const = 0;
    virtual EShadingPath GetShadingPath() const = 0;
    virtual void BuildPasses(const FRendererFrameContext&, const FRenderScene&,
                             const FRenderView&, FRenderPipelinePlan& OutPlan) = 0;
};
```

`FRenderPipelinePlan` 是一个简单的 `IRenderPass*` 数组，由 `FRenderer::RenderFrame` 消费并转化为 RFG 节点。

---

## 3. 架构分层

```
+--------------------------+
|        Renderer          |  <- 本模块（场景/视图/管线抽象）
|  FRenderer               |
|  IRenderPipeline         |
|  IRenderPass             |
|  FRenderScene            |
|  FRenderView             |
+--------------------------+
|    RFG Bridge            |  <- FRenderGraphBuilderBridge
|  资源导入 / Read / Write  |
+--------------------------+
|    RFG (Frame Graph)     |  <- FRFGInstance / FRFGBuilder
|  图构建 / 编译 / 调度 / 执行 |
+--------------------------+
|    RHI (Abstraction)     |  <- FRHICommandList / FRHIDevice
|  跨平台 GPU 指令抽象      |
+--------------------------+
|    Platform Backend      |  <- Vulkan / D3D12 / Metal ...
+--------------------------+
```

- **Renderer**：面向场景，定义高层概念。
- **RFG Bridge**：解耦 Renderer 与 RFG，避免 Renderer 直接依赖 RFG 内部类型；同时缓存已导入的 RHI 资源句柄，防止重复导入。
- **RFG**：负责资源生命周期、同步屏障、执行顺序优化。
- **RHI**：负责命令列表、管线状态、资源描述的跨平台抽象。

---

## 4. 主要类说明

### 4.1 `FRenderer`（Renderer.h）

编排和录制渲染图的实例。

| 方法 | 说明 |
|------|------|
| `Initialize()` | 初始化 `FRFGPassRegistry`、`FRFGRuntime`、`FRFGInstance` |
| `Shutdown()` | 逆序关闭 |
| `RenderFrame(FrameContext, RenderScene)` | 每帧录制入口：构建管线计划 → 创建 RFG Builder → 遍历 Pass Setup/Record → 编译图；将 RFG-owned transient 转交当前 frame scope，不负责 Acquire、Submit 或 Present |
| `GetGraphInstance()` | 暴露底层 `FRFGInstance`，供外部直接操作 |

当前 `RenderFrame` 仅处理 `ViewFamily.Views` 的第一个视图（`front()`），多视图支持尚未实现。

### 4.2 `FRenderScene`（RenderScene.h）

帧级场景代理容器。WorldRenderer 将它封装在只读
`FWorldRenderSnapshot` 中；Renderer 只在当前 frame callback 内同步读取。
`FRenderPrimitiveId` 是两个 `uint64` 组成的 Renderer-neutral strong value，
`FRenderBounds` 是默认 invalid、显式校验 finite/min-max 的 world-space AABB。

### 4.3 `FRenderView` / `FRenderViewFamily`（RenderView.h）

视图参数与目标绑定的载体。当前 `ERenderPlatformProfile` 和 `EShadingPath` 仅作标记，尚未影响实际管线行为。

### 4.4 `IRenderPass` / `FSimpleRenderPass`（RenderPass.h / SimpleRenderPass.h）

`IRenderPass` 是所有自定义 Pass 的基类。`FSimpleRenderPass` 通过回调减少样板代码：

```cpp
FSimpleRender Pass Pass("MyPass", ERFGQueueType::Graphics,
    [](FRenderPassSetupContext& Ctx){ /* import/write resources */ },
    [](FRenderPassRecordContext& Ctx){ /* record commands */ });
```

### 4.5 `IRenderPipeline` / `FSimpleRenderPipeline`（RenderPipeline.h / SimpleRenderPipeline.h）

`FSimpleRenderPipeline` 是静态 Pass 列表的包装器，适合固定管线原型：

```cpp
FSimpleRenderPipeline Pipeline("Simple", EShadingPath::Deferred);
Pipeline.AddPass(&PassA);
Pipeline.AddPass(&PassB);
```

### 4.6 `FRenderGraphBuilderBridge`（RenderGraphBuilderBridge.h）

桥接 Renderer 与 RFG 的关键类，职责：

- `ImportTexture` / `ImportBuffer`：将 `FRHITexture*` / `FRHIBuffer*` 导入 RFG，返回 `FRFGResourceHandle`；重复导入会返回已缓存的句柄。
- `Read` / `Write`：在 Pass 的 Setup 阶段声明资源访问。
- `MarkOutput`：标记图的外部输出资源（如 BackBuffer）。

---

## 5. SceneRenderPipeline 与 SimpleRenderPipeline

### 5.1 默认场景管线（ShadowDepth → BasePass [→ SkyPass] → PostProcessPass [→ OverlayPass] [→ CanvasPass]）

`FSceneRenderer` 是默认场景管线入口，持有着色器模块、管线、布局、`R16G16B16A16_FLOAT` HDR SceneColor 和 `D32_FLOAT` SceneDepth 附件、PostProcess 绑定、按需 GPU 烘焙的 Split-Sum IBL 资源（`FSkyEnvironmentBaker`）及双帧槽 Set 0 View/Light/Shadow/IBL 资源。引擎 Shader 源码独立位于 `Engine/Shaders/`，按 `Common/`、`Contracts/`、`Shading/`、`Passes/` 分层，并与 `Renderer/ShaderContracts.h` 保持静态布局对齐。调整尺寸时先构建候选附件与 PostProcess 资源，等待已提交帧，再替换原资源。

`FSceneRenderPipeline` 编排核心场景 Pass：`FDirectionalShadowPass`（`ShadowDepth`）、`FBasePass`（`BasePass`）、可选的 `FSkyPass`（`SkyPass`，仅当场景存在有效 `SkyAtmosphere` 且已加载天空着色器时插入）与 `FPostProcessPass`（`PostProcessPass`），在编辑器/画布模式下追加可选 `FOverlayPass` 与 `FCanvasPass`。`FBasePass` 将线性 HDR 辐射率写入 `SceneColor` 与 `SceneDepth`，`FSkyPass` 以 `LessEqual` 只读深度测试在 `z = 1.0` 远平面填充背景大气并保留前景像素，独立的 `FPostProcessPass` 通过 `FPostProcessPassResources` 采样 HDR `SceneColor` 并应用 Stephen Hill ACESFit 色调映射，输出 `[0, 1]` 线性色至 sRGB 目标。

#### `FBasePass`

`FRenderAssetProvider` 将已解码的 CPU 网格与材质转换为 BasePass payload。网格上传位置、白色顶点色、UV、法线、四分量切线（`FBasePassVertex`, 60 字节）和索引。Renderer 创建按更新频率分层的绑定契约：
- **Set 0（Per-View/Frame，双帧槽）**：`b0` `FViewUniforms`（224 字节，含 `ViewProjection`、`CameraWorldPosition`、方向光、阴影矩阵/参数、`SkyLightTintAndIntensity` 与 `IBLParams`）、`t1` `ShadowDepth`、`s2` 硬件比较采样器 `ShadowCompareSampler`、`t3` `IrradianceMap`（`TextureCube`）、`t4` `PrefilteredEnvMap`（5-mip `TextureCube`）、`t5` `BRDFLUT`（256×256 `R16G16_FLOAT`）、`s6` Trilinear Clamp 采样器 `IBLSampler`。
- **Set 1（Per-Material）**：`b0` `FMaterialUniforms`（48 字节，`BaseColorFactor` + `PBRFactors` + `EmissiveFactor`）、`t1` `BaseColorTexture`（`R8G8B8A8_SRGB`）、`t2` `MetallicRoughnessTexture`（`R8G8B8A8_UNORM`）、`t3` `NormalTexture`（`R8G8B8A8_UNORM`）、`t4` `OcclusionTexture`（`R8G8B8A8_UNORM`）、`t5` `EmissiveTexture`（`R8G8B8A8_SRGB`）、`s6` Trilinear Linear + 受设备能力上限钳制的各向异性采样器（上限 8x）。缺省贴图槽位回退至内置 1×1 白图（SRGB/Linear）或平法线图 `(128,128,255,255)`。
- **Push Constant（Per-Draw）**：`FObjectConstants`（112 字节，`LocalToWorld` 与逆转置法线行，其中 `NormalToWorldRows[0].w = bHasNormals`、`NormalToWorldRows[1].w = bHasTangents`）。

首次请求某个 `(AssetId, ETextureUploadSemantic)` 纹理时，provider 按通道语义在 CPU 生成完整 Mipmap 链（`SRGBColor` 线性盒滤波、`LinearData` 直接盒滤波、`LinearNormal` 盒滤波后逐纹素重归一化），写入 staging 缓冲并逐 mip 拷贝上传，等待专用 fence 确认完成后创建覆盖全 mip 层级的视图并加入会话缓存（同一图像被多个线性槽位如 ORM 共享时只上传一次）。

- Preflight 在产生计划前验证唯一 primary camera、`R16G16B16A16_FLOAT` HDR SceneColor、`D32_FLOAT` depth、extent、opaque blend/depth contract、slot0 60 字节 vertex binding、VB/IB usage/size、R16/R32 index format、Set 0 View/Shadow/IBL 七槽位绑定、有效持久 Material ID 及匹配的 Set 1 七槽位材质绑定。
- 光照使用 mesh v3/v4 的显式顶点法线与切线（`Shading/PBR.lsi` + `Shading/Lighting.lsi`），在线性空间计算能量守恒的 Cook-Torrance GGX 金属度-粗糙度直接光、TBN 法线贴图扰动、Split-Sum IBL 漫反射/高光环境光（当 `SkyLight` 启用时，无 `SkyLight` 时回退至经典半球环境光以保持 `DemoContent` 零回归）与 HDR 自发光，直接写入 HDR `SceneColor`。
- 零可见 mesh 仍是有效计划，BasePass 仍清除 HDR `SceneColor`/depth。

#### `FSkyPass` 与 `FSkyEnvironmentBaker`

- `FSkyPass` 在 `BasePass` 之后、`PostProcessPass` 之前执行，加载现有 `SceneColor` 与 `SceneDepth`（`LoadOp::Load`），开启 `LessEqual` 深度测试并关闭深度写入，通过 `SkyPassVS/PS` 在 `z = 1.0` 远平面绘制全屏三角形，实时求值单次 Rayleigh/Mie 物理大气散射、太阳盘光晕与地面下半球过渡。
- `FSkyEnvironmentBaker` 在初始化时一次性在 GPU 烘焙 256×256 `R16G16_FLOAT` Split-Sum `BRDFLUT`；每帧仅当 `SkyLight` 启用且影响环境的太阳/大气/天光参数发生变化时，按帧槽在离屏队列同步烘焙 128×128×6 环境立方体贴图、32×32×6 漫反射辐照度立方体贴图与 5-mip 128×128×6 GGX 预滤波高光立方体贴图，静态帧零重复烘焙开销。

#### `FDirectionalShadowPass`

- 将投影体的世界包围盒投影到光源空间，建立单方向光的正交覆盖范围。使用独立于主相机可见网格的投影体列表，支持屏幕外物体向屏幕内投影。
- 每个帧槽保存一张 1024×1024 `D32_FLOAT` 深度纹理和 Set 0 `FViewUniforms` 中的 `ShadowWorldToLight` 与 `ShadowParams`。RFG 根据 `ShadowDepth` 写入和 `BasePass` 读取自动推导深度附件到采样状态的屏障。
- `BasePass` 通过 `Shading/Shadow.lsi` 与硬件比较采样器执行 3×3 PCF 软阴影滤波。

#### `FPostProcessPass`

- Setup 读取 HDR `SceneColor` 并写/输出 BackBuffer，由 RFG 推导 `BasePass -> PostProcessPass` 依赖及 `RenderTarget -> ShaderResource` 屏障；PostProcess 不读取 depth。
- Record 仅使用 RHI render pass、pipeline、Set 0 bind group 与全屏三角形绘制，通过 `PostProcessPS.lsf` 的 ACESFit 将 HDR 映射到 BackBuffer。
- 即使 BasePass 零可见 mesh，PostProcess 仍采样并输出清屏后的色调映射结果。

### 5.2 SimpleRenderPipeline

`FSimpleRenderPipeline` 是一个通用容器，内部维护 `LE::Array<IRenderPass*>`。`BuildPasses` 时直接复制该列表到 `FRenderPipelinePlan`。它适合作为自定义管线的基座，但当前尚无正式的生产级管线基于它构建。

---

## 6. PlatformRenderProfile

`ERenderPlatformProfile` 是一个枚举，定义于 `PlatformRenderProfile.h`：

```cpp
enum class ERenderPlatformProfile : uint8 {
    Desktop = 0,
    Mobile,
};
```

**用途**：标记当前视图的目标平台特性（如性能等级、功能集、分辨率策略）。`FRenderView` 携带该字段，供未来管线根据平台差异选择不同的着色路径、分辨率缩放或功能裁剪。当前代码中尚未产生实际分支逻辑。

---

## 7. 依赖关系

`Build.ts` 声明了以下公开依赖：

| 模块 | 用途 |
|------|------|
| **Core** | 基础类型（`LE::String`、`LE::FNonCopyable`、平台宏） |
| **Asset** | persistent asset IDs 与 opaque Mesh/Material logical identities |
| **RHI** | 渲染硬件接口（`FRHICommandList`、`FRHIDevice`、`FRHISwapchain`、`FRHITexture`、`FRHIBuffer` 等） |
| **RFG** | 渲染帧图（`FRFGInstance`、`FRFGBuilder`、`FRFGPassHandle`、`FRFGResourceHandle`、`FRFGPassContext` 等） |

Renderer 自身被更高层模块（如 Game、Editor）依赖，作为渲染调用的统一入口。

### 7.1 两槽帧调度

`FRenderFrameScheduler` 固定维护两个 frame slot。每槽独占 command allocator/list、acquire
semaphore、render-finished semaphore、initially-signaled completion fence 与 deferred
release 队列。槽复用顺序为 fence wait → creator-side deferred release → allocator reset →
Acquire；同步 record callback 返回后，由 scheduler 自己执行 fence reset、精确 SubmitInfo
提交和 Present，调用方不能伪造 InFlight 状态。

`FRenderFrameScope` 是 callback 期间的 borrowed view，并提供 generation-checked
`DeferRelease` ownership sink；callback 返回后不可再向旧槽投递。正常成功帧不调用
`WaitIdle`。resize/shutdown 会等待实际 InFlight 槽；submit 失败留下的 unsignaled fence 不会
被等待，terminal shutdown 才使用 exceptional queue idle。

`FRenderer::RenderFrame` 只负责构建和录制 RFG，不再提交或 Present。Renderer 在调用栈内用
backend-neutral borrowed `IRFGDeferredReleaseSink` 适配当前 `FRenderFrameScope`；RFG-owned
texture/buffer ownership 在录制完成后、提交前转入 exact frame slot。imported resources 不转移，
sink 缺失或拒绝时不会提交，未转移资源仍由 RFG 精确清理。

---

## 8. 当前限制

1. **BasePass 仍是最小 vertical slice**：生产级 `Forward+`、`Deferred`、透明与多 Pass 材质尚未实现；`EShadingPath` 枚举存在但未驱动选择。
2. **材质范围** 不透明 PBR 绘制可以逐网格覆盖基础色、金属度、粗糙度、法线强度、遮蔽强度和自发光。无覆盖的网格沿用基础绑定。对有覆盖的可见网格，`FMaterialInstanceBindings` 在当前帧槽准备独立常量缓冲和绑定组，复用基础纹理和采样器。通用着色器变体与实例纹理替换仍待扩展。
3. **场景数据范围**：已有主相机、CPU 视锥剔除、单方向光和单张方向光阴影图。LOD 与 occlusion culling 留给后续阶段。
4. **单视图限制**：`FRenderer::RenderFrame` 仅取 `ViewFamily.Views.front()`，多视口、分屏和级联阴影仍待扩展。
5. **同步资产路径**：Asset registry 和 WorldRenderer snapshot build 仍同步执行，没有异步加载或 render thread。
6. **无多阶段后处理链框架**：ACESFit Tone Mapping 已通过独立 `FPostProcessPass` 接入，Bloom、AA 等多阶段后处理 Pass 的标准注册与组合机制待扩展。
7. **Transient 暂无跨帧复用池**：RFG-owned transient 已绑定 exact frame slot 并在 fence 完成后安全销毁，但尚未实现跨帧 aliasing/复用池或显存预算策略。

---

## 9. 未来扩展方向

### 9.1 着色路径
- 实现正式的 **Deferred Shading** 管线（GBuffer Pass → Lighting Pass → Shading Pass）。
- 实现 **Forward+**（Tiled/Clustered Forward）管线，适配透明材质和 MSAA 需求。
- 根据 `EShadingPath` 和 `ERenderPlatformProfile` 自动选择管线。

### 9.2 材质系统
- 引入 `FMaterial` / `FMaterialInstance` 抽象，管理 Shader、纹理采样器、常量缓冲。
- 根据材质与 Pass 选择着色变体及相应管线。
- 支持 Shader 变体（Keyword / Feature Level）和运行时热重载。

### 9.3 后处理
- 构建 `PostProcessChain`，支持按顺序注入 Tonemapping、Bloom、SSAO、TAA、FSR/DLSS 等 Pass。
- 定义后处理体积（Post Process Volume）与混合权重。

### 9.4 场景与剔除
- 扩展 `FRenderLightProxy`，支持其他光源类型、位置和阴影参数。
- 在现有 CPU frustum culling 之后增加 LOD、occlusion culling 与批处理。

### 9.5 多视图与并行
- 支持 `FRenderViewFamily` 的多视图渲染（分屏、级联阴影、反射探针）。
- 在其余调用方迁移到 `FRenderFrameScheduler` 后，淘汰 RFG 的 legacy immediate-submit / `WaitIdle` 兼容入口。

---

## 10. 文件索引

| 文件 | 说明 |
|------|------|
| `Public/Renderer/Renderer.h` | `FRenderer` 主类 |
| `Public/Renderer/SceneRenderer.h` | 默认场景管线、附件调整和帧录制入口 |
| `Public/Renderer/RenderScene.h` | `FRenderScene` 和网格、投影体、方向光、相机代理 |
| `Public/Renderer/RenderView.h` | `FRenderView`、`FRenderViewFamily`、`FRenderTargetBinding` |
| `Public/Renderer/RenderPass.h` | `IRenderPass`、`FRenderPassSetupContext`、`FRenderPassRecordContext` |
| `Public/Renderer/RenderPipeline.h` | `IRenderPipeline`、`FRenderPipelinePlan` |
| `Public/Renderer/RenderGraphBuilderBridge.h` | `FRenderGraphBuilderBridge` |
| `Public/Renderer/RendererFrameContext.h` | `FRendererFrameContext` |
| `Public/Renderer/RenderFrameScheduler.h` | 两槽帧调度、borrowed frame scope 与 deferred-release sink |
| `Public/Renderer/PlatformRenderProfile.h` | `ERenderPlatformProfile` |
| `Public/Renderer/ShadingPath.h` | `EShadingPath` |
| `Public/Renderer/SimpleRenderPass.h` | `FSimpleRenderPass` |
| `Public/Renderer/SimpleRenderPipeline.h` | `FSimpleRenderPipeline` |
| `Public/Renderer/ShaderContracts.h` | C++ 与 `Engine/Shaders/Contracts/*.lsi` 对齐的 Set 0/1 与 PushConstant 契约 |
| `Public/Renderer/BasePass.h` | BasePass、双帧槽 Set 0 View/Light/Shadow/IBL 资源与阴影 Pass |
| `Public/Renderer/SkyPass.h` | 物理大气 `FSkyPass` 与按需 GPU Split-Sum IBL 烘焙器 `FSkyEnvironmentBaker` |
| `Public/Renderer/PostProcessPass.h` | 独立的 HDR SceneColor PostProcess Pass 与 `FPostProcessPassResources`（支持直写 BackBuffer 或离屏 `ViewportColor`） |
| `Public/Renderer/CanvasPass.h` | 后端无关的 2D 裁剪图元画布 Pass（`FCanvasPass`、`FCanvasVertex`、`FCanvasDrawList`） |
| `Public/Renderer/OverlayPass.h` | 后端无关的 3D 世界空间辅助线框/Gizmo 覆盖 Pass（`FOverlayPass`、`FOverlayVertex`、`FOverlayDrawList`） |
| `Public/Renderer/RenderAssetProvider.h` | BasePass 网格、Set 1 材质 UBO、语义化 CPU Mipmap 上传、会话缓存及帧边界 PBR 因子热更新 |
| `Public/Renderer/SceneRenderPipeline.h` | 默认 `ShadowDepth → BasePass → PostProcessPass [→ OverlayPass] [→ CanvasPass]` 场景渲染管线 |
| `Public/Renderer/RendererMinimal.h` | 模块统一头文件（聚合包含） |
| `Private/Renderer/Renderer.cpp` | `FRenderer` 实现 |
| `Private/Renderer/RenderFrameScheduler.cpp` | 两槽 Acquire/record/Submit/Present 状态机 |
| `Private/Renderer/RenderGraphBuilderBridge.cpp` | `FRenderGraphBuilderBridge` 实现 |
| `Private/Renderer/Passes/BasePass.cpp` | BasePass preflight、RFG Setup 与 RHI Record |
| `Private/Renderer/Passes/DirectionalShadow.cpp` | Set 0 View/Shadow/IBL 帧槽资源、光源正交变换和深度 Pass |
| `Private/Renderer/Passes/SkyPass.cpp` | `FSkyPass` 远平面天空渲染与 `FSkyEnvironmentBaker` 离屏 Cubemap/BRDF LUT 烘焙 |
| `Private/Renderer/Passes/PostProcessPass.cpp` | 独立 `FPostProcessPass` 的校验、RFG Setup 与 RHI Record |
| `Private/Renderer/Passes/OverlayPass.cpp` | 通用 3D `FOverlayPass`（深度测试层 + 顶层覆盖层、SRGB 线性解码、动态上传顶点缓冲） |
| `Private/Renderer/Passes/CanvasPass.cpp` | 通用 2D `FCanvasPass`（动态 Scissor、Alpha Blend、SRGB/线性色彩一致性与 `ViewportColor` RFG 读依赖） |
| `Private/Renderer/Pipelines/SceneRenderPipeline.cpp` | `ShadowDepth`、`BasePass`、`PostProcessPass` 与可选 `OverlayPass` / `CanvasPass` 管线计划构建 |
