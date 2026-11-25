# renderer-pbr-shading Specification

## Purpose

在默认 HDR 场景管线中为不透明网格提供基于金属度-粗糙度工作流的 Cook-Torrance GGX 物理着色、切线空间法线贴图、AO 调制与 HDR 自发光，并通过语义化色彩空间上传与缺省贴图回退消除着色器宏变体。

## Requirements

### Requirement: Evaluate metallic-roughness Cook-Torrance PBR shading

BasePass SHALL 对受光照的不透明表面应用金属度-粗糙度 Cook-Torrance BRDF（Trowbridge-Reitz GGX 法线分布、高度相关 Smith-GGX 可见度函数与 Schlick Fresnel），以 `Metallic` 在介质基础反射率 `0.04` 与线性 `BaseColor` 之间插值 `F0`，并以 `1 - Metallic` 缩放能量守恒漫反射项 `BaseColor / PI`，结果直接写入 HDR `SceneColor`。

#### Scenario: Distinguish dielectric and metallic specular response

- **WHEN** 同一方向光照射粗糙度较低的金属材质（`metallic = 1.0`）与同基色的介质材质（`metallic = 0.0`）
- **THEN** 金属表面呈现与基色一致的彩色镜面高光且漫反射趋近于零，介质表面呈现非彩色 Fresnel 高光与明显的漫反射基色

#### Scenario: Vary specular lobe width with roughness

- **WHEN** 在相同视角与方向光下分别渲染低粗糙度与高粗糙度表面，或采样 `MetallicRoughnessTexture`（G 通道粗糙度、B 通道金属度）
- **THEN** 低粗糙度表面产生集中明亮的镜面高光，高粗糙度表面呈现宽散柔和的高光，且平滑表面不出现除零或 NaN 噪点

### Requirement: Perturb surface normals with tangent-space normal maps

当网格提供单位顶点切线且材质绑定法线贴图时，BasePass SHALL 在像素阶段以 Gram-Schmidt 正交化 TBN 基底（保留切线 `w` 手性）解包切线空间法线并按 `NormalScale` 缩放，再用于光照计算。缺乏切线或未绑定法线贴图时 SHALL 安全回退至顶点几何法线。

#### Scenario: Perturb lighting with an authored tangent-space normal map

- **WHEN** 带 `TANGENT` 的网格使用含倾斜法线细节的线性法线贴图并受方向光照射
- **THEN** 表面明暗随法线贴图凹凸与 `NormalScale` 变化，切线镜像 UV 的手性 `w = -1` 产生正确副切线方向

#### Scenario: Fall back cleanly without tangents or normal map

- **WHEN** 网格仅含法线不含切线，或材质未指定法线贴图
- **THEN** BasePass 使用归一化后的世界几何法线完成 PBR 着色，不出现黑斑或非法法线

### Requirement: Upload PBR textures with semantic color spaces and fallbacks

Renderer SHALL 按材质通道语义选择纹理格式与 Mipmap 策略：`BaseColor` 与 `Emissive` 使用 `R8G8B8A8_SRGB` 与线性空间盒滤波 Mipmap；`MetallicRoughness` 与 `Occlusion` 使用 `R8G8B8A8_UNORM` 与线性盒滤波 Mipmap；`Normal` 使用 `R8G8B8A8_UNORM` 并在每层 Mipmap 滤波后重归一化法线向量。未绑定贴图的通道 SHALL 回退至内置 1×1 默认纹理。

#### Scenario: Preserve linear data channels without sRGB decode

- **WHEN** 材质引用线性的法线贴图与金属粗糙度贴图（含中灰值 `128`）
- **THEN** GPU 按 `R8G8B8A8_UNORM` 采样保持线性数值不变，法线贴图各 mip 层级保持近似单位长度，不发生错误 gamma 解码

#### Scenario: Share one image across linear PBR channels

- **WHEN** 同一张纹理 UUID 同时被材质的 `MetallicRoughness` 与 `Occlusion` 槽位引用
- **THEN** 同一内容会话仅上传一次线性 GPU 纹理并由两个槽位共享，BasePass 对该图像不产生重复的 RFG 资源冲突

#### Scenario: Bind fallback textures for omitted channels

- **WHEN** 材质仅指定部分贴图或为旧版 v1/v2 材质
- **THEN** 缺失槽位自动绑定内置 1×1 白图（sRGB/Linear）或平法线图 `(128,128,255,255)`，所有材质共用同一 Set 1 布局

### Requirement: Combine HDR emissive and AO-modulated ambient fill

BasePass SHALL 将线性 `EmissiveFactor * EmissiveTexture` 直接叠加到 HDR `SceneColor`，使强自发光可超过 `1.0` 并由 `PostProcess` 的 ACESFit 平滑映射。当场景存在启用的 `SkyLight` 时，BasePass SHALL 对有法线表面应用受 `Occlusion` 与 `OcclusionStrength` 调制的能量守恒 Split-Sum IBL（采样 Diffuse Irradiance Cubemap、按粗糙度 LOD 采样 Prefiltered Specular Cubemap 并查表 BRDF Integration LUT）；当场景不存在启用 `SkyLight` 但存在有效强度大于零的方向光时，BasePass SHALL 保留原有轻量半球环境填充回退。

#### Scenario: Emit HDR glow from emissive texture

- **WHEN** 材质配置非零 `EmissiveFactor` 与 `EmissiveTexture`（如灯笼发光玻璃），即使位于阴影或背光处
- **THEN** 自发光区域在 HDR `SceneColor` 中保持可见并经 ACESFit 平滑输出，不受阴影遮挡归零

#### Scenario: Modulate hemisphere ambient fill with occlusion

- **WHEN** 场景无启用 `SkyLight` 但启用方向光且表面背光或处于阴影内，材质带 `OcclusionTexture` 与 `OcclusionStrength`
- **THEN** 表面获得受 `1 + OcclusionStrength * (AO - 1)` 调制的微弱环境填充，而当方向光停用或强度为零时环境填充与直接光一同归零

#### Scenario: Reflect HDR sky environment on metallic and rough surfaces via Split-Sum IBL

- **WHEN** 场景启用 `SkyLight`（如 `CaptureAtmosphere`）且渲染高金属度低粗糙度材质与高粗糙度介质材质（包含背光或阴影区域）
- **THEN** 光滑金属表面呈现清晰的天空与地平线镜面反射并受 Fresnel 与粗糙度 Mip LOD 调制，粗糙介质表面获得平滑的 Irradiance 环境漫反射并受 AO 与 `SkyLight` 强度控制，无 NaN 或能量异常过曝
