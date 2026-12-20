#include "EditorCore/EditorHierarchy.h"
#include "EditorCore/EditorSession.h"

#include "Containers/HashMap.h"
#include "Logger/Log.h"
#include "Math/MathUtility.h"
#include "Templates/Move.h"

namespace LE
{
LE_DECLARE_LOG_CATEGORY_EXTERN(LogEditor);

bool FEditorHierarchy::Build(const FScene& Scene) noexcept
{
    const auto Entities = Scene.GetEntities();
    const auto& World = Scene.GetWorld();
    FirstRoot = None;
    Nodes.Clear();
    HashMap<FEntity, uint32> Indices;
    if (Entities.Size() > MaxSceneEntities || !Nodes.TryResize(Entities.Size()) || !Indices.TryReserve(Entities.Size()))
    {
        return false;
    }
    for (uint32 Index = 0; Index < Entities.Size(); ++Index)
    {
        if (Indices.TryInsert(Entities[Index], Index) != EHashInsertResult::Inserted) return false;
    }
    for (uint32 Count = static_cast<uint32>(Entities.Size()); Count > 0; --Count)
    {
        const uint32 Index = Count - 1;
        FEntity Parent;
        auto& Node = Nodes[Index];
        if (World.TryGetTransformParent(Entities[Index], Parent) && Parent.IsValid())
        {
            const auto* Found = Indices.Find(Parent);
            if (!Found) return false;
            Node.Parent = *Found;
        }
        auto& Head = Node.Parent == None ? FirstRoot : Nodes[Node.Parent].FirstChild;
        Node.NextSibling = Head;
        Head = Index;
    }
    return true;
}

namespace
{

bool SamePose(const Math::Matrix4f& A, const Math::Matrix4f& B) noexcept
{
    for (uint32 Row = 0; Row < 3; ++Row)
    {
        for (uint32 Column = 0; Column < 4; ++Column)
        {
            const float Value = A(Row, Column);
            const float Actual = B(Row, Column);
            if (!Math::IsFinite(Value) || !Math::IsFinite(Actual) ||
                Math::Abs(Value - Actual) > 1e-4f * Math::Max(1.0f, Math::Abs(Value))) return false;
        }
    }
    return true;
}

// Extract the largest quaternion component first, including rotations close to 180 degrees.
// A reflected basis is represented using one signed scale. Recomposition rejects shear.
bool TryLocalTRS(const Math::Matrix4f& Matrix, FTransform& Out) noexcept
{
    Math::Vector3f Axes[3];
    for (uint32 I = 0; I < 3; ++I)
    {
        Out.Translation[I] = Matrix(I, 3);
        const Math::Vector3f Axis(Matrix(0, I), Matrix(1, I), Matrix(2, I));
        Out.Scale[I] = Axis.Length();
        if (Out.Scale[I] < 1e-7f || !Math::IsFinite(Out.Scale[I])) return false;
        Axes[I] = Axis * (1.0f / Out.Scale[I]);
    }
    if (Math::Vector3f::Dot(Math::Vector3f::Cross(Axes[0], Axes[1]), Axes[2]) < 0.0f)
    {
        Out.Scale[0] = -Out.Scale[0];
        Axes[0] = Axes[0] * -1.0f;
    }
    const float Trace = Axes[0][0] + Axes[1][1] + Axes[2][2];
    auto& Q = Out.Rotation;
    if (Trace > 0.0f)
    {
        const float S = Math::Sqrt(1.0f + Trace) * 2.0f;
        Q = Math::Quaternionf((Axes[1][2] - Axes[2][1]) / S, (Axes[2][0] - Axes[0][2]) / S,
                              (Axes[0][1] - Axes[1][0]) / S, S * 0.25f);
    }
    else
    {
        uint32 I = Axes[0][0] > Axes[1][1] ? 0 : 1;
        if (Axes[2][2] > Axes[I][I]) I = 2;
        const uint32 J = (I + 1) % 3;
        const uint32 K = (I + 2) % 3;
        const float S = Math::Sqrt(1.0f + Axes[I][I] - Axes[J][J] - Axes[K][K]) * 2.0f;
        Q[I] = S * 0.25f;
        Q[J] = (Axes[J][I] + Axes[I][J]) / S;
        Q[K] = (Axes[K][I] + Axes[I][K]) / S;
        Q.w = (Axes[J][K] - Axes[K][J]) / S;
    }
    Out.Rotation = Out.NormalizedRotation();
    return SamePose(Matrix, Out.ToMatrix());
}

bool ChangeParent(FWorld& World, FEntity Entity, FEntity Parent) noexcept
{
    const auto Result = Parent.IsValid() ? World.SetTransformParent(Entity, Parent) : World.ClearTransformParent(Entity);
    return Result == ETransformParentResult::Reparented || Result == ETransformParentResult::Unchanged;
}

} // namespace

bool FEditorSession::AffectsPrimaryCamera(FEntity Entity) const noexcept
{
    if (!NavigationSceneCameraId.IsValid()) return false;
    const auto& World = Scene->GetWorld();
    for (FEntity Camera : World.GetCameraComponents()->GetEntities())
    {
        FSceneEntityId Id;
        if (!Scene->TryGetEntityId(Camera, Id) || Id != NavigationSceneCameraId) continue;
        while (Camera.IsValid())
        {
            if (Camera == Entity) return true;
            FEntity Parent;
            if (!World.TryGetTransformParent(Camera, Parent)) break;
            Camera = Parent;
        }
        break;
    }
    return false;
}

bool FEditorSession::RenameEntity(FSceneEntityId Id, StringView Name) noexcept
{
    if (IsPlaying()) return false;
    FEntity Entity;
    if (!Scene || !Scene->TryFindEntity(Id, Entity) || (!Name.IsEmpty() && !IsValidSceneEntityName(Name))) return false;
    const auto Previous = Scene->GetEntityName(Entity);
    if (Previous == Name) return true;
    if (bReplaying) return Scene->TrySetEntityName(Entity, Name);
    FEditorUndoCommand Cmd;
    if (!Cmd.BeforeName.TryAssign(Previous) || !Cmd.AfterName.TryAssign(Name) ||
        !PrepareEdit(Cmd, EEditorCommandKind::RenameEntity, Id, EEditorEditMode::Single, "Rename Entity") ||
        !Scene->TrySetEntityName(Entity, Name))
    {
        return false;
    }
    RecordEdit(Move(Cmd), EEditorEditMode::Single);
    LE_LOG(LogEditor, Info, "Renamed entity {}.", Id.ToString().Data());
    return true;
}

bool FEditorSession::ReparentEntity(FSceneEntityId Id, FSceneEntityId ParentId, bool bKeepWorld) noexcept
{
    if (IsPlaying()) return false;
    FEntity Entity, Parent, Previous;
    if (!Scene || Id == ParentId || !Scene->TryFindEntity(Id, Entity) ||
        (ParentId.IsValid() && !Scene->TryFindEntity(ParentId, Parent))) return false;
    auto& World = Scene->GetWorld();
    FEditorUndoCommand Cmd;
    Cmd.bAddedTransform = !World.HasTransform(Entity);
    Cmd.bAddedParentTransform = Parent.IsValid() && !World.HasTransform(Parent);
    if (!Cmd.bAddedTransform && (!World.TryGetTransformParent(Entity, Previous) ||
        !World.TryGetLocalTransform(Entity, Cmd.BeforeTransform))) return false;
    if (Parent == Previous) return true;
    if (Previous.IsValid() && !Scene->TryGetEntityId(Previous, Cmd.BeforeParent)) return false;
    Cmd.AfterParent = ParentId;
    Cmd.AfterTransform = Cmd.BeforeTransform;

    if (bKeepWorld)
    {
        auto Current = Math::Matrix4f::Identity();
        auto Target = Math::Matrix4f::Identity();
        auto Inverse = Math::Matrix4f::Identity();
        if ((!Cmd.bAddedTransform && !World.TryGetWorldMatrix(Entity, Current)) ||
            (Parent.IsValid() && !Cmd.bAddedParentTransform &&
             (!World.TryGetWorldMatrix(Parent, Target) || !FEditorViewportInteraction::TryInvertAffineMatrix(Target, Inverse))))
        {
            return false;
        }
        if (!SamePose(Current, Target * Cmd.BeforeTransform.ToMatrix()) &&
            (!TryLocalTRS(Inverse * Current, Cmd.AfterTransform) || !SamePose(Current, Target * Cmd.AfterTransform.ToMatrix())))
        {
            LE_LOG(LogEditor, Warn, "Cannot preserve this pose as local TRS. Try keeping the local transform.");
            return false;
        }
    }
    if (!PrepareEdit(Cmd, EEditorCommandKind::ReparentEntity, Id, EEditorEditMode::Single, "Change Parent") ||
        !ApplyParentEdit(Cmd, false)) return false;
    RecordEdit(Move(Cmd), EEditorEditMode::Single);
    SelectedEntity = Id;
    LE_LOG(LogEditor, Info, "Changed parent of entity {}.", Id.ToString().Data());
    return true;
}

bool FEditorSession::ApplyParentEdit(const FEditorUndoCommand& Cmd, bool bUndo) noexcept
{
    auto& World = Scene->GetWorld();
    FEntity Entity, OldParent, NewParent;
    if (World.GetTickState() != EWorldTickState::Idle || !Scene->TryFindEntity(Cmd.EntityId, Entity) ||
        (Cmd.BeforeParent.IsValid() && !Scene->TryFindEntity(Cmd.BeforeParent, OldParent)) ||
        (Cmd.AfterParent.IsValid() && !Scene->TryFindEntity(Cmd.AfterParent, NewParent))) return false;

    const FEntity From = bUndo ? NewParent : OldParent;
    const FEntity To = bUndo ? OldParent : NewParent;
    FEntity Actual;
    if (!Cmd.bAddedTransform || bUndo)
    {
        if (!World.TryGetTransformParent(Entity, Actual) || From != Actual) return false;
    }
    if (!bUndo && Cmd.bAddedTransform && World.TryAddTransform(Entity) != EComponentMutationResult::Added)
    {
        return false;
    }
    if (!bUndo && Cmd.bAddedParentTransform && World.TryAddTransform(NewParent) != EComponentMutationResult::Added)
    {
        if (Cmd.bAddedTransform) World.RemoveTransform(Entity);
        return false;
    }
    const auto RemoveAdded = [&]() {
        if (Cmd.bAddedTransform) World.RemoveTransform(Entity);
        if (Cmd.bAddedParentTransform) World.RemoveTransform(NewParent);
    };
    if (!ChangeParent(World, Entity, To))
    {
        if (!bUndo) RemoveAdded();
        return false;
    }

    const auto Result = World.SetLocalTransform(Entity, bUndo ? Cmd.BeforeTransform : Cmd.AfterTransform);
    if ((Result != ETransformUpdateResult::Updated && Result != ETransformUpdateResult::Unchanged) ||
        (NavigationCameraId.IsValid() && !ValidateRenderState(AffectsPrimaryCamera(Entity))))
    {
        ChangeParent(World, Entity, From);
        World.SetLocalTransform(Entity, bUndo ? Cmd.AfterTransform : Cmd.BeforeTransform);
        if (!bUndo) RemoveAdded();
        return false;
    }
    if (bUndo) RemoveAdded();
    return true;
}

bool FEditorSession::DuplicateSubtree(FSceneEntityId Id) noexcept
{
    if (IsPlaying()) return false;
    if (!Scene) return false;
    FEditorHierarchy Tree;
    if (!Tree.Build(*Scene)) return false;
    const auto Ids = Scene->GetEntityIds();
    uint32 Root = 0;
    while (Root < Ids.Size() && Ids[Root] != Id) ++Root;
    if (Root == Ids.Size()) return false;

    FEditorUndoCommand Cmd;
    Array<FSceneEntityId> NewIds;
    if (!NewIds.TryResize(Ids.Size())) return false;
    uint32 Index = Root;
    while (true)
    {
        FEditorEntitySnapshot Copy;
        if (Ids.Size() + Cmd.Copies.Size() >= MaxSceneEntities || !CaptureEntitySnapshot(Ids[Index], Copy, false) ||
            !FSceneEntityId::TryGenerate(NewIds[Index])) return false;
        Copy.Id = NewIds[Index];
        if (Index == Root)
        {
            if (Copy.Name.IsEmpty())
            {
                if (Copy.bHasMesh && !Copy.Mesh.DebugName.IsEmpty())
                    Copy.Name.TryAssign(Copy.Mesh.DebugName.View());
                else if (Copy.bHasCamera && !Copy.Camera.DebugName.IsEmpty())
                    Copy.Name.TryAssign(Copy.Camera.DebugName.View());
            }
            if (!IsValidSceneEntityName(Copy.Name.View()) || Copy.Name.Size() + 5 > MaxSceneNameBytes)
            {
                if (!Copy.Name.TryAssign("Copy")) return false;
            }
            else if (!Copy.Name.TryAppend(" Copy")) return false;
        }
        else
        {
            Copy.ParentId = NewIds[Tree.Nodes[Index].Parent];
        }
        Copy.Camera.bActive = false;
        Copy.DirectionalLight.bActive = false;
        Copy.SkyAtmosphere.bActive = false;
        Copy.SkyLight.bActive = false;
        if (!Cmd.Copies.TryPushBack(Move(Copy))) return false;

        if (Tree.Nodes[Index].FirstChild != FEditorHierarchy::None)
        {
            Index = Tree.Nodes[Index].FirstChild;
            continue;
        }
        while (Index != Root && Tree.Nodes[Index].NextSibling == FEditorHierarchy::None) Index = Tree.Nodes[Index].Parent;
        if (Index == Root) break;
        Index = Tree.Nodes[Index].NextSibling;
    }
    if (!PrepareEdit(Cmd, EEditorCommandKind::DuplicateSubtree, Id, EEditorEditMode::Single, "Duplicate Subtree") ||
        !ApplyCopies(Cmd, false)) return false;
    LE_LOG(LogEditor, Info, "Duplicated {} entities. New root {}.", Cmd.Copies.Size(), SelectedEntity.ToString().Data());
    RecordEdit(Move(Cmd), EEditorEditMode::Single);
    return true;
}

bool FEditorSession::ApplyCopies(const FEditorUndoCommand& Cmd, bool bUndo) noexcept
{
    auto& World = Scene->GetWorld();
    if (Cmd.Copies.IsEmpty() || World.GetTickState() != EWorldTickState::Idle) return false;
    Array<FEntity> Entities;
    if (!Entities.TryReserve(Cmd.Copies.Size())) return false;
    const auto Previous = SelectedEntity;
    if (bUndo)
    {
        // Check every handle before removing anything. Descendants are removed first.
        for (const auto& Copy : Cmd.Copies)
        {
            FEntity Entity;
            if (!Scene->TryFindEntity(Copy.Id, Entity) || IsLastActiveCamera(Entity)) return false;
            Entities.PushBack(Entity);
        }
    }
    else
    {
        for (const auto& Copy : Cmd.Copies)
        {
            FEntity Entity;
            if (!RestoreEntitySnapshot(Copy, &Entity)) break;
            Entities.PushBack(Entity);
        }
        if (Entities.Size() == Cmd.Copies.Size() && (!NavigationCameraId.IsValid() || ValidateRenderState()))
        {
            SelectedEntity = Cmd.Copies[0].Id;
            return true;
        }
    }
    for (auto Count = Entities.Size(); Count > 0; --Count)
    {
        World.DestroyEntity(Entities[Count - 1]);
    }
    SelectedEntity = bUndo ? Cmd.EntityId : Previous;
    return bUndo;
}

} // namespace LE
