# Dear ImGui (`v1.91.9-docking`)

Pinned upstream release: `https://github.com/ocornut/imgui/tree/v1.91.9-docking` (MIT License, see [LICENSE.txt](LICENSE.txt)).

Only the core library headers and implementation files are vendored here. Platform and rendering backends (`imgui_impl_*`) are intentionally excluded: `EditorView` bridges `Platform` events and translates `ImDrawData` to `Renderer`'s backend-neutral `FCanvasPass`. `ImGui` is built only for `TargetType.Editor` as a static library consumed solely by `EditorView`.
