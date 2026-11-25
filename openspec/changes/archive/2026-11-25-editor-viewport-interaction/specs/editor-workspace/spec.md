# Editor Workspace Specification Delta

## ADDED Requirements

### Requirement: Pick scene entities directly in the 3D Viewport via engine-native raycasting

Editor SHALL 支持在 3D Viewport 内通过左键点击直接选中场景实体，使用引擎原生视口射线反投影与实体局部包围盒（及无网格灯光/相机标记）求交，不依赖任何第三方 UI 库或 GPU 回读阻塞。

#### Scenario: Select an entity by clicking it in the 3D Viewport

- **WHEN** 用户在 3D Viewport 内左键点击某个场景网格实体，随后点击空白背景区域
- **THEN** 点击实体时该实体成为当前选中实体并在 Scene Outliner 与 Inspector 中同步高亮；点击空白区域时清空当前选中状态

#### Scenario: Prioritize active Gizmo handles over background entity picking

- **WHEN** 已有实体处于选中状态且 3D Gizmo 处于显示状态，用户在某个 Gizmo 轴手柄上按下并拖动鼠标左键
- **THEN** 交互路由进入 Gizmo 拖拽状态而不触发背景实体的重新点选

### Requirement: Manipulate entity transforms with an engine-native 3D Gizmo and viewport aids

Editor SHALL 在 3D Viewport 内提供不依赖 `ImGuizmo` 的引擎原生 3D Transform Gizmo，支持 **Translate（`W`）**、**Rotate（`E`）**、**Scale（`R`）** 模式、**World / Local** 坐标系切换、悬停高亮、屏幕恒定尺寸缩放，以及世界参考网格与选中实体包围盒显示。

#### Scenario: Drag Translate, Rotate, and Scale Gizmo handles in the Viewport

- **WHEN** 用户选中实体后依次切换至 Translate（`W`）、Rotate（`E`）、Scale（`R`）模式并拖动对应轴手柄（非右键漫游状态）
- **THEN** 实体在 `World` 中的 `Transform` 随鼠标拖拽实时更新并在下一帧反映到 3D Viewport 与 Inspector 数值；若处于右键漫游状态，`W/A/S/D` 仍只驱动相机移动而不误切 Gizmo 模式

#### Scenario: Keep Gizmo handles readable across camera distances

- **WHEN** 用户拉远或拉近编辑器相机观察选中实体
- **THEN** 3D Gizmo 自动按相机距离缩放以维持稳定的屏幕视觉尺寸，且始终可见于实体前景之上

### Requirement: Undo and redo editor mutations through a domain-level command history

Editor 核心领域层 SHALL 维护有界命令历史栈，支持 `Ctrl+Z` 撤销与 `Ctrl+Y`（及 `Ctrl+Shift+Z`）重做，覆盖实体新建/删除、Transform（连续 Gizmo 或 Inspector 拖拽合并为单次事务）、DirectionalLight、Camera 与材质 PBR 因子编辑，并在场景重载或切换后安全清空历史栈。

#### Scenario: Coalesce continuous Gizmo or Inspector drag into one undoable transaction

- **WHEN** 用户通过 3D Gizmo 拖动实体平移一段距离后松开鼠标，随后按 `Ctrl+Z` 再按 `Ctrl+Y`
- **THEN** 单次 `Ctrl+Z` 即将实体完整恢复到拖拽起始前的原始变换，单次 `Ctrl+Y` 恢复到拖拽结束后的变换，无需逐帧多次撤销

#### Scenario: Undo and redo entity creation, deletion, and PBR material adjustments

- **WHEN** 用户新建实体、编辑灯光与 PBR 材质滑块或删除非最后活动相机实体后，连续执行 `Ctrl+Z` 与 `Ctrl+Y`
- **THEN** 所有变更按逆序精确还原（包括被删除实体的原始 UUID 与组件）并可按正序重做，且脏标记与场景状态保持一致

### Requirement: Focus selected entities and adjust camera fly speed in the Viewport

Editor SHALL 支持在选中实体后按 `F` 键（或通过 `Edit → Focus Selected`）将编辑器相机聚焦对准该实体，并在 Viewport 右键漫游期间通过鼠标滚轮平滑调节相机移动速度。

#### Scenario: Frame the selected entity with the F shortcut

- **WHEN** 用户在 Outliner 或 Viewport 选中一个场景实体后按下 `F` 键（且当前无文本输入框获得焦点）
- **THEN** 编辑器相机移动到合适观察距离并朝向选中实体包围盒中心，完整展示目标实体
