# Design: SkyAtmosphere & SkyLight Split-Sum IBL

## Context

见 [proposal.md](proposal.md) 的背景说明。当前引擎已具备：
- `ShadowDepth → BasePass → PostProcessPass → [OverlayPass] → [CanvasPass]` RFG 渲染管线；
- `FWorldDirectionalLightComponent` → `Scene.json (v2)` → `FWorldRenderer` → `FRenderScene` → `FSceneRenderer` → `EditorSession` / `EditorView` 的完整单光源数据流；
- `RHI`（Vulkan 1.3 Dynamic Rendering）已支持 `R16G16_FLOAT`、`R16G16B16A16_FLOAT`、多级 `MipLevels` 与 `ArrayLayers`，但尚未开放 Cubemap 标志与视图类型；
- `BasePass` Set 0（`ViewBindings.lsi`）目前占用 `b0`（`FViewUniforms`, 192B）、`t1`（`ShadowDepthTexture`）、`s2`（`ShadowCompareSampler`）。

本设计将 `SkyAtmosphere` 与 `SkyLight` 作为与 `DirectionalLight` 完全平级的一等组件接入全链路，采用基于现有 RHI 图形管线的 GPU 离屏 Split-Sum IBL 烘焙，零外部资产依赖、零 Compute 管线侵入，且对无大气/天光的历史场景 100% 零回归。

## Goals / Non-Goals

**Goals:**
- `FWorldSkyAtmosphereComponent` 与 `FWorldSkyLightComponent` 在 `World`、`Scene`（v3）、`SceneTool`、`WorldRenderer`、`Renderer`、`EditorCore`、`EditorView` 全链路与 `FWorldDirectionalLightComponent` 平级对称。
- RHI 新增向后兼容的 Cubemap 纹理与视图能力（`bIsCubeMap`），无须修改现有 2D 纹理契约。
- 通过现有 RHI Graphics Pipeline 实现毫秒级 GPU 离屏 Split-Sum IBL 烘焙（BRDF LUT 一次性烘焙；Environment / Irradiance / Prefiltered Specular Cubemap 仅在参数哈希变化时按需重烘）。
- `SkyPass` 在 HDR `SceneColor` 阶段绘制物理 Rayleigh + Mie 大气与太阳盘，与 `BasePass` 共享 `SceneDepth` 并共同进入 `PostProcessPass` ACESFit 色调映射。
- `DemoContent`（v1）与现有 `SolidGeometry` / `DirectionalLight`（v2）场景验收基准保持 100% 一致；`Lantern` 样例默认配置 `SkyAtmosphere` + `SkyLight` 展示真实金属反射与天空。

**Non-Goals:**
- 本阶段不引入 Compute Pipeline RHI 或体素/体积云、多散射 LUT 雾效（Aerial Perspective Volume）。
- 本阶段不引入外部 `.hdr` / `.exr` 文件资产管线导入器（但 `ESkyLightSourceMode` 枚举预留扩展空间，后续可平滑增加 `SpecifiedHDRI`）。
- 本阶段不引入多盏 SkyLight 混合或局部 Reflection Capture Probe。

## Decisions

### Decision 1: 平级一等组件数据模型（`World` + `Scene v3` + `RenderScene`）

- **`FWorldSkyAtmosphereComponent`**（`Engine/Source/Runtime/World/Public/World/World.h` + `SkyAtmosphere.h` 校验器）：
  - `Math::Vector3f RayleighScattering{0.005802f, 0.013558f, 0.033100f}`（物理地球大气海平面 Rayleigh 散射系数，合法范围 `[0, 1]`）
  - `Math::Vector3f MieScattering{0.003996f, 0.003996f, 0.003996f}`（合法范围 `[0, 1]`）
  - `Math::Vector3f GroundAlbedo{0.18f, 0.17f, 0.16f}`（合法范围 `[0, 1]`）
  - `float MieAnisotropy = 0.80f`（Henyey-Greenstein 相位函数 `g`，合法范围 `[-0.99, 0.99]`）
  - `float AtmosphereHeightKm = 60.0f`（合法范围 `[1.0, 200.0]`）
  - `float SunDiscIntensity = 18.0f`（合法范围 `[0.0, 1000.0]`）
  - `float SkyLuminanceFactor = 1.0f`（合法范围 `[0.0, 32.0]`）
  - `bool bActive = true`
- **`FWorldSkyLightComponent`**（`Engine/Source/Runtime/World/Public/World/World.h` + `SkyLight.h` 校验器）：
  - `ESkyLightSourceMode SourceMode = ESkyLightSourceMode::CaptureAtmosphere`（枚举：`CaptureAtmosphere` / `SpecifiedColor`）
  - `Math::Vector3f TintColor{1.0f, 1.0f, 1.0f}`（线性 RGB，范围 `[0, 1]`）
  - `float Intensity = 1.0f`（范围 `[0, 32]`）
  - `float LowerHemisphereLuminance = 0.15f`（范围 `[0, 4]`）
  - `bool bActive = true`
- **Scene 文档版本演进（Scene v3）**：
  - 沿用 v1 → v2 的精确最小版本写出规则：
    - 无 `directionalLight` / `skyAtmosphere` / `skyLight` → 写为 `version: 1`；
    - 仅含 `directionalLight` → 写为 `version: 2`；
    - 含 `skyAtmosphere` 或 `skyLight` → 写为 `version: 3`。
  - 解码时 `version == 1` 拒绝灯光与天空字段，`version == 2` 拒绝 `skyAtmosphere`/`skyLight`，`version == 3` 全部接受；校验每场景至多 1 个启用 `SkyAtmosphere` 与 1 个启用 `SkyLight`（新增诊断码 `MultipleActiveSkyAtmospheres` / `MultipleActiveSkyLights`）。
- **替代方案**：把天空参数塞进 `FSceneDocument` 顶层全局字段。拒绝原因：不符合用户明确期望的“与 `DirectionalLight` 平级”，且无法复用现有实体 UUID、Outliner 层级、Viewport 标记球 Picking 与组件级 Undo/Redo 机制。

### Decision 2: RHI 最小向后兼容 Cubemap 扩展

- 在 `FRHITextureDesc` 新增 `bool bIsCubeMap = false;`；在 `FRHITextureViewDesc` 新增 `bool bIsCubeMap = false;`。
- `FVulkanRHITexture`：当 `Desc.bIsCubeMap` 为 true 时，要求 `Desc.ArrayLayers == 6 && Desc.Depth == 1 && Desc.Width == Desc.Height`，并向 `VkImageCreateInfo::flags` 添加 `VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT`。
- `FVulkanRHITextureView`：当 `ViewDesc.bIsCubeMap` 为 true 时，要求 `Owner->GetDesc().bIsCubeMap && ViewDesc.ArrayLayers == 6 && ViewDesc.ArraySlice == 0`，映射为 `VK_IMAGE_VIEW_TYPE_CUBE`；当 `ViewDesc.bIsCubeMap == false && ViewDesc.ArrayLayers == 1` 时，即使底层纹理是 Cubemap 也允许创建单面单级 `VK_IMAGE_VIEW_TYPE_2D` 视图用于离屏 `BeginRenderPass` 渲染写入！
- **替代方案**：在 RHI 引入完整的 `ETextureDimension` 枚举重构。拒绝原因：改动面大且容易波及已有测试；布尔标志严格向后兼容，后续可按需扩展而不破坏现有调用点。

### Decision 3: 基于 Graphics Pass 的 GPU 离屏 Split-Sum IBL 烘焙与缓存

- **贴图规格与格式**：
  - `BRDFLUT`：`256×256`, `EPixelFormat::R16G16_FLOAT`, 1 mip（`FSceneRenderer::Initialize` 时一次性通过独立同步命令列表烘焙并长期驻留 `ShaderResource` 状态）。
  - `SkyEnvironmentCube`：`128×128×6`, `EPixelFormat::R16G16B16A16_FLOAT`, 1 mip（用于采样生成 Irradiance 与 Prefiltered Specular）。
  - `IrradianceCube`：`32×32×6`, `EPixelFormat::R16G16B16A16_FLOAT`, 1 mip（Cosine-weighted 半球卷积）。
  - `PrefilteredEnvCube`：`128×128×6`, `EPixelFormat::R16G16B16A16_FLOAT`, `5` mips（`Mip 0..4` 线性映射 Roughness `0.0, 0.25, 0.5, 0.75, 1.0`，GGX 重要性采样）。
  - `FallbackBlackCube`：`1×1×6`, `EPixelFormat::R16G16B16A16_FLOAT`（初始化清零），确保未启用 `SkyLight` 时 Set 0 描述符依然全部绑定有效 Cubemap 视图，零 Vulkan 验证错误。
- **烘焙执行与按需触发（Dirty Cache）**：
  - 维护 `FEnvironmentBakeKey`（包含活动 `SkyLight` 参数、活动 `SkyAtmosphere` 参数与主 `DirectionalLight` 方向/辐射度）。
  - 每次 `RecordFrame` 前比对当前帧的 `FEnvironmentBakeKey` 与上次已烘焙键；仅当键变化且存在活动 `SkyLight` 时，在同一帧命令列表的 **Render Graph 执行之前**（或通过专用前置烘焙步骤，注意与帧槽隔离：先 `WaitIdle` 或在渲染前对独占持久 IBL 贴图加全子资源 `ShaderResource → RenderTarget → ShaderResource` 屏障；若多帧并发在飞，采用轻量 **双槽/单次烘焙前等待旧帧完成或按需同步**——考虑到参数只在用户拖动滑块或首帧变化，对 IBL 贴图使用**每帧槽独立或变更时在当前命令流前置屏障**；为了在拖动 Editor 滑块时既不卡顿又零并发读写冲突，在 `FSceneRenderer` 为 `SkyEnvironmentCube` / `IrradianceCube` / `PrefilteredEnvCube` 按帧槽或 2 槽双缓冲，或仅当变更时烘焙到当前 `FrameSlot` 的 IBL 集并在下一帧未变更时复用最新有效槽——甚至更简单清晰：**`FIblResourceSet` 只有 128×128×6×8B ≈ 786 KB + Prefilter ≈ 1 MB，总计 < 2 MB/槽**，按帧槽持有 2 份 `FIblResourceSet`（每槽记录自己的 `LastBakedKey`），总显存仅 ~4 MB，彻底消除跨帧读写竞争且完全无需 `vkQueueWaitIdle`！）。
  - **太优雅了！** 每帧槽持有自己的 `LastBakedKey` 与 `< 2 MB` 的 IBL 贴图集：
    - 静态帧：每槽最多在初始化首帧烘焙一次，之后永久零开销；
    - 拖动滑块时：每帧槽独立在自己的 CommandList 上完成 `< 0.5 ms` GPU 烘焙，绝无跨帧资源冲突，帧率丝滑不卡顿！
- **着色器设计（复用 `PostProcessVS.lsf` 全屏三角形！）**：
  - `Engine/Shaders/Shading/Atmosphere.lsi`：公共物理大气求值函数（单次数值积分 Rayleigh + Mie 相位函数 + 太阳盘 + 地平线地景反射，供 `SkyPassPS.lsf` 与 `SkyEnvBakePS.lsf` 100% 共享，保证天空盒与金属镜面反射严格一致！）。
  - `Engine/Shaders/Passes/SkyPassVS.lsf` / `SkyPassPS.lsf`：全屏三角形，深度固定在远平面 `z = 1.0`，`DepthFunc = LessOrEqual`，`bDepthWriteEnable = false`，通过逆 ViewProjection（无平移旋转矩阵）重建世界空间射线方向求值大气并写入 HDR `SceneColor`。
  - `Engine/Shaders/Passes/SkyEnvBakePS.lsf`：复用 `PostProcessVS.lsf`，通过 128B PushConstant（或 1 个 UBO + 简短 PushConstant）将 `[0,1] UV + FaceIndex (0..5)` 映射到 Cubemap 世界方向并输出 HDR 辐射度（支持 `CaptureAtmosphere` 与 `SpecifiedColor` 两种模式）。
  - `Engine/Shaders/Passes/IBLConvolvePS.lsf`：复用 `PostProcessVS.lsf`，通过 PushConstant 区分 `Mode=0`（Diffuse Irradiance 卷积）与 `Mode=1`（GGX Prefiltered Specular + `Roughness`）以及 `FaceIndex`，采样 `SkyEnvironmentCube` 输出至目标 Face/Mip。
  - `Engine/Shaders/Passes/BRDFLUTPS.lsf`：复用 `PostProcessVS.lsf`，对 `(NdotV, Roughness)` 积分 GGX Split-Sum `(Scale, Bias)` 写入 `R16G16_FLOAT`。

### Decision 4: `ViewBindings.lsi`（Set 0）与 `Lighting.lsi` 扩展

- `FViewUniforms`（`b0, space0`）从 192B 扩展至 **224B**（新增 `float4 SkyLightTintAndIntensity;`（`xyz`: Tint*Intensity, `w`: `bSkyLightEnabled`）与 `float4 IBLParams;`（`x`: `MaxPrefilterMip` = 4.0, `y`: `bUseSkyLightIBL`, `zw`: reserved））。
- `ViewBindings.lsi`（Set 0）新增绑定：
  - `t3, space0`：`TextureCube IrradianceMap`
  - `t4, space0`：`TextureCube PrefilteredEnvMap`
  - `t5, space0`：`Texture2D<float2> BRDFLUT`
  - `s6, space0`：`SamplerState IBLSampler`（三线性 `Linear/Linear/Linear`、`ClampToEdge`）
- `Lighting.lsi` 能量守恒 Split-Sum IBL：
  - 当 `ViewUniforms.IBLParams.y > 0.5`（启用 `SkyLight`）且表面接收光照且有有效法线时：
    - `F_IBL = F_SchlickRoughness(NdotV, F0, Roughness)`
    - `kD = (1.0 - F_IBL) * (1.0 - Metallic)`
    - `Irradiance = IrradianceMap.Sample(IBLSampler, N).rgb`
    - `R = reflect(-V, N)`；`Prefiltered = PrefilteredEnvMap.SampleLevel(IBLSampler, R, Roughness * MaxPrefilterMip).rgb`
    - `EnvBRDF = BRDFLUT.Sample(IBLSampler, float2(NdotV, Roughness)).rg`
    - `Ambient = (kD * DiffuseColor * Irradiance + Prefiltered * (F_IBL * EnvBRDF.x + EnvBRDF.y)) * SkyLightTintAndIntensity.rgb * AO`
  - 当 `bSkyLightEnabled == false`：
    - 完全走既有 `DirectionalLight` 半球回退路径（`DemoContent` 等无 `SkyLight` 场景像素输出 100% 不变！）；
  - 注意当 `SkyLight` 启用但 `DirectionalLight` 停用时：有法线网格仍由 `SkyLight` IBL + `Emissive` 正确照亮（符合真实物理引擎语义，支持纯天光场景！）。

### Decision 5: `SkyPass` 与 RFG 帧图集成

- 新增 `Engine/Source/Runtime/Renderer/Public/Renderer/SkyPass.h` 与 `Private/Renderer/Passes/SkyPass.cpp`（RFG 节点名称 `"SkyPass"`）。
- `SkyPass::Setup` 声明对 `SceneColor`（`RenderTarget`）与 `SceneDepth`（`DepthStencilWrite` / 管道禁用写入，沿用既有 Vulkan `BeginRenderPass` 深度布局约束避免额外转换）的依赖，使 RFG 自动将 `SkyPass` 排在 `BasePass` 之后、`PostProcessPass` 之前。
- 仅当 `RenderScene.bHasSkyAtmosphere == true` 时将 `SkyPass` 纳入 `FRenderPipelinePlan`；否则完全省略。

## Risks / Trade-offs

- **[Risk] Vulkan Cubemap 坐标系与右手世界坐标方向映射不一致，导致天空盒与反射上下/左右翻转** → Mitigation：在 `SkyPass` 与 `SkyEnvBakePS` 中严格遵循 Vulkan / Khronos 标准 Cubemap 6 面基向量表（`+X, -X, +Y, -Y, +Z, -Z` 对应标准 `TextureCube.Sample(dir)` 采样约定），并在 `BuilderTests` 与 Win64 截图验收中验证太阳方位在天空盒与镜面反射方向的一致性。
- **[Risk] `BasePass` Set 0 描述符布局扩展后影响 F7 Shader 热预览或既有测试** → Mitigation：F7 热预览动态读取当前启动的 `BasePassPS.spv` 作为基线 ABI，只要离线着色器与 C++ `ViewBindings` 同步更新并全量重编即可自动对齐；同步更新 `ShaderContracts` `static_assert`、`CustomActions.test.ts` 与 `ShaderPreview.integration.test.ts`。
- **[Risk] 更改 `Lantern` 样例场景文件引入 Scene v3 后影响独立打包与 `SceneTool`** → Mitigation：同步升级 `SceneTool` 校验与 `DemoApplication` `Lantern` 内容生成，在 Win64 验收中覆盖 `SceneTool check`、`LimitlessGame.exe`（`DemoContent` 11 像素回归 + `Lantern`）、`LimitlessEditor.exe` 与脱离源码的独立运行包。
