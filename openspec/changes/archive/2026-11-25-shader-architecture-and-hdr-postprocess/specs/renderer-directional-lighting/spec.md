# Renderer Directional Lighting Delta

## MODIFIED Requirements

### Requirement: Shade authored normals in linear space

BasePass SHALL 在有启用灯且网格提供法线时，以变换并归一化后的顶点法线插值计算线性 Lambert 漫反射。世界空间法线 SHALL 使用模型线性变换的逆转置。光照 SHALL 在线性空间乘到 Base Color 结果并直接写入 HDR `SceneColor`，不提前执行 LDR 截断，输出保持不透明。

#### Scenario: Facing, perpendicular, and opposite normals

- **WHEN** 同一场景中有朝光、侧对光和背光的法线，并在保持相机和材质不变时反转光线
- **THEN** 朝光和背光区域的亮暗互换，垂直区域保持零直接漫反射，带贴图和纯色材质在 HDR 与 ACESFit 映射后符合预期参考值

#### Scenario: Illuminate a tilted normal under nonuniform scale

- **WHEN** 带倾斜作者法线的网格应用非均匀缩放或有效镜像变换
- **THEN** 着色与逆转置及 ACESFit 参考结果一致，漫游相机时同一表面点的照明保持一致

#### Scenario: Reject a draw that has no valid normal transform

- **WHEN** 有启用灯的候选场景包括带顶点法线、但法线变换不可逆或结果非有限的网格
- **THEN** Game 报出该实体和原因并拒绝发布候选场景，当前可用场景继续呈现

### Requirement: Cast one directional shadow map

A scene rendered with shadows enabled SHALL shadow the direct directional illumination on opaque receivers using geometry in the light's view, including geometry outside the main camera frustum, and SHALL filter shadow visibility with PCF soft shadow sampling.

#### Scenario: Cast from outside the camera frustum
- **WHEN** the off-camera pillar blocks light to a visible point on the ground in the solid sample
- **THEN** the point is shadowed while an unoccluded reference continues to receive direct light

#### Scenario: Produce smooth shadow edges with PCF filtering
- **WHEN** an opaque caster casts a directional shadow onto a lit receiver surface
- **THEN** the interior umbra remains shadowed, the unoccluded region remains fully lit, and the shadow boundary exhibits smooth partial visibility instead of single-texel stair-stepping

#### Scenario: Move a caster and navigate around the scene
- **WHEN** the pillar moves in the scene or the user changes the view
- **THEN** the shadow follows the caster geometry, and changing only the camera keeps it at the same world-space position

#### Scenario: Read submitted shadow maps safely
- **WHEN** the renderer alternates frame slots, resizes, or restores the window after minimization
- **THEN** the BasePass reads the corresponding frame's shadow map after the depth pass with valid frame-slot isolation and zero Vulkan validation errors
