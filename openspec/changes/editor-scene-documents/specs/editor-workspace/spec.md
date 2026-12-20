# Spec Delta

## ADDED Requirements

### Requirement: Create and open scene documents

Win64 Editor SHALL 支持通过 File 菜单、Ctrl+N 和 Ctrl+O 新建或打开场景，显示当前文档和保存状态。打开文件沿用当前挂载的资产目录。

#### Scenario: Start a new document
- **WHEN** 新建场景成功
- **THEN** 视口呈现带活动相机、基础光照和天空的场景，文档为未命名且未保存，旧选择和历史已清除，首次保存前不能重载

#### Scenario: Open an author document
- **WHEN** 选中一个已有场景 JSON
- **THEN** 只有加载、资产解析与渲染预检全部成功后才替换场景并重置历史和保存点，失败或取消时保留原场景、选择、路径和历史

### Requirement: Save as a separate author document

Editor SHALL 支持 File 菜单和 Ctrl+Shift+S 另存为，写入前进行校验，覆盖已有文件须确认。样例或未命名文档的 Ctrl+S SHALL 进入另存为。对已打开的作者文档，Ctrl+S 继续原子写回当前文件。

#### Scenario: Change the save target
- **WHEN** 样例或已有文档成功另存为
- **THEN** 目标文件成为当前作者文档，星号消失，历史、选择与当前视角保留，后续保存和 F5 指向目标文件，F6 刷新资产代时沿用该作者路径

#### Scenario: Reject or cancel a save
- **WHEN** 取消文件选择或覆盖，或校验、写入、原子替换失败
- **THEN** 不移动保存点，不改变活动路径、历史或已有文件，失败时提供诊断

### Requirement: Protect unsaved documents during replacement and exit

Editor SHALL 在新建、打开、切换样例、F5 重载、F6 刷新或退出可能丢失未保存场景时，提供保存、放弃与取消选项，覆盖快捷键、面板、菜单和系统关闭入口。

#### Scenario: Save before continuing
- **WHEN** 用户选择保存
- **THEN** 仅在保存成功后执行原操作一次，失败或取消时继续编辑且不执行原操作

#### Scenario: Discard or cancel a pending request
- **WHEN** 确认窗口打开时收到其他请求，用户放弃或取消
- **THEN** 其他请求不会覆盖原请求，放弃只允许本次操作，替换失败仍可编辑原文档，取消后不切换也不退出，窗口仍响应输入
