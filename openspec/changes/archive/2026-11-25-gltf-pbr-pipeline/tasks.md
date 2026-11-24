# Tasks

## 1. AssetFormat（Mesh v4 切线与 Material v3 PBR）与 AssetLoading 多纹理依赖

- [x] 1.1 扩展 `AssetFormat`（`AssetFormat.h` / `AssetFormat.cpp`）支持 `MeshTangentsAssetFileVersion = 4`（含 `IsValidAssetMeshTangent` 单位切线与 `±1` 手性校验）和 `PbrMaterialAssetFileVersion = 3`（`MetallicFactor`、`RoughnessFactor`、`NormalScale`、`OcclusionStrength`、`EmissiveFactor` 及 5 个可选纹理 UUID 掩码编码），保持 Mesh v1/v2/v3 与 Material v1/v2 逐字节兼容。在 `BuilderTests` 的资产格式测试中补充 v4/v3 编解码往返、旧版默认值兼容与非法切线/越界因子拒绝测试并验证通过。
- [x] 1.2 扩展 `AssetLoading`（`AssetLoading.h` / `AssetLoading.cpp`）新增 `FMaterialTextureSet` 并升级材质构造回调签名，使 `FAssetLoadSession` 在发布材质前解析、去重并验证最多 5 个纹理依赖，任一依赖失败时原子回滚本次新注册的临时依赖并在诊断中记录 `DependencyId`。更新并运行 `BuilderTests` 的同步资产加载单测验证通过。

## 2. AssetImport 与 Builder glTF PBR 导入链路

- [x] 2.1 扩展 `AssetImport`（`AssetImport.cpp`、`GltfSource.h/.cpp`、`GltfImportCommand.cpp`）：在文本 `.material` 中支持可选 PBR 因子与 4 个扩展纹理 UUID 指令；在 glTF 导入中读取 `TANGENT` 属性（Y 轴 180° 旋转保持手性并正交化，带法线贴图但缺 `TANGENT` 时基于 UV 离线生成确定性切线）与全部 5 通道 PBR 材质因子/PNG 纹理，更新 `inspect` 与 `cook` 协议。通过 `AssetImport` 单元测试覆盖 glTF 切线、PBR 通道、ORM 共享纹理与错误诊断。
- [x] 2.2 更新 `Engine/Builder/Source/Content/ImportGltf.ts` 适配多纹理材质检查与 recipe 生成；将上游 pinned commit（`e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea`）的 CC0 `Lantern_roughnessMetallic.png`、`Lantern_normal.png`、`Lantern_emissive.png` 纳入 `Engine/Content/Examples/Lantern/` 并更新 `Import.json`（保留既有资产/实体 UUID）与 `Lantern/README.md` 校验表。运行 Builder 的 glTF 导入测试验证 `Lantern` 全套 PBR 资产导入与校验通过。

## 3. ShaderContracts 与 `Engine/Shaders/` Cook-Torrance PBR 着色

- [x] 3.1 升级 `Renderer/Public/Renderer/ShaderContracts.h` 与 `Engine/Shaders/Contracts/{MaterialBindings.lsi,ObjectConstants.lsi}`：将 `FMaterialUniforms` 扩展为 48 字节（`BaseColorFactor` + `PbrFactors` + `EmissiveFactor`），`Set 1` 固定为 `b0` UBO + `t1..t5` 五张 PBR 纹理 + `s6` `MaterialSampler`，利用 `FObjectConstants::NormalToWorldRows[1].w` 传递 `bHasTangents`（维持 112 字节不变）。
- [x] 3.2 在 `Engine/Shaders/Shading/` 新增 `PBR.lsi`（`ApplyNormalMap`、`D_GGX`、`V_SmithGGXCorrelated`、`F_Schlick`、`EvaluateDirectionalPBR` 含受 AO 调制的轻量半球环境填充与 HDR 自发光），同步扩展 `Surface.lsi`、`BasePassVS.lsf`（增加 `Tangent` 输入与 `WorldTangent` 输出）与 `BasePassPS.lsf`。用 `glslangValidator` + `spirv-val` 验证全部 5 个入口编译通过，并更新运行 Builder 的 `CustomActions.test.ts` 与 `ShaderPreview.integration.test.ts`（含 Set 1 五纹理 ABI 校验）全绿。

## 4. Renderer 语义化纹理上传、顶点切线与 BasePass 接入

- [x] 4.1 升级 `FRenderAssetProvider`（`RenderAssetProvider.h/.cpp`、`RenderAssets.h`）：支持 `ETextureUploadSemantic`（`SrgbColor` / `LinearData` / `LinearNormal`）与对应 CPU Mipmap 生成（含法线 Mipmap 逐层重归一化），GPU 缓存按 `(FAssetId, Semantic)` 键控复用，内置 1×1 `DefaultWhiteSrgb`、`DefaultWhiteLinear` 与 `DefaultFlatNormalLinear` 缺省贴图；扩展 `FBasePassVertex` 为 60 字节（含 `Tangent`）并绑定 Set 1 全 7 个槽位。使用 `LE::Math` 封装数学计算，并在 `RenderAssetProviderTests` 中验证三类语义 Mipmap、共享 ORM 纹理、缺省回退与释放顺序。
- [x] 4.2 更新 `FBasePass`、`FSceneRenderer` 与 `Docs/Renderer.md` 适配 60 字节顶点布局、Set 1 七槽位布局、材质去重 RFG 全 mip 读声明与 `bHasTangents` PushConstant 标志。构建并运行全部 C++ `LimitlessTests`（含 `LIMITLESS_TEST_VULKAN_UPLOAD=1`）验证全绿。

## 5. Win64 端到端 PBR 渲染、基准核对与 F5/F6/F7 验收

- [x] 5.1 构建 Win64 Debug `LimitlessGame.exe` 与 `LimitlessEditor.exe`，启用 Khronos 验证层运行 `DemoContent`（验证 11 个无灯基准像素不变）、`DirectionalLightContent`（含零强度/停用/高光滚降回归）、`SolidGeometryContent`（验证 PBR + 3×3 PCF 阴影）与 `LanternContent`（验证真实金属高光、法线细节、自发光灯罩与阴影），验证全部运行 Vulkan 验证错误为 0，并按 PBR + ACESFit 参考值更新 `Docs/DirectionalLight.md`、`Docs/SolidGeometry.md` 及 `Lantern` 验收说明。
- [x] 5.2 在 Win64 Editor 中加载完整 PBR `Lantern` 验证 F7 修改 `Engine/Shaders/Shading/PBR.lsi` 间接 include 热预览生效、触发编译错误与 Set 1 绑定变更回退及修复恢复，并与 F5 场景重载、F6 资产刷新在同一会话联动通过；验证离线独立目录启动 Game 与 Editor 正常退出。
