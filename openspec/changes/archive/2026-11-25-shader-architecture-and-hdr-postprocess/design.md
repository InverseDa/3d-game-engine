# Design

## Context

详见 [proposal.md](proposal.md) 的背景说明。当前引擎已具备：
- Vulkan RHI 已映射 `EPixelFormat::R16G16B16A16_FLOAT`、`FRHISamplerDesc` 的 `Linear`/`MipmapMode`/`Anisotropy`/`CompareEnable`，且 `FVulkanRHIDevice` 已启用 `samplerAnisotropy` 特性。
- `FVulkanRHICommandList::TextureUploadBarrier` 与 `CopyBufferToTexture2D` 目前硬编码仅支持单 mip（`MipLevels == 1`）。
- `FSceneRenderer` 与 `FBasePass` 当前把材质放 `Set 0`、灯光放 `Set 1`、阴影放 `Set 2`，Push Constant 已占满 128 字节，且 `BasePassShadowVS/PS` 通过 `#define LIMITLESS_DIRECTIONAL_SHADOW` 拼接变体。
- Builder 通过 `VulkanShaders.ts` 负责离线编译/Staging，并通过 `PreviewVulkanShader.ts` + `VulkanShaderPreviewAbi.ts` 为 Win64 Editor F7 预览提供递归 include 采集与 SPIR-V 接口比对。

## Goals / Non-Goals

**Goals:**
- 建立独立于 `Engine/Content/` 的 `Engine/Shaders/` 分层架构，使 Shader 代码易读、无宏变体膨胀，并为 Step 1B（glTF PBR）预留无缝扩展位。
- 建立 C++ 与 HLSL 严格对齐的轻量绑定契约（`Set 0 = View/Frame`、`Set 1 = Material`、`PushConstant = Object`），解开 128B Push Constant 瓶颈。
- 将 `Composite` 正式更名为 `PostProcess`，打通 `R16G16B16A16_FLOAT` HDR `SceneColor` 与 ACESFit 色调映射。
- 落地确定性 CPU 线性空间 Mipmap 生成、多 mip RHI 上传、Trilinear + Anisotropic 采样以及 PCF 软阴影。

**Non-Goals:**
- 不引入通用 Shader 变体编译器、材质节点图或绑定反射自动代码生成（留给阶段 4 渲染架构泛化）。
- 不新增 glTF 切线/法线/MR/AO/Emissive 资产格式或 GGX BRDF（属于 Step 1B）。
- 不将 F7 预览扩展到 Vertex/PostProcess 阶段或增加自动文件监听。

## Decisions

### 1. Shader 目录独立与四层源码规范

将源码从 `Engine/Content/Shaders/` 迁至 `Engine/Shaders/`，划分为四层：

```text
Engine/Shaders/
├── Common/
│   ├── Math.lsi              # 矩阵行点乘、安全归一化等纯数学工具
│   └── ColorSpace.lsi        # ACESFit 色调映射与线性/sRGB 辅助函数
├── Contracts/
│   ├── ViewBindings.lsi      # Set 0: FViewUniforms + ShadowDepth + ShadowCompareSampler
│   ├── MaterialBindings.lsi  # Set 1: FMaterialUniforms + BaseColorTexture + MaterialSampler
│   ├── ObjectConstants.lsi   # PushConstant: FObjectConstants (112B)
│   └── PostProcessBindings.lsi # PostProcess Set 0: SceneColor + Sampler
├── Shading/
│   ├── Surface.lsi           # FSurfaceData 结构体定义
│   ├── Lighting.lsi          # EvaluateDirectionalLambert(Surface, Light, ShadowVisibility)
│   └── Shadow.lsi            # SampleDirectionalShadowPCF(...)
└── Passes/
    ├── ShadowDepthVS.lsf     # 阴影深度 Pass 顶点入口
    ├── BasePassVS.lsf        # 主场景顶点入口
    ├── BasePassPS.lsf        # 主场景像素入口（兼作 F7 预览入口）
    ├── PostProcessVS.lsf     # 全屏三角形顶点入口
    └── PostProcessPS.lsf     # ACESFit PostProcess 像素入口
```

- **理由**：`Common/` 和 `Shading/` 严禁出现全局 `register(...)` 或 `ConstantBuffer`，所有函数通过值参数交互；`Passes/*.lsf` 只负责解包输入、填充 `FSurfaceData`、调用纯函数并输出。这样单个入口文件约 30-50 行即可读完，且 Step 1B 增加 PBR 时只需在 `Shading/` 新增 `PBR.lsi` 并扩展 `FSurfaceData` 与 `MaterialBindings.lsi`。
- **替代方案**：继续沿用单文件 + `#ifdef` 变体（例如保留 `BasePassShadowPS.lsf`）。被否决，因为随着 PBR 与阴影选项增加，宏组合会迅速恶化可读性并增加预览与维护成本。

### 2. 按更新频率分层的 Descriptor Set 与共享 C++ 契约

在 `Renderer/Public/Renderer/ShaderContracts.h` 集中定义 C++ 与 HLSL 1:1 对应的 POD 结构体、Set/Binding 常量及 `static_assert` 布局检查：

- **Set 0（Per-View / Per-Frame，双帧槽）**：
  - `b0` (`UniformBuffer`, `Vertex | Pixel`): `FViewUniforms`（192 字节）
    - `ViewProjection` (`Matrix4f`, 64B)
    - `CameraWorldPosition` (`Vector4f`, 16B，为 Step 1B 的视角向量预留并当下即由相机位置填充)
    - `LightDirectionAndEnabled` (`Vector4f`, 16B，`xyz` = 朝光单位向量，`w` = 1/0)
    - `LightRadiance` (`Vector4f`, 16B)
    - `ShadowWorldToLight` (`Matrix4f`, 64B)
    - `ShadowParams` (`Vector4f`, 16B，`x` = DepthBias，`yz` = `1 / ShadowResolution`，`w` = 1/0)
  - `t1` (`SampledImage`, `Pixel`): 当前帧槽的 `ShadowDepth`（D32_FLOAT，无投影体或无灯时该槽仍清空为 1.0 且 `ShadowParams.w = 0`，彻底消除无阴影/有阴影的管线变体分裂）
  - `s2` (`Sampler`, `Pixel`): `ShadowCompareSampler`（`Linear`、`ClampToEdge`、`bEnableCompare = true`、`CompareFunc = LessEqual`）
- **Set 1（Per-Material）**：
  - `b0` (`UniformBuffer`, `Pixel`): `FMaterialUniforms`（16 字节：`BaseColorFactor`；Step 1B 可直接追加 PBR 标量因子）
  - `t1` (`SampledImage`, `Pixel`): `BaseColorTexture`（无纹理材质绑定内置 1×1 白纹理）
  - `s2` (`Sampler`, `Pixel`): 共享材质采样器
- **Push Constant（Per-Draw，`Vertex | Pixel`）**：
  - `FObjectConstants`（112 字节 ≤ 128B）：`LocalToWorld`（64B）+ `NormalToWorldRows[3]`（48B，其中 `NormalToWorldRows[0].w` 存放 `bHasNormals` 标志）。
  - VS 用 `ViewProjection * LocalToWorld * LocalPos` 计算 `SV_Position`，并直接向 PS 传递 `WorldPosition`，消除原先通过 `Inv(ViewProjection)` 反推阴影坐标的额外矩阵求逆和精度损失。
- **替代方案**：保留 `Set 0 = Material / Set 1 = Light / Set 2 = Shadow` 并把 `BaseColor` 留在 Push Constant。被否决，因为 128B Push Constant 已满，且将高变动频率的 Material 放在 Set 0 不符合 Vulkan 管线布局兼容性最佳实践。

### 3. HDR `SceneColor` 与 ACESFit `PostProcess`

- `SceneColor` 格式从 `B8G8R8A8_SRGB` 升级为 `EPixelFormat::R16G16B16A16_FLOAT`，BasePass 清屏色转换为线性值；`BasePassPS` 移除针对 LDR 的 `saturate` 和 `min(BaseColor, 1/factor)` 截断。
- 原 `FSceneColorCompositePass`、`FBasePassCompositePipeline`、`CompositeVS/PS` 统一重构为独立的 `FPostProcessPass`（`Public/Renderer/PostProcessPass.h`，持有独立 `FPostProcessPassResources`，不隶属于 BasePass）、`FSceneRenderPipeline`（`Public/Renderer/SceneRenderPipeline.h`）与 `PostProcessVS/PS`。
- `PostProcessPS` 在 `Common/ColorSpace.lsi` 中调用 Stephen Hill `ACESFit`（`ACESInputMat` → `RRTAndODTFit` → `ACESOutputMat` → `saturate`），输出 `[0, 1]` 线性 RGB 写入 `B8G8R8A8_SRGB` BackBuffer，由硬件执行单次 Linear → sRGB 编码。
- **替代方案**：在 Shader 中手动 `pow(color, 1/2.2)` 写入 UNORM BackBuffer。被否决，因为当前 Swapchain 已使用 `B8G8R8A8_SRGB`，硬件编码更精确且避免双重 gamma。

### 4. CPU 线性空间 Mipmap 生成与多 Mip RHI 上传

- **Mipmap 生成**：在 `RenderAssetProvider` 中对 RGBA8 sRGB 源像素先查表/公式解码至线性空间，按 2×2 盒滤波（奇数维度处理末尾像素覆盖避免边缘丢失）逐层生成至 1×1，再编码回 sRGB 写入单个连续 staging buffer。Mip 数量为 `floor(log2(max(W, H))) + 1`。
- **RHI 最小扩展**：
  - `IsTextureUploadDestination` 放宽 `MipLevels >= 1`（且不超过尺寸允许的最大 mip 数）；
  - `CopyBufferToTexture2D` 增加 `uint32 MipLevel = 0` 参数并按该层尺寸校验 `SourceOffset` 与字节边界，允许在一次 `Undefined -> CopyDestination` 屏障后顺序录制 `0..MipLevels-1` 次拷贝；
  - `TextureUploadBarrier` 的 `subresourceRange.levelCount` 使用 `Image->GetDesc().MipLevels`，并在确认至少完成所有 mip 拷贝后执行 `CopyDestination -> ShaderResource`。
  - 遵循 Core 约定，使用 `LE::Math`（如 `LE::Math::Max` / `LE::Math::Min` / `LE::Math::Clamp`）进行尺寸与参数计算。
- **Sampler 升级**：材质采样器改为 `MinFilter = Linear`、`MagFilter = Linear`、`MipmapMode = Linear`、`MinLOD = 0`、`MaxLOD = 32`；查询设备是否支持 `samplerAnisotropy` 与最大各向异性值，支持时启用 `bEnableAnisotropic = true` 且 `MaxAnisotropy = LE::Math::Min(8.0f, DeviceMaxAnisotropy)`。纹理视图 `FRHITextureViewDesc::MipLevels` 设置为纹理实际 `MipLevels`。
- **替代方案**：使用 `vkCmdBlitImage` 在 GPU 端生成 mipmap。被否决，因为 `R8G8B8A8_SRGB` 的 `VK_FORMAT_FEATURE_BLIT_SRC/DST` 与硬件插值精度在不同驱动间存在差异，且增加额外 RHI blit 抽象；CPU 线性盒滤波跨后端确定性强、易于单测、且 sRGB 能量守恒准确。

### 5. PCF 软阴影滤波

- 阴影深度采样器改为硬件比较采样器（`Linear`、`ClampToEdge`、`bEnableCompare = true`、`CompareFunc = LessEqual`），HLSL 使用 `SamplerComparisonState` + `SampleCmpLevelZero`。
- `Shading/Shadow.lsi` 在世界坐标投影至光源空间后，以 `ShadowParams.yz`（`1 / 1024`）为步长执行 3×3 PCF 核采样（配合硬件 2×2 双线性深度比较），取平均可见度；超出光源视锥或 `ShadowParams.w == 0` 时返回 `1.0`。
- 对 `ShadowDepth` 接收端保持适度深度偏置（沿用并按软阴影复核 bias，避免自阴影条纹和漏光）。

### 6. Builder 与 F7 Shader 预览路径升级

- `VulkanShaders.ts` 扩展 `VulkanShader` 定义支持相对子路径（例如 `{ Name: "BasePassPS", Source: "Passes/BasePassPS.lsf", Stage: "frag", EntryPoint: "MainPS" }`），输出仍平铺至 `[engine.Binaries]/Shaders/Vulkan/<Name>.spv`。
- `WalkVulkanShaderSources` 保持严格的目录沙箱校验：允许 `Passes/BasePassPS.lsf` 通过 `../Contracts/ViewBindings.lsi`、`../Shading/Shadow.lsi` 等相对路径引用同根目录内文件，同时拒绝任何解析到 `Engine/Shaders/` 之外的路径。
- `PreviewVulkanShader.ts`、`VulkanShaderPreviewSources.ts` 与 `EditorShaderPreview.cpp` 同步指向 `Engine/Shaders` 与 `Passes/BasePassPS.lsf`。

## Risks / Trade-offs

- **[像素基准变更]** 引入 HDR + ACESFit + Linear/Mipmap + PCF 后，既有样例（`TextureSampling`、`DirectionalLight`、`SolidGeometry`、`Lantern`）的 8 位输出 RGB 会按 ACESFit 曲线发生确定性变化 → 在验收阶段重新计算并核对基于 ACESFit 数学参考值的新像素基准，同步更新 `Docs/TextureSampling.md`、`Docs/DirectionalLight.md`、`Docs/SolidGeometry.md`。
- **[多 Mip 上传的 CPU 耗时]** 2K/4K 贴图（如 `Lantern_baseColor.png`）在启动加载时生成 CPU mipmap 会增加数十毫秒同步加载耗时 → 使用 256 项 sRGB→Linear 静态查表加速解码，且会话内按纹理 UUID 缓存复用；后续异步资产加载阶段再进一步移出主线程。
- **[比较采样器与跨平台验证]** Vulkan 下 `SamplerComparisonState` 与 `Texture2D<float>` 配合 `SampleCmpLevelZero` 需确认 `glslangValidator` 编译出的 SPIR-V 与 `spirv-cross` 反射在 `VulkanShaderPreviewAbi.ts` 中能稳定识别 → 在 Builder 集成测试与 Win64 Vulkan 验证层验收中覆盖 ABI 校验和 F7 预览全链路。
- **[API 破坏性更名]** `Composite` 更名为 `PostProcess` 与 Set 编号重排会影响所有直接构造 `FBasePassResources` 的单测 → 在同一 change 内同步更新 `BuilderTests`、`BasePassTests`、`RenderAssetProviderTests` 与文档，不保留废弃别名。

## Migration Plan

1. 先扩展 RHI 多 mip 上传、设备各向异性上限查询与单测。
2. 迁出并重写 `Engine/Shaders/` 四层源码，同步更新 Builder 编译、Staging 与 F7 预览工具链并通过 Node 集成测试。
3. 在 Renderer 中落地 `ShaderContracts.h`、重塑 `Set 0 / Set 1 / PushConstant`、`R16G16B16A16_FLOAT` `SceneColor`、`FPostProcessPass`、CPU mipmap + Linear/Aniso 采样与 PCF 软阴影，并更新 `DemoApplication` 与全部 C++ 单元测试。
4. 构建 Win64 Editor / Game / Tests，开启 Khronos 验证层跑通样例画面、像素参考值与 F5/F6/F7 联动验收，并更新相关文档。
