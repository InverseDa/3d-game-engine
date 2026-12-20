#include "EditorCore/EditorCommandHistory.h"

#include "Math/MathUtility.h"
#include "Templates/Move.h"

namespace LE
{

FEditorCommandHistory::FEditorCommandHistory(const std::size_t InMaxEntries) noexcept
    : MaxEntries(Math::Max<std::size_t>(InMaxEntries, 1))
{
}

bool FEditorUndoCommand::HasChanges() const noexcept
{
    switch (Kind)
    {
    case EEditorCommandKind::Transform:
    {
        const auto& Before = BeforeTransform;
        const auto& After = AfterTransform;
        return Before != After;
    }
    case EEditorCommandKind::DirectionalLight:
    {
        const auto& Before = BeforeLight;
        const auto& After = AfterLight;
        return !(Before.Direction == After.Direction && Before.Color == After.Color &&
                 Before.Intensity == After.Intensity && Before.bActive == After.bActive);
    }
    case EEditorCommandKind::Camera:
    {
        const auto& Before = BeforeCamera;
        const auto& After = AfterCamera;
        return !(Before.VerticalFieldOfViewRadians == After.VerticalFieldOfViewRadians &&
                 Before.NearPlane == After.NearPlane && Before.FarPlane == After.FarPlane &&
                 Before.Priority == After.Priority && Before.bActive == After.bActive &&
                 Before.DebugName.View() == After.DebugName.View());
    }
    case EEditorCommandKind::SkyAtmosphere:
    {
        const auto& Before = BeforeSkyAtmosphere;
        const auto& After = AfterSkyAtmosphere;
        return !(Before.RayleighScattering == After.RayleighScattering &&
                 Before.MieScattering == After.MieScattering &&
                 Before.GroundAlbedo == After.GroundAlbedo &&
                 Before.MieAnisotropy == After.MieAnisotropy &&
                 Before.AtmosphereHeightKm == After.AtmosphereHeightKm &&
                 Before.SunDiscIntensity == After.SunDiscIntensity &&
                 Before.SkyLuminanceFactor == After.SkyLuminanceFactor &&
                 Before.bActive == After.bActive);
    }
    case EEditorCommandKind::SkyLight:
    {
        const auto& Before = BeforeSkyLight;
        const auto& After = AfterSkyLight;
        return !(Before.SourceMode == After.SourceMode &&
                 Before.TintColor == After.TintColor &&
                 Before.Intensity == After.Intensity &&
                 Before.LowerHemisphereLuminance == After.LowerHemisphereLuminance &&
                 Before.bActive == After.bActive);
    }
    case EEditorCommandKind::MaterialPBR: return !(BeforePBR == AfterPBR);
    case EEditorCommandKind::AddComponent:
    case EEditorCommandKind::RemoveComponent:
    case EEditorCommandKind::ReplaceMesh:
    case EEditorCommandKind::RenameEntity:
    case EEditorCommandKind::ReparentEntity:
    case EEditorCommandKind::DuplicateSubtree:
    case EEditorCommandKind::CreateEntity:
    case EEditorCommandKind::DeleteEntity:
        return true;
    }
    return false;
}

bool FEditorCommandHistory::TryPrepare(EEditorCommandKind Kind, FSceneEntityId Id, FEditorEdit Edit) noexcept
{
    if (Edit.Mode == EEditorEditMode::Single || Pending.Kind != Kind || Pending.EntityId != Id ||
        Pending.Property != Edit.Property)
    {
        FinishEdit();
    }
    // Truncating a branch or dropping the oldest entry also frees a slot.
    return Cursor < Entries.Size() || Entries.Size() >= MaxEntries || Entries.TryReserve(MaxEntries);
}

void FEditorCommandHistory::Record(FEditorUndoCommand&& Command, EEditorEditMode Mode) noexcept
{
    if (Mode == EEditorEditMode::Single)
    {
        if (Command.HasChanges())
        {
            Push(Move(Command));
        }
        return;
    }
    if (!Pending.EntityId.IsValid())
    {
        Pending = Move(Command);
        return;
    }

    // Keep the start of the gesture even if it crosses its initial value.
    switch (Command.Kind)
    {
    case EEditorCommandKind::Transform: Pending.AfterTransform = Command.AfterTransform; break;
    case EEditorCommandKind::DirectionalLight: Pending.AfterLight = Command.AfterLight; break;
    case EEditorCommandKind::Camera: Pending.AfterCamera = Move(Command.AfterCamera); break;
    case EEditorCommandKind::SkyAtmosphere: Pending.AfterSkyAtmosphere = Command.AfterSkyAtmosphere; break;
    case EEditorCommandKind::SkyLight: Pending.AfterSkyLight = Command.AfterSkyLight; break;
    case EEditorCommandKind::MaterialPBR: Pending.AfterPBR = Command.AfterPBR; break;
    case EEditorCommandKind::AddComponent:
    case EEditorCommandKind::RemoveComponent:
    case EEditorCommandKind::ReplaceMesh:
    case EEditorCommandKind::RenameEntity:
    case EEditorCommandKind::ReparentEntity:
    case EEditorCommandKind::DuplicateSubtree:
    case EEditorCommandKind::CreateEntity:
    case EEditorCommandKind::DeleteEntity:
        break;
    }
}

void FEditorCommandHistory::FinishEdit() noexcept
{
    if (Pending.EntityId.IsValid())
    {
        if (Pending.HasChanges())
        {
            Push(Move(Pending));
        }
        Pending = {};
    }
}

void FEditorCommandHistory::Push(FEditorUndoCommand&& Command) noexcept
{
    if (Cursor < Entries.Size())
    {
        Entries.Erase(Cursor, Entries.Size() - Cursor);
    }
    if (Entries.Size() >= MaxEntries)
    {
        Entries.Erase(0, 1);
    }
    // A cursor can be reused by a new branch. Persistent revisions never are.
    Command.BeforeRevision = CurrentRevision;
    CurrentRevision = ++NextRevision;
    Command.AfterRevision = CurrentRevision;
    Entries.PushBack(Move(Command));
    Cursor = Entries.Size();
}

void FEditorCommandHistory::MarkSaved() noexcept
{
    FinishEdit();
    SavedRevision = CurrentRevision;
}

bool FEditorCommandHistory::IsDirty() const noexcept
{
    return CurrentRevision != SavedRevision ||
           (Pending.EntityId.IsValid() && Pending.HasChanges());
}

void FEditorCommandHistory::Clear() noexcept
{
    Pending = {};
    Entries.Clear();
    Cursor = 0;
    CurrentRevision = SavedRevision = NextRevision = 0;
}

StringView FEditorCommandHistory::GetUndoDescription() const noexcept
{
    return CanUndo() ? Entries[Cursor - 1].Description.View() : StringView();
}

StringView FEditorCommandHistory::GetRedoDescription() const noexcept
{
    return CanRedo() ? Entries[Cursor].Description.View() : StringView();
}

const FEditorUndoCommand* FEditorCommandHistory::PeekUndo() const noexcept
{
    return CanUndo() ? &Entries[Cursor - 1] : nullptr;
}

const FEditorUndoCommand* FEditorCommandHistory::PeekRedo() const noexcept
{
    return CanRedo() ? &Entries[Cursor] : nullptr;
}

void FEditorCommandHistory::CommitUndo() noexcept
{
    if (CanUndo())
    {
        CurrentRevision = Entries[--Cursor].BeforeRevision;
    }
}

void FEditorCommandHistory::CommitRedo() noexcept
{
    if (CanRedo())
    {
        CurrentRevision = Entries[Cursor++].AfterRevision;
    }
}

} // namespace LE
