# Proposal

## Why

第二阶段 2.5 要让 Inspector 的属性控件和编辑命令使用同一份描述。现有六组手写控件重复实现组件访问和拖动事务，新增字段容易漏掉校验、单位换算或撤销。

## What Changes

- 用现有反射注册表提供变换、方向光、天空大气、天光、相机和 PBR 参数的稳定身份与成员访问。
- 在 EditorCore 提供无 UI 依赖的属性描述、读取、修改和逐项复位。按属性区分连续编辑，复用已有领域校验、历史与保存逻辑。
- 用通用面板渲染六组字段，支持属性筛选、复位、错误反馈并标明材质参数的作用范围。

## Capabilities

### New Capabilities

无。

### Modified Capabilities

- `editor-workspace` 增加基于反射的属性编辑与查找。

## Impact

涉及 EditorCore、EditorView、BuilderTests、编辑器和反射文档。本变更保留原有场景格式和 Game 依赖。后续材质持久化见 `editor-asset-placement-and-material-instances`。
