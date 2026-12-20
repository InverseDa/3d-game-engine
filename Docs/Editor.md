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

## 试运行场景（2.6）

1. 点击顶部绿色 `Play (F8)` 或按 `F8`，从当前内存场景开始试运行。新建场景和未保存的修改都能直接运行。打开弹窗或正在输入文字时，请先结束当前操作。
2. 运行从场景主相机开始。视口隐藏网格、选择框和 Gizmo，菜单栏显示运行秒数和帧数。在视口内按住右键配合 WASD、鼠标和滚轮可独立漫游。静态场景没有游戏系统驱动时，物体保持原位。
3. 在 Scene Outliner 中点击运行对象，即可在 Inspector 查看实时属性。运行期间禁用场景编辑、撤销重做、保存、切换文档和 F5/F6/F7 操作。
4. 点击红色 `Stop (Esc)`、按 `Esc` 或再按 `F8` 返回编辑。运行中的变动会丢弃，原选择、编辑相机、撤销历史、文档路径和未保存标记保持原样。直接关闭窗口会先停止，再按原文档状态提示保存。

可以先选中一个模型，按 `F` 聚焦并修改粗糙度，保持未保存状态进入 Play。此时从主相机能看到新粗糙度。停止后应恢复聚焦视角，按 `Ctrl+Z` 可撤销刚才的修改。

Play 需要一个有效的活动相机。复制、调度或快照验证失败时会留在编辑模式，运行过程中更新或渲染快照失败会返回编辑模式。具体原因见 Console。

## Inspector 属性编辑（2.5）

在 Scene Outliner 选中实体后，Inspector 会按已有组件列出属性。变换、方向光、天空大气、天光、相机和材质的 31 个字段都使用 [EditorCore 的反射描述](Reflection.md#editor-property-provider)。

- 在 `Filter properties...` 中输入组名、字段显示名或 C++ 成员名的一部分。搜索忽略英文大小写，例如 `intensity` 或 `NearPlane`。筛选时自动显示匹配字段，点 `Clear` 恢复原先的折叠状态。
- 拖动数字或滑块，或按住 Ctrl 单击输入数值。旋转和相机视角以度显示。编辑被拒绝时保留上一次有效值，顶部状态栏给出提示。
- 每一行的 `Reset` 只复位当前字段，默认值来自组件或绑定的材质资产。`Reset to Asset Defaults` 一次恢复整组材质参数。复位同样可以撤销，未改变值时不占用历史。
- 例如选中方向光，搜索 `Intensity`，调到 4 后点 `Reset` 恢复默认强度 1，再按 `Ctrl+Z` 恢复 4。按 `Ctrl+S` 保存到作者场景，用 `F5` 重载验证。

## 从资产面板搭建场景

1. 打开 `Content / Assets`，在 `Placement material` 选择放置网格时要用的基础材质。默认选用目录中的第一个材质。材质需要 UV 而网格缺少 UV 时，请改选兼容材质。
2. 把 Mesh 行的资产路径拖入视口。新实体以原始尺寸落在地面 Y=0 上，编辑器选中并聚焦它。视线平行于地面、交点在身后或距离超出 0.1 到 1000 时，放在射线前方 5 个单位处。点 `Place` 可放在世界原点。放置可一次撤销。
3. 把 Material 路径拖到目标网格上，或选中一个网格后点 `Apply`。切换基础材质会清除旧覆盖，撤销时恢复。拖到空处或无效目标不会改变场景。纹理行仅用于查看。
4. 在 `Mesh & PBR Material` 中修改六项参数，观察选中网格的变化。蓝色字段名表示该网格有独立覆盖。单项复位可恢复该字段的继承，`Reset to Asset Defaults` 恢复全部继承。可复制网格后分别调色。用 `Ctrl+S` 保存，再按 `F5` 检查效果。

## 组织场景层级

1. 在 Scene Outliner 选中实体，按 `F2` 或点 `Rename`。按 Enter 应用，Esc 取消。清空后恢复组件调试名或 UUID 短码。名称最多 1024 个 UTF-8 字节，允许重名。Windows 上存在微软雅黑时会补充中文字形。
2. 把实体拖到另一个实体上，或在 Inspector 的 `Parent` 列表里选择父级。点击或拖到 `To Root` 可解除父子关系。两种方式都使用 `Keep world transform` 选项。
3. 默认保持世界变换。新父级无法求逆或会产生局部 TRS 无法表示的剪切时，先调整父级，或取消勾选以保留局部坐标。编辑器拒绝循环和无效的主相机变换。缺少变换的节点会自动补齐，撤销时一并还原。
4. `Ctrl+D` 或 `Duplicate` 原地复制选中实体及其全部后代，保留原父级并选中新副本。按 `W` 移动副本即可看到两份。复制的相机、方向光、天空大气和天光默认停用。模型和材质仍引用相同资产。
5. `Ctrl+Z` 和 `Ctrl+Y` 每次撤销或重做整项操作。删除父节点时子节点回到根级，保留局部变换。保存后用 `F5` 重载。含自定义名称的文件需要支持 [Scene v4](SceneFormat.md) 的工具，旧版编辑器无法打开。

## 实体与组件

1. 按 `Ctrl+N` 新建场景，在 Scene Outliner 点击 `+ Create Empty`，或直接选中已有实体。
2. 在 Inspector 点击 `+ Add Component`。选择 `Mesh & Material...` 后，分别选网格和材质，点击 `Add Mesh`。场景中第一个网格会自动在视口中聚焦，不改变场景相机。后续添加或替换时保留当前视角，可按 `F` 聚焦所选模型。选项来自当前挂载的资产目录。
3. 选择带网格的实体，点击 `Edit Mesh` 可查看或更改绑定。`Apply Binding` 一次应用两项选择，`Cancel` 放弃本次选择。带贴图的材质需要网格提供 UV。
4. 同一个菜单还能添加 Camera、Directional Light、Sky Atmosphere 和 Sky Light。点击 `Remove` 可以单独移除组件，`Ctrl+Z` 和 `Ctrl+Y` 可撤销、重做。按 `Ctrl+S` 保存后用 `F5` 重载确认。

相机、方向光、天空大气、天光和网格各自都可以挂到同一实体上，每种最多一个。第二台相机默认关闭，方向光、天空大气和天光在已有同类活动组件时也默认关闭。移除组件会保留实体、层级、变换和其他组件。没有变换的实体添加相机或网格时会获得单位变换，撤销这次添加会一起撤回该变换。

场景必须保留一台活动相机。切换时先启用新相机，再提高它的 Priority 或停用原相机。主相机的世界变换需要保持单位缩放。绑定不兼容的资产或切换到无效视角时，编辑器会撤回本次修改并在 Console 记录原因。组件增删和网格绑定各占一步撤销历史，保存场景会记录组件和绑定的资产 UUID。

## 方向光编辑

场景最多启用一盏方向光。切换光源时先停用当前光源，再启用另一盏。方向向量必须非零，RGB 各通道范围为 0 至 1，强度范围为 0 至 16。可单击或拖动 `Intensity` 滑块调节强度，按住 `Ctrl` 单击可输入数值。无效方向或冲突的启用请求会保留原值，原因可在 Console 查看。

## 场景保存范围

- `Ctrl+N` 创建未命名场景，包含活动相机、方向光、天空和天光。保存前一直显示星号，暂时不能用 F5、F6 读取磁盘版本。
- `Ctrl+O` 打开场景 JSON。编辑器沿用当前资产目录。若需要另一套样例的网格或材质，先在 File → Open Sample 切换到对应样例，再打开文件。解析、引用或渲染预检失败时原场景保持可用。
- `Ctrl+S` 保存当前作者文档。内置样例和未命名场景会先打开另存为窗口。建议把文件放在构建输出之外，详见[独立作者场景](GltfImport.md)。
- `Ctrl+Shift+S` 另存为。成功后，当前路径切换到新文件，撤销历史和视角保留。F5 从该文件重载。使用发布代时，F6 刷新资产后仍读取该文件。直接预览 Lantern 样例时，F6 跟随新代的样例文件。

有未保存修改时，新建、打开、切换样例、重载、刷新或关闭窗口都会先询问。选择 `Save` 或 `Save As...` 会在写入成功后继续，取消选择文件或保存失败会中止原操作。选择 `Discard` 只放弃本次即将被替换的内容，加载失败时旧场景仍保留。选择 `Cancel` 留在当前文档。

场景名旁的星号表示当前场景有尚未保存的修改。撤销或重做回到上次成功保存的版本，星号会消失。保存失败、写出其他路径的副本均不会移动当前场景的保存点。加载成功后历史清空。

Inspector 和 Gizmo 连续拖动只记录一次，拖回原值不占历史。编辑器保留最后一个通过校验的值，保存、切换选择或撤销会先提交当前拖动。撤销或重做失败时，可以在解决冲突后重试同一步。

每个网格按字段保存自己的材质参数。未覆盖的字段跟随基础材质更新，原始材质和 `.leasset` 保持不变。存在覆盖时保存为 [Scene v5](SceneFormat.md)，读取需要新版工具。清空所有覆盖后，下次保存自动选择 v1 至 v4 中满足场景内容的最低版本。

删除父实体时，直属子实体会移到场景根下，保留各自的局部变换，因此世界位置可能改变。撤销会恢复原 UUID、组件、父级和所有直属子级。若原父级已丢失、子级已有新父级或活动光源冲突，恢复会停止，现有关系保持不变。

## 主菜单与五大核心面板

### 主菜单栏

- **File**
  - `New Scene`（`Ctrl+N`）创建未命名的场景。
  - `Open Scene...`（`Ctrl+O`）从文件选择器打开场景 JSON。
  - `Open Sample`：一键切换 `Lantern`、`SolidGeometry`、`DirectionalLight`、`Demo` 样例场景。
  - `Save Scene`（`Ctrl+S`）：保存前执行 `CaptureScene` + `ValidateSceneDocument` + `ValidateSceneMeshTransforms` 预检，通过后原子写回当前场景 JSON；若校验失败则拒绝覆盖并提示原因。
  - `Save Scene As...`（`Ctrl+Shift+S`）选择目标文件，覆盖已有文件时由系统询问。
  - `Exit`、窗口关闭按钮和 `Alt+F4` 共用未保存提示。按 `Esc` 或选择 `Cancel` 可返回编辑。
- **Edit**
  - `Undo`（`Ctrl+Z`）：撤销最近一次编辑操作（显示操作名称），支持实体创建/删除（还原原 UUID、父子关系与组件）、Gizmo/Inspector Transform、DirectionalLight、SkyAtmosphere、SkyLight、Camera 与 PBR 材质因子修改。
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
2. **Scene Outliner**：按父子层级树状展示当前 `World` 实体（包括平级标记的 `[DirectionalLight]`、`[SkyAtmosphere]`、`[SkyLight]`、`[Camera]` 与 `[Mesh]`），支持点击选中、`+ Create Empty` 创建带默认 `FTransform` 的实体，以及 `Delete` 删除实体（自动阻止删除最后一个活动 Camera）；创建与删除均记录为可 Undo/Redo 命令。
3. **Inspector**：实时编辑选中实体的：
   - **Transform**：`Translation`、欧拉角 `Rotation (deg)`、`Scale`（连续拖拽释放后合并为单次 Undo 事务）；
   - **Directional Light**：`Active`、`Direction`、`Color`、`Intensity`；
   - **Sky Atmosphere**：`Active`、`Sky Luminance`、`Sun Disc Intensity`、`Mie Anisotropy`、`Atmosphere Height (km)`、`Rayleigh Scattering`、`Mie Scattering`、`Ground Albedo`（实时更新天空背景并在 `SkyLight` 处于 `CaptureAtmosphere` 模式时联动重烘 IBL）；
   - **Sky Light (IBL)**：`Active`、`Source Mode`（`Capture Atmosphere` / `Specified Color`）、`Tint Color`、`Intensity`、`Lower Hemisphere`（实时重烘 Split-Sum IBL 辐照度与 GGX 预滤波环境贴图，释放后合并为单次 Undo 事务）；
   - **Camera**：`Active`、`Vertical FOV (deg)`、`Near Plane`、`Far Plane`、`Priority`；
   - **Mesh & PBR Material**：显示只读 Mesh / Material UUID，并支持实时调节 `Base Color`、`Metallic`、`Roughness`、`Normal Scale`、`Occlusion`、`Emissive`（按在途帧槽更新实例的 48 字节 UBO，不重传纹理，释放后记录单次 Undo 事务），提供 `Reset to Asset Defaults` 一键复位（同样可 Undo）。
4. **Content / Assets**：展示资产来源、放置材质和资产列表，通过 `Details` 查看场景路径、发布代 UUID 和 GPU 纹理上传计数，内置 F5 / F6 / F7 快捷按钮。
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
| **`Ctrl+N` / `Ctrl+O`** | 新建场景 / 打开场景 JSON |
| **`Ctrl+S`** | 保存当前文档，样例和未命名文档先选路径 |
| **`Ctrl+Shift+S`** | 另存为并切换保存目标 |
| **`F5`** | 重新加载当前活动场景 |
| **`F6`** | 刷新已发布资产代（`current.json`） |
| **`F8`** | 开始或停止试运行 |
| **`Esc`**（运行时） | 停止并返回作者场景 |
| **`F7`** | 后台编译并热预览 `BasePassPS.lsf` |
