# Spec Delta

## ADDED Requirements

### Requirement: Author components on the selected entity

Editor SHALL 允许在 Inspector 给选中实体添加或移除相机、方向光、天空大气、天光及网格组件。操作保留实体 UUID、其他组件、层级和选择。结构编辑参与场景保存、撤销及重做。

#### Scenario: Add and remove components
- **WHEN** 在空实体上添加组件，编辑属性并移除组件
- **THEN** 属性面板和视口同步更新，逐次撤销可还原移除前的值，重做和保存后重载反映同样的结构

#### Scenario: Protect the current view
- **WHEN** 添加第二台相机或已有活动实例的方向光、天空大气或天光
- **THEN** 新组件默认不启用，缺少变换的相机或网格实体自动补充变换，撤销时只回收本次补充的变换

#### Scenario: Reject unsafe changes
- **WHEN** 重复添加、移除不存在的组件、移除最后活动相机或操作将破坏渲染
- **THEN** 拒绝该操作，现有组件、选择及历史保持可用，界面提示受限条件或失败原因

### Requirement: Assign mesh and material from the mounted catalog

Editor SHALL 支持按类型选择当前挂载的网格和材质，在同一次可撤销的操作中添加或更换绑定，并在场景中保存资产引用。

#### Scenario: Build a visible model
- **WHEN** 为新建场景的实体选择合法的网格和材质并应用
- **THEN** 编辑器按需加载资产，首次添加网格时聚焦选中的模型，保持场景相机不变。保存重载保留引用，替换或移除后撤销恢复原绑定

#### Scenario: Reject invalid bindings
- **WHEN** 放弃选择、选项不全、资产不存在、类型错误、加载失败或绑定不兼容
- **THEN** 不留下半成品组件，不替换既有绑定，不产生额外撤销步骤
