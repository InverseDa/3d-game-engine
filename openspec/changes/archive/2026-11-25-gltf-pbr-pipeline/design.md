# Design

## Context

详见 [proposal.md](proposal.md)。Step 1A 已奠定本阶段所需的全部基础设施：
- `Engine/Shaders/` 已按 `Common/`、`Contracts/`、`Shading/`、`Passes/` 分层，且 `Set 0` `FViewUniforms` 已包含 `CameraWorldPosition`。
- `SceneColor` 已为 `R16G16B16A16_FLOAT` HDR，`PostProcessPass` 已独立为 `Public/Renderer/PostProcessPass.h` 并应用 Stephen Hill ACESFit。
- `FRenderAssetProvider` 与 Vulkan RHI 已支持 CPU 多 Mip 纹理上传与 Trilinear + Anisotropic（上限 8x）采样。
- `Engine/Content/Examples/Lantern/Lantern.gltf`（固定于 Khronos `glTF-Sample-Assets` commit `e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea`）本身已声明 `TANGENT`（VEC4）及 `Lantern_baseColor.png`、`Lantern_roughnessMetallic.png`、`Lantern_normal.png`、`Lantern_emissive.png`，此前静态导入器仅提取了 BaseColor 并忽略了其余 PBR 通道。

## Goals / Non-Goals

**Goals:**
- 以零宏变体膨胀的方式在现有四层 `Engine/Shaders/` 架构内落地标准 glTF 2.0 金属度-粗糙度 PBR 着色（`Shading/PBR.lsi`）。
- 完整向后兼容既有 Mesh v1/v2/v3、Material v1/v2、Texture v1 资产与旧样例（`DemoContent`、`DirectionalLightContent`、`SolidGeometryContent`）。
- 打通 `Lantern` 与任意核心静态 glTF 2.0 PBR 模型的离线导入、同步加载、色彩空间正确的 Mipmap 上传及 Win64 实时渲染与 F5/F6/F7 热迭代。

**Non-Goals:**
- 不引入 IBL 天空盒/预过滤环境贴图（Radiance/Irradiance Cubemap）或多光源/点光/聚光灯（留待后续光照与环境阶段）。
- 不引入 Alpha Blend / Alpha Mask 透明排序、双面渲染管线变体或 glTF KHR 材质扩展（如 clearcoat/transmission/sheen/anisotropy/specular）。
- 不新增独立于 `BasePass` 的 GBuffer/Deferred Pass（留待阶段 4 渲染架构泛化）。

## Decisions

### 1. 向后兼容的资产格式演进（Mesh v4 + Material v3）

- **Mesh v4（`MeshTangentsAssetFileVersion = 4`）**：
  - 仅在 `Mesh.Tangents` 非空时写出 v4；无切线网格继续写出 v1/v2/v3，确保旧产物逐字节不变。
  - Header 延续 v3 布局：`VertexCount(u32)`、`IndexCount(u32)`、`Flags(u32)`（`MeshUVFlag = 1`, `MeshTangentFlag = 2`，v4 要求 `MeshTangentFlag` 置位），紧随顺序为 `Positions(Vec3)`、`UVs(Vec2, optional)`、`Normals(Vec3)`、`Tangents(Vec4)`、`Indices(u32)`。
  - 校验函数 `IsValidAssetMeshTangent(Vector4f)` 要求 `xyz` 为单位长度（`|len^2 - 1| <= 1e-4`）且 `w == +1.0f || w == -1.0f`。
  - **坐标系手性**：`GltfSource` 使用 `(FlipAxis(x), y, FlipAxis(z))`（绕 Y 轴 180° 旋转，行列式为 `+1`），因此对 `TANGENT.xyz` 施加同样的 Y 轴 180° 旋转后，`TANGENT.w` 手性符号严格保持不变；解码时执行 Gram-Schmidt 正交化与归一化。若 glTF 网格关联了 `normalTexture` 但未提供 `TANGENT` 且同时具有 `NORMAL` 与 `TEXCOORD_0`，导入器基于三角形位置与 UV 偏导数离线生成确定性正交切线并写入 v4。
- **Material v3（`PbrMaterialAssetFileVersion = 3`）**：
  - `FMaterialAssetData` 扩展字段及默认值：
    - `BaseColor = {1, 1, 1}`
    - `MetallicFactor = 0.0f`（旧 v1/v2 材质解码默认值，保持介质漫反射表现；glTF 2.0 缺失该字段时导入器按 glTF 规范填 `1.0f`）
    - `RoughnessFactor = 1.0f`
    - `NormalScale = 1.0f`
    - `OcclusionStrength = 1.0f`
    - `EmissiveFactor = {0, 0, 0}`
    - `BaseColorTexture`、`MetallicRoughnessTexture`、`NormalTexture`、`OcclusionTexture`、`EmissiveTexture`（均为 `FAssetId`）
  - 仅当任一 PBR 扩展字段偏离 v1/v2 默认值或包含任一 PBR 扩展纹理时写出 v3，否则继续写出 v1/v2。
  - v3 载荷布局：`TextureFlags(u32)`（5 bit 分别表示 5 个可选纹理 UUID 是否存在）+ `BaseColor(3f)` + `MetallicFactor(1f)` + `RoughnessFactor(1f)` + `NormalScale(1f)` + `OcclusionStrength(1f)` + `EmissiveFactor(3f)`（共 44 字节定长头）+ 按 bit 顺序紧跟存在的 16 字节 `FAssetId`。
  - 同步扩展文本 `.material` 解析（`AssetImport.cpp`），支持可选指令 `metallic`、`roughness`、`normal-scale`、`occlusion-strength`、`emissive` 以及 `metallic-roughness-texture`、`normal-texture`、`occlusion-texture`、`emissive-texture`，方便手写 PBR 校准测试样例。
- **替代方案**：修改 `FCpuTextureAsset` 为 v2 增加色彩空间标签。被否决，因为同一张图片资产在磁盘上只是无语义 RGBA8 像素，色彩空间由材质槽位决定；将格式选择留在 GPU 上传层可保证 Texture v1 资产 100% 兼容，且兼容 `MetallicRoughness` 与 `Occlusion` 共享同一 PNG 的 glTF 常见打包方式。

### 2. glTF 导入协议与 `AssetLoading` 多纹理依赖解析

- **glTF 导入（`GltfSource` / `GltfImportCommand` / `ImportGltf.ts`）**：
  - `FGltfMaterial` 扩展为保存 `BaseColorImage`、`MetallicRoughnessImage`、`NormalImage`、`OcclusionImage`、`EmissiveImage` 五个可选索引（均要求 core PNG 且 `texcoord == 0`、`!has_transform`）。
  - `inspect` JSON 中每个 material 返回这 5 个槽位的 image index（兼容保留 `image` 或直接升级为 `images: { baseColor, metallicRoughness, normal, occlusion, emissive }`）；`ImportGltf.ts` 为所有被引用的去重 image 检查清单绑定，在 recipe `material` 行传递逗号分隔的 5 个 UUID（缺失用 `-`）。
  - 当材质绑定了上述 PBR 通道时，不再发出旧的 `material_approximation` 警告；若 `doubleSided == true` 仍发出清晰的近似警告。
  - `Engine/Content/Examples/Lantern/` 引入上游 CC0（同一 pinned commit `e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea`）的 `Lantern_roughnessMetallic.png`、`Lantern_normal.png`、`Lantern_emissive.png`，在 `Import.json` 中追加 3 条 `texture` 绑定并保持既有资产/实体 UUID 不变（`Lantern.gltf` 字节与 `sourceDocumentSha256` 完全不变！）。
- **同步加载（`AssetLoading`）**：
  - 定义 `FMaterialTextureSet`（包含 5 个 `const FCpuTextureAsset*` 指针，未绑定槽位为 `nullptr`），将 `TAssetLoadProvider<FMaterialAsset, FMaterialAssetData>::Create` 回调参数升级为 `const FMaterialTextureSet&`。
  - `FAssetLoadSession::LoadAssetInternal` 加载材质前，遍历材质引用的最多 5 个非空纹理 UUID（内部去重：相同 UUID 只加载一次），追踪本次新注册的 `FCpuTextureAssetHandle` 列表；若任一纹理加载或材质构造失败，统一回滚所有本次新注册的纹理条目并记录失败 `DependencyId`。

### 3. 语义化纹理上传、法线 Mipmap 与 Set 1 固定槽位布局

- **纹理上传语义（`ETextureUploadSemantic`）**：
  - `SrgbColor`：格式 `EPixelFormat::R8G8B8A8_SRGB`，256 项 sRGB→Linear LUT + 2×2 盒滤波 → sRGB 编码。
  - `LinearData`：格式 `EPixelFormat::R8G8B8A8_UNORM`，直接线性 2×2 盒滤波 → UNORM 编码（用于 `MetallicRoughness`、`Occlusion`）。
  - `LinearNormal`：格式 `EPixelFormat::R8G8B8A8_UNORM`，解包 `[0,1] -> [-1,1]` 向量求 2×2 盒平均后重新归一化为单位向量，再编码回 `[0,1]` UNORM（防止低层级 mip 法线缩水变平）。
  - GPU 会话缓存按 `(FAssetId, ETextureUploadSemantic)` 键控（`FRenderAssetProvider::FSession`），允许同一纹理 ID 在多个线性槽位（如 ORM 贴图）间零冗余共享。
- **内置 1×1 默认回退纹理（Session 级只上传一次）**：
  - `DefaultWhiteSrgb`：`(255,255,255,255)` `R8G8B8A8_SRGB`（用于缺省 `BaseColor`、`Emissive`）
  - `DefaultWhiteLinear`：`(255,255,255,255)` `R8G8B8A8_UNORM`（用于缺省 `MetallicRoughness`、`Occlusion`）
  - `DefaultFlatNormalLinear`：`(128,128,255,255)` `R8G8B8A8_UNORM`（用于缺省 `Normal`）
- **Set 1 与顶点契约（`ShaderContracts.h` & `MaterialBindings.lsi`）**：
  - `FBasePassVertex`（60 字节）：`Position(float3, loc0)`、`Color(float3, loc1)`、`UV(float2, loc2)`、`Normal(float3, loc3)`、`Tangent(float4, loc4)`（无切线网格填 `(1,0,0,1)` 并设 `bHasTangents = false`）。
  - `FObjectConstants`（维持 112 字节不变）：`NormalToWorldRows[0].w = bHasNormals`，`NormalToWorldRows[1].w = bHasTangents`。
  - `FMaterialUniforms`（48 字节，std140 16B 对齐）：
    - `float4 BaseColorFactor;`（`xyz` = BaseColor，`w` = `bHasNormalTexture ? 1.0 : 0.0`）
    - `float4 PbrFactors;`（`x` = MetallicFactor，`y` = RoughnessFactor，`z` = NormalScale，`w` = OcclusionStrength）
    - `float4 EmissiveFactor;`（`xyz` = EmissiveFactor，`w` = 0）
  - `Set 1` 绑定槽位：
    - `b0`: `MaterialUniforms` (`UniformBuffer`, `Pixel`)
    - `t1`: `BaseColorTexture` (`SampledImage`, `Pixel`)
    - `t2`: `MetallicRoughnessTexture` (`SampledImage`, `Pixel`)
    - `t3`: `NormalTexture` (`SampledImage`, `Pixel`)
    - `t4`: `OcclusionTexture` (`SampledImage`, `Pixel`)
    - `t5`: `EmissiveTexture` (`SampledImage`, `Pixel`)
    - `s6`: `MaterialSampler` (`Sampler`, `Pixel`)
  - `FBasePass::Setup` 对每个可见材质声明上述所有纹理（按指针去重，避免重复声明默认贴图或共享 ORM 贴图）的全 `MipLevels` `ShaderResource` 读访问，保证 RFG 屏障准确无冗余。

### 4. Cook-Torrance GGX PBR 着色与轻量半球环境填充（`Shading/PBR.lsi`）

- 在 `Engine/Shaders/Shading/` 新增纯函数模块 `PBR.lsi`，保持 `Common/` 与 `Shading/` 零全局绑定声明的架构规范：
  - `ApplyNormalMap(WorldNormal, WorldTangent, SampledNormal, NormalScale, bHasTangents, bHasNormalTexture)`：Gram-Schmidt 正交化 TBN，`B = cross(N, T) * WorldTangent.w`，解码切线空间法线 `(SampledNormal.xy * 2 - 1) * NormalScale`（`z` 兼容直接解码 `SampledNormal.z * 2 - 1` 并归一化），返回世界空间单位法线。
  - `D_GGX(NdotH, Alpha)`、`V_SmithGGXCorrelated(NdotV, NdotL, Alpha)`、`F_Schlick(VdotH, F0)`。
  - `EvaluateDirectionalPBR(Surface, Light, ShadowVisibility)`：
    - 无启用灯或 `!Surface.bReceivesLighting` → 返回 `Surface.BaseColor + Surface.Emissive`（保留 `DemoContent` 与旧无法线网格视觉语义）。
    - 启用灯且 `Light.Radiance == 0` → 返回 `Surface.Emissive`（严格满足零强度灯下直接光与环境填充为零）。
    - 否则：`Roughness = clamp(Surface.Roughness, 0.045, 1.0)`、`Alpha = Roughness * Roughness`、`F0 = lerp(0.04, Surface.BaseColor, Surface.Metallic)`、`DiffuseColor = Surface.BaseColor * (1 - Surface.Metallic)`。
    - 直接光：`((1 - F) * DiffuseColor / PI + D * V * F) * Light.Radiance * (NdotL * ShadowVisibility)`。
    - 轻量半球环境填充（在正式 IBL 阶段前提供金属与背光可读性）：以方向光亮度标量的一小比例（如天空 `0.06` / 地面 `0.025`，`lerp(Ground, Sky, N.y * 0.5 + 0.5)`）按 `DiffuseColor + F0 * (1 - Roughness * 0.5) * 0.5` 估算低强度环境反射，并乘以 `AO = lerp(1.0, Surface.Occlusion, Surface.OcclusionStrength)`。
    - 最终输出：`Direct + Ambient + Surface.Emissive`（线性 HDR，交由 `PostProcessPass` ACESFit 映射）。
- **替代方案**：不做任何环境填充，纯直接光 + 自发光。被否决，因为金属度接近 `1.0` 的 `Lantern` 金属支架与铁链在背光面和阴影内漫反射为 0，无环境填充时会完全死黑、失去轮廓层次；按方向光亮度比例耦合的轻量半球填充既能展示金属与 AO 层次，又能在零强度灯时自然归零。

## Risks / Trade-offs

- **[像素基准再次变更]** `DirectionalLightContent` 与 `SolidGeometryContent` 受光面由 Lambert 切换为 Cook-Torrance PBR（带 `1/PI` 能量守恒 + GGX 高光 + 轻量半球环境光）后，受光像素值会按新模型变化 → 在 Win64 验收阶段依据 PBR + ACESFit 解析参考值更新 `Docs/DirectionalLight.md`、`Docs/SolidGeometry.md`（无灯的 `DemoContent` 11 个像素保持不变作为强回归检查）。
- **[Lantern 上游贴图获取与体量]** `Lantern_roughnessMetallic.png`、`Lantern_normal.png`、`Lantern_emissive.png` 均为 2048×2048 PNG，纳入仓库后同步加载首次生成 4 张 2K 贴图 CPU Mipmap 耗时约 100–250ms → 保持同步会话内缓存复用，并在 `Lantern/README.md` 记录 4 张上游文件的精确 SHA-256 校验值；若离线环境无法访问 GitHub，可先用本地生成或确认用户下载后放置。
- **[F7 Shader 预览 ABI 变更]** Set 1 从 3 个 binding 变为 7 个 binding、顶点输入增加 `Tangent` 后，启动基线 `BasePassPS.spv` 与热预览候选的 ABI 同步更新，仍由 `VulkanShaderPreviewAbi.ts` 全量比对 → 补充测试覆盖 Set 1 新增贴图槽位的 ABI 兼容性与破坏检测。

## Migration Plan

1. 扩展 `AssetFormat`（Mesh v4 + Material v3）与 `AssetImport`（文本 `.material` PBR 参数 + glTF 切线/PBR 通道解析）及 `ImportGltf.ts`，验证单元测试与 `Lantern` PBR 导入。
2. 扩展 `AssetLoading` 多纹理依赖解析/去重/回滚机制与单测。
3. 升级 `ShaderContracts.h`、`Engine/Shaders/`（新增 `Shading/PBR.lsi`、升级 `MaterialBindings.lsi`/`Surface.lsi`/`BasePassVS.lsf`/`BasePassPS.lsf`）及 Builder 测试。
4. 升级 `FRenderAssetProvider`（语义化 sRGB/Linear/Normal Mipmap + 缓存 + 默认回退贴图 + Set 1 绑定）与 `FBasePass`/`FSceneRenderer`，跑通全部 C++ 单测。
5. 引入 `Lantern` 全套 CC0 PBR 贴图并更新 `Import.json`，构建 Win64 Game/Editor 完成全样例 + PBR 校准 + F5/F6/F7 端到端渲染与验证层验收。
