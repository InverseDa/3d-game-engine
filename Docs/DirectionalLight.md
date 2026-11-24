# 单方向光样例

在仓库根目录构建 Win64 Debug Game。Builder 将两个内容样例分别暂存到可执行程序旁的 `DemoContent` 和 `DirectionalLightContent`。运行下列命令查看光照样例。

```powershell
Engine/Builder/LimitlessBuilder.bat build --target Limitless --platform Win64 --config Debug --type Game
Engine/Builder/LimitlessBuilder.bat build --target SceneTool --platform Win64 --config Debug --type Program
$gameRoot = (Resolve-Path 'Engine/Binaries/Win64/Debug/Limitless/Game').Path
$lightContent = Join-Path $gameRoot 'DirectionalLightContent'
$tool = (Resolve-Path 'Engine/Binaries/Win64/Debug/SceneTool/Program/SceneTool.exe').Path
& $tool check "$lightContent/Scene.json" Game "$lightContent/Assets"
$env:LIMITLESS_DEMO_CONTENT = $lightContent
try {
    Start-Process -FilePath "$gameRoot/LimitlessGame.exe" -WorkingDirectory (Get-Location).Path -Wait
} finally {
    Remove-Item Env:LIMITLESS_DEMO_CONTENT
}
```

源文件在 [DirectionalLight](../Engine/Content/Examples/DirectionalLight) 中。按 UUID `8a0a5d74-17ef-48e0-a46b-f7105518e707` 找到方向光，编辑 `directionalLight` 的世界传播方向、线性颜色、强度和启用状态。修改源文件后重新构建。也可以复制暂存的 Scene.json，在副本中修改、运行同一个 `SceneTool check`，再用 `LIMITLESS_DEMO_SCENE` 指向副本绝对路径。用 `LIMITLESS_DEMO_SAVE_SCENE` 保存到另一个路径并重启，可检查作者光源数据和画面。

## 取样位置

初始相机在 `(0,0,4)`，垂直视场角为 60°。令 `s = 客户区高度 / (8 × tan(π/6))`。各块中心的像素坐标是 `(宽度/2 + x × s, 高度/2 - y × s)`。参考颜色为经 Cook-Torrance GGX PBR（默认金属度 0、粗糙度 1、受 AO 调制的轻量半球环境填充）、`R16G16B16A16_FLOAT` HDR `SceneColor` 与 `ACESFit` ToneMapping 映射后的 8 位 RGB，每通道容差 ±3。

| (x,y) | 内容 | 初始光照 |
| --- | --- | --- |
| (−1.4, 0.7) | 白材质、+Z 法线 | (86,53,31) |
| (0, 0.7) | 白材质、+X 法线 | (11,4,1) |
| (1.4, 0.7) | 白材质、−Z 法线 | (11,4,1) |
| (−1.4, −0.7) | 128 灰贴图、+Z 法线 | (23,11,4) |
| (0, −0.7) | (1,0,1) 作者法线、(2,1,1) 缩放 | (80,49,28) |
| (1.4, −0.7) | 无法线旧网格、白材质 | (206,206,206) |

反转 `direction` 可交换上排左右面的亮暗。将强度设为 0，受光网格为黑 `(0,0,0)`（无环境填充泄漏）。停用灯后，白材质和灰贴图恢复无灯基色经 `ACESFit` 映射的值（`(206,206,206)` 与 `(104,104,104)`）。将方向光强度提高至 `8.0`（颜色 `[1, 0.5, 0.25]`）时，HDR `SceneColor` 完整保留 `> 1.0` 辐射度，经 `ACESFit` 平滑滚降后 `(−1.4, 0.7)` 参考颜色为 `(242,222,196)`。默认的 [纹理样例](TextureSampling.md) 可用于回归无灯输出和 11 个历史取样点。

## Win64 Debug 验收记录

- RTX 4070 Ti（Vulkan 1.4.341）上，样例的 6 个初始 Cook-Torrance PBR + ACESFit 取样点及默认纹理场景的 11 个无灯取样点均与理论值误差 ≤ 3（6 个受光点实测误差为 0）；启用方向光高光测试（`intensity = 8.0`，颜色 `[1, 0.5, 0.25]`）时，`(−1.4, 0.7)` 实测 `(242,222,196)`，与理论值完全一致，验证 HDR 保留与单次硬件 sRGB 编码无双重 Gamma。
- 零强度 `(0,0,0)`、停用恢复无灯基色、非均匀缩放法线变换、窗口 resize / 最小化恢复（纹理上传数保持不变）均通过。验收进程启用了 Khronos 验证层，验证错误为 0。
