#include "EditorCore/EditorSession.h"

#include "Logger/Log.h"
#include "Templates/Move.h"

namespace LE
{
LE_DECLARE_LOG_CATEGORY_EXTERN(LogEditor);

namespace
{

template <typename Snapshot, typename Operation>
bool VisitComponent(FWorld& World, EEditorComponentKind Kind, Snapshot& Data, Operation Apply) noexcept
{
    switch (Kind)
    {
    case EEditorComponentKind::Camera: return Apply(World.GetCameraComponents(), Data.Camera);
    case EEditorComponentKind::DirectionalLight: return Apply(World.GetDirectionalLightComponents(), Data.DirectionalLight);
    case EEditorComponentKind::SkyAtmosphere: return Apply(World.GetSkyAtmosphereComponents(), Data.SkyAtmosphere);
    case EEditorComponentKind::SkyLight: return Apply(World.GetSkyLightComponents(), Data.SkyLight);
    case EEditorComponentKind::Mesh: return Apply(World.GetMeshComponents(), Data.Mesh);
    }
    return false;
}

} // namespace

bool FEditorSession::ValidateRenderState(bool bFollowCamera) noexcept
{
    FWorldRenderSnapshotBuildContext Context;
    Context.ViewportWidth = 1280;
    Context.ViewportHeight = 720;
    FWorldRenderSnapshot Preview;
    FWorldRenderSnapshotBuildReport Report;
    if (WorldRenderer.BuildSnapshot(Scene->GetWorld(), *GetAssetRegistry(), Context, Preview, &Report) != EWorldRenderSnapshotBuildResult::Success)
    {
        const char* Reason = "Scene cannot be rendered";
        switch (Report.Result)
        {
        case EWorldRenderSnapshotBuildResult::InvalidCameraTransform: Reason = "The primary camera requires a rigid transform with unit scale"; break;
        case EWorldRenderSnapshotBuildResult::MissingMeshUV: Reason = "The material requires UV coordinates missing from this mesh"; break;
        case EWorldRenderSnapshotBuildResult::InvalidNormalTransform: Reason = "A lit mesh requires an invertible transform"; break;
        default: break;
        }
        LE_LOG(LogEditor, Warn, "Edit rejected: {} (result {}, mesh {}).", Reason, static_cast<uint32>(Report.Result), Report.MeshIndex);
        return false;
    }

    // Adopt a different primary camera once. Keep free navigation during unrelated edits.
    const auto& Pose = Preview.GetAuthoredPrimaryCameraPose();
    if (bFollowCamera || !(Pose.PrimitiveId == NavigationCameraId))
    {
        NavigationCameraId = Pose.PrimitiveId;
        static_cast<void>(Scene->TryGetEntityId(Pose.Entity, NavigationSceneCameraId));
        CameraNavigation.Start(Pose.CameraToWorld);
    }
    return true;
}

bool FEditorSession::RemoveComponent(FSceneEntityId Id, EEditorComponentKind Kind) noexcept
{
    FEntity Entity;
    if (!Scene || !Scene->TryFindEntity(Id, Entity))
    {
        return false;
    }
    FWorld& World = Scene->GetWorld();
    FEditorUndoCommand Cmd;
    Cmd.Kind = EEditorCommandKind::RemoveComponent;
    Cmd.EntityId = Id;
    Cmd.ComponentKind = Kind;
    auto Capture = [&](auto* Storage, auto& Value) {
        const auto* Current = Storage ? World.GetComponent(*Storage, Entity) : nullptr;
        if (!Current)
        {
            return false;
        }
        Value = *Current;
        return true;
    };
    return VisitComponent(World, Kind, Cmd.EntitySnapshot, Capture) && CommitComponentEdit(Cmd, "Remove Component");
}

bool FEditorSession::CommitComponentEdit(FEditorUndoCommand& Cmd, StringView Description) noexcept
{
    FEntity Entity;
    if (!Scene->TryFindEntity(Cmd.EntityId, Entity))
    {
        return false;
    }
    Cmd.bAddedTransform = Cmd.Kind == EEditorCommandKind::AddComponent &&
                          (Cmd.ComponentKind == EEditorComponentKind::Camera || Cmd.ComponentKind == EEditorComponentKind::Mesh) &&
                          !Scene->GetWorld().HasTransform(Entity);
    if (!PrepareEdit(Cmd, Cmd.Kind, Cmd.EntityId, EEditorEditMode::Single, Description) || !ApplyComponentEdit(Cmd, false))
    {
        return false;
    }
    LE_LOG(LogEditor, Info, "{} on entity {}.", Cmd.Description.Data(), Cmd.EntityId.ToString().Data());
    RecordEdit(Move(Cmd), EEditorEditMode::Single);
    return true;
}

bool FEditorSession::ApplyComponentEdit(const FEditorUndoCommand& Cmd, bool bUndo) noexcept
{
    FEntity Entity;
    if (!Scene->TryFindEntity(Cmd.EntityId, Entity))
    {
        return false;
    }
    FWorld& World = Scene->GetWorld();
    if (!World.IsAlive(Entity) || World.GetTickState() != EWorldTickState::Idle)
    {
        return false;
    }
    if (Cmd.Kind == EEditorCommandKind::ReplaceMesh)
    {
        auto* Mesh = World.GetComponent(*World.GetMeshComponents(), Entity);
        const auto& Previous = bUndo ? Cmd.ReplacementMesh : Cmd.EntitySnapshot.Mesh;
        if (!Mesh || !(Mesh->Mesh == Previous.Mesh) || !(Mesh->Material == Previous.Material))
        {
            return false;
        }
        *Mesh = bUndo ? Cmd.EntitySnapshot.Mesh : Cmd.ReplacementMesh;
        if (ValidateRenderState())
        {
            return true;
        }
        *Mesh = Previous;
        return false;
    }

    const bool bAdd = (Cmd.Kind == EEditorCommandKind::AddComponent) != bUndo;
    if (!bAdd && Cmd.ComponentKind == EEditorComponentKind::Camera && IsLastActiveCamera(Entity))
    {
        LE_LOG(LogEditor, Warn, "Cannot remove the last active camera.");
        return false;
    }
    auto Apply = [&](auto* Storage, const auto& Value) {
        if (!Storage || (World.GetComponent(*Storage, Entity) != nullptr) == bAdd)
        {
            return false;
        }
        if (bAdd)
        {
            if (Cmd.bAddedTransform && (World.HasTransform(Entity) ||
                World.TryAddTransform(Entity, {}) != EComponentMutationResult::Added))
            {
                return false;
            }
            if (World.TryAddComponent(*Storage, Entity, Value) == EComponentMutationResult::Added)
            {
                if (ValidateRenderState())
                {
                    return true;
                }
                World.RemoveComponent(*Storage, Entity);
            }
            if (Cmd.bAddedTransform)
            {
                World.RemoveTransform(Entity);
            }
            return false;
        }

        if (World.RemoveComponent(*Storage, Entity) != EComponentRemoveResult::Removed)
        {
            return false;
        }
        if (ValidateRenderState() && (!Cmd.bAddedTransform || World.RemoveTransform(Entity) == EComponentRemoveResult::Removed))
        {
            return true;
        }
        // Removal leaves the storage capacity available to restore the old component.
        World.TryAddComponent(*Storage, Entity, Value);
        return false;
    };
    return VisitComponent(World, Cmd.ComponentKind, Cmd.EntitySnapshot, Apply);
}

} // namespace LE
