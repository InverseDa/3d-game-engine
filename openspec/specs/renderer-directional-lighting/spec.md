# renderer-directional-lighting Specification

## Purpose

让场景作者用一个世界空间方向光照亮具备顶点法线的不透明网格，并使同一份网格、材质与灯光输入在相机移动及场景重启后仍能得到可复现的着色结果。

## Requirements

### Requirement: Publish one directional light per render snapshot

场景快照 SHALL 包含零或一个启用的方向光。灯光 SHALL 携带单位世界空间朝光方向和线性 RGB 强度。填充失败或发现多盏启用灯时 SHALL 拒绝该快照。灯光数据 MUST NOT 依赖相机、光源实体的位置或父变换。

#### Scenario: Extract the same light across camera motion

- **WHEN** 从有一盏启用灯和若干停用灯的场景构建快照，再漫游相机或移动灯光实体
- **THEN** 两次快照携带同一个启用光源及等价的光照值，朝光方向与作者所填的光线传播方向相反

### Requirement: Shade authored normals in linear space

BasePass SHALL 在有启用灯且网格提供法线时，以变换并归一化后的顶点法线（并在存在切线与法线贴图时叠加切线空间法线扰动）计算能量守恒的金属度-粗糙度 Cook-Torrance GGX 直接光照与受 AO 调制的轻量半球环境填充，并叠加材质自发光写入 HDR `SceneColor`，不提前执行 LDR 截断，输出保持不透明。世界空间法线 SHALL 使用模型线性变换的逆转置。

#### Scenario: Facing, perpendicular, and opposite normals

- **WHEN** 同一场景中有朝光、侧对光和背光的法线，并在保持相机和材质不变时反转光线
- **THEN** 朝光和背光区域的亮暗互换，侧对光与背光表面无直接方向光贡献，带贴图和纯色材质在 Cook-Torrance PBR 与 ACESFit 映射后符合预期参考值

#### Scenario: Illuminate a tilted normal under nonuniform scale

- **WHEN** 带倾斜作者法线的网格应用非均匀缩放或有效镜像变换
- **THEN** 着色与逆转置法线及 Cook-Torrance PBR + ACESFit 参考结果一致，漫游相机时同一表面点按新视角更新镜面响应且漫反射方向保持一致

#### Scenario: Reject a draw that has no valid normal transform

- **WHEN** 有启用灯的候选场景包括带顶点法线、但法线变换不可逆或结果非有限的网格
- **THEN** Game 报出该实体和原因并拒绝发布候选场景，当前可用场景继续呈现

### Requirement: Preserve legacy draws and frame isolation

无启用灯或网格无顶点法线时，BasePass SHALL 输出未受光的基础颜色与自发光（保持旧版纯色与贴图绘制语义）。启用灯强度为零时，有法线网格的直接光照与环境填充 SHALL 为零（仅保留自发光）。连续帧的灯光数据 SHALL 归属于各自的提交帧。

#### Scenario: Mix lit and legacy meshes

- **WHEN** 同一帧绘制带法线网格和原 v1/v2 无法线网格，再停用方向光
- **THEN** 光照只影响启用期间的有法线绘制，无光照绘制保持原像素结果

#### Scenario: Render through frame and window transitions

- **WHEN** 在两个帧槽间呈现不同的灯光值，再调整窗口尺寸、最小化后恢复并退出
- **THEN** 每一帧只读取本帧的灯光值，resize 不触发纹理重传，Vulkan 验证开启且错误为零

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
