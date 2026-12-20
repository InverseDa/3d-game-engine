## ADDED Requirements

### Requirement: Validate directional light edits before publication

编辑器 SHALL 在修改前校验方向光。方向必须有限且非零，颜色各通道限于 [0, 1]，强度限于 [0, 16]，数值必须有限，最多一盏活动方向光。

#### Scenario: Reject invalid input during a drag
- **WHEN** 用户先输入合法强度，随后输入越界值、零方向或激活第二盏方向光
- **THEN** 编辑器保持最后合法值并给出诊断，视口继续工作，撤销和重做只包含已生效的改动

### Requirement: Restore scene hierarchy atomically

编辑器 SHALL 在撤销删除时恢复原实体 UUID、支持的组件、自身父级及直属子级关系。重做删除沿用原有的子级脱离语义。任何命令执行失败均须保留场景内容、选择、保存状态及历史位置。

#### Scenario: Undo a parent deletion
- **WHEN** 删除带父级和多个子级的实体，撤销、重做并再次撤销
- **THEN** 所有层级、组件与局部变换恢复，保存并重新加载后仍一致

#### Scenario: Reject a failed replay
- **WHEN** 恢复所需的实体缺失、父级冲突、组件无法添加或目标无法修改
- **THEN** 没有部分恢复，历史可在条件恢复后重试同一条命令

### Requirement: Track saved scene revisions

编辑器 SHALL 按持久场景的保存点显示星号，场景挂载或成功切换后为干净状态。失败的保存、另存副本和仅会话材质预览不得推进当前文档保存点。

#### Scenario: Navigate a saved revision
- **WHEN** 保存后继续编辑，再撤销回保存版本并重做
- **THEN** 回到保存点时星号消失，离开后重新出现，连续拖动只占一步，未产生净变化的拖动不占历史

#### Scenario: Branch or evict history
- **WHEN** 撤销后产生新分支，或历史超过 128 步
- **THEN** 位置相同的不同版本不能假冒保存版本，仍可到达的保存版本继续有效
