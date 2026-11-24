# Tasks

## 1. RHI 多 Mip 纹理上传与设备采样能力

- [x] 1.1 扩展 `FRHICommandList` 与 `FVulkanRHICommandList` 的多 mip 上传契约：`IsTextureUploadDestination` 支持合法多 mip 链，`CopyBufferToTexture2D` 支持指定 `MipLevel` 并按该层尺寸校验 `SourceOffset` 与字节边界，`TextureUploadBarrier` 覆盖纹理全 `MipLevels` 范围并允许逐层拷贝全部 mip 后切至 `ShaderResource`。在 `RHICopyTests` 中补充多 mip 顺序拷贝、越界 mip/偏移拒绝与未写满 mip 时拒绝转换的单元测试并验证通过。
- [x] 1.2 在 `FRHIDevice` 与 `FVulkanRHIDevice` 暴露最大各向异性采样倍率查询（不支持时返回 `1.0f`），确保 `FVulkanRHISampler` 按设备能力上限钳制 `MaxAnisotropy`。通过 BuilderTests 单元测试验证模拟设备与 Vulkan 采样器参数边界。

## 2. 独立 `Engine/Shaders/` 分层架构与 Builder 工具链

- [x] 2.1 在仓库顶层新建 `Engine/Shaders/` 四层源码结构（`Common/Math.lsi`、`Common/ColorSpace.lsi` 含 Stephen Hill ACESFit、`Contracts/ViewBindings.lsi`、`Contracts/MaterialBindings.lsi`、`Contracts/ObjectConstants.lsi`、`Contracts/PostProcessBindings.lsi`、`Shading/Surface.lsi`、`Shading/Lighting.lsi`、`Shading/Shadow.lsi` 含 3×3 PCF 软阴影、`Passes/ShadowDepthVS.lsf`、`Passes/BasePassVS.lsf`、`Passes/BasePassPS.lsf`、`Passes/PostProcessVS.lsf`、`Passes/PostProcessPS.lsf`），删除旧 `Engine/Content/Shaders/`。用 `glslangValidator` + `spirv-val` 验证全部 5 个入口编译与 SPIR-V 合法性。
- [x] 2.2 更新 `Engine/Builder/Source/Content/VulkanShaders.ts`、`PreviewVulkanShader.ts`、`VulkanShaderPreviewSources.ts` 与 `DemoApplication/Build.ts`，支持 `Engine/Shaders/` 根目录、子目录相对源码（如 `Passes/BasePassPS.lsf`）及跨子目录相对 include 追踪与逃逸拒绝，暂存产物命名为 `BasePassVS/PS`、`ShadowDepthVS`、`PostProcessVS/PS`。同步更新并运行 `CustomActions.test.ts`、`ShaderPreview.integration.test.ts` 与 `TestTarget.integration.test.ts` 验证全绿（含 `SamplerComparisonState` 的 ABI 反射校验）。

## 3. Renderer 绑定契约重塑、HDR `SceneColor` 与 `PostProcess` 管线

- [x] 3.1 新增 `Renderer/Public/Renderer/ShaderContracts.h`，集中定义与 `Engine/Shaders/Contracts/*.lsi` 严格对齐的 `FViewUniforms`、`FMaterialUniforms`、`FObjectConstants`（112B）及 `Set 0`（View/Frame）/`Set 1`（Material）槽位常量和 `static_assert` 布局检查。重构 `FBasePass`、`FDirectionalShadowMaps`/`FDirectionalShadowPass` 与 `FSceneRenderer` 使用 `Set 0` 双帧槽 View+Light+Shadow 统一绑定（采用 `WorldToLight` 与硬件比较采样器）和 `PushConstant` 逐物体变换，在 `BasePassTests` 中验证新契约校验、异常输入拒绝和跨帧隔离。
- [x] 3.2 将 `FSceneColorCompositePass`、`FBasePassCompositePipeline` 及相关接口/文件/日志统一重构为独立的 `FPostProcessPass`（`Public/Renderer/PostProcessPass.h` + `FPostProcessPassResources`，脱离 `BasePass` 依赖）与 `FSceneRenderPipeline`（`Public/Renderer/SceneRenderPipeline.h`），将 `SceneColor` 格式切换为 `EPixelFormat::R16G16B16A16_FLOAT`，移除 BasePass 的 LDR 截断，并接入 `PostProcessVS/PS`（ACESFit Tone Mapping）。在 `BasePassTests` 和 `BuilderTests` 中验证 HDR `SceneColor` 格式校验、独立 `FPostProcessPass` 校验、零可见网格执行、RFG 屏障推导、Resize 重建与 `FSceneRenderer` 像素 Shader 热替换路径。

## 4. CPU 线性空间 Mipmap、Trilinear/Anisotropic 采样与 `DemoApplication` 接入

- [x] 4.1 升级 `FRenderAssetProvider` 的材质布局为 `Set 1`（`b0` `FMaterialUniforms` UBO、`t1` `BaseColorTexture`、`s2` `MaterialSampler`）；实现基于 256 项 sRGB→Linear 查表与 2×2 盒滤波（含非 2 的幂尺寸）的完整 Mipmap 链生成与打包上传，视图覆盖全部 `MipLevels`；将材质采样器升级为 Trilinear Linear + 受设备上限钳制的 Anisotropic 过滤（上限 8x）。使用 `LE::Math` 封装数学计算，并在 `RenderAssetProviderTests` 中验证 1×1、2 的幂、非 2 的幂 Mipmap 尺寸与线性能量平均、纹理缓存共享、上传失败清理和材质释放顺序。
- [x] 4.2 更新 `DemoShaders`、`DemoApplication` 与 `EditorShaderPreview.cpp` 适配 `PostProcessVS/PS`、`BasePassVS/PS` 与 `Engine/Shaders/Passes/BasePassPS.lsf` 预览入口；更新 `Docs/Renderer.md`、`Docs/EditorShaderPreview.md` 与 `Docs/ProjectOverview.md` 中关于 `Engine/Shaders/`、`PostProcess` 和 HDR 管线的描述。构建并运行全部 C++ `BuilderTests` 与 `RFGTests` 验证通过。

## 5. Win64 端到端渲染与预览验收

- [x] 5.1 构建 Win64 Debug Editor 与 Game，启用 Khronos 验证层依次运行 `DemoContent`（纹理）、`DirectionalLightContent`（光照）、`SolidGeometryContent`（立体与阴影）与 `LanternContent` 样例：验证 Vulkan 验证错误为 0，确认 `SolidGeometry` 呈现平滑 PCF 软阴影边缘、高强度光源下经 ACESFit 平滑滚降且无双重 gamma、以及 Resize/最小化恢复不重复上传纹理；按新 ACESFit 数学参考值更新 `Docs/TextureSampling.md`、`Docs/DirectionalLight.md`、`Docs/SolidGeometry.md` 像素基准并核对截图。
- [x] 5.2 在 Win64 Editor 中加载 `Lantern` 验证 F7 修改 `Engine/Shaders/Shading/` 间接 include 后同进程热预览换色、触发编译报错与 binding 不兼容后正确回退、修复后恢复出图，并与 F5 场景重载、F6 资产刷新在同一会话联动通过；从无源码和工具路径的独立目录启动打包 Game 与 Editor 验证离线运行正常。
