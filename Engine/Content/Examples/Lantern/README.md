# Lantern import sample

The Lantern model and its four PBR textures are from Khronos glTF Sample Assets at commit `e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea`. Microsoft and sbtron created the model. The copied model files are CC0-1.0. The upstream license document is included under CC-BY-4.0. [Versioned source and credits](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Lantern) · [License](Upstream-LICENSE.md)

| Upstream file | SHA-256 |
| --- | --- |
| `glTF/Lantern.gltf` | `2106fea76c458caf43078c34ae7da7016cedd1f22e6f4badf94590be590f53d6` |
| `glTF/Lantern.bin` | `ef0e2e89e4b14ff9035b43867a16dc3218569b29363ccb16b283b86f1dc50eb0` |
| `glTF/Lantern_baseColor.png` | `a2d6aa660f0b9ce46b3863e955248454e73be96063218b799af9f750e0f7be71` |
| `glTF/Lantern_roughnessMetallic.png` | `01b8105756fd86f13e66602f85ee03e7e5daf22a8531f32bef8bbe678cf38cf6` |
| `glTF/Lantern_normal.png` | `3318a4d3bef8be53c192d87b7401145493774126c54a22e50e1269f9476065fa` |
| `glTF/Lantern_emissive.png` | `eafa6390501d537f5bbcf92c64ad1c39d2493aef4508e9cc9d537771efe8bad7` |

The sample imports all four PBR maps (BaseColor, MetallicRoughness, Normal, Emissive) together with authored vertex tangents (`TANGENT`) while keeping `Lantern.gltf`'s exact bytes for the manifest digest.

`PreviewRig.json` adds a placement parent, a ground plane, a camera, a directional light, a sky atmosphere and a sky light. The imported root `0694e55a-83ec-48fe-848b-b73a76ff0104` is a convenient entity to move when checking F5 and the ground shadow.

## Win64 PBR acceptance

Verified on Win64 Debug Vulkan (RTX 4070 Ti, Vulkan 1.4.341, Khronos validation layer enabled, 0 validation errors):
- Uploads 4 authored 2048×2048 PBR textures at publication (`BaseColor` and `Emissive` as `R8G8B8A8_SRGB`; `MetallicRoughness` and `Normal` as `R8G8B8A8_UNORM` with per-mip normal re-normalization) plus built-in 1×1 fallbacks.
- Renders Cook-Torrance GGX metal/wood shading, TBN normal detail, HDR emissive lantern glass, and 3×3 PCF ground shadow cleanly in both `LimitlessGame.exe` and `LimitlessEditor.exe` (including detached standalone packages without `VULKAN_SDK` or source checkout).
- Live Editor preview verified in a single session: F7 hot-reloading indirect include `Engine/Shaders/Shading/PBR.lsi`, compile-error diagnostics with remapped `Shading/PBR.lsi` path, Set 1 ABI mismatch rejection (`t2 -> t7`), recovery, F5 scene reload, and F6 generation refresh preserving the active preview shader.
