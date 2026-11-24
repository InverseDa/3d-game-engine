# Asset Import Delta

## ADDED Requirements

### Requirement: Encode and decode PBR material and tangent mesh payloads

资产编解码器 SHALL 支持 Mesh v4（可选 `UV` 与每顶点四分量单位切线 `Tangents`，其中 `w` 仅允许 `+1` 或 `-1`）与 Material v3（`BaseColor`、`MetallicFactor`、`RoughnessFactor`、`NormalScale`、`OcclusionStrength`、`EmissiveFactor` 及最多 5 个可选纹理 UUID），同时保持既有 Mesh v1/v2/v3 与 Material v1/v2 编码与解码逐字节兼容。

#### Scenario: Round-trip Mesh v4 and Material v3 payloads

- **WHEN** 编码含单位法线、UV、有效手性切线的 Mesh v4 以及含全部 PBR 因子与 5 个纹理 UUID 的 Material v3，再解码回内存
- **THEN** 所有字段与边界值精确还原；旧版 v1/v2/v3 网格和 v1/v2 材质仍以原版本解码，缺省 PBR 标量取安全默认值（`Metallic = 0`、`Roughness = 1`、`NormalScale = 1`、`OcclusionStrength = 1`、`Emissive = 0`）

#### Scenario: Reject malformed tangent or PBR material fields

- **WHEN** 网格切线含非有限值、非单位长度向量或非 `±1` 的 `w` 手性，或材质 `MetallicFactor`/`RoughnessFactor`/`OcclusionStrength` 越界 `[0, 1]`、或 `NormalScale`/`EmissiveFactor` 非有限或为负
- **THEN** 编码与解码均返回无效载荷错误并保留输出原值

## MODIFIED Requirements

### Requirement: Cook static glTF assets into existing runtime formats

导入工具 SHALL 离线转换一个选定 glTF 2.0 scene 的静态节点、索引三角网格和不透明金属度-粗糙度 PBR 材质。输入为 `.gltf`、根内外置 BIN 和外置 PNG（Base Color、MetallicRoughness、Normal、Occlusion、Emissive），输出为 `.leasset`（含 Mesh v3/v4、Material v1/v2/v3 与 Texture v1）和可校验的初始 Scene JSON。位置和法线必需，带贴图材质使用 `TEXCOORD_0`。导入 SHALL 保留受支持的节点层级、局部 TRS、UV、切线（提供 `TANGENT` 时保留并正交化，带法线贴图但缺 `TANGENT` 时离线基于 UV 生成）和全部 PBR 材质关联。

#### Scenario: Import a textured scene hierarchy

- **WHEN** 选定的场景包含带旋转的父节点、带平移的子节点和使用同一 Base Color PNG 的不透明网格
- **THEN** 对应实体保留层级和等价变换，网格位置、绕序、法线和 UV 正确，材质解析到同一个纹理资产 ID，生成的场景及引用通过无窗口校验

#### Scenario: Preserve several primitives and instances

- **WHEN** 一个两 primitive、两材质的网格被两个节点引用
- **THEN** 每个节点下的两次绘制各保留自己的材质和可编辑实体 ID，两个节点复用相应的网格资产 ID

#### Scenario: Import full PBR channels and tangents from glTF

- **WHEN** 受支持的 glTF 模型包含 `TANGENT` 属性及 `pbrMetallicRoughness`、`normalTexture`、`occlusionTexture`、`emissiveTexture` 与对应因子
- **THEN** 导入工具输出携带单位切线的 Mesh v4、携带全部因子和纹理 UUID 的 Material v3 及各去重纹理资产，缺失的 PBR 通道按 glTF 2.0 默认因子补齐

#### Scenario: Report material approximation and reject unsupported semantics

- **WHEN** 受支持的模型声明双面材质（`doubleSided`），或候选依赖必需扩展、压缩数据、动画、透明材质或域外 URI
- **THEN** 前者导入全部受支持 PBR 通道并报告采用现有单面不透明着色近似，后者以非零状态退出并指出相关文件、元素或路径

### Requirement: Preview imported assets with authored scene edits on Win64

Win64 验收 SHALL 从包含完整 PBR 贴图与切线的真实 glTF 模型（如 `Lantern`）已发布批次运行 Game 与 Editor，呈现几何、PBR 金属粗糙度高光、法线细节、自发光和方向光阴影。使用独立的作者 Scene JSON，AI SHALL 能按持久 UUID 改动模型节点，通过 `SceneTool check --json`，并在同一进程按 F5 看到修改后的画面。

#### Scenario: Edit an imported node and recover from an invalid edit

- **WHEN** AI 修改作者场景中一个导入节点的局部变换，然后试写一个无效的父实体引用，再修复并重试
- **THEN** 合法修改通过无窗口检查并在 F5 后呈现；非法修改带实体定位被拒绝，旧画面和漫游机位继续可用，修复后 F5 成功，检查和预览均未回写场景

#### Scenario: Load a newly imported batch with an existing authored scene

- **WHEN** 新批次复用了原资产身份并修改了纹理 PNG，使用原作者场景重新启动 Game 或在 Editor 按 F6 刷新
- **THEN** 画面使用新纹理与完整 PBR 材质，场景中的作者变换和引用仍然有效，另一个已启动并挂载旧批次的进程可继续使用旧纹理
