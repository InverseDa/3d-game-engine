# Proposal

## Why

方向光输入可以越过 World 的合法范围，导致快照构建失败。删除父实体再撤销会丢失子级关系，恢复失败也可能提前移动历史游标。当前星号无法表示撤销是否回到保存点。需要先让已有编辑可靠，再扩展场景创作功能。

## What Changes

- 对齐 Inspector 和 World 的方向光约束，拒绝第二盏活动方向光。无效输入保留最近一次有效结果。
- 撤销删除时恢复完整局部层级和组件，失败时保留场景、选择与历史位置。
- 记录已保存的场景版本，正确处理撤销、重做、覆盖分支、历史淘汰及仅会话材质预览。
- 覆盖无窗口回归、Win64 编辑器和原有样例验证。

## Capabilities

### New Capabilities

无。

### Modified Capabilities

- `editor-workspace` 的实时校验、命令原子性和场景保存点语义。

## Impact

涉及 EditorCore、EditorView、World 的方向光约束、BuilderTests 与编辑器使用说明。沿用当前 Scene v1 至 v3 编解码、128 步历史和现有资产身份。新建及另存为、退出提示和持久材质实例属于后续阶段。
