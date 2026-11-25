# Limitless Editor

Limitless Editor 是 Limitless Engine 的交互式桌面编辑器（Stage 2A），基于后端无关的 `FCanvasPass` 与零 UI 依赖的 `EditorCore` 构建。

## 架构分层

| 模块 | 路径 | 职责与边界 |
| :--- | :--- | :--- |
| **`Renderer::FCanvasPass`** | `Engine/Source/Runtime/Renderer/Public/Renderer/CanvasPass.h` | 后端无关的 2D 裁剪四边形绘制 Pass（RFG 节点 `CanvasPass`），与 `ViewportColor`（`R8G8B8A8_SRGB` 离屏纹理）组成 `ShadowDepth → BasePass → PostProcessPass → CanvasPass` 管线。未来自研 AI-Native UI 与游戏内 HUD 可直接复用。 |
| **`ThirdParty/ImGui`** | `Engine/Source/ThirdParty/ImGui/` | 仅在 `TargetType.Editor` 构建为静态库（`Output = OutputType.Lib`）的 Dear ImGui `v1.91.9-docking` 最小核心源码（不含 `imgui_impl_*`）。`LimitlessGame` 与所有 `Runtime/` 模块绝不依赖它。 |
| **`EditorCore`** | `Engine/Source/Editor/EditorCore/` | 纯 C++ 编辑器领域层（**零 ImGui 依赖**）：包含 `FEditorLogBuffer`（挂接 `LE::Log::AddListener`）、`FEditorContentGeneration` / `FEditorShaderBundle`、`FEditorShaderPreviewService`（F7）、`FEditorCameraNavigation` 与 `FEditorSession`（样例切换、场景加载/预检原子保存、实体层级与选中、组件编辑、实时 PBR 材质因子更新）。 |
| **`EditorView`** | `Engine/Source/Editor/EditorView/` | 薄视图适配层（**全引擎唯一允许 `#include <imgui.h>` 的模块**）：将 `Platform` 事件桥接到 `ImGuiIO`，将 `ImDrawData` 翻译为 `FCanvasDrawList` 交由 `FCanvasPass` 渲染，承载停靠工作区与五大面板。 |

### 色彩空间一致性

- **3D Viewport**：`PostProcessPass` 将线性 HDR 场景经 `ACESFit` 色调映射后写入 `ViewportColor`（`R8G8B8A8_SRGB`，硬件执行 Linear → SRGB 编码）。`FCanvasPass` 以白色顶点色采样 `ViewportColor`（硬件解码回线性）再写入 SRGB Swapchain，与 `LimitlessGame.exe` 保持一致的色彩输出。
- **Editor UI**：UI 面板与控件在 `CanvasPS.lsf` 中通过 PushConstant 标志位对 SRGB 顶点色执行 `SRGBToLinear` 解码后再写入 SRGB Swapchain，确保深色主题清晰准确、无双重 Gamma 泛白。

## 构建与启动

```powershell
# 构建 Win64 Debug Editor
.\Engine\Builder\LimitlessBuilder.bat build --target Limitless --platform Win64 --config Debug --type Editor

# 直接启动（默认打开完整 PBR Lantern 样例）
.\Engine\Binaries\Win64\Debug\Limitless\Editor\LimitlessEditor.exe
```

可选环境变量（向后兼容旧工作流）：

- `LIMITLESS_EDITOR_CONTENT` + `LIMITLESS_DEMO_SCENE`：挂载自定义发布代目录与独立作者场景文件（配合 **F6** 刷新资产代）。
- `LIMITLESS_EDITOR_SHADER_ROOT`：指向仓库根目录以启用 **F7** `BasePassPS.lsf` 及其递归 include 热预览（详见 [EditorShaderPreview.md](EditorShaderPreview.md)）。

## 主菜单与五大核心面板

### 主菜单栏

- **File**
  - `Open Sample`：一键切换 `Lantern`、`SolidGeometry`、`DirectionalLight`、`Demo` 样例场景。
  - `Save Scene`（`Ctrl+S`）：保存前执行 `CaptureScene` + `ValidateSceneDocument` + `ValidateSceneMeshTransforms` 预检，通过后原子写回当前场景 JSON；若校验失败则拒绝覆盖并提示原因。
  - `Exit`：安全退出编辑器。
- **Tools**
  - `Reload Scene`（`F5`）：从磁盘重新加载当前活动场景。
  - `Refresh Published Content`（`F6`）：检查 `current.json` 并刷新已发布的资产代。
  - `Preview BasePass Shader`（`F7`）：后台离线编译并热切换 `BasePassPS.lsf`。
- **Window**：显隐五大停靠面板。

### 五大停靠面板

1. **Viewport**：实时嵌入离屏 3D `ViewportColor`。支持随面板拖动独立缩放离屏分辨率且**不触发场景纹理重传**；仅当光标悬停在 Viewport 上按住**鼠标右键**时捕获光标并启用 `WASD` + 鼠标漫游；左上角叠加显示实时 FPS、帧耗时与 Viewport 分辨率。
2. **Scene Outliner**：按父子层级树状展示当前 `World` 实体，支持点击选中、`+ Create Empty` 创建带默认 `FTransform` 的实体，以及 `Delete Selected` 删除实体（自动阻止删除最后一个活动 Camera）。
3. **Inspector**：实时编辑选中实体的：
   - **Transform**：`Translation`、欧拉角 `Rotation (deg)`、`Scale`；
   - **Directional Light**：`Active`、`Direction`、`Color`、`Intensity`；
   - **Camera**：`Active`、`Vertical FOV (deg)`、`Near Plane`、`Far Plane`、`Priority`；
   - **Mesh & PBR Material**：显示只读 Mesh / Material UUID，并支持实时调节 `BaseColor`、`Metallic`、`Roughness`、`NormalScale`、`OcclusionStrength`、`EmissiveFactor`（帧边界直接更新材质 48 字节 UBO，不重传纹理），提供 `Reset to Asset Defaults` 一键复位。
4. **Content / Assets**：展示当前活动样例、场景路径、发布代 UUID、GPU 纹理上传计数与 `FAssetCatalog` 资产列表，内置 F5 / F6 / F7 快捷按钮。
5. **Console**：实时订阅 `LE::Log::AddListener` 日志流，支持 `Trace` / `Info` / `Warn` / `Error` 级别过滤、`Clear`、`Auto-scroll`，并在工具栏高亮展示最近一次 F7 Shader 预览的状态与错误码。

## 快捷键速查

| 快捷键 | 功能 |
| :--- | :--- |
| **右键按住 + WASD**（Viewport 悬停） | 3D 视口自由漫游与视角旋转 |
| **`Ctrl+S`** | 预检校验并原子保存当前场景 |
| **`F5`** | 重新加载当前活动场景 |
| **`F6`** | 刷新已发布资产代（`current.json`） |
| **`F7`** | 后台编译并热预览 `BasePassPS.lsf` |
