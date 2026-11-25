# editor-workspace Specification

## Purpose

为 Limitless Engine 提供真正可交互、架构解耦的第一版 Win64 桌面编辑器工作区，将核心编辑器状态与服务（`EditorCore`）同当前视图层实现（`EditorView`）严格分离，支撑场景浏览、实时属性与 PBR 材质调参、安全保存、日志诊断及 F5/F6/F7 热更联动。

## Requirements

### Requirement: Isolate EditorCore domain state from UI view implementation and Game builds

编辑器架构 SHALL 拆分为零第三方 UI 依赖的核心模块（`EditorCore`）与封装具体 UI 框架的薄视图层（`EditorView`）。`LimitlessGame` 与全部 Runtime 模块 MUST NOT 依赖任何编辑器模块或第三方 UI 库。

#### Scenario: Build Game and Editor targets with strict module isolation

- **WHEN** 构建 Win64 `Limitless` Game 与 `Limitless` Editor 目标
- **THEN** `LimitlessGame.exe` 依赖图不包含 `ImGui`、`EditorCore` 或 `EditorView`；`EditorCore` 源码树与公开头文件不含任何 ImGui 引用；`EditorCore` 状态与日志逻辑可在无窗口 `LimitlessTests` 中直接单元测试

### Requirement: Present a dockable multi-panel editor workspace with offscreen 3D viewport

Win64 Editor SHALL 提供停靠式工作区布局，包含 **Viewport**、**Scene Outliner**、**Inspector**、**Content / Assets**、**Console** 五个核心面板及顶部菜单栏。3D 场景 SHALL 渲染至可独立缩放的离屏视口纹理并嵌入 Viewport 面板。

#### Scenario: Resize the Viewport panel without re-uploading scene textures

- **WHEN** 用户拖动分割条改变 Viewport 面板尺寸或最小化后恢复主窗口
- **THEN** 离屏 `ViewportColor` 按新视口尺寸重建并清晰呈现 3D 场景，已加载的场景网格与 PBR 纹理不重新上传，Vulkan 验证错误为零

#### Scenario: Navigate the 3D camera only when interacting with the Viewport

- **WHEN** 鼠标位于 Inspector 或 Console 面板内输入文字或拖动数值，随后移入 Viewport 面板并按住右键配合 WASD 漫游
- **THEN** 在非视口面板操作时不触发相机移动，在 Viewport 内右键拖动与 WASD 流畅控制相机，面板角落实时显示 FPS、帧耗时与视口分辨率

### Requirement: Inspect and edit entities, lighting, and live PBR material parameters with safe save

Editor SHALL 在 Scene Outliner 中按父子层级展示 `World` 实体并支持选中、新建与删除；在 Inspector 中实时编辑选中实体的 `Transform`、`DirectionalLight`、`Camera` 及关联材质的 PBR 因子（`BaseColor`、`Metallic`、`Roughness`、`NormalScale`、`OcclusionStrength`、`Emissive`），并支持通过菜单或 `Ctrl+S` 将修改经预检后安全写回作者 `Scene.json`。

#### Scenario: Edit transform, directional light, and PBR factors live in the viewport

- **WHEN** 在 Outliner 选中场景实体并在 Inspector 调整平移/旋转/缩放、方向光方向/颜色/强度，或拖动材质金属度/粗糙度/法线强度滑块
- **THEN** 修改在下一帧立即反映到 3D Viewport 画面中，且材质 PBR 因子调整在帧边界更新对应材质 UBO 而不重新上传贴图

#### Scenario: Save authored scene changes safely after validation

- **WHEN** 用户在编辑实体与灯光后触发 `Ctrl+S` 或 `File → Save Scene`
- **THEN** Editor 先校验当前场景可序列化且通过引用检查，随后原子写回目标作者 `Scene.json`；若校验失败或路径不可写则拒绝覆盖原文件并在 Console 报告错误

### Requirement: Unify sample switching, console diagnostics, and F5/F6/F7 hot-reload in one workspace

Editor SHALL 默认启动加载完整 PBR `Lantern` 样例，并在菜单栏提供 `File → Open Sample` 在 `Lantern`、`SolidGeometry`、`DirectionalLight`、`Demo` 间切换；Content 面板与菜单栏 SHALL 提供 F5 场景重载、F6 发布代刷新与 F7 Shader 热预览触发入口，Console 面板 SHALL 实时收集引擎日志并高亮展示 F7 编译诊断。

#### Scenario: Switch samples and execute F5, F6, and F7 inside the Editor UI

- **WHEN** 在同一个 Win64 Editor 会话中通过菜单切换样例、编辑 `Engine/Shaders/Shading/PBR.lsi` 后触发 F7 预览与错误恢复、再执行 F5 与 F6
- **THEN** 画面在 Viewport 内正确切换并保持既有 F5/F6/F7 状态契约，Console 实时显示按级别可过滤的日志与 F7 错误源码定位，退出进程且 Vulkan 验证错误为零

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

### Requirement: Inspect, edit, and undo peer SkyAtmosphere and SkyLight entities

Editor SHALL 将 `SkyAtmosphere` 与 `SkyLight` 作为与 `DirectionalLight` 平级的场景实体一等支持：在 Scene Outliner 中展示类型标签、支持 3D Viewport 标记球点选、在 Inspector 中实时编辑全部大气与天光参数并纳入 `Ctrl+Z` / `Ctrl+Y` 撤销重做事务及 `Ctrl+S` 安全保存。

#### Scenario: Edit SkyAtmosphere and SkyLight live in the Editor with Undo/Redo

- **WHEN** 用户在默认 `Lantern` 场景的 Outliner 中分别选中 `[SkyAtmosphere]`、`[SkyLight]` 或 `[DirectionalLight]` 实体，在 Inspector 中调整太阳方向、大气亮度系数、天光强度/色调或切换启用状态，并执行 `Ctrl+Z` / `Ctrl+Y` 与 `Ctrl+S`
- **THEN** Viewport 中的天空盒与金属 PBR IBL 反射实时同步变化，单次 `Ctrl+Z` / `Ctrl+Y` 精确撤销与重做拖拽后的参数变更，`Ctrl+S` 将修改经 Scene v3 校验后安全写回磁盘
