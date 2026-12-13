# Limitless Engine 项目总览

Limitless Engine 使用 C++17 和 Vulkan。当前可以在 Win64 上构建桌面编辑器、独立游戏样例、两个内容工具和 C++ 测试程序。编辑器默认打开 Lantern，独立游戏默认打开 Demo。

[现阶段架构图](Architecture.md) 说明 Editor 与 Game 的装配、逐帧数据流、渲染管线和模块依赖。也可以在浏览器中打开[交互式架构图](Architecture/current-architecture.html)，分别查看 World 快照、内容导入和资源生命周期。

## 从 Win64 Debug 开始

在仓库根目录运行以下 PowerShell 命令。构建需要 Node.js 22.6 或更高版本、Ninja、MSVC、Windows SDK 和 Vulkan 着色器工具。`LIMITLESS_BUILDER_NODE` 可以指定 `node.exe` 的绝对路径。

```powershell
$builder = '.\Engine\Builder\LimitlessBuilder.bat'
& $builder build --target Limitless --platform Win64 --config Debug --type Editor
.\Engine\Binaries\Win64\Debug\Limitless\Editor\LimitlessEditor.exe
```

在 Editor 里通过 `File → Open Sample` 切换 Lantern、SolidGeometry、DirectionalLight 和 Demo。Lantern 可以用来检查木柱纹理、灯笼自发光、地面投影、天空和选中物体的 Gizmo。编辑前请先看[场景保存范围](Editor.md)和[独立作者场景的创建方法](GltfImport.md)。

在同一 PowerShell 会话中可继续构建其余目标。修改内容编解码后，单独构建两个 Program 可以确保手动检查使用的是当前版本的工具。

```powershell
& $builder build --target Limitless --platform Win64 --config Debug --type Game
& $builder build --target SceneTool --platform Win64 --config Debug --type Program
& $builder build --target AssetImport --platform Win64 --config Debug --type Program
& $builder build --target LimitlessTests --platform Win64 --config Debug --type Test
.\Engine\Binaries\Win64\Debug\LimitlessTests\Test\LimitlessTestsDebug.exe
```

`Engine/Binaries/Win64/Debug/Limitless/Game/LimitlessGame.exe` 使用旁边的 `Shaders` 和样例内容目录。用 Game 运行 Lantern 时，按 [glTF 预览步骤](GltfImport.md)读取 `current.json`，将 `LIMITLESS_DEMO_CONTENT` 指向对应的 `generations/<UUID>`。

## 代码和数据在哪里

| 目录 | 入口与职责 |
|---|---|
| `Engine/Builder` | LimitlessBuilder 读取各模块 `Build.ts`，生成构建图，执行内容导入、Shader 编译和反射代码生成。详见[构建系统](BuildSystem.md)。 |
| `Engine/Source/Runtime` | [Launch](Launch.md) 选择应用工厂，[Application](Application.md) 驱动帧循环，WorldRenderer 提取快照，[Renderer](Renderer.md) 通过 RFG 和 RHI 绘制。 |
| `Engine/Source/Editor` | EditorCore 管理会话、命令和视口交互。EditorView 负责窗口、面板和 ImGui 适配。 |
| `Engine/Source/Programs` | [AssetImport](AssetImport.md) 编码资产，SceneTool 无窗口校验场景、层级和引用。 |
| `Engine/Source/Tests/BuilderTests` | `LimitlessTests` 的 C++ 契约和回归测试。Builder 的 TypeScript 测试位于 `Engine/Builder/Tests`。 |
| `Engine/Content/Examples` | 受版本控制的源资产、导入清单和场景。参见[场景格式](SceneFormat.md)和[资产格式](AssetFormat.md)。 |
| `Engine/Shaders` | 渲染 Pass、着色模型、公共函数和绑定契约。 |
| `Engine/Source/ThirdParty` | 外部依赖和构建描述。 |

Windows 运行 `GenerateProject.bat` 生成仓库根目录的 `LimitlessEngine.sln`。macOS 运行 `./GenerateProject.sh` 生成 `LimitlessEngine.xcodeproj`。`Engine/Binaries` 和 `Engine/Intermediate` 存放可重建的输出。

## 代码约定

[ADR-0001](ADR/0001-modern-cpp-core-types-and-containers.md) 定义标准库和第三方互操作边界。通用容器位于 `LE`，数学工具位于 `LE::Math`。在 `Engine/Builder` 中运行 `npm test` 可执行单元测试和 [C++ 治理扫描](CppGovernance.md)，`npm run test:integration` 执行集成测试。

已落地的 allocator、containers、String 契约见 [Core allocation and containers](CoreContainers.md)；
跨 DLL creator-side destruction、`UniquePtr`/`SharedPtr`/`WeakPtr` 与 `Function` 规则见
[Core ownership and callable utilities](CoreOwnership.md)。

引擎采用 **Unreal Engine (UE) 风格** 命名规范，核心规则如下：

| 前缀 | 含义 | 示例 |
|------|------|------|
| `F` | 普通 native/value/RAII 类型（非 tracing GC） | `FNonCopyable`、`FPlatformWindow`、`FRHIBuffer` |
| `L` | 未来 managed lifecycle / tracing GC 对象 | 暂不随意新增 |
| `T` | **Template** (模板类 / 泛型) | `TVulkanResourceBase` |
| `E` | **Enum** (枚举类型) | `ERHIPlatform`、`EPixelFormat`、`EQueueType` |
| `I` | Interface (接口) | `IApplication`、`IRenderPass` |

其中 `F` 表示不参与未来 tracing GC 的普通 native/value/RAII 类型；`L` 保留给将来受
managed lifecycle/GC 契约机械约束的对象。P0 保留既有类型、函数、成员、常量和布尔命名，
基础设施迁移不夹带 cosmetic rename。

### 变量与函数

- 函数名和普通变量名默认使用大驼峰（PascalCase），每个单词首字母大写。局部变量、成员和形参都遵循这一约定，例如 `FrameIndex`、`TickState` 和 `OutFlushResult`。
- `bool` 变量在大驼峰名称前加小写 `b`，包括局部变量、成员和形参，例如 `bTransformsUpdated`、`bActive` 和 `bEnabled`。
- 返回 `bool` 的函数仍按函数命名，例如 `IsValid()` 和 `HasTransform()`。

### 其他约定

- 类型别名：使用 `int8`、`int32`、`uint32`、`float32` 等明确位宽的别名。
- 宏命名：全大写 + 下划线，如 `LE_SMALL_NUMBER`、`LE_KINDA_SMALL_NUMBER`。
- 模块 API 宏：由构建系统自动生成，格式为 `[MODULE_NAME]_API` (如 `CORE_API`、`RHI_API`)。
- 文件/目录：模块内按 `Public/` 与 `Private/` 分离接口与实现；头文件按子系统分目录存放 (如 `RHI/`、`Renderer/`)。
