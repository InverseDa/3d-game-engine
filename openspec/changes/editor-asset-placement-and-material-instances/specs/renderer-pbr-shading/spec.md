# Spec Delta

## ADDED Requirements

### Requirement: Render independent mesh material instances

Renderer SHALL 在编辑器和游戏中按网格应用 PBR 覆盖，共用基础材质的纹理，不改写其他实体或在途帧使用的参数。

#### Scenario: Render two meshes with one base material
- **WHEN** 同帧提交共享材质但参数不同的两个网格
- **THEN** 使用各自的有效参数绘制，参数变化不重复上传贴图
