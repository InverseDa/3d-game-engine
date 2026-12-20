#pragma once

#include "Containers/Array.h"
#include "Containers/String.h"
#include "Reflection/ReflectionTypes.h"
#include "Renderer/RenderAssets.h"
#include "Scene/Scene.h"
#include "World/World.h"

namespace LE
{

enum class EEditorEditMode : uint8
{
    Single,
    Continuous,
};

// Reflected controls distinguish adjacent gestures within the same component.
// Existing whole-component callers (including the Gizmo) use an empty property.
struct FEditorEdit
{
    EEditorEditMode Mode;
    FPropertyId Property;
    StringView Label;

    FEditorEdit(EEditorEditMode InMode, FPropertyId InProperty = {}, StringView InLabel = {}) noexcept
        : Mode(InMode), Property(InProperty), Label(InLabel) {}
};

enum class EEditorComponentKind : uint8
{
    Camera,
    DirectionalLight,
    SkyAtmosphere,
    SkyLight,
    Mesh,
};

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
    AddComponent,
    RemoveComponent,
    ReplaceMesh,
    RenameEntity,
    ReparentEntity,
    DuplicateSubtree,
};

struct FEditorEntitySnapshot
{
    FSceneEntityId Id;
    String Name;
    FSceneEntityId ParentId;
    Array<FSceneEntityId> ChildIds;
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

struct EDITORCORE_API FEditorUndoCommand
{
    EEditorCommandKind Kind = EEditorCommandKind::Transform;
    String Description;
    FSceneEntityId EntityId;
    FPropertyId Property;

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
    FMaterialOverrides BeforePBR;
    FMaterialOverrides AfterPBR;
    // Structural commands use only the affected component of EntitySnapshot.
    FEditorEntitySnapshot EntitySnapshot;
    EEditorComponentKind ComponentKind = EEditorComponentKind::Camera;
    bool bAddedTransform = false;
    FWorldMeshComponent ReplacementMesh;

    String BeforeName;
    String AfterName;
    FSceneEntityId BeforeParent;
    FSceneEntityId AfterParent;
    bool bAddedParentTransform = false;
    Array<FEditorEntitySnapshot> Copies;

    uint64 BeforeRevision = 0;
    uint64 AfterRevision = 0;
    bool HasChanges() const noexcept;
};

// Pure C++ bounded command-pattern undo/redo stack owned by EditorCore.
class EDITORCORE_API FEditorCommandHistory final : public FNonCopyable
{
public:
    explicit FEditorCommandHistory(std::size_t InMaxEntries = 128) noexcept;

    // Reserve before mutating the scene. Only record after a successful write.
    bool TryPrepare(EEditorCommandKind Kind, FSceneEntityId Id, FEditorEdit Edit) noexcept;
    void Record(FEditorUndoCommand&& Command, EEditorEditMode Mode) noexcept;
    void FinishEdit() noexcept;
    void MarkSaved() noexcept;
    bool IsDirty() const noexcept;
    void Clear() noexcept;

    bool CanUndo() const noexcept { return Cursor > 0; }
    bool CanRedo() const noexcept { return Cursor < Entries.Size(); }
    std::size_t GetUndoCount() const noexcept { return Cursor; }
    std::size_t GetRedoCount() const noexcept { return Entries.Size() - Cursor; }

    StringView GetUndoDescription() const noexcept;
    StringView GetRedoDescription() const noexcept;

    const FEditorUndoCommand* PeekUndo() const noexcept;
    const FEditorUndoCommand* PeekRedo() const noexcept;
    void CommitUndo() noexcept;
    void CommitRedo() noexcept;

private:
    void Push(FEditorUndoCommand&& Command) noexcept;

    FEditorUndoCommand Pending;
    uint64 CurrentRevision = 0;
    uint64 SavedRevision = 0;
    uint64 NextRevision = 0;
    Array<FEditorUndoCommand> Entries;
    std::size_t Cursor = 0;
    std::size_t MaxEntries = 128;
};

} // namespace LE
