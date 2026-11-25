# Renderer Sky and IBL Specification Delta

## Purpose

在 Renderer 与 RHI 中提供与 `DirectionalLight` 平级的物理大气天空渲染（`SkyAtmosphere` / `SkyPass`）与基于 Split-Sum 近似的 GPU 离屏 IBL 烘焙能力（`SkyLight` 的 Diffuse Irradiance Cubemap、Prefiltered Specular Mip Cubemap 与 BRDF Integration LUT），为 PBR 材质提供物理一致的环境漫反射与粗糙度相关镜面反射。

## ADDED Requirements

### Requirement: Support RHI Cubemap textures and face/mip render views

RHI SHALL 向后兼容地支持 Cubemap 纹理创建与采样视图（6 层等宽高纹理、支持完整 Mip 链及 `TextureCube` 着色器采样），同时支持为单个 Cubemap Face 与 Mip 级创建 2D 渲染目标视图以便 GPU 离屏烘焙。

#### Scenario: Create a multi-mip HDR Cubemap and per-face 2D render target views

- **WHEN** Renderer 请求创建 `R16G16B16A16_FLOAT`、`ArrayLayers = 6`、`bIsCubeMap = true` 且带多级 Mip 的纹理，并分别为整体采样创建 Cubemap 视图、为单面单级创建 2D 渲染目标视图
- **THEN** Vulkan RHI 正确设置 `VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT` 与 `VK_IMAGE_VIEW_TYPE_CUBE` / `VK_IMAGE_VIEW_TYPE_2D`，可无验证错误地完成离屏烘焙渲染与像素着色器采样

### Requirement: Render physical SkyAtmosphere background in HDR SceneColor

当场景存在启用的 `SkyAtmosphere` 组件时，Renderer SHALL 在 `SkyPass` 中结合当前视角与主方向光方向，基于物理 Rayleigh 与 Mie 散射及太阳盘辐射度渲染 HDR 天空背景至 `SceneColor`，并利用 `SceneDepth` 仅填充未被不透明几何体遮挡的远景像素。

#### Scenario: Render atmospheric gradient and sun disc behind opaque geometry

- **WHEN** 场景包含启用的 `SkyAtmosphere` 与 `DirectionalLight` 并渲染带不透明前景网格的帧
- **THEN** 前景网格像素保持 `BasePass` 着色结果不被天空覆盖，背景像素呈现由地平线到天顶平滑过渡的 HDR 大气散射与太阳方向高光，并随 `DirectionalLight` 方向变化实时更新

#### Scenario: Preserve solid clear color when SkyAtmosphere is absent or inactive

- **WHEN** 场景不包含 `SkyAtmosphere` 或该组件处于停用状态
- **THEN** 渲染管线跳过 `SkyPass`，背景保持原有的纯色清除行为

### Requirement: Bake Split-Sum IBL maps on GPU on demand for active SkyLight

当场景存在启用的 `SkyLight` 组件时，Renderer SHALL 在初始化阶段一次性 GPU 烘焙 2D `BRDF Integration LUT`（`R16G16_FLOAT`），并在活动 `SkyLight`、`SkyAtmosphere` 或关联方向光参数变更时按需 GPU 离屏烘焙 HDR Environment Cubemap、Diffuse Irradiance Cubemap 与多级粗糙度 Prefiltered Specular Cubemap；参数未变帧 MUST NOT 重复执行烘焙。

#### Scenario: Capture active SkyAtmosphere into Split-Sum IBL maps and cache across static frames

- **WHEN** 场景启用 `CaptureAtmosphere` 模式的 `SkyLight` 并连续渲染多帧，随后修改 `DirectionalLight` 方向或 `SkyAtmosphere` 参数
- **THEN** 首帧按需完成 Environment / Irradiance / Prefiltered Specular Cubemap 烘焙，后续静态帧直接复用缓存结果不重烘；参数变化后的下一帧自动重烘并更新画面反射，全程零 Vulkan 验证错误

#### Scenario: Support specified-color SkyLight without SkyAtmosphere

- **WHEN** 场景启用 `SpecifiedColor` 模式的 `SkyLight` 且未启用 `SkyAtmosphere`
- **THEN** 烘焙管线基于 `SkyLight` 的着色与下半球亮度生成对应的 HDR Cubemap 与 Split-Sum 贴图，为金属与粗糙表面提供一致的环境光照明
