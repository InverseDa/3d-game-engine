# Spec Delta

## ADDED Requirements

### Requirement: Persist sparse mesh overrides

Scene SHALL 在网格存在覆盖时写出 v5 和非空 materialOverrides，仅保存被覆盖的参数及原有资产引用，其他场景保持 v1 至 v4 最小版本。

#### Scenario: Save and reopen
- **WHEN** 保存后重新加载带有实例覆盖的场景
- **THEN** 保留覆盖与未覆盖字段的继承关系，重复保存字节稳定

#### Scenario: Invalid override
- **WHEN** 旧版本出现覆盖或对象为空、有未知或重复键、非法数值或类型
- **THEN** 拒绝整个文档且不替换现有内容
