# Scene Persistence Specification Delta

## MODIFIED Requirements

### Requirement: Durable scene identity and authored data

场景 SHALL 使用可直接编辑的 UTF-8 JSON 保存实体持久 ID、可选局部 TRS 和父 ID，以及 Mesh 和 Camera 组件。Scene v1 保持原有字段，Scene v2 可额外保存 DirectionalLight 组件，Scene v3 可额外保存与 DirectionalLight 平级的 SkyAtmosphere 和 SkyLight 组件。Mesh SHALL 通过持久 Asset ID 引用网格与材质。场景文件 MUST NOT 保存运行时句柄、World 域、GPU 对象、派生矩阵或玩法执行状态。

#### Scenario: Round trip a multi-entity scene across processes

- **WHEN** 保存包含空实体、仅有 Transform 的父节点、两个共享网格和材质的子实体及一个有效主相机的场景，再启动新进程加载
- **THEN** 恢复全部实体 ID、父子关系、等价局部 TRS、相机参数、组件字段及资产引用，两个子实体共享本次会话的资源句柄

## ADDED Requirements

### Requirement: Author and validate SkyAtmosphere and SkyLight peer components in Scene v3

Scene v3 SHALL 支持与 `directionalLight` 平级的实体可选 `skyAtmosphere` 与 `skyLight` 对象，并在加载与 `SceneTool check` 阶段校验全部数值有限性、合法范围及唯一活动约束（场景 MUST NOT 同时存在两个启用的 `skyAtmosphere` 或两个启用的 `skyLight`）。Scene v1 与 v2 MUST NOT 接受 `skyAtmosphere` 或 `skyLight` 字段。

#### Scenario: Validate script-authored SkyAtmosphere and SkyLight without graphics

- **WHEN** 开发者或脚本在 Scene v3 副本中编辑 `skyAtmosphere`（散射系数、地景反照率、Mie 各向异性、大气高度、太阳盘强度、天空亮度系数、启用状态）或 `skyLight`（源模式、色调、强度、下半球亮度、启用状态）后运行 `SceneTool check --json`
- **THEN** 合法编辑通过校验且原文件字节不变；非法范围、未知源模式、重复启用组件或旧版本包含新字段时工具返回非零退出码并在诊断中定位文件、字段与实体 UUID

### Requirement: Save and restore SkyAtmosphere and SkyLight while preserving v1 and v2 output

保存 SHALL 保留 `skyAtmosphere` 与 `skyLight` 全部作者字段及实体身份，并按文档所用能力自动选择最小兼容版本：含 `skyAtmosphere` 或 `skyLight` 的文档写为 Scene v3，仅含 `directionalLight` 的文档写为 Scene v2，其余场景维持 Scene v1 规范形式。

#### Scenario: Round trip Scene v3 and preserve legacy v1/v2 serialization

- **WHEN** 分别保存一个含 `directionalLight` + `skyAtmosphere` + `skyLight` 的场景，以及一个仅含 `directionalLight` 的旧 Scene v2 场景
- **THEN** 前者写为 Scene v3 且重载后所有字段与实体 ID 完全恢复、重复保存字节一致；后者保持写出为 Scene v2 规范格式
