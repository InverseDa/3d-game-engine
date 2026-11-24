# Renderer HDR and PostProcess Specification Delta

## Purpose

让默认场景渲染管线在浮点线性 HDR `SceneColor` 中保留超过 1.0 的光照动态范围，并通过统一的 `PostProcess` 通道执行 ACESFit 色调映射，稳定输出到展示用 sRGB BackBuffer。

## ADDED Requirements

### Requirement: Render scene color into an HDR linear target

BasePass SHALL 将线性空间着色结果输出至 `R16G16B16A16_FLOAT` 格式的离屏 `SceneColor` 纹理，不在线性着色阶段执行 LDR 硬截断。窗口尺寸变化时 SHALL 以相同格式重建离屏目标并在旧提交帧完成后切换。

#### Scenario: Preserve HDR radiance above 1.0 before post-processing

- **WHEN** 场景中启用强度大于 1.0 的方向光照亮受光表面并经 BasePass 写入 `SceneColor`
- **THEN** BasePass 不对线性辐射率做 `[0, 1]` 硬裁剪，由后续 `PostProcess` 通道统一完成高光压缩

#### Scenario: Rebuild HDR SceneColor across resize

- **WHEN** 应用在渲染多帧后调整窗口尺寸或从最小化恢复
- **THEN** Renderer 重建匹配新尺寸的 `R16G16B16A16_FLOAT` `SceneColor` 与深度附件，且不重建材质 GPU 纹理缓存

### Requirement: Tone map HDR SceneColor in PostProcess

`PostProcess` 通道 SHALL 读取 HDR `SceneColor`，在线性空间应用 ACESFit 色调映射并将 `[0, 1]` 线性结果输出至 sRGB BackBuffer（由硬件完成线性到 sRGB 编码），不重复执行软件 gamma 编码。即使当前帧零可见网格，`PostProcess` SHALL 仍输出清屏后的色调映射结果。

#### Scenario: Apply ACESFit tone mapping from HDR to sRGB BackBuffer

- **WHEN** `PostProcess` 采样 HDR `SceneColor`（含正常亮度与超过 1.0 的高光区域）并写入 `B8G8R8A8_SRGB` BackBuffer
- **THEN** 输出像素与线性 ACESFit 曲线及单次硬件 sRGB 编码参考值一致，高光平滑滚降且无双重 gamma 偏亮

#### Scenario: Run PostProcess with zero visible meshes

- **WHEN** 当前渲染快照不包含可见网格
- **THEN** BasePass 仍清除 HDR `SceneColor` 与深度，RFG 推导 `RenderTarget -> ShaderResource` 屏障，`PostProcess` 正常输出清屏色至 BackBuffer

#### Scenario: Reject mismatched PostProcess target configuration

- **WHEN** `PostProcess` 配置中的 `SceneColor` 不是 `R16G16B16A16_FLOAT`、缺少采样用途，或管线输出格式与 BackBuffer 视图不匹配
- **THEN** 管线预检拒绝生成执行计划，不向 GPU 提交无效绘制
