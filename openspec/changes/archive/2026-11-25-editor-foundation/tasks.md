# Tasks

## 1. 底层基础能力补齐（Core 日志监听、Platform GUI 输入、RHI Alpha Blend）

- [x] 1.1 在 `Core`（`Logger/Log.h` / `Log.cpp`）新增线程安全的 `Log::AddListener` / `Log::RemoveListener` 引擎日志回调接口（内部封装 `spdlog` 自定义 Sink，不对外暴露 `spdlog` Sink 类型）。在 `BuilderTests` 中补充日志监听回调的注册、转发、过滤与反注册单测并运行通过。
- [x] 1.2 在 `Platform`（`PlatformEvents.h`、`WindowsPlatformWindow.cpp`）向后兼容地扩展鼠标按键（Left/Right/Middle）、客户端光标坐标、鼠标滚轮、UTF-32 文本输入（`WM_CHAR`）、焦点变化及编辑/修饰按键事件，保持既有 `FPlatformWindowInput`（WASD + F5/F6/F7 + 右键捕获取消）语义不变。在 `BuilderTests` 补充新事件往返与焦点丢失清理单测并验证通过。
- [x] 1.3 在 `RHI`（`RHIDescription.h`、`VulkanPipeline.cpp`）补全 `FRHIBlendStateDesc`（混合因子、混合操作、颜色写掩码，启用时默认标准 Alpha Blend）并在 Vulkan 图形管线创建中落地；在 `BuilderTests` 验证 BlendState 默认值与 Vulkan 管线构建通过。

## 2. 后端无关 `FCanvasPass`、离屏 `ViewportColor` 与实时材质调参

- [x] 2.1 新增 `Engine/Shaders/Passes/CanvasVS.lsf` 与 `CanvasPS.lsf`（支持 20 字节 PushConstant `Scale/Translate/Flags`、Set 0 `t0/s1` 纹理采样与可选 SRGB 顶点色转线性解码），接入 Builder 离线 Shader 编译列表并经 `glslangValidator` + `spirv-val` 与 `CustomActions.test.ts` 验证通过。
- [x] 2.2 在 `Renderer` 新增后端无关的 `FCanvasPass`（`Public/Renderer/CanvasPass.h`、`Private/Renderer/Passes/CanvasPass.cpp`，RFG 节点 `CanvasPass`），实现 `FCanvasVertex`/`FCanvasDrawCommand`/`FCanvasDrawList`、按帧槽隔离的动态顶点/索引上传缓冲、每批次动态 Scissor 裁剪与纹理绑定缓存，并更新 `Docs/Renderer.md`。在 `BuilderTests` 补充 `CanvasPass` 空批次/越界裁剪/多纹理绘制录制单测并验证通过。
- [x] 2.3 扩展 `FSceneRenderer` 与 `FSceneRenderPipeline` 支持可选离屏 `ViewportColor`（`R8G8B8A8_SRGB`）、独立 `ResizeViewport` 与 `RecordFrameWithCanvas`（RFG 自动编排 `ShadowDepth → BasePass → PostProcessPass → CanvasPass`），同时保持原 `RecordFrame` 直写 Swapchain 路径不变；扩展 `FRenderAssetProvider` 支持帧边界更新已加载材质的 PBR Uniform 因子（`UpdateMaterialPBRFactors`）。在 `BuilderTests` 中验证双输出模式 RFG 编译图、独立视口缩放及实时 PBR Uniform 更新全绿。

## 3. 零 UI 依赖的 `EditorCore` 与静态库 `ThirdParty/ImGui`

- [x] 3.1 将 Dear ImGui 稳定 `docking` release 版本核心源码（`imgui*.h/.cpp`、`imstb_*.h`、`LICENSE.txt`）与 `Build.ts`（`ThirdParty = true`、`Output = OutputType.Lib`）纳入 `Engine/Source/ThirdParty/ImGui/`，并在 `Builder/Tests/EditorDllLinkGraph.test.ts` 中新增断言确保 `LimitlessGame` 与所有 Runtime 模块绝不依赖 `ImGui`、`EditorCore` 或 `EditorView`。
- [x] 3.2 新建 `Engine/Source/Editor/EditorCore/`（零 ImGui 依赖）：实现 `FEditorLogBuffer`（挂接 `LE::Log::AddListener` 的有界日志环形缓冲）、`FEditorContentService`（样例目录发现与切换、发布代挂载与 F6 刷新、作者场景加载与预检原子保存、F7 Shader 热预览管理）及 `FEditorSession`（选中实体、层级遍历、实体创建/删除、Transform/Camera/Light 编辑、材质 PBR 实时调参与复位）。在 `BuilderTests` 中补充 `EditorCore` 无窗口单元测试并运行通过。

## 4. `EditorView` 薄视图层、五大核心面板与 `Launch` 接入

- [x] 4.1 新建 `Engine/Source/Editor/EditorView/`（唯一允许包含 `<imgui.h>` 的模块）：实现 `FImGuiPlatformBridge`（`FPlatformEvent → ImGuiIO`）、`FImGuiCanvasTranslator`（字体图集上传与 `ImDrawData → FCanvasDrawList`）、主菜单栏（`File → Open Sample / Save Scene (Ctrl+S) / Exit`、`Tools → Reload Scene (F5) / Refresh Content (F6) / Preview Shader (F7)`、`Window` 面板开关）与五大停靠面板（**Viewport** 含离屏 3D 渲染/独立缩放/悬停漫游/FPS Overlay、**Scene Outliner**、**Inspector** 含实时组件编辑与 PBR 材质因子滑块、**Content / Assets**、**Console** 含级别过滤与 F7 诊断高亮）。
- [x] 4.2 更新 `Launch/Build.ts` 与 `Launch.cpp`，使 `TargetType.Editor` 启动 `EditorView::CreateEditorApplication()`（默认打开完整 PBR `Lantern` 样例），`TargetType.Game` 保持 `DemoApplication` 不变。构建 Win64 Debug `LimitlessTests`、`LimitlessGame.exe` 与 `LimitlessEditor.exe` 并验证全部 C++ 与 Builder 测试全绿。

## 5. Win64 端到端 Editor 验收与文档更新

- [x] 5.1 在 Win64 Debug Vulkan（启用 Khronos 验证层）下验收 `LimitlessEditor.exe`：验证默认打开 `Lantern` 的停靠工作区与清晰 PBR 视口截图（确认 Viewport 像素与 Game 色彩一致、UI 无双重 Gamma 泛白）、切换样例（`Lantern` / `SolidGeometry` / `DirectionalLight` / `Demo`）、拖动改变 Viewport 尺寸不重传场景纹理、实时编辑 Transform/灯光/PBR 参数并 `Ctrl+S` 安全写回场景副本、同会话执行 F7（`PBR.lsi` 热更/报错/ABI 拒绝/恢复）+ F5 + F6、以及验证 `LimitlessGame.exe` 与离线独立目录打包回归零回归、全程 Vulkan 验证错误为 0。
- [x] 5.2 新增 `Docs/Editor.md`（记录 `EditorCore`/`EditorView`/`FCanvasPass` 架构分层、启动方式、五大面板与快捷键）并同步更新 `Docs/EditorShaderPreview.md`。

## Workflow follow-up

- Review the completed implementation and screenshots before archiving `editor-foundation`.
- Run `openspec-archive-change` to sync delta specs into `openspec/specs/` and archive the change, then commit.
