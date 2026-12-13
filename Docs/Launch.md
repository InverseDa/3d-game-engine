# Launch 模块

`Launch.cpp` 通过 `WinMain` 或 `main` 进入 `LE::GuardedMain`。`Build.ts` 按目标选择应用工厂，两个产品共用 [FEngineLoop](Application.md) 和日志生命周期。

| 目标 | `LIMITLESS_EDITOR_TARGET` | Launch 的直接依赖 | 工厂 |
|---|---|---|---|
| Editor | `1` | Core、EditorView | `CreateEditorApplication()` |
| Game | `0` | Core、DemoApplication | `CreateDemoApplication()` |

```text
WinMain / main
    -> GuardedMain
    -> LE_INIT
    -> CreateEditorApplication / CreateDemoApplication
    -> FEngineLoop::Initialize
       -> RegisterModules / dependency validation / StartupAll
       -> IApplication::Initialize
    -> while FEngineLoop::Tick == Continue
    -> FEngineLoop::Shutdown
    -> destroy FApplicationPtr through the creating module
    -> LE_SHUTDOWN
```

`GuardedMain` 持有 `FApplicationPtr`，引擎循环只借用应用。工厂创建失败或 `Initialize` 失败时返回 `-1`。只要应用已创建，即使初始化失败也会调用 `Shutdown`。成功运行并退出循环时返回 `0`。

窗口、输入、场景和渲染资源由各应用及其依赖模块管理。参见[应用装配和帧流程](Architecture.md)与[编辑器操作](Editor.md)。
