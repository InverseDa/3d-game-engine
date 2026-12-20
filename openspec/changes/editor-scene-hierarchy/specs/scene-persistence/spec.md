# Spec Delta

## ADDED Requirements

### Requirement: Preserve independent entity names

Scene v4 SHALL 支持可选的实体字段 `name`，独立于组件调试名。名称须为有效单行 UTF-8，长度为 1 至 1024 字节，未命名时省略字段。

#### Scenario: Reject unsupported or malformed names
- **WHEN** 旧版本出现 name 或名称为空、含控制字符、超长或编码非法
- **THEN** 拒绝文档，保留原有状态

## MODIFIED Requirements

### Requirement: Save and restore SkyAtmosphere and SkyLight while preserving v1 and v2 output

保存 SHALL 保留实体名称、UUID 及天空等组件属性并选择最小版本。存在材质覆盖时写为 Scene v5。没有材质覆盖时，存在名称则写为 Scene v4，无名称时，有天空大气或天光使用 v3，否则有方向光使用 v2，其余使用 v1。

#### Scenario: Round trip Scene v3 and preserve legacy v1/v2 serialization
- **WHEN** 保存无名称的天空、方向光或普通场景
- **THEN** 分别写为 v3、v2 或 v1，重复保存字节稳定

#### Scenario: Round trip a named scene
- **WHEN** 保存包含中文名称和天空组件的场景后重载
- **THEN** 名称、组件和身份保持一致，去掉最后一个名称后可再次写为 v3
