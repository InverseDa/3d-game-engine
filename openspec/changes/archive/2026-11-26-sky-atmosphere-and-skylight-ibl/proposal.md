# Proposal: SkyAtmosphere & SkyLight Split-Sum IBL

## Why

当前 Limitless Engine 的 PBR 管线仅包含单盏 `DirectionalLight` 与简单的半球常量环境光近似（`BasePass` 背景为纯黑），导致金属材质缺乏真实环境镜面反射、暗部缺少物理天光漫反射、场景缺少天空背景。将 **大气（`SkyAtmosphere`）** 与 **天光（`SkyLight` / Split-Sum IBL）** 作为与 `DirectionalLight` 平级的一等场景实体组件引入，既能显著提升 PBR 渲染真实感与观感，又能保持与 Unreal Engine 一致的场景资产组织方式，并且对不含大气/天光组件的既有回归场景零侵入。

## What Changes

- **World / Scene / SceneTool 平级实体组件**：
  - 在 `World` 新增与 `FWorldDirectionalLightComponent` 平级的 `FWorldSkyAtmosphereComponent`（物理大气散射与太阳盘参数）与 `FWorldSkyLightComponent`（Split-Sum IBL 天光源模式、着色与强度）。
  - 在 `Scene` 扩展至向后兼容的 **Scene v3** 文档格式（支持实体可选 `skyAtmosphere` 与 `skyLight` 对象；无大气/天光的场景继续按原 v1/v2 规范写出；约束每场景至多 1 个启用 `SkyAtmosphere` 与 1 个启用 `SkyLight`），同步接入 `SceneTool check`。
  - 在 `WorldRenderer` / `FRenderScene` 中提取 `FRenderSkyAtmosphereProxy` 与 `FRenderSkyLightProxy` 传入渲染管线。
- **RHI Cubemap 扩展与 GPU 离屏 Split-Sum IBL 烘焙**：
  - 在 `RHI`（`RHIDescription.h`、`VulkanTexture.cpp`）向后兼容地支持 Cubemap 纹理与视图（`bIsCubeMap`、`VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT`、`VK_IMAGE_VIEW_TYPE_CUBE`），以及按指定 Face / Mip 渲染写入。
  - 在 `Renderer` 新增基于现有图形管线的 GPU 离屏烘焙系统：启动时一次性烘焙 2D **BRDF Integration LUT**（`256×256 R16G16_FLOAT`）；当活动 `SkyLight` / `SkyAtmosphere` / 主方向光方向或参数变化时，按需将 HDR 天空环境烘焙为 **Environment Cubemap**（`128×128×6`）、**Diffuse Irradiance Cubemap**（`32×32×6`）与 **Prefiltered Specular Cubemap**（`128×128×6` 5 级粗糙度 Mip 链），无变更帧零重烘开销。
- **SkyPass 与 BasePass Split-Sum IBL 着色**：
  - 新增 `SkyPass`（位于 `BasePass` 之后、`PostProcessPass` 之前，利用 `SceneDepth` 的 `LessOrEqual` 深度测试在背景像素绘制物理 Rayleigh + Mie 大气与太阳盘，仅在存在活动 `SkyAtmosphere` 时编排执行）。
  - 扩展 `ViewBindings.lsi`（Set 0）与 `Lighting.lsi` / `BasePassPS.lsf`：当场景存在活动 `SkyLight` 时，使用能量守恒的 Split-Sum IBL（Diffuse Irradiance + Prefiltered Specular + BRDF LUT，受 AO 与 `SkyLight` 强度/色调调制）替代旧半球常量填充；当场景无活动 `SkyLight` 时保持原有回退逻辑，确保 `DemoContent` 等历史回归基准 100% 零变动。
- **样例升级与 Editor 一等支持**：
  - 为 `Lantern` PBR 样例添加默认 `SkyAtmosphere` 与 `SkyLight` 实体，使默认 Game 与 Editor 视图开箱具备真实天空与金属环境反射。
  - 在 `EditorCore` 与 `EditorView` 中将 `SkyAtmosphere` 与 `SkyLight` 作为与 `DirectionalLight` 平级的实体支持：Scene Outliner 显示 `[SkyAtmosphere]` / `[SkyLight]`、Viewport 标记球 Picking、Inspector 实时调参（含 Undo/Redo 与 `Ctrl+S` 持久化），调节方向光方向或天空/天光参数时天空盒与金属 IBL 反射实时联动更新。

## Capabilities

### New Capabilities

- `renderer-sky-and-ibl`: 后端无关的物理大气天空渲染（`SkyPass`）与 GPU 离屏 Split-Sum IBL（Environment / Irradiance / Prefiltered Specular Cubemap + BRDF LUT）按需烘焙及资源隔离能力。

### Modified Capabilities

- `scene-persistence`: 扩展 Scene v3 规范化文档与 `SceneTool` 无窗口校验，支持与 `directionalLight` 平级的 `skyAtmosphere` 和 `skyLight` 组件，同时完全保留 v1/v2 写出与兼容契约。
- `renderer-pbr-shading`: 在存在活动 `SkyLight` 时用能量守恒 Split-Sum IBL 替换固定半球环境填充，并在无活动 `SkyLight` 时保留既有回退行为。
- `renderer-scene-pipeline`: 在 HDR `BasePass` 与 `PostProcessPass` 之间支持可选的 `SkyPass`（`ShadowDepth → BasePass → [SkyPass] → PostProcessPass → [OverlayPass] → [CanvasPass]`），无活动大气时自动省略。
- `editor-workspace`: 在 Outliner、3D Picking、Inspector 与 Undo/Redo 命令栈中将 `SkyAtmosphere` 与 `SkyLight` 作为与 `DirectionalLight` 平级的实体支持实时编辑与保存。

## Impact

- **Runtime**：`RHI`、`Renderer`、`World`、`Scene`、`WorldRenderer`、`DemoApplication`（`Lantern` 样例场景定义）。
- **Shaders & Builder**：新增 `SkyPassVS/PS`、`SkyEnvBakePS`、`IBLIrradiancePS`、`IBLPrefilterPS`、`BRDFLUTPS` 等着色器与 `ViewBindings.lsi` / `Lighting.lsi` 更新，接入 `VulkanShaders.ts`。
- **Editor**：`EditorCore`（`EditorSession`、`EditorCommandHistory`、`EditorViewportInteraction`、`EditorContentGeneration`）与 `EditorView`（`EditorApplication`）。
- **Tools & Tests & Docs**：`SceneTool`、`BuilderTests`、`Docs/Renderer.md`、`Docs/Editor.md`。
