# Renderer PBR Shading Specification Delta

## MODIFIED Requirements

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
