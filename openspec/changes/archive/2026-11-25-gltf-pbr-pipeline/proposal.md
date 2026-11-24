# Proposal

## Why

引擎已完成 `Engine/Shaders/` 分层架构、按频率划分的绑定契约、`R16G16B16A16_FLOAT` HDR `SceneColor`、独立 `FPostProcessPass`（ACESFit）、CPU 线性 Mipmap 与 3×3 PCF 软阴影，但材质与着色模型仍停留在仅消费 Base Color 的 Lambert 漫反射。为了让标准 glTF 2.0 资产（如 `Lantern`）在 HDR 管线下呈现真实的金属/粗糙度高光、法线细节、环境光遮蔽与自发光效果，需要打通从离线资产格式、glTF 导入、同步加载到 BasePass PBR 着色的完整链路。

## What Changes

- **资产格式演进（保持向后兼容）**：
  - 新增 Mesh v4（`MeshTangentsAssetFileVersion = 4`），在保留 v1/v2/v3 字节兼容的前提下支持每顶点四分量切线 `Tangents`（`xyz` 单位切线 + `w` 手性 `±1`）。
  - 新增 Material v3（`PbrMaterialAssetFileVersion = 3`），在保留 v1/v2 字节兼容的前提下增加 `MetallicFactor`、`RoughnessFactor`、`NormalScale`、`OcclusionStrength`、`EmissiveFactor` 及 5 个可选纹理 UUID（`BaseColorTexture`、`MetallicRoughnessTexture`、`NormalTexture`、`OcclusionTexture`、`EmissiveTexture`）。
- **glTF 导入与资产加载扩展**：
  - 扩展 `AssetImport`（`GltfSource` / `GltfImportCommand`）与 `ImportGltf.ts`：读取 glTF `TANGENT` 属性（缺失但材质使用法线贴图时离线基于 UV 生成正交切线），采集并编译 `pbrMetallicRoughness`、`normalTexture`、`occlusionTexture`、`emissiveTexture` 与对应标量因子；允许 `Lantern` 样例纳入上游 CC0 完整 PBR 贴图（`Lantern_roughnessMetallic.png`、`Lantern_normal.png`、`Lantern_emissive.png`）。
  - 扩展 `AssetLoading` 材质同步加载：在发布材质前解析、缓存并校验所有引用的 CPU 纹理依赖（支持同一图片被 `MetallicRoughness` 与 `Occlusion` 共享），任一依赖失败时完整回滚已注册依赖。
- **按语义区分色彩空间的纹理上传与 Mipmap**：
  - 扩展 `FRenderAssetProvider` 按纹理用途（sRGB 颜色 vs Linear 数据 vs Linear 法线）生成对应 Mipmap（sRGB 线性盒滤波、Linear 直接盒滤波、法线贴图滤波后逐纹素重归一化）并以 `R8G8B8A8_SRGB` 或 `R8G8B8A8_UNORM` 上传；GPU 纹理缓存按 `(FAssetId, 纹理语义)` 键控复用，内置 1×1 默认白图（sRGB/Linear）与平法线图 `(128,128,255,255)` 作为缺省槽位回退。
- **Renderer Set 1 材质契约与 Cook-Torrance GGX PBR 着色**：
  - **BREAKING（Renderer Set 1 绑定布局与 BasePass 顶点格式）**：`FBasePassVertex` 增加 `Tangent`（`float4`），`FMaterialUniforms` 扩展为 48 字节标量块，`Set 1` 扩展为 `b0` `FMaterialUniforms` + `t1..t5` 五张 PBR 纹理 + `s6` `MaterialSampler`；`FObjectConstants::NormalToWorldRows[1].w` 携带 `bHasTangents` 标志，无需增加 Push Constant 大小。
  - 在 `Engine/Shaders/Shading/` 新增 `PBR.lsi`（`D_GGX`、`V_SmithGGXCorrelated`、`F_Schlick`、TBN 法线解包与受 AO 调制的轻量半球环境填充），并在 `BasePassPS.lsf` 中统一执行方向光 PBR + 阴影 + HDR 自发光输出。

## Capabilities

### New Capabilities

- `renderer-pbr-shading`: 金属度-粗糙度 Cook-Torrance GGX PBR 着色、切线空间法线映射、AO 调制与 HDR 自发光，以及按 sRGB/Linear 语义区分的纹理上传、法线 Mipmap 归一化与缺省贴图回退。

### Modified Capabilities

- `asset-import`: 支持 glTF 2.0 静态网格切线与完整 PBR 材质通道（MetallicRoughness、Normal、Occlusion、Emissive）导入，输出向后兼容的 Mesh v4 与 Material v3 产物，并在 `Lantern` 样例中使用全套 PBR 贴图。
- `synchronous-asset-loading`: 材质同步加载按需解析、去重并验证多张纹理依赖，失败时原子回滚且保留既有已发布资产。
- `renderer-directional-lighting`: 将有法线不透明表面的方向光响应升级为能量守恒的 Cook-Torrance GGX PBR（含镜面反射、法线贴图、自发光与可选轻量半球环境光），保持零强度灯、无灯及无法线旧网格的兼容行为。

## Impact

- **AssetFormat / AssetLoading**：`Engine/Source/Runtime/AssetFormat/`、`Engine/Source/Runtime/AssetLoading/`
- **AssetImport / Builder**：`Engine/Source/Programs/AssetImport/`、`Engine/Builder/Source/Content/ImportGltf.ts`、`Engine/Builder/Source/Content/GltfImportManifest.ts`
- **Renderer & Shaders**：`Engine/Shaders/{Contracts,Shading,Passes}/`、`Engine/Source/Runtime/Renderer/{Public,Private}/`
- **Content & Tests & Docs**：`Engine/Content/Examples/Lantern/`、`Engine/Source/Tests/BuilderTests/`、`Engine/Builder/Tests/`、`Docs/`
