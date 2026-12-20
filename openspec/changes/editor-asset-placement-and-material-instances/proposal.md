# Proposal

## Why

资产目录只能查看，网格需要手动建实体再绑定，材质编辑会影响所有引用者且无法保存。补齐第二阶段的场景搭建与独立调色流程。

## What Changes

- 拖动目录中的网格到视口创建实体，支持选择放置材质，拖材质到模型换材质。提供按钮操作和失败提示。
- 网格实体按字段覆盖基础材质的六项 PBR 参数。复用纹理，属性复位恢复继承，支持复制、撤销重做和保存点。
- 含覆盖的场景写为 v5，旧场景保留最小兼容版本。Game、Editor 和 SceneTool 共用语义。

## Capabilities

### New Capabilities

无。

### Modified Capabilities

- `editor-workspace` 资产放置、换材质与实体级参数编辑。
- `scene-persistence` 增加可选网格材质覆盖和版本检查。
- `renderer-pbr-shading` 同一基础材质可在同帧按实体提交不同参数。

## Impact

涉及 Asset 的共享值类型，World、Scene、WorldRenderer、Renderer、编辑器、测试与文档。保留原始资产、着色器接口与贴图缓存。更新未归档的反射面板规格中已被替代的共享预览说明。
