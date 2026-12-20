#include "EditorCore/EditorSession.h"
#include "Logger/Log.h"
#include "Renderer/RenderFrameScheduler.h"
#include "Renderer/SceneRenderer.h"
#include "Templates/Move.h"
#include "TestDirectory.h"
#include "World/WorldCommandBuffer.h"

namespace LE
{
namespace
{
LE_DECLARE_LOG_CATEGORY(LogPlayTests);

bool CheckPlay(bool Condition, const char* Description)
{
    if (!Condition) LE_LOG(LogPlayTests, Error, "FAILED [EditorCoreTests]: {}", Description);
    return Condition;
}

struct FTestMotion
{
    uint64 Count = 0;
    bool bFail = false;

    static ENativeGameplaySystemResult Update(void* State, const FNativeGameplaySystemUpdateContext& Context) noexcept
    {
        auto& Self = *static_cast<FTestMotion*>(State);
        auto& World = *Context.World;
        const auto* Cameras = World.GetCameraComponents();
        FEntity Camera;
        for (uint32 I = 0; I < Cameras->GetEntities().Size(); ++I)
            if (Cameras->GetComponents()[I].bActive) Camera = Cameras->GetEntities()[I];
        FTransform Transform;
        ++Self.Count;
        if (!CheckPlay(Context.FrameIndex + 1 == Self.Count && Context.FrameDeltaSeconds == 0.125 &&
                       Context.FrameElapsedSeconds == Self.Count * 0.125, "Simulated clock") ||
            !CheckPlay(World.TryGetLocalTransform(Camera, Transform), "Active play camera transform"))
            return ENativeGameplaySystemResult::Failure;
        Transform.Translation[0] += 2.0f;
        if (!CheckPlay(Context.Commands->TrySetLocalTransform(Camera, Transform) == EWorldCommandRecordResult::Recorded, "Camera motion") || Self.bFail)
            return ENativeGameplaySystemResult::Failure;
        return ENativeGameplaySystemResult::Success;
    }
};
} // namespace

bool RunEditorPlayTests()
{
    FTestDirectory Files;
    FRenderFrameScheduler Scheduler;
    FSceneRenderer Renderer;
    FEditorSession Session;
    const auto Path = Files.FilePath("Author.json");
    const auto Other = Files.FilePath("Runtime.json");
    UniquePtr<FScene> Invalid;
    if (!CheckPlay(Files.IsValid() && !Session.StartPlay() && !Session.StopPlay() && FScene::Create(Invalid) &&
                   Session.MountHeadlessScene(Move(Invalid)) && !Session.StartPlay() && !Session.IsPlaying() &&
                   Session.NewScene(Scheduler, Renderer), "Reject a missing world or camera, then create a scene")) return false;
    auto* Author = Session.GetScene();
    FWorld& World = Author->GetWorld();
    const auto Camera = World.GetCameraComponents()->GetEntities()[0];
    FSceneEntityId CameraId, Parent, Child;
    FTransform Pose;
    if (!CheckPlay(Author->TryGetEntityId(Camera, CameraId) && World.TryGetLocalTransform(Camera, Pose) &&
                   Session.StartPlay() && Session.RequiresSaveAs() && Session.StopPlay() && Session.GetScene() == Author &&
                   Session.CreateEmptyEntity(&Parent) && Session.CreateEmptyEntity(&Child) &&
                   Session.ReparentEntity(Child, Parent, false) && Session.AddComponent(Parent, EEditorComponentKind::Camera) &&
                   Session.SaveSceneAs(Path.View()).bSuccess &&
                   Session.RenameEntity(Child, "Unsaved") && Session.RenameEntity(Child, "Redo") && Session.Undo(),
                   "Prepare unsaved hierarchy and a redo branch")) return false;
    Session.SelectEntity(Child);
    const auto Cursor = Session.GetCommandHistory().GetUndoCount();
    auto EditView = Math::Matrix4f::Identity();
    EditView(0, 3) = 42.0f;
    Session.GetCameraNavigation().Start(EditView);
    Session.GetCameraNavigation().SetMoveSpeed(7.0f);
    FTestMotion Motion;
    FNativeGameplaySystemDescriptor System;
    System.Name = "TestMotion";
    System.ProviderContext = &Motion;
    System.Update = &FTestMotion::Update;
    const StringView Missing[] = {"Unknown"};
    System.Dependencies = Missing;
    bool bOk = CheckPlay(!Session.StartPlay({&System, 1}) && Session.GetScene() == Author && Session.CanRedo(),
                         "Unresolved gameplay dependencies leave the source untouched");
    System.Dependencies = {};
    const FWorldTickContext Frame{100, 0.125, 987.0};
    FWorldTickContext Tick;
    if (!CheckPlay(Session.TickWorld(Frame) && !World.TryGetTickContext(Tick) && Session.StartPlay({&System, 1}) &&
                   !Session.StartPlay() && Session.IsPlaying() && Session.GetScene() != Author,
                   "Only start one runtime world and never tick the author")) return false;
    auto& Runtime = *Session.GetScene();
    FEntity RuntimeChild, RuntimeParent, ActualParent;
    bOk &= CheckPlay(Runtime.TryFindEntity(Child, RuntimeChild) && Runtime.TryFindEntity(Parent, RuntimeParent) &&
                     Runtime.GetEntityName(RuntimeChild) == StringView("Unsaved") &&
                     Runtime.GetWorld().TryGetTransformParent(RuntimeChild, ActualParent) && ActualParent == RuntimeParent &&
                     !World.IsAlive(RuntimeChild) && Session.GetSelectedEntity() == Child, "Preserve authored identity, name and parent in a new domain");
    bOk &= CheckPlay(!Session.SaveActiveScene().bSuccess && !Session.SaveSceneAs(Other.View()).bSuccess &&
                     !Session.SaveActiveScene(Other.View()).bSuccess && !Session.NewScene(Scheduler, Renderer) &&
                     !Session.OpenScene(Path.View(), Scheduler, Renderer) && !Session.ReloadActiveScene(Scheduler, Renderer) &&
                     !Session.CanReload() && !Session.CanRefresh() && !Session.CreateEmptyEntity() &&
                     !Session.DeleteEntity(Parent) && !Session.DuplicateSubtree(Child) && !Session.ReparentEntity(Child, {}, false) &&
                     !Session.RenameEntity(Child, "Game") && !Session.SetEntityTransform(Child, Pose) &&
                     !Session.AddComponent(Child, EEditorComponentKind::Camera) && !Session.RemoveComponent(Parent, EEditorComponentKind::Camera) &&
                     !Session.Undo() && !Session.Redo() && !Session.CanUndo() && !Session.CanRedo(), "Reject edits, file writes and document swaps");
    Session.SelectEntity(CameraId);
    FWorldRenderSnapshot Snapshot;
    const auto Render = [&]() { return Session.BuildRenderSnapshot(7, 1280, 720, Snapshot) == EWorldRenderSnapshotBuildResult::Success; };
    if (!CheckPlay(Session.GetSelectedEntity() == CameraId && Session.GetCameraNavigation().GetCameraToWorld()(0, 3) == Pose.Translation[0] &&
                   Session.TickWorld(Frame) && Render() && Motion.Count == 1 &&
                   Session.GetCameraNavigation().GetCameraToWorld()(0, 3) == Pose.Translation[0] + 2.0f,
                   "Play uses the running camera after a native update")) return false;
    FPlatformInputFrame Look;
    Look.MouseDeltaX = 120;
    Session.GetCameraNavigation().SetMoveSpeed(1.0f);
    bOk &= CheckPlay(Session.UpdateCameraNavigation(Look, 0.125) && Session.TickWorld(Frame) && Render() && Motion.Count == 2 &&
                     Session.GetPlayElapsedSeconds() == 0.25 && Session.GetPlayFrameCount() == 2 &&
                     Session.GetCameraNavigation().GetCameraToWorld()(0, 3) == Pose.Translation[0] + 2.0f &&
                     Snapshot.GetAuthoredPrimaryCameraPose().CameraToWorld(0, 3) == Pose.Translation[0] + 4.0f,
                     "Independent free look, gameplay clock and simulation camera");
    Runtime.GetWorld().DestroyEntity(RuntimeChild);
    FEntity Original;
    FTransform Restored;
    if (!CheckPlay(Session.StopPlay() && !Session.StopPlay() && Session.GetScene() == Author &&
                   Author->TryFindEntity(Child, Original) && Author->GetEntityName(Original) == StringView("Unsaved") &&
                   World.TryGetLocalTransform(Camera, Restored) && Restored == Pose && !World.TryGetTickContext(Tick) &&
                   Session.GetCameraNavigation().GetCameraToWorld()(0, 3) == 42.0f && Session.GetCameraNavigation().GetMoveSpeed() == 7.0f &&
                   Session.GetSelectedEntity() == Child && Session.GetActiveScenePath() == Path.View() &&
                   Session.GetCommandHistory().GetUndoCount() == Cursor && Session.CanRedo() && Session.IsSceneDirty(),
                   "Stop restores the exact author view, selection, document and history after deletion")) return false;
    Motion = {0, true};
    bOk &= CheckPlay(Session.StartPlay({&System, 1}) && Session.GetPlayFrameCount() == 0 && Session.GetPlayElapsedSeconds() == 0 &&
                     !Session.TickWorld(Frame) && Motion.Count == 1 && !Session.IsPlaying() && Session.GetScene() == Author &&
                     Session.Redo() && Author->GetEntityName(Original) == StringView("Redo") && Session.Undo() && Session.Undo() &&
                     !Session.IsSceneDirty(), "Failed native update discards runtime changes and preserves redo and saved revision");
    FEntity LiveCamera;
    if (!CheckPlay(Session.StartPlay() && Session.GetScene()->TryFindEntity(CameraId, LiveCamera), "Restart with the live camera")) return false;
    Session.GetScene()->GetWorld().DestroyEntity(LiveCamera);
    bOk &= CheckPlay(!Render() && !Session.IsPlaying() && Session.GetScene() == Author && Render() && World.IsAlive(Camera),
                     "A lost runtime camera returns to the renderable author scene");
    bOk &= CheckPlay(Session.StartPlay() && Session.TickWorld(Frame) && Session.StopPlay() && !Session.IsSceneDirty() &&
                     Session.ReloadActiveScene(Scheduler, Renderer) && Session.GetScene()->TryFindEntity(Child, Original) &&
                     Session.GetScene()->GetEntityName(Original).IsEmpty(), "Restart from clean scene, then reload the untouched file");
    return bOk;
}
} // namespace LE
