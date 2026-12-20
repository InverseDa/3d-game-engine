# Proposal

## Why

2.3 已支持组件编辑。组织含多个部件的物件仍需手改场景文件，空实体只能靠 UUID 区分，无法把已搭好的层级作为一组复用。

## What Changes

- 在编辑器中命名实体、复制选中子树、设置父级及移回根级，提供撤销和重做。
- 将独立名称随实体持久化到 Scene v4，未使用名称的场景保持最小旧版本。
- 为父子关系变更提供保留世界变换与保留局部变换的选项，保护场景和渲染状态。

## Capabilities

### New Capabilities

无。

### Modified Capabilities

- `editor-workspace` 支持直接组织和复用场景层级。
- `scene-persistence` 支持实体名称与最小兼容版本选择。

## Impact

涉及 Scene、EditorCore、EditorView、Platform、BuilderTests 和使用说明。Win32 窗口使用 Unicode 消息，编辑器按需加载系统中文字体。复用 World 变换关系和现有资产，不引入新的资产格式。
