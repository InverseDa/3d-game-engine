# Spec Delta

## ADDED Requirements

### Requirement: Play a separate runtime copy of the current scene

Editor SHALL 从当前内存场景创建独立运行世界，保留 UUID、组件、父子关系和材质覆盖，复用已加载的资产。编辑世界不执行游戏更新。每次 Play 使用独立的模拟时钟与游戏调度。

#### Scenario: Start with unsaved changes
- **WHEN** 在未保存或已修改的场景进入 Play
- **THEN** 使用当前内存内容和场景主相机运行，游戏更新仅修改运行副本，不写盘或重复上传纹理

#### Scenario: Reject an unusable scene
- **WHEN** 场景复制、系统调度或可渲染性检查失败
- **THEN** 留在编辑模式并给出诊断，保留作者数据和历史

### Requirement: Protect authoring during play and restore it on stop

Editor SHALL 提供可见的 Play 和 Stop 操作与快捷键，播放时显示运行状态并隐藏编辑辅助图形，阻止编辑、撤销重做、保存和替换文档。退出运行后恢复原作者世界、选中实体、编辑相机、历史及保存状态。

#### Scenario: Navigate and stop
- **WHEN** 运行时漫游或改变运行对象，再停止并重新进入 Play
- **THEN** 临时状态被丢弃，作者状态保持完整，新运行从场景主相机和新时钟开始

#### Scenario: Recover from runtime errors and close safely
- **WHEN** 游戏更新失败、运行世界无法构建快照或用户关闭窗口
- **THEN** 退出试运行，失败时提示并继续编辑，关闭窗口仍按作者场景处理未保存保护
