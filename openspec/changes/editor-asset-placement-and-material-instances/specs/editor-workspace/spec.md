# Spec Delta

## ADDED Requirements

### Requirement: Place catalog assets in the viewport

Editor SHALL 支持从当前目录拖动网格到视口创建实体，拖动材质到模型换绑，并提供无需拖动的按钮。

#### Scenario: Place a mesh
- **WHEN** 用户将网格拖到视口
- **THEN** 以可见的放置材质创建并选中带变换的实体，一步撤销和重做保留原身份

#### Scenario: Reject an invalid asset or target
- **WHEN** 资产缺失、不兼容或材质未落到网格
- **THEN** 提示失败，原场景和历史保持可用

### Requirement: Author per-entity PBR parameters

Editor SHALL 独立编辑网格的基础色、金属度、粗糙度、法线强度、遮蔽强度和自发光。参数编辑和复位都参与撤销、重做和保存点。

#### Scenario: Copy and reset an instance
- **WHEN** 复制有覆盖的网格后修改或复位副本
- **THEN** 原件不变，单项复位只恢复该字段的继承，整组复位清空覆盖

#### Scenario: Rebind a material
- **WHEN** 换用另一基础材质并撤销
- **THEN** 换绑时使用新默认值，撤销后恢复旧绑定及覆盖
