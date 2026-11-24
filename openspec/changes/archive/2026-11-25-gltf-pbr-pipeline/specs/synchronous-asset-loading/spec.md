# Synchronous Asset Loading Delta

## MODIFIED Requirements

### Requirement: Resolve a material color texture before publication

同步加载器 SHALL 在发布材质前按 UUID 解析、去重并验证材质引用的全部 CPU 纹理依赖（`BaseColor`、`MetallicRoughness`、`Normal`、`Occlusion`、`Emissive`），再把已验证的纹理视图集合交给材质构造方。独立 CPU 纹理加载 SHALL 继续可在没有 GPU 的情况下使用。任一依赖失败 SHALL 诊断材质与失败纹理身份、回滚本次新注册的临时依赖，并保留既有已发布句柄及输出值。

#### Scenario: Resolve a shared CPU dependency

- **WHEN** 两个材质、同一材质的多个 PBR 通道（如 `MetallicRoughness` 与 `Occlusion`），或一次独立 CPU 请求在同一会话中使用同一个纹理 ID
- **THEN** 成功请求复用已验证的 CPU 条目，材质构造方不需要重入公共加载接口

#### Scenario: A texture dependency is invalid

- **WHEN** 材质引用的任一纹理（含 BaseColor 或任一 PBR 通道纹理）不存在、类型不符、数据损坏或构造失败
- **THEN** 材质不可解析，本次已加载但未提交的临时依赖被清理，诊断指出材质 ID 与失败纹理 ID，先前发布的资源仍有效；修复后可重试
