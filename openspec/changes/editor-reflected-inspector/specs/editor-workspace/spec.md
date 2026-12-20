# Spec Delta

## ADDED Requirements

### Requirement: Inspect reflected properties through a common interface

Editor SHALL 通过稳定类型和属性身份枚举、读取和编辑所选实体上的变换、方向光、天空大气、天光、相机与可用 PBR 参数，提供显示名、控件类型、适用的范围与枚举选项。

#### Scenario: Filter the inspector
- **WHEN** 输入组名或属性名的一部分
- **THEN** 只展示匹配项，清除后恢复全部可用字段，筛选本身不修改场景或历史

#### Scenario: Inspect a mesh material
- **WHEN** 选中含可用材质的实体
- **THEN** 显示资产身份及当前网格的材质继承或覆盖状态，保留实时更新与整组复位

### Requirement: Apply validated property edits and resets

Editor SHALL 通过统一入口执行属性修改与单项复位，保留既有领域校验、撤销、重做与保存行为。

#### Scenario: Separate gestures and properties
- **WHEN** 连续拖动一个字段再调整同一组件的另一个字段
- **THEN** 两个字段各占一步撤销，保存重载保留已提交的场景组件值

#### Scenario: Reset a property
- **WHEN** 复位一个允许恢复的字段
- **THEN** 使用组件或材质资产的默认值，保留其他字段，可撤销，未改变数值时不增加历史

#### Scenario: Reject stale or invalid edits
- **WHEN** 实体或组件不存在、身份或类型不符、数值或枚举非法，或违反场景约束
- **THEN** 拒绝编辑，保留有效状态与已有历史，界面操作失败时给出反馈
