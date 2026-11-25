#pragma once

#include "Containers/Array.h"
#include "Containers/String.h"
#include "Renderer/RenderAssets.h"
#include "Scene/Scene.h"
#include "World/World.h"

namespace LE
{

enum class EEditorCommandKind : uint8
{
    Transform = 0,
    DirectionalLight,
    Camera,
    CreateEntity,
    DeleteEntity,
    MaterialPBR,
    SkyAtmosphere,
    SkyLight,
};

struct FEditorEntitySnapshot
{
    FSceneEntityId Id;
    FSceneEntityId ParentId;
    bool bHasTransform = false;
    FTransform Transform;
    bool bHasMesh = false;
    FWorldMeshComponent Mesh;
    bool bHasCamera = false;
    FWorldCameraComponent Camera;
    bool bHasDirectionalLight = false;
    FWorldDirectionalLightComponent DirectionalLight;
    bool bHasSkyAtmosphere = false;
    FWorldSkyAtmosphereComponent SkyAtmosphere;
    bool bHasSkyLight = false;
    FWorldSkyLightComponent SkyLight;
};

struct FEditorUndoCommand
{
    EEditorCommandKind Kind = EEditorCommandKind::Transform;
    String Description;
    FSceneEntityId EntityId;

    FTransform BeforeTransform;
    FTransform AfterTransform;
    FWorldDirectionalLightComponent BeforeLight;
    FWorldDirectionalLightComponent AfterLight;
    FWorldCameraComponent BeforeCamera;
    FWorldCameraComponent AfterCamera;
    FWorldSkyAtmosphereComponent BeforeSkyAtmosphere;
    FWorldSkyAtmosphereComponent AfterSkyAtmosphere;
    FWorldSkyLightComponent BeforeSkyLight;
    FWorldSkyLightComponent AfterSkyLight;
    FMaterialPBRFactors BeforePBR;
    FMaterialPBRFactors AfterPBR;
    FEditorEntitySnapshot EntitySnapshot;
};

// Pure C++ bounded command-pattern undo/redo stack owned by EditorCore.
class EDITORCORE_API FEditorCommandHistory final : public FNonCopyable
{
public:
    explicit FEditorCommandHistory(std::size_t InMaxEntries = 128) noexcept;

    void Push(FEditorUndoCommand Command) noexcept;
    void Clear() noexcept;

    bool CanUndo() const noexcept { return Cursor > 0; }
    bool CanRedo() const noexcept { return Cursor < Entries.Size(); }
    std::size_t GetUndoCount() const noexcept { return Cursor; }
    std::size_t GetRedoCount() const noexcept { return Entries.Size() - Cursor; }

    StringView GetUndoDescription() const noexcept;
    StringView GetRedoDescription() const noexcept;

    const FEditorUndoCommand* StepUndo() noexcept;
    const FEditorUndoCommand* StepRedo() noexcept;

private:
    Array<FEditorUndoCommand> Entries;
    std::size_t Cursor = 0;
    std::size_t MaxEntries = 128;
};

} // namespace LE
