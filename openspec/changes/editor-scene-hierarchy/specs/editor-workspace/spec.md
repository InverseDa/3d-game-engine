# Spec Delta

## ADDED Requirements

### Requirement: Edit scene hierarchy and names

Editor SHALL 支持命名、清空名称和设置或解除父子关系。在层级树显示名称，未命名时回退到组件名或 UUID。各项操作支持撤销、重做和场景保存。

#### Scenario: Reparent a selection
- **WHEN** 在层级树拖动或在 Inspector 指定父级或根级
- **THEN** 默认保持世界变换，也可选择保持局部变换。缺失的变换按需补齐，撤销后还原

#### Scenario: Reject invalid hierarchy changes
- **WHEN** 目标不存在、形成环、无法保持指定变换或会使场景不可渲染
- **THEN** 拒绝操作并提示原因，原层级、选择和历史保持可用

#### Scenario: Rename an entity
- **WHEN** 修改名称，删除并撤销删除，随后保存和重载
- **THEN** 名称跟随原实体 UUID，组件调试名独立保留

### Requirement: Duplicate the selected subtree

Editor SHALL 一次复制选中实体及全部后代，复用资产并为副本生成独立 UUID。复制不改变当前活动相机和光照。

#### Scenario: Duplicate and replay
- **WHEN** 复制一个包含子实体的层级
- **THEN** 选中新副本，复制根保留原父级和局部变换，子实体改指副本父级。相机和光照组件复制后停用。一次撤销移除整份副本，重做复用副本 ID
