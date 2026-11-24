# BasePass 纹理内容验收

在 [Imports.json](../Engine/Content/Examples/AssetImport/Imports.json) 中查看可编辑源及其持久 ID。默认场景从左到右绘制四块内容：

| 画面 | 源和预期 |
|---|---|
| 无乘色的 2×2 | `TextureQuad.obj`、`TextureCorners.material`、`TextureCorners.ppm` |
| M1 纯色三角形 | v1 `Triangle.obj`、`WarmOrange.material` |
| M1 纹理 | `TextureBlue.material` 引用 M1 `Palette.ppm` |
| 乘色后的 2×2 | `TextureTint.material` 对同一张 `TextureCorners.ppm` 施加 0.25 线性 RGB 乘数 |

编辑源文件，再用 [内容工作流](M1ContentWorkflow.md) 的命令重建。单个资产可用 `AssetImport --check` 验证语法和可编码性，`SceneTool check` 用暂存目录中的 cooked 文件进一步检查实体引用和 UV。材质可添加单行 `base-color-texture <UUID>`，场景继续保存 Mesh 和 Material UUID。纹理的 sRGB 值在着色器采样时解码为线性值，BasePass 渲染到 `R16G16B16A16_FLOAT` HDR `SceneColor`，再由 `PostProcessPass` 应用 Stephen Hill `ACESFit` ToneMapping 输出线性值到 sRGB BackBuffer（硬件单次 sRGB 编码）。贴图在 CPU 线性空间通过 2×2 盒式滤波生成完整 Mipmap 链，使用三线性过滤、受设备上限约束的各向异性过滤（上限 8x）、clamp-to-edge 和不透明输出。

可以在有效场景启动后测试一次失败的替换。先将样例 `Scene.json` 复制到工作目录，把首个贴图实体的 mesh 改成无 UV 的 `62fdc991-27a8-4a81-a077-647b47fd1f7b`，再把副本绝对路径传给 `LIMITLESS_DEMO_NEXT_SCENE`。首帧呈现后 Demo 尝试替换，日志应定位到实体和 Mesh/Material ID，随后输出 `Presented the preserved scene with 2 texture uploads.`。退出后可移除该环境变量。

## Win64 Debug 像素基准

在客户区截图的色块内部采样，避开边缘。以下目标为经过 `ACESFit` ToneMapping 与硬件 sRGB 编码后的 8 位 RGB，每通道允许 ±3。使用默认相机和 z=0 网格时，可用 `s = 客户区高度 / (6 × tan(π/6))` 将世界坐标换算到像素。x 取该物体中心 ±0.25，y 取 ±0.25，屏幕原点在左上。纯色三角形在物体中心下方 0.1 处采样。

| 区域 | 左上 | 右上 | 左下 | 右下 |
|---|---|---|---|---|
| 无乘色的 2×2 | 216,0,9 | 0,101,0 | 0,0,204 | 209,206,64 |
| 0.25 线性乘色 | 100,0,0 | 0,32,0 | 0,0,105 | 113,113,0 |

M1 纯色预期为 211,143,83，M1 纹理左右色块为 6,8,0 和 98,33,163。RTX 4070 Ti（Vulkan 1.4.341）上的 1280×720 客户区截图中，上述 11 个像素全部落在 ACESFit 理论参考值的 ±3 容差内（无乘色 2×2 实测 216,0,12 / 0,100,0 / 0,0,204 / 209,206,64；0.25 乘色实测 99,0,1 / 0,32,0 / 0,0,105 / 113,113,0；纯色三角形 211,143,83；M1 纹理 7,8,1 与 97,33,163）。窗口尺寸变化以及最小化/恢复后，纹理上传计数保持为 2，启用 Khronos 验证层时验证错误为 0 并正常退出。测试进程通过 `DISABLE_VULKAN_OW_OBS_CAPTURE=1` 禁用了本机的第三方 Overwolf 捕获层。
