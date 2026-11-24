# Proposal

## Why

当前 Shader 源码散放在 `Engine/Content/Shaders/`，逻辑与绑定堆叠在单文件并通过 `#define` 拼接变体，BasePass Push Constant 已顶满 128 字节上限，且渲染管线仍停留在 LDR `B8G8R8A8_SRGB` SceneColor、单 mip nearest 采样和单点硬阴影。在进入完整 glTF PBR 材质之前，需要先确立清晰易懂的 Shader 分层与绑定契约，并将 `Composite` 整理为支持 HDR 与 ACESFit Tone Mapping 的 `PostProcess` 管线。

## What Changes

- **BREAKING**：将引擎 Shader 源码从 `Engine/Content/Shaders/` 独立迁出至顶层 `Engine/Shaders/`，按 `Common/`、`Contracts/`、`Shading/`、`Passes/` 分层组织；移除 `BasePassShadowVS/PS` 宏包装入口，统一为 `Passes/BasePassVS.lsf`、`Passes/BasePassPS.lsf`、`Passes/ShadowDepthVS.lsf`、`Passes/PostProcessVS.lsf`、`Passes/PostProcessPS.lsf`。
- **BREAKING**：重塑 BasePass 绑定契约为按更新频率分层的 `Set 0`（Per-View/Frame：相机 ViewProjection、相机世界位置、方向光与阴影数据）与 `Set 1`（Per-Material：材质常量与贴图/采样器），Push Constant 精简为逐物体变换（`LocalToWorld` 与法线变换行，≤ 128B），并在 C++ 侧提供统一契约头文件与布局静态校验。
- **BREAKING**：将 `Composite` 通道与相关类型/Shader 命名统一更名为 `PostProcess`；`SceneColor` 切换为 `R16G16B16A16_FLOAT` 线性 HDR 渲染目标，`PostProcess` 执行 ACESFit Tone Mapping 后输出至 sRGB BackBuffer。
- 纹理上传与采样升级：RHI 与 `RenderAssetProvider` 支持为 RGBA8 sRGB 颜色纹理生成线性空间盒滤波 Mipmap 链并上传全 mip 层级，BasePass 采样升级为 Trilinear 线性过滤与各向异性过滤。
- 方向光阴影升级：BasePass 阴影采样升级为 PCF 软阴影滤波，保留跨帧槽隔离与相机外投影体支持。
- 同步更新 Win64 Editor F7 Shader 预览路径至 `Engine/Shaders/Passes/BasePassPS.lsf`，保持递归 include 追踪与接口校验。

### Out of Scope

- glTF PBR 完整材质链（Tangent 切线、Normal / MetallicRoughness / Occlusion / Emissive 贴图与 GGX BRDF）留给下一步 Step 1B。
- AgX Tone Mapping、Bloom、SSAO、TAA 等额外后处理效果。
- 通用材质模板/Shader 变体系统、多阶段（VS/PostProcess）F7 预览及自动文件监听。

## Capabilities

### New Capabilities

- `renderer-hdr-postprocess`: HDR 线性 `SceneColor` 离屏缓冲与 `PostProcess` 后处理通道（ACESFit Tone Mapping 及向 BackBuffer 的 sRGB 输出）。

### Modified Capabilities

- `shader-artifacts`: Shader 源码根目录独立至 `Engine/Shaders/`，采用分层结构与 `BasePass` / `PostProcess` / `ShadowDepth` 编译暂存清单。
- `editor-shader-preview`: Win64 Editor F7 预览入口切换至 `Engine/Shaders/Passes/BasePassPS.lsf`，覆盖新分层目录的递归 include。
- `renderer-texture-sampling`: 颜色纹理支持完整 Mipmap 链生成与上传，以及线性/各向异性过滤采样，并经 HDR + ACESFit 管线呈现。
- `renderer-directional-lighting`: 方向光阴影采用 PCF 软阴影滤波，线性光照结果写入 HDR `SceneColor` 并通过 PostProcess 映射输出。

## Impact

- 影响 `Engine/Shaders/`（新建并迁出 `Engine/Content/Shaders/`）、`Engine/Builder/`（Shader 编译、Staging 与 Preview 工具链）、`RHI`（多 mip 纹理上传与屏障）、`Renderer`（契约头文件、`BasePass`、`DirectionalShadow`、`PostProcess`、`SceneRenderer`、`RenderAssetProvider`）、`DemoApplication`、测试夹具与相关文档。
