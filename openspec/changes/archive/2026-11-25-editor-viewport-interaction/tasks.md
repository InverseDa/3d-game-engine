# Tasks

## 1. RHI 线框拓扑与后端无关 `FOverlayPass` 渲染通道

- [x] 1.1 在 `RHI`（`RHIDescription.h`、`VulkanPipeline.cpp`）向后兼容地新增 `EPrimitiveTopology`（默认 `TriangleList`，新增 `LineList`）并映射至 Vulkan `VkPipelineInputAssemblyStateCreateInfo`；在 `BuilderTests` 中补充拓扑默认值与线框管线构建单测并验证通过。
- [x] 1.2 新增 `Engine/Shaders/Contracts/OverlayBindings.lsi`、`Engine/Shaders/Passes/OverlayVS.lsf` 与 `OverlayPS.lsf`（64B `ViewProjection` PushConstant + 16B `FOverlayVertex` 含 3D 位置与 SRGB RGBA8 颜色解码），接入 `VulkanShaders.ts` 离线编译列表并经 `glslangValidator` + `spirv-val` 与 `CustomActions.test.ts` 验证通过。
- [x] 1.3 在 `Renderer` 新增后端无关的 `FOverlayPass`（`Public/Renderer/OverlayPass.h`、`Private/Renderer/Passes/OverlayPass.cpp`，RFG 节点 `OverlayPass`），支持 `DepthTested` 与 `AlwaysOnTop` 两层的线段/三角形绘制及按帧槽隔离的动态上传缓冲；扩展 `FSceneRenderPipeline` 与 `FSceneRenderer` 支持在 `PostProcessPass` 与 `CanvasPass` 之间可选编排 `OverlayPass`（Game 模式及空列表自动省略），同步更新 `Docs/Renderer.md` 并在 `BuilderTests` 补充 `OverlayPass` 与 5-Pass RFG 编译单测运行通过。

## 2. 零 UI 依赖的 3D Picking、原生 3D Gizmo 与相机聚焦（`EditorCore`）

- [x] 2.1 在 `EditorCore` 实现 `EditorViewportInteraction.h/.cpp` 的视口射线反投影与实体 3D Picking（网格 OBB 局部空间 Ray-AABB 求交 + 灯光/相机世界标记球求交，按最近交点选中、点击空白清空选中），并在 `BuilderTests` 补充投影-反投影一致性、旋转/缩放网格 Picking 与空白取消选中单测运行通过。
- [x] 2.2 在 `EditorViewportInteraction` 中实现屏幕恒定尺寸的引擎原生 3D Transform Gizmo（`Select`/`Translate`/`Rotate`/`Scale` 模式、`World`/`Local` 空间、悬停高亮、单轴与双轴平面拖拽、父子层级逆矩阵写回）以及世界参考网格/选中包围盒 `FOverlayDrawList` 生成器；在 `BuilderTests` 补充平移/旋转/缩放与父子节点拖拽数学单测并验证通过。
- [x] 2.3 在 `EditorCameraNavigation` 与 `EditorSession` 中新增 `FocusSelectedEntity()`（`F` 键对齐选中实体包围盒）与相机飞行速度滚轮调节（钳制范围 `[0.25, 50.0]`），在 `BuilderTests` 补充聚焦位姿与速度钳制单测并运行通过。

## 3. 领域级命令模式 Undo / Redo 历史栈（`EditorCore`）

- [x] 3.1 在 `EditorCore` 实现有界命令历史栈 `FEditorCommandHistory` 并接入 `FEditorSession`，覆盖实体创建/删除（完整恢复原 UUID、父级与组件）、Transform（支持连续 Gizmo/Inspector 拖拽合并为单次事务）、DirectionalLight、Camera 与 PBR 材质因子调参/复位，并在重载/切换样例/刷新发布代时清空历史栈。
- [x] 3.2 在 `BuilderTests`（`EditorCoreTests.cpp`）补充完整 Undo/Redo 单元测试（创建/删除还原原 UUID、拖拽事务合并、撤销后新操作截断 Redo 分支、场景切换清空栈、仍拒绝删除最后一个活动相机）并运行通过。

## 4. `EditorView` 视口交互集成、Win64 端到端验收与文档更新

- [x] 4.1 扩展 `EditorView`（`ImGuiPlatformBridge` 与 `EditorApplication`）：接入 `Ctrl+Z` / `Ctrl+Y`（`Ctrl+Shift+Z`）、`Q`/`W`/`E`/`R`、`F` 快捷键（严格避开文本输入与右键漫游冲突）、Viewport 内左键 Picking 与 Gizmo 拖拽事务提交、滚轮调节漫游速度、Inspector 拖拽结束自动合并 Undo 事务、顶部 `Edit` 菜单及 Viewport 紧凑工具栏（模式/空间/网格开关与 Undo/Redo 按钮）；同步更新 `Docs/Editor.md` 并在 `EditorDllLinkGraph.test.ts` 验证隔离性无回归。
- [x] 4.2 构建 Win64 Debug `LimitlessTests`、`LimitlessGame.exe` 与 `LimitlessEditor.exe`，验证全部 C++ 单测（含 `LIMITLESS_TEST_VULKAN_UPLOAD=1`）与 Builder 测试全绿。
- [x] 4.3 在 Win64 Debug Vulkan（启用 Khronos 验证层）下端到端验收 `LimitlessEditor.exe`：截取带世界参考网格、选中实体包围盒与 3D Transform Gizmo 的清晰 Viewport 截图并核验无双重 Gamma 与正确深度遮挡；验证视口点击 Picking、Gizmo 拖拽变换 + `Ctrl+Z` / `Ctrl+Y` 撤销重做、`W/E/R/F` 快捷键、F5/F6/F7/`Ctrl+S` 无回归以及 `LimitlessGame.exe` 与独立打包目录零回归、全程 Vulkan 验证错误为 0。

## Workflow follow-up

- Review the completed implementation and Viewport Gizmo/Grid screenshots before archiving `editor-viewport-interaction`.
- Run `openspec-archive-change` to sync delta specs into `openspec/specs/` and archive the change, then commit.
