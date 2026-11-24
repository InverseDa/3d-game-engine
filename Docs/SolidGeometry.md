# 立体几何样例

这个场景包含带贴图的箱体、立柱和地面。箱体和立柱共用一个封闭三角网格，每面有独立的法线和 UV。箱体的三轴缩放与旋转用于检查遮挡、纹理接缝和受光。样例的 OBJ、PPM、材质和场景 JSON 都在 [SolidGeometry](../Engine/Content/Examples/SolidGeometry)。

## 启动和编辑

Win64 Game 和 Editor 会把样例暂存到各自的 `SolidGeometryContent`。在仓库根目录构建 Game 和 SceneTool，再运行下面的命令。

```powershell
$gameRoot = (Resolve-Path 'Engine/Binaries/Win64/Debug/Limitless/Game').Path
$solidContent = Join-Path $gameRoot 'SolidGeometryContent'
$tool = (Resolve-Path 'Engine/Binaries/Win64/Debug/SceneTool/Program/SceneTool.exe').Path
& $tool check --json "$solidContent/Scene.json" Game "$solidContent/Assets"
$previousContent = $env:LIMITLESS_DEMO_CONTENT
try {
    $env:LIMITLESS_DEMO_CONTENT = $solidContent
    Start-Process -FilePath "$gameRoot/LimitlessGame.exe" -WorkingDirectory (Get-Location).Path -Wait
} finally {
    $env:LIMITLESS_DEMO_CONTENT = $previousContent
}
```

用 WASD 和右键转向绕看箱体。初始相机同时看到箱体的顶部和侧面，移动后可检查箱体的轮廓、地面遮挡和各面的贴图。要编辑并在运行中按 F5 重载，可用 `LIMITLESS_DEMO_SCENE` 指向场景副本，操作与 [场景预检及重载](M1ContentWorkflow.md#预检并重载正在运行的场景) 相同。

## 方向光阴影取样

初始相机在 `(0, 3.2, 6.3)`，向下俯视 23°，垂直视场角为 50°。立柱在 `(8, 1.8, 0.2)`，高 3.6。光线沿 `(-1.8, -1, -0.4)` 传播。立柱完全位于初始 16:9 画面的右侧，地面上的投影落在画面内。表格坐标以客户区左上角为原点，适用于初始 1280×720 视口。

| 地面测点 | 世界坐标 | 客户区像素 | 初始预期 |
| --- | --- | --- | --- |
| 立柱投影内部 | `(2.1, 0, -1.11)` | `(841, 365)` | 遮光 |
| 同一材质的受光处 | `(2.1, 0, 0.10)` | `(873, 418)` | 受光 |

立柱实体的 UUID 是 `96e540d4-209d-47be-8be0-08d14fb5ef02`。在场景副本中将它的平移 `z` 从 `0.2` 改为 `1.6` 并重载，两个位置的预期亮暗会互换，立柱仍在视野外。

## Win64 验收

初始场景有两个主相机可见网格。在 RTX 4070 Ti（Vulkan 1.4.341、1280×720）上启用 Cook-Torrance GGX PBR（含轻量半球环境填充）、HDR `SceneColor`、`ACESFit` ToneMapping 与 3×3 PCF 软阴影后，两个地面取样点分别测得 RGB `(28,31,32)`（本影）和 `(83,89,91)`（受光处），贴图表面呈三线性/各向异性平滑过滤且阴影边缘柔化。移动屏幕外立柱后两点亮暗互换，相机移动及窗口变化后一致。

RFG 依次执行 `ShadowDepth → BasePass → PostProcessPass`。每个在途帧槽有独立的 1024×1024 深度图，使用硬件比较采样器（`SamplerComparisonState` + `SampleCmpLevelZero`）执行 3×3 PCF 软阴影过滤与固定接收深度偏移。图形验收进程正常退出，Vulkan 验证错误为零。

## 从独立目录运行

在 Win64 构建 Game 时，Builder 使用 Vulkan SDK 或 PATH 中的 `glslangValidator` 生成 `Shaders/Vulkan/*.spv`。Game 从 EXE 所在目录读取这些产物。

要做一个双击即可打开立体样例的目录，在仓库根目录运行以下命令。

```powershell
$game = (Resolve-Path 'Engine/Binaries/Win64/Debug/Limitless/Game').Path
$pack = Join-Path (Get-Location).Path ('Engine/Intermediate/SolidPreview-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $pack | Out-Null
Copy-Item -LiteralPath "$game/LimitlessGame.exe" -Destination $pack
Copy-Item -LiteralPath "$game/Shaders" -Destination $pack -Recurse
Copy-Item -LiteralPath "$game/SolidGeometryContent" -Destination "$pack/DemoContent" -Recurse
Start-Process -FilePath "$pack/LimitlessGame.exe" -WorkingDirectory $pack
```

该目录可复制到源码树之外。运行机器需要可用的 Vulkan 驱动和加载器。启动时若有字节码缺失或损坏，可在工作目录的 `Firefly.log` 查看对应路径。
