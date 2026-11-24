# Renderer Directional Lighting Delta

## MODIFIED Requirements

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
