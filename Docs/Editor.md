# Limitless Editor

Limitless Editor 是 Limitless Engine 的交互式桌面编辑器（Stage 2A / 2B），基于后端无关的 `FOverlayPass` + `FCanvasPass` 与零 UI 依赖的 `EditorCore` 构建，**全程不依赖 `ImGuizmo` 或任何第三方 Gizmo 库**。

## 架构分层

| 模块 | 路径 | 职责与边界 |
| :--- | :--- | :--- |
| **`Renderer::FOverlayPass`** | `Engine/Source/Runtime/Renderer/Public/Renderer/OverlayPass.h` | 后端无关的 3D 世界叠加层渲染通道（RFG 节点 `OverlayPass`），位于 `PostProcessPass` 与 `CanvasPass` 之间。支持 `DepthTested`（世界参考网格、选中实体包围盒）与 `AlwaysOnTop`（3D Transform Gizmo 轴/环/手柄）两层 `LineList`/`TriangleList` 几何体绘制；`LimitlessGame` 与空列表自动跳过该 Pass。 |
| **`Renderer::FCanvasPass`** | `Engine/Source/Runtime/Renderer/Public/Renderer/CanvasPass.h` | 后端无关的 2D 裁剪四边形绘制 Pass（RFG 节点 `CanvasPass`），与 `ViewportColor`（`R8G8B8A8_SRGB` 离屏纹理）组成 `ShadowDepth → BasePass [→ SkyPass] → PostProcessPass → OverlayPass → CanvasPass` 5/6-Pass 编辑器管线。未来自研 AI-Native UI 与游戏内 HUD 可直接复用。 |
| **`ThirdParty/ImGui`** | `Engine/Source/ThirdParty/ImGui/` | 仅在 `TargetType.Editor` 构建为静态库（`Output = OutputType.Lib`）的 Dear ImGui `v1.91.9-docking` 最小核心源码（不含 `imgui_impl_*`）。`LimitlessGame` 与所有 `Runtime/` 模块绝不依赖它。 |
| **`EditorCore`** | `Engine/Source/Editor/EditorCore/` | 纯 C++ 编辑器领域层（**零 ImGui 依赖**）：包含 `FEditorLogBuffer`、`FEditorContentGeneration` / `FEditorShaderBundle`、`FEditorShaderPreviewService`（F7）、`FEditorCameraNavigation`（聚焦 + 滚轮调速）、`FEditorViewportInteraction`（3D 射线 Picking、原生 3D Transform Gizmo 与世界叠加层几何体生成）、`FEditorCommandHistory`（128 步有界 Undo/Redo 命令栈）与 `FEditorSession`。 |
| **`EditorView`** | `Engine/Source/Editor/EditorView/` | 薄视图适配层（**全引擎唯一允许 `#include <imgui.h>` 的模块**）：将 `Platform` 事件桥接到 `ImGuiIO`，转发视口鼠标 Picking / Gizmo 拖拽与 `Ctrl+Z`/`Ctrl+Y`/`Q/W/E/R/F` 快捷键至 `EditorCore`，将 `ImDrawData` 翻译为 `FCanvasDrawList` 交由 `FCanvasPass` 渲染。 |

### 色彩空间一致性

- **3D Viewport**：`PostProcessPass` 将线性 HDR 场景经 `ACESFit` 色调映射后写入 `ViewportColor`（`R8G8B8A8_SRGB`，硬件执行 Linear → SRGB 编码）。`FOverlayPass` 的 `OverlayPS.lsf` 将 SRGB 顶点色解码回线性空间后绘制到 `ViewportColor`，`FCanvasPass` 以白色顶点色采样 `ViewportColor` 写入 SRGB Swapchain，与 `LimitlessGame.exe` 保持一致的色彩输出。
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

## 场景保存范围

`Ctrl+S` 写入当前场景的 JSON。直接打开 Lantern 样例时，目标位于构建输出的 `LanternContent/generations/<UUID>` 中。重导入并切换到新版本后，Editor 会读取新版本中的场景。需要长期保留的修改请使用[独立作者场景](GltfImport.md)，并将副本保存在生成目录之外。

Inspector 调整的 PBR 因子作用于会话中共享同一 Material UUID 的所有网格。可以撤销、重做或重置这些调整。场景只记录材质引用，保存场景不会把因子写回材质源文件或 `.leasset`。

## 主菜单与五大核心面板

### 主菜单栏

- **File**
  - `Open Sample`：一键切换 `Lantern`、`SolidGeometry`、`DirectionalLight`、`Demo` 样例场景。
  - `Save Scene`（`Ctrl+S`）：保存前执行 `CaptureScene` + `ValidateSceneDocument` + `ValidateSceneMeshTransforms` 预检，通过后原子写回当前场景 JSON；若校验失败则拒绝覆盖并提示原因。
  - `Exit`：安全退出编辑器。
- **Edit**
  - `Undo`（`Ctrl+Z`）：撤销最近一次编辑操作（显示操作名称），支持实体创建/删除（还原原 UUID、父级与组件）、Gizmo/Inspector Transform、DirectionalLight、SkyAtmosphere、SkyLight、Camera 与 PBR 材质因子修改。
  - `Redo`（`Ctrl+Y` 或 `Ctrl+Shift+Z`）：重做已撤销的操作。
  - `Focus Selected`（`F`）：将编辑器相机聚焦到当前选中实体的世界包围盒中心。
  - `Delete Selected`：删除当前选中实体（自动保护最后一个活动相机）。
- **Tools**
  - `Reload Scene`（`F5`）：从磁盘重新加载当前活动场景（同时清空 Undo/Redo 历史栈）。
  - `Refresh Published Content`（`F6`）：检查 `current.json` 并刷新已发布的资产代。
  - `Preview BasePass Shader`（`F7`）：后台离线编译并热切换 `BasePassPS.lsf`。
- **Window**：显隐五大停靠面板。

### 五大停靠面板

1. **Viewport**：实时嵌入离屏 3D `ViewportColor` 与 `FOverlayPass` 叠加层。
   - **视口内 3D Picking**：左键点击 3D 实体执行精确射线求交（网格 OBB 局部空间 Ray-AABB + 灯光/相机标记球），点击空白区域取消选中。
   - **引擎原生 3D Transform Gizmo**：支持 `Select (Q)` / `Move (W)` / `Rotate (E)` / `Scale (R)` 四种模式、`World`/`Local` 坐标系切换、单轴与双轴平面拖拽、悬停高亮、屏幕恒定尺寸缩放，以及父子节点层级逆矩阵精确写回。
   - **世界参考网格与选中包围盒**：`Y=0` 网格与选中实体 OBB 线框经深度测试渲染（被场景几何体自然遮挡），Gizmo 本体位于 `AlwaysOnTop` 层确保始终可见。
   - **漫游与聚焦**：按住**鼠标右键**捕获光标并启用 `WASD` + 鼠标视角漫游，漫游时滚动**鼠标滚轮**动态调节飞行速度（`[0.25, 50.0]` m/s）；按 **`F`** 键将相机对齐至选中实体。
   - 顶部浮动工具栏内置 `Select/Move/Rotate/Scale`、`World/Local`、`Grid`、`Focus (F)`、`Undo`/`Redo` 快捷按钮，左上角叠加显示实时 FPS、帧耗时、分辨率与飞行速度。
2. **Scene Outliner**：按父子层级树状展示当前 `World` 实体（包括平级标记的 `[DirectionalLight]`、`[SkyAtmosphere]`、`[SkyLight]`、`[Camera]` 与 `[Mesh]`），支持点击选中、`+ Create Empty` 创建带默认 `FTransform` 的实体，以及 `Delete Selected` 删除实体（自动阻止删除最后一个活动 Camera）；创建与删除均记录为可 Undo/Redo 命令。
3. **Inspector**：实时编辑选中实体的：
   - **Transform**：`Translation`、欧拉角 `Rotation (deg)`、`Scale`（连续拖拽释放后合并为单次 Undo 事务）；
   - **Directional Light**：`Active`、`Direction`、`Color`、`Intensity`；
   - **Sky Atmosphere**：`Active`、`Sky Luminance`、`Sun Disc Intensity`、`Mie Anisotropy`、`Atmosphere Height (km)`、`Rayleigh Scattering`、`Mie Scattering`、`Ground Albedo`（实时更新天空背景并在 `SkyLight` 处于 `CaptureAtmosphere` 模式时联动重烘 IBL）；
   - **Sky Light (IBL)**：`Active`、`Source Mode`（`Capture Atmosphere` / `Specified Color`）、`Tint Color`、`Intensity`、`Lower Hemisphere`（实时重烘 Split-Sum IBL 辐照度与 GGX 预滤波环境贴图，释放后合并为单次 Undo 事务）；
   - **Camera**：`Active`、`Vertical FOV (deg)`、`Near Plane`、`Far Plane`、`Priority`；
   - **Mesh & PBR Material**：显示只读 Mesh / Material UUID，并支持实时调节 `BaseColor`、`Metallic`、`Roughness`、`NormalScale`、`OcclusionStrength`、`EmissiveFactor`（帧边界直接更新材质 48 字节 UBO，不重传纹理，释放后记录单次 Undo 事务），提供 `Reset to Asset Defaults` 一键复位（同样可 Undo）。
4. **Content / Assets**：展示当前活动样例、场景路径、发布代 UUID、GPU 纹理上传计数与 `FAssetCatalog` 资产列表，内置 F5 / F6 / F7 快捷按钮。
5. **Console**：实时订阅 `LE::Log::AddListener` 日志流，支持 `Trace` / `Info` / `Warn` / `Error` 级别过滤、`Clear`、`Auto-scroll`，并在工具栏高亮展示最近一次 F7 Shader 预览的状态与错误码。

## 快捷键速查

| 快捷键 | 功能 |
| :--- | :--- |
| **左键点击**（Viewport） | 3D 视口实体 Picking / 拖拽 3D Transform Gizmo |
| **右键按住 + WASD + 滚轮**（Viewport 悬停） | 3D 视口自由漫游、视角旋转与飞行速度调节 |
| **`Q` / `W` / `E` / `R`**（非漫游/非输入） | 切换 Gizmo 模式：Select / Translate / Rotate / Scale |
| **`F`**（非漫游/非输入） | 将相机聚焦至当前选中实体 |
| **`Ctrl+Z`** | 撤销上一步编辑（Undo） |
| **`Ctrl+Y` / `Ctrl+Shift+Z`** | 重做已撤销编辑（Redo） |
| **`Ctrl+S`** | 预检校验并原子保存当前场景 |
| **`F5`** | 重新加载当前活动场景 |
| **`F6`** | 刷新已发布资产代（`current.json`） |
| **`F7`** | 后台编译并热预览 `BasePassPS.lsf` |
