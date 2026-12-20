#include "EditorCore/EditorSession.h"

#include "Logger/Log.h"
#include "Templates/Move.h"

namespace LE
{
LE_DECLARE_LOG_CATEGORY_EXTERN(LogEditor);

bool FEditorSession::StartPlay(Span<const FNativeGameplaySystemDescriptor> Systems) noexcept
{
    if (IsPlaying() || !Scene || Scene->GetWorld().GetTickState() != EWorldTickState::Idle) return false;

    // Resolve existing handles by persistent UUID. No file I/O, asset registration
    // or new uploads are needed, even for an unsaved or untitled scene.
    FSceneDocument Document;
    const auto* Registry = GetAssetRegistry();
    FSceneOperationDiagnostic Diagnostic;
    auto Result = CaptureScene(*Scene, *Registry, Document, &Diagnostic);
    UniquePtr<FScene> Candidate;
    if (Result == ESceneOperationResult::Success)
    {
        FSceneAssetResolver Resolver;
        Resolver.Registry = Registry;
        Result = RestoreScene(Document, Resolver, Candidate, &Diagnostic);
    }
    if (Result != ESceneOperationResult::Success)
    {
        LE_LOG(LogEditor, Error, "Play could not copy the scene: {}.", DescribeSceneOperationResult(Result));
        return false;
    }

    FWorld& World = Candidate->GetWorld();
    for (const auto& System : Systems)
    {
        if (World.RegisterNativeGameplaySystem(System) != ENativeGameplaySystemRegisterResult::Success)
        {
            LE_LOG(LogEditor, Error, "Play could not register a gameplay system.");
            return false;
        }
    }
    if (World.CompileNativeGameplaySystemSchedule() != ENativeGameplayScheduleResult::Success)
    {
        LE_LOG(LogEditor, Error, "Play could not compile the gameplay schedule.");
        return false;
    }
    FWorldRenderSnapshot Preview;
    FWorldRenderSnapshotBuildContext Context;
    Context.ViewportWidth = 1280;
    Context.ViewportHeight = 720;
    const auto Check = WorldRenderer.BuildSnapshot(World, *Registry, Context, Preview);
    if (Check != EWorldRenderSnapshotBuildResult::Success)
    {
        LE_LOG(LogEditor, Error, "Play requires a renderable scene with an active camera (result {}).", static_cast<uint32>(Check));
        return false;
    }

    FinishEdit();
    ViewportInteraction.CancelDrag();
    Play.Scene = Move(Candidate);
    Play.Selection = SelectedEntity;
    FollowPlayCamera(Preview.GetAuthoredPrimaryCameraPose());
    LE_LOG(LogEditor, Info, "Play started with {} entities and {} texture uploads.", World.GetEntityCount(), GetTextureUploadCount());
    return true;
}

bool FEditorSession::StopPlay() noexcept
{
    if (!IsPlaying() || Play.Scene->GetWorld().GetTickState() != EWorldTickState::Idle) return false;
    LE_LOG(LogEditor, Info, "Play stopped after {} frames. Returning to the author scene.", Play.Frames);
    Play = {};
    return true;
}

bool FEditorSession::TickWorld(const FWorldTickContext& Context) noexcept
{
    if (!IsPlaying()) return static_cast<bool>(Scene);
    FWorld& World = Play.Scene->GetWorld();
    const FWorldTickContext Tick{Play.Frames, Context.DeltaSeconds, Play.Elapsed + Context.DeltaSeconds};
    const auto Begin = World.BeginTick(Tick);
    if (Begin != EWorldTickResult::Success && Begin != EWorldTickResult::CompletedWithCommandFailures)
    {
        LE_LOG(LogEditor, Error, "Play could not start a tick (result {}).", static_cast<uint32>(Begin));
        StopPlay();
        return false;
    }
    const auto Update = Begin == EWorldTickResult::Success ? World.UpdateNativeGameplaySystems() : ENativeGameplayUpdateResult::InvalidState;
    const auto End = World.EndTick();
    if (Update != ENativeGameplayUpdateResult::Success || End != EWorldTickResult::Success)
    {
        LE_LOG(LogEditor, Error, "Play update failed: {} / {}.", static_cast<uint32>(Update), static_cast<uint32>(End));
        StopPlay();
        return false;
    }
    ++Play.Frames;
    Play.Elapsed = Tick.ElapsedSeconds;
    FEntity Selected;
    if (Play.Selection.IsValid() && !Play.Scene->TryFindEntity(Play.Selection, Selected)) Play.Selection = {};
    return true;
}

void FEditorSession::FollowPlayCamera(const FWorldRenderCameraPose& Pose) noexcept
{
    Play.Navigation.Start(Pose.CameraToWorld);
    Play.Camera = Pose.PrimitiveId;
    Play.CameraEntity = {};
    static_cast<void>(Play.Scene->TryGetEntityId(Pose.Entity, Play.CameraEntity));
    Play.bFreeCamera = false;
}

bool FEditorSession::UpdateCameraNavigation(const FPlatformInputFrame& Input, double DeltaSeconds) noexcept
{
    if (!GetCameraNavigation().Update(Input, DeltaSeconds)) return false;
    if (IsPlaying()) Play.bFreeCamera = true;
    return true;
}

EWorldRenderSnapshotBuildResult FEditorSession::BuildRenderSnapshot(uint64 FrameIndex, uint32 ViewportWidth, uint32 ViewportHeight,
                                                                   FWorldRenderSnapshot& OutSnapshot,
                                                                   FWorldRenderSnapshotBuildReport* OutReport) noexcept
{
    if (!GetScene()) return EWorldRenderSnapshotBuildResult::InvalidWorld;
    FWorldRenderSnapshotBuildContext Context;
    Context.FrameIndex = FrameIndex;
    Context.ViewportWidth = ViewportWidth;
    Context.ViewportHeight = ViewportHeight;
    if (!IsPlaying()) Context.CameraOverride = {NavigationCameraId, CameraNavigation.GetCameraToWorld()};
    else if (Play.bFreeCamera) Context.CameraOverride = {Play.Camera, Play.Navigation.GetCameraToWorld()};

    const auto Result = WorldRenderer.BuildSnapshot(GetScene()->GetWorld(), *GetAssetRegistry(), Context, OutSnapshot, OutReport);
    if (IsPlaying() && Result == EWorldRenderSnapshotBuildResult::Success)
    {
        const auto& Pose = OutSnapshot.GetAuthoredPrimaryCameraPose();
        if (!Play.bFreeCamera || !(Pose.PrimitiveId == Play.Camera)) FollowPlayCamera(Pose);
    }
    else if (IsPlaying() && Result != EWorldRenderSnapshotBuildResult::InvalidViewport)
    {
        LE_LOG(LogEditor, Error, "Play scene can no longer render (result {}).", static_cast<uint32>(Result));
        StopPlay();
    }
    return Result;
}
} // namespace LE
