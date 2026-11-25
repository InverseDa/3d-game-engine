# Tasks

## 1. 平级 `SkyAtmosphere` / `SkyLight` 领域组件与 Scene v3 持久化

- [x] 1.1 在 `World`（`World.h`、`World.cpp`、新增 `SkyAtmosphere.h` / `SkyLight.h` 校验器）新增与 `FWorldDirectionalLightComponent` 平级的 `FWorldSkyAtmosphereComponent`、`FWorldSkyLightComponent` 及其组件存储与参数校验函数，在 `BuilderTests` 补充组件存储与参数校验单测并验证通过。
- [x] 1.2 在 `Scene`（`SceneDocument.h`、`SceneDocument.cpp`、`Scene.cpp`）与 `SceneTool` 中扩展 Scene v3 编解码与校验：支持可选 `skyAtmosphere` 与 `skyLight` 对象、单场景唯一启用约束与自动最小版本（v1/v2/v3）写出，在 `BuilderTests` 补充 v1/v2 兼容、v3 往返与非法字段/双启用组件拒绝单测并验证通过。
- [x] 1.3 在 `Renderer`（`RenderScene.h`）与 `WorldRenderer` 中新增 `FRenderSkyAtmosphereProxy` 与 `FRenderSkyLightProxy` 快照提取逻辑（拒绝多启用组件），并在 `BuilderTests` 补充快照提取与多启用拒绝单测并验证通过。

## 2. RHI Cubemap 支持与大气 / Split-Sum IBL 着色器管线

- [x] 2.1 在 `RHI`（`RHIDescription.h`、`VulkanTexture.cpp`）向后兼容地新增 `bIsCubeMap` 纹理与视图标志（映射 `VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT`、`VK_IMAGE_VIEW_TYPE_CUBE` 与单面 2D 渲染目标视图），在 `BuilderTests` 补充 Cubemap 创建与视图参数单测（含 `LIMITLESS_TEST_VULKAN_UPLOAD=1`）并验证通过。
- [x] 2.2 新增大气与 IBL 着色器：`Engine/Shaders/Shading/Atmosphere.lsi`、`Passes/SkyPassVS.lsf`、`Passes/SkyPassPS.lsf`、`Passes/SkyEnvBakePS.lsf`、`Passes/IBLConvolvePS.lsf`、`Passes/BRDFLUTPS.lsf`，更新 `Contracts/ViewBindings.lsi`（Set 0 新增 `IrradianceMap`、`PrefilteredEnvMap`、`BRDFLUT`、`IBLSampler` 及 224B `FViewUniforms`）、`Shading/Lighting.lsi` 与 `Passes/BasePassPS.lsf` 的 Split-Sum IBL 与回退路径；接入 `VulkanShaders.ts` 离线编译列表并验证 `glslangValidator` + `spirv-val` 与 `CustomActions.test.ts`、`ShaderPreview.integration.test.ts` 全绿。

## 3. `SkyPass` 与 GPU 离屏 Split-Sum IBL 烘焙集成（`Renderer`）

- [x] 3.1 在 `Renderer` 新增后端无关的 `FSkyPass`（`Public/Renderer/SkyPass.h`、`Private/Renderer/Passes/SkyPass.cpp`，RFG 节点 `SkyPass`）与 GPU 离屏 Split-Sum IBL 烘焙器（启动烘焙 256×256 `R16G16_FLOAT` BRDF LUT；每帧槽持有独立的 `SkyEnvironmentCube` / `IrradianceCube` / `PrefilteredEnvCube` 并按 `FEnvironmentBakeKey` 缓存按需烘焙）。
- [x] 3.2 扩展 `ShaderContracts.h`、`FSceneRenderPipeline` 与 `FSceneRenderer`：在存在活动 `SkyAtmosphere` 时于 `BasePass` 与 `PostProcessPass` 之间编排 `SkyPass`，否则省略；更新 `BasePass` Set 0 描述符绑定与无 `SkyLight` 时的 `FallbackBlackCube` 回退；同步更新 `Docs/Renderer.md` 并在 `BuilderTests` 补充 `SkyPass` 与 4/5/6-Pass RFG 编译单测运行通过。

## 4. `Lantern` 样例升级、`EditorCore` / `EditorView` 平级支持与 Win64 端到端验收

- [x] 4.1 升级 `DemoApplication`（`Lantern` 样例）与 `EditorContentGeneration`：为默认 `Lantern` 样例配置平级 `SkyAtmosphere` 与 `SkyLight` 实体（Scene v3），加载新增着色器字节码至 Game 与 Editor，并确保 `SceneTool check` 校验通过。
- [x] 4.2 扩展 `EditorCore`（`EditorSession`、`EditorCommandHistory`、`EditorViewportInteraction`）与 `EditorView`（`EditorApplication`）：在 Outliner 展示 `[SkyAtmosphere]` 与 `[SkyLight]`、支持 Viewport 标记球 Picking、在 Inspector 实时编辑全部大气与天光参数并接入合并 Undo/Redo 与 `Ctrl+S` 保存；同步更新 `Docs/Editor.md` 并在 `BuilderTests` 与 `EditorDllLinkGraph.test.ts` 验证通过。
- [x] 4.3 构建 Win64 Debug `LimitlessTests`、`LimitlessGame.exe` 与 `LimitlessEditor.exe`，运行全部 C++ 与 Builder 测试并执行 Win64 Debug Vulkan 端到端验收：截取含物理大气天空、太阳盘与金属 Split-Sum IBL 反射的 `LimitlessEditor.exe` 与 `LimitlessGame.exe` 实机截图，验证实时调节方向光/天空/天光参数后天空与反射联动更新及 Undo/Redo/保存无回归，验证 `DemoContent` 11 像素基准与独立打包目录零回归、全程 Vulkan 验证错误为 0。

## Workflow follow-up

- Review the completed SkyAtmosphere & Split-Sum IBL screenshots and implementation before archiving `sky-atmosphere-and-skylight-ibl`.
- Run `openspec-archive-change` to sync delta specs into `openspec/specs/` and archive the change, then commit.
