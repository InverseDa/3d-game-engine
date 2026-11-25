# scene-persistence Specification

## Purpose

场景文件保存可编辑的场景数据和持久资源引用，使场景能够在进程重启后重建，并继续由现有渲染链路消费。保存和恢复的失败不破坏上一个可用结果。

## Requirements

### Requirement: Durable scene identity and authored data

场景 SHALL 使用可直接编辑的 UTF-8 JSON 保存实体持久 ID、可选局部 TRS 和父 ID，以及 Mesh 和 Camera 组件。Scene v1 保持原有字段，Scene v2 可额外保存 DirectionalLight 组件，Scene v3 可额外保存与 DirectionalLight 平级的 SkyAtmosphere 和 SkyLight 组件。Mesh SHALL 通过持久 Asset ID 引用网格与材质。场景文件 MUST NOT 保存运行时句柄、World 域、GPU 对象、派生矩阵或玩法执行状态。

#### Scenario: Round trip a multi-entity scene across processes

- **WHEN** 保存包含空实体、仅有 Transform 的父节点、两个共享网格和材质的子实体及一个有效主相机的场景，再启动新进程加载
- **THEN** 恢复全部实体 ID、父子关系、等价局部 TRS、相机参数、组件字段及资产引用，两个子实体共享本次会话的资源句柄

### Requirement: Recoverable scene restore

加载 SHALL 验证场景版本、实体身份、层级、组件数据及资源引用，并在候选 World 完成后才发布。失败 SHALL 提供原因并保留当前 World、已发布资源和可用的渲染状态。

#### Scenario: Reject invalid scene content

- **WHEN** 场景有不支持的版本或组件、重复 ID、悬空父引用、环、非法 TRS 或相机数据、缺失或类型不符的资源
- **THEN** 返回带文件及相关实体或资源的错误，当前场景仍能继续更新和渲染

#### Scenario: Recover after a partial candidate load

- **WHEN** 候选场景已加载第一个资源但随后读取、分配、构造或恢复失败
- **THEN** 释放候选场景及其资源，已发布场景和资源保持可用，重试可从有效文件恢复

### Requirement: Deterministic and atomic scene save

保存 SHALL 从已提交状态生成完整场景文档，采用稳定实体顺序和明确的版本。相同文档 SHALL 得到相同字节。编码、写入或文件替换失败时 SHALL 保留之前已保存的文件。场景相机的漫游只作用于当前会话。漫游 MUST NOT 改写源文件或进入显式场景保存的结果。

#### Scenario: Save a supported edit

- **WHEN** 对已提交场景中的一个实体修改局部 Transform 并保存
- **THEN** 重新加载得到更新后的 Transform 和原有实体 ID、层级及资源引用

#### Scenario: Edit a scene without starting the renderer

- **WHEN** 直接编辑文本场景中的 Transform 并运行无窗口校验
- **THEN** 工具校验文档与资源引用，失败时定位到字段或实体，成功时原文档保持可继续编辑

#### Scenario: Edit the authored camera from JSON

- **WHEN** AI 或脚本按稳定实体 UUID 直接修改 Scene v1 副本中的主相机 `transform` 及 `camera.verticalFieldOfViewRadians`，以相同的已导入资产挂载运行 `SceneTool check`，再启动 Win64 Game 加载副本
- **THEN** 合法修改通过无窗口校验，校验期间文件字节不变，Game 首帧使用新姿态和视场角；若将视场角设为 0 或将旋转四元数设为零，工具以非零状态退出并定位文件中的相机字段或实体

#### Scenario: Preserve the authored pose after navigation

- **WHEN** 按场景原有的显式保存流程保存同一作者状态，一次未经漫游，一次经过键鼠漫游
- **THEN** 两份存档字节相同，源场景未被改写；重新启动加载源场景或存档均从作者机位起步

#### Scenario: Preserve the previous file after save failure

- **WHEN** 目标已有有效文件，而本次保存遇到未提交状态、未受支持的实体数据或写入或替换失败
- **THEN** 返回错误，目标仍能读取为上一次有效版本

### Requirement: Render the scene loaded from disk

Win64 Debug Game Demo SHALL 从磁盘加载 M1 样例，并用现有 WorldRenderer 和 BasePass 到 Composite 链路渲染。窗口尺寸变化 SHALL 保持多实体的材质和网格引用有效。

#### Scenario: Display and resize an imported scene

- **WHEN** 启动 Demo，加载含两个可见子网格和主相机的样例，并调整窗口尺寸、最小化后恢复再正常退出
- **THEN** 两个网格在可渲染帧中使用从磁盘加载的资源，窗口恢复后仍可见，Vulkan 验证启用且日志没有 validation error

### Requirement: Validate textured scene references without graphics

场景检查和恢复 SHALL 沿 Mesh、Material 引用检查 Base Color 纹理的 ID、类型和有效数据。纹理材质引用的网格 SHALL 有完整 UV。JSON v1 继续保存原有 Mesh/Material Asset ID。无窗口检查 SHALL 不创建 GPU 对象，失败时 SHALL 标出实体、资源及原因。

#### Scenario: Reload an existing scene with updated material

- **WHEN** 在相同 UUID 下给网格加入 UV、给材质添加有效纹理引用，再校验并加载之前的场景文件
- **THEN** 原场景 JSON 可直接使用，运行时得到新的纹理材质

#### Scenario: Reject a broken material dependency

- **WHEN** 纹理缺失、类型或数据错误，或者纹理材质用于无 UV 网格
- **THEN** 无窗口校验失败并定位问题，运行时拒绝发布候选场景，已有场景保持可用

### Requirement: Author and validate a directional light in JSON

Scene v2 SHALL 支持实体的可选 `directionalLight` 对象。存在时 SHALL 包含有限非零的世界空间传播方向 `direction`、每通道在 [0,1] 的线性 RGB `color`、[0,16] 内的有限标量 `intensity` 和布尔值 `active`。场景 MUST NOT 有第二盏启用灯，Scene v1 MUST NOT 接受该组件。

#### Scenario: Validate a script-authored light without graphics

- **WHEN** AI 或脚本按实体 UUID 在 Scene v2 副本中编辑方向、颜色、强度或启用状态，再运行 `SceneTool check`
- **THEN** 合法编辑通过且文件字节不变；无效向量、颜色、强度、字段或第二盏启用灯使工具以非零状态退出，诊断指出文件、字段和相关实体

#### Scenario: Validate corrupt normals as a mesh dependency

- **WHEN** SceneTool 或运行时加载场景引用的 mesh v3，且其中的法线数据损坏
- **THEN** 校验失败并报告实体和网格 Asset ID；若是运行时替换，当前可用场景与漫游机位保持可用

### Requirement: Save and restore authored light fields

保存 SHALL 保留方向光的原始方向、颜色、强度、启用状态及实体身份。带方向光组件的文档 SHALL 写为 Scene v2。完全没有方向光组件的场景 SHALL 写为原有的 Scene v1 规范形式。

#### Scenario: Round trip an active and an inactive light

- **WHEN** 保存含一盏启用灯和一盏停用灯的场景，重新加载并保存同一作者状态
- **THEN** 两个实体和字段值均恢复，单位方向只在渲染提取阶段派生，重复保存产生相同字节

#### Scenario: Reject a second active light during scene replacement

- **WHEN** Game 已发布有效场景和会话相机，候选场景启用了两盏灯
- **THEN** 候选加载以带定位信息的错误失败，原场景、漫游机位和渲染可继续使用

#### Scenario: Save an unchanged legacy scene

- **WHEN** 读取无光源的旧 Scene v1 并保存相同的作者状态
- **THEN** 输出使用原有 Scene v1 规范形式，实体及资产引用不变

### Requirement: Repeatably reload the active scene in Win64 Demo

The Win64 Demo SHALL accept a fresh F5 press to reload the currently published scene file, validate the candidate before publication, and continue accepting later requests in the same process after success or failure.

#### Scenario: Apply sequential authored edits
- **WHEN** the developer edits a camera or light by UUID and presses F5 after each valid edit
- **THEN** the game presents each accepted edit in order and starts navigation from the accepted author camera

#### Scenario: Reject a candidate and recover
- **WHEN** the active file contains an invalid candidate at reload and the developer later corrects it and requests reload again
- **THEN** the invalid candidate preserves the published scene and its session navigation state, and the corrected candidate can be approved and presented in the same process

### Requirement: Return machine-readable scene diagnostics

SceneTool SHALL support `check --json SCENE.json MOUNT ABSOLUTE_ASSET_ROOT` and output a single UTF-8 JSON report with success status, stable diagnostic code and available context. The check SHALL preserve the scene file.

#### Scenario: Diagnose an authored edit
- **WHEN** a script asks for JSON output on a valid scene or a scene with an invalid authored field
- **THEN** it receives one parseable report and the matching exit status, with file, field and known entity identity for an authored field error

#### Scenario: Reject a degenerate lighted mesh headlessly
- **WHEN** a scene has an active directional light and a mesh with authored normals whose composed world transform fails the normal-transform rule
- **THEN** the headless check rejects it with the corresponding diagnostic and mesh and entity IDs, using the same condition as Game preflight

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
