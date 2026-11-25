# Editor Workspace Specification Delta

## Purpose

为 Limitless Engine 提供真正可交互、架构解耦的第一版 Win64 桌面编辑器工作区，将核心编辑器状态与服务（`EditorCore`）同当前视图层实现（`EditorView`）严格分离，支撑场景浏览、实时属性与 PBR 材质调参、安全保存、日志诊断及 F5/F6/F7 热更联动。

## ADDED Requirements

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
