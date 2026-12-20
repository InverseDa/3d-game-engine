#include "AssetFormat/AssetFormat.h"
#include "EditorCore/EditorContentGeneration.h"
#include "EditorCore/EditorDocumentActions.h"
#include "EditorCore/EditorLogBuffer.h"
#include "EditorCore/EditorSession.h"
#include "EditorCore/EditorViewportInteraction.h"
#include "FileSystem/FileSystem.h"
#include "Logger/Log.h"
#include "Renderer/RenderAssets.h"
#include "Renderer/RenderFrameScheduler.h"
#include "Renderer/SceneRenderer.h"
#include "Scene/Scene.h"
#include "Templates/Move.h"
#include "TestDirectory.h"

#include <cmath>
#include <cstdio>

namespace LE
{

namespace
{

LE_DECLARE_LOG_CATEGORY(LogEditorCoreTest);

bool ExpectCore(bool bCondition, const char* Name)
{
    if (!bCondition)
    {
        std::fprintf(stderr, "FAILED [EditorCoreTests]: %s\n", Name);
        return false;
    }
    return true;
}

bool TestLogBufferCaptureAndBound()
{
    FEditorLogBuffer Buffer(4);
    bool bOk = true;
    bOk &= ExpectCore(Buffer.Attach(), "EditorLogBuffer Attach succeeds");

    Buffer.Push(LogLevel::Info, "Cat", "One");
    Buffer.Push(LogLevel::Warn, "Cat", "Two");
    Buffer.Push(LogLevel::Error, "Cat", "Three");
    Buffer.Push(LogLevel::Trace, "Cat", "Four");
    Buffer.Push(LogLevel::Info, "Cat", "Five");

    Array<FEditorLogRecord> Records;
    Buffer.CopyRecords(Records);
    bOk &= ExpectCore(Records.Size() == 4, "EditorLogBuffer bounds to MaxEntries");
    bOk &= ExpectCore(Records[0].Message.View() == StringView("Two"), "EditorLogBuffer evicts oldest entry");
    bOk &= ExpectCore(Records[3].Message.View() == StringView("Five"), "EditorLogBuffer keeps newest entry");
    bOk &= ExpectCore(Records[3].Sequence > Records[0].Sequence, "EditorLogBuffer sequence monotonic");

    const uint64 RevBefore = Buffer.GetRevision();
    LE_LOG(LogEditorCoreTest, Warn, "EditorCore log listener roundtrip");
    bOk &= ExpectCore(Buffer.GetRevision() > RevBefore, "EditorLogBuffer receives LE_LOG messages");

    Buffer.Clear();
    bOk &= ExpectCore(Buffer.GetCount() == 0, "EditorLogBuffer Clear resets count");
    FEditorLogBuffer Other(4);
    bOk &= ExpectCore(Other.Attach(), "Attach a second listener");
    Buffer.Detach();
    LE_LOG(LogEditorCoreTest, Info, "After first listener detached");
    bOk &= ExpectCore(Buffer.GetCount() == 0 && Other.GetCount() == 1, "Removing one listener preserves the other without duplicate dispatch");
    Other.Detach();
    return bOk;
}

bool TestSessionEntityEditingAndSafeSave()
{
    bool bOk = true;

    UniquePtr<FScene> Scene;
    bOk &= ExpectCore(FScene::Create(Scene), "Create headless scene for EditorSession");

    FSceneEntityId CameraId;
    FSceneEntityId LightId;
    bOk &= ExpectCore(FSceneEntityId::TryGenerate(CameraId), "Generate Camera UUID");
    bOk &= ExpectCore(FSceneEntityId::TryGenerate(LightId), "Generate Light UUID");

    FEntity CameraEntity;
    FEntity LightEntity;
    bOk &= ExpectCore(Scene->TryCreateEntity(CameraId, CameraEntity), "Create camera entity");
    bOk &= ExpectCore(Scene->GetWorld().TryAddTransform(CameraEntity, FTransform{}) == EComponentMutationResult::Added, "Add camera transform");
    FWorldCameraComponent CamComp;
    CamComp.bActive = true;
    CamComp.VerticalFieldOfViewRadians = 0.04f;
    bOk &= ExpectCore(Scene->GetWorld().TryAddComponent(*Scene->GetWorld().GetCameraComponents(), CameraEntity, CamComp) == EComponentMutationResult::Added, "Add camera component");

    bOk &= ExpectCore(Scene->TryCreateEntity(LightId, LightEntity), "Create light entity");
    FWorldDirectionalLightComponent LightComp;
    LightComp.Direction = Math::Vector3f(0.0f, -1.0f, -1.0f);
    LightComp.Color = Math::Vector3f(1.0f, 0.9f, 0.8f);
    LightComp.Intensity = 2.5f;
    LightComp.bActive = true;
    bOk &= ExpectCore(Scene->GetWorld().TryAddComponent(*Scene->GetWorld().GetDirectionalLightComponents(), LightEntity, LightComp) == EComponentMutationResult::Added, "Add light component");

    FTestDirectory TempDir;
    if (!ExpectCore(TempDir.IsValid(), "Create editor save directory"))
    {
        return false;
    }
    const String SavePath = TempDir.FilePath("TestScene.json");

    FEditorSession Session;
    bOk &= ExpectCore(Session.MountHeadlessScene(Move(Scene), {}, SavePath.View()), "Mount headless scene");
    bOk &= ExpectCore(Session.GetSelectedEntity().IsValid(), "Initial selection populated");

    FWorld& World = Session.GetScene()->GetWorld();
    FSceneEntityId OtherId;
    FEntity Other;
    FWorldDirectionalLightComponent Inactive = LightComp;
    Inactive.bActive = false;
    if (!ExpectCore(FSceneEntityId::TryGenerate(OtherId) && Session.GetScene()->TryCreateEntity(OtherId, Other) &&
                    World.TryAddComponent(*World.GetDirectionalLightComponents(), Other, Inactive) == EComponentMutationResult::Added,
                    "Add inactive light"))
    {
        return false;
    }
    FWorldDirectionalLightComponent Invalid = LightComp;
    bOk &= ExpectCore(!Session.SetEntityDirectionalLight(OtherId, Invalid), "Reject second active directional light");
    Invalid.Intensity = 16.01f;
    bOk &= ExpectCore(!Session.SetEntityDirectionalLight(LightId, Invalid), "Reject excessive light intensity");
    Invalid = LightComp;
    Invalid.Color[1] = 1.01f;
    bOk &= ExpectCore(!Session.SetEntityDirectionalLight(LightId, Invalid), "Reject excessive color channel");
    bOk &= ExpectCore(!Session.IsSceneDirty() && !Session.CanUndo() &&
                      World.GetComponent(*World.GetDirectionalLightComponents(), LightEntity)->Intensity == 2.5f,
                      "Rejected edits preserve the light and clean history");
    bOk &= ExpectCore(World.DestroyEntity(Other), "Remove temporary inactive light");
    LightComp.Intensity = 0.0f;
    bOk &= ExpectCore(Session.SetEntityDirectionalLight(LightId, LightComp, EEditorEditMode::Continuous), "Accept minimum intensity");
    LightComp.Intensity = 16.0f;
    bOk &= ExpectCore(Session.SetEntityDirectionalLight(LightId, LightComp, EEditorEditMode::Continuous), "Accept maximum intensity");

    bOk &= ExpectCore(!Session.SetEntityDirectionalLight(LightId, Invalid, EEditorEditMode::Continuous), "Invalid drag tail rejected");
    Session.FinishEdit();
    bOk &= ExpectCore(Session.GetCommandHistory().GetUndoCount() == 1 && Session.Undo() && !Session.IsSceneDirty() &&
                      World.GetComponent(*World.GetDirectionalLightComponents(), LightEntity)->Intensity == 2.5f,
                      "One undo reverts the whole light gesture");
    bOk &= ExpectCore(Session.Redo() && World.GetComponent(*World.GetDirectionalLightComponents(), LightEntity)->Intensity == 16.0f,
                      "Redo uses the last accepted light value");

    // Guard against deleting the last active camera
    bOk &= ExpectCore(!Session.DeleteEntity(CameraId), "Refuse deleting last active camera");

    // Create empty entity and edit transform
    FSceneEntityId CreatedId;
    bOk &= ExpectCore(Session.CreateEmptyEntity(&CreatedId), "CreateEmptyEntity succeeds");
    bOk &= ExpectCore(Session.GetSelectedEntity() == CreatedId, "Created entity becomes selected");
    bOk &= ExpectCore(Session.IsSceneDirty(), "Scene marked dirty after create");

    FTransform NewTransform;
    NewTransform.Translation = Math::Vector3f(1.5f, 2.5f, -3.0f);
    bOk &= ExpectCore(Session.SetEntityTransform(CreatedId, NewTransform), "SetEntityTransform succeeds");

    FEntity FoundEntity;
    FTransform ReadBack;
    bOk &= ExpectCore(Session.GetScene()->TryFindEntity(CreatedId, FoundEntity), "Find created entity");
    bOk &= ExpectCore(Session.GetScene()->GetWorld().TryGetLocalTransform(FoundEntity, ReadBack), "Read back transform");
    bOk &= ExpectCore(ReadBack.Translation[0] == 1.5f && ReadBack.Translation[1] == 2.5f && ReadBack.Translation[2] == -3.0f,
                      "Transform edit persisted in World");

    // Edit DirectionalLight & Camera
    LightComp.Intensity = 4.0f;
    bOk &= ExpectCore(Session.SetEntityDirectionalLight(LightId, LightComp), "SetEntityDirectionalLight succeeds");
    LightComp.Direction = Math::Vector3f(0.0f, 0.0f, 0.0f);
    bOk &= ExpectCore(!Session.SetEntityDirectionalLight(LightId, LightComp), "Reject zero-length light direction");

    CamComp.VerticalFieldOfViewRadians = 1.2f;
    bOk &= ExpectCore(Session.SetEntityCamera(CameraId, CamComp), "SetEntityCamera succeeds");
    bOk &= ExpectCore(Session.Undo() && World.GetComponent(*World.GetCameraComponents(), CameraEntity)->VerticalFieldOfViewRadians == 0.04f &&
                      Session.Redo(), "Undo accepts a valid authored field of view outside the slider range");
    CamComp.bActive = false;
    bOk &= ExpectCore(!Session.SetEntityCamera(CameraId, CamComp), "Reject deactivating last active camera");

    // Safe preflight save
    const FEditorSaveResult SaveResult = Session.SaveActiveScene();
    bOk &= ExpectCore(SaveResult.bSuccess, "SaveActiveScene succeeds on valid scene");
    bOk &= ExpectCore(!Session.IsSceneDirty(), "Dirty flag cleared after successful save");

    // Verify saved JSON decodes back cleanly
    Array<uint8> Bytes;
    bOk &= ExpectCore(ReadContentFile(SavePath.View(), MaxSceneDocumentBytes, Bytes) == EFileSystemResult::Success, "Read back saved scene file");
    FSceneDocument Decoded;
    bOk &= ExpectCore(DecodeSceneDocument({reinterpret_cast<const char*>(Bytes.Data()), Bytes.Size()}, Decoded) == ESceneDocumentResult::Success,
                      "Saved scene JSON decodes cleanly");
    bOk &= ExpectCore(Decoded.Entities.Size() == 3, "Saved scene contains all 3 entities");

    FTransform Moved = NewTransform;
    Moved.Translation[0] += 3.0f;
    const auto Steps = Session.GetCommandHistory().GetUndoCount();
    bOk &= ExpectCore(Session.SetEntityTransform(CreatedId, Moved, EEditorEditMode::Continuous) && Session.IsSceneDirty() &&
                      Session.SetEntityTransform(CreatedId, NewTransform, EEditorEditMode::Continuous), "Drag back to start");
    Session.FinishEdit();
    bOk &= ExpectCore(Session.SetEntityTransform(CreatedId, NewTransform) && !Session.IsSceneDirty() &&
                      Session.GetCommandHistory().GetUndoCount() == Steps, "No-op edits preserve the savepoint");

    const String CopyPath = TempDir.FilePath("Copy.json");
    bOk &= ExpectCore(Session.SetEntityTransform(CreatedId, Moved, EEditorEditMode::Continuous) &&
                      Session.SaveActiveScene(CopyPath.View()).bSuccess && Session.IsSceneDirty(), "Saving a copy finishes the drag but leaves dirty state");
    bOk &= ExpectCore(!Session.SaveActiveScene(TempDir.GetRoot()).bSuccess && Session.IsSceneDirty(), "Failed save does not advance the savepoint");
    Session.SelectEntity(CameraId);
    bOk &= ExpectCore(World.RemoveTransform(FoundEntity) == EComponentRemoveResult::Removed && !Session.Undo() &&
                      Session.GetSelectedEntity() == CameraId && Session.IsSceneDirty() &&
                      Session.GetCommandHistory().GetUndoCount() == Steps + 1, "Failed undo preserves selection, dirty state and cursor");
    bOk &= ExpectCore(World.TryAddTransform(FoundEntity, Moved) == EComponentMutationResult::Added &&
                      Session.Undo() && !Session.IsSceneDirty(), "Retry undo reaches the savepoint");
    bOk &= ExpectCore(World.RemoveTransform(FoundEntity) == EComponentRemoveResult::Removed && !Session.Redo() &&
                      Session.CanRedo() && !Session.IsSceneDirty(), "Failed redo leaves the same command available");
    bOk &= ExpectCore(World.TryAddTransform(FoundEntity, NewTransform) == EComponentMutationResult::Added &&
                      Session.Redo() && Session.IsSceneDirty() && Session.SaveActiveScene().bSuccess &&
                      Session.Undo() && Session.IsSceneDirty(), "Undo leaves the newly saved revision");
    bOk &= ExpectCore(Session.SetEntityTransform(CreatedId, NewTransform) && Session.CanRedo(), "No-op preserves redo branch");
    Moved.Translation[1] += 1.0f;
    bOk &= ExpectCore(Session.SetEntityTransform(CreatedId, Moved) && Session.IsSceneDirty() && !Session.CanRedo(),
                      "Branch at the saved depth is a different revision");

    // Delete created entity
    bOk &= ExpectCore(Session.DeleteEntity(CreatedId), "Delete created entity succeeds");
    bOk &= ExpectCore(!Session.GetSelectedEntity().IsValid(), "Selection cleared after deleting selected entity");

    return bOk;
}

bool TestDocumentActions()
{
    using Action = EEditorDocumentAction;
    FEditorDocumentActions Requests;
    bool bOk = true;
    const Action Replacing[] = {Action::NewScene, Action::OpenScene, Action::OpenSample, Action::Reload, Action::Refresh, Action::Exit};
    for (const Action Intent : Replacing)
    {
        bOk &= ExpectCore(Requests.Request(Intent, false) && !Requests.NeedsConfirmation() &&
                          Requests.TakeReadyAction() == Intent && !Requests.IsBusy(), "Clean document proceeds directly");
        bOk &= ExpectCore(Requests.Request(Intent, true) && Requests.NeedsConfirmation() && !Requests.Request(Action::SaveAs, false) &&
                          Requests.TakeReadyAction() == Action::None && Requests.GetPending() == Intent, "Dirty document holds one request");
        Requests.Decide(EEditorSaveChoice::Cancel);
        bOk &= ExpectCore(!Requests.IsBusy() && Requests.TakeReadyAction() == Action::None, "Cancel abandons request");

        Requests.Request(Intent, true);
        Requests.Decide(EEditorSaveChoice::Discard);
        bOk &= ExpectCore(Requests.TakeReadyAction() == Intent && Requests.TakeReadyAction() == Action::None, "Discard authorizes one request");
        Requests.Request(Intent, true);
        Requests.Decide(EEditorSaveChoice::Save);
        bOk &= ExpectCore(Requests.NeedsSave() && !Requests.Request(Action::Exit, false) && Requests.TakeReadyAction() == Action::None,
                          "Save waits for confirmation of the write");
        Requests.CompleteSave(false);
        bOk &= ExpectCore(!Requests.IsBusy() && Requests.TakeReadyAction() == Action::None, "Failed or cancelled save never continues");
        Requests.Request(Intent, true);
        Requests.Decide(EEditorSaveChoice::Save);
        Requests.CompleteSave(true);
        bOk &= ExpectCore(Requests.TakeReadyAction() == Intent && !Requests.IsBusy() &&
                          Requests.TakeReadyAction() == Action::None, "Successful save resumes original request once");
    }
    bOk &= ExpectCore(Requests.Request(Action::SaveAs, true) && Requests.NeedsSave(), "Explicit Save As skips the discard prompt");
    Requests.CompleteSave(true);
    bOk &= ExpectCore(!Requests.IsBusy() && Requests.TakeReadyAction() == Action::None, "No continuation after direct Save As");
    return bOk;
}

bool TestSceneDocuments()
{
    FTestDirectory TempDir;
    FRenderFrameScheduler Scheduler;
    FSceneRenderer Renderer;
    FEditorSession Session;
    const String First = TempDir.FilePath("First scene.json");
    const String Second = TempDir.FilePath("Second.json");
    const String Broken = TempDir.FilePath("Broken.json");
    if (!ExpectCore(TempDir.IsValid() && Session.NewScene(Scheduler, Renderer), "Create and preflight a renderable document"))
    {
        return false;
    }

    bool bOk = true;
    FWorld& World = Session.GetScene()->GetWorld();
    bOk &= ExpectCore(World.GetCameraComponents()->GetComponents().Size() == 1 &&
                      World.GetDirectionalLightComponents()->GetComponents().Size() == 1 &&
                      World.GetSkyAtmosphereComponents()->GetComponents().Size() == 1 &&
                      World.GetSkyLightComponents()->GetComponents().Size() == 1, "New scene contains an active camera, sun and sky");
    bOk &= ExpectCore(Session.IsSceneDirty() && !Session.CanUndo() && Session.RequiresSaveAs() &&
                      !Session.CanReload() && !Session.CanRefresh() && !Session.SaveActiveScene().bSuccess &&
                      !Session.SaveSceneAs({}).bSuccess, "Untitled document needs a target");
    FSceneEntityId Extra;
    bOk &= ExpectCore(Session.CreateEmptyEntity(&Extra) && Session.Undo() && Session.IsSceneDirty() && Session.Redo(),
                      "Undo to a new document still requires the first save");
    bOk &= ExpectCore(Session.SaveSceneAs(First.View()).bSuccess && !Session.IsSceneDirty() && Session.CanReload() &&
                      !Session.RequiresSaveAs() && Session.GetActiveScenePath() == First.View() &&
                      Session.GetSelectedEntity() == Extra && Session.CanUndo(), "First save adopts the path and preserves history");

    FTransform Changed;
    Changed.Translation = Math::Vector3f(5.0f, 1.0f, -2.0f);
    bOk &= ExpectCore(Session.SetEntityTransform(Extra, Changed) && !Session.SaveSceneAs(TempDir.GetRoot()).bSuccess &&
                      Session.IsSceneDirty() && Session.GetActiveScenePath() == First.View(), "Failed Save As leaves old path and savepoint");
    bOk &= ExpectCore(Session.SaveSceneAs(Second.View()).bSuccess && Session.Undo() && Session.IsSceneDirty() &&
                      Session.Redo() && !Session.IsSceneDirty(), "Save As preserves navigation through the saved revision");
    FSceneEntityId Last;
    bOk &= ExpectCore(Session.CreateEmptyEntity(&Last) && Session.SaveActiveScene().bSuccess &&
                      Session.SetEntityTransform(Last, Changed), "Next ordinary save targets the adopted path");
    const FScene* Before = Session.GetScene();
    const auto Steps = Session.GetCommandHistory().GetUndoCount();
    const uint8 BadJson[] = {'{', '!'};
    bOk &= ExpectCore(WriteContentFileAtomically(Broken.View(), {BadJson, 2}) == EFileSystemResult::Success &&
                      !Session.OpenScene(Broken.View(), Scheduler, Renderer) && Session.GetScene() == Before &&
                      Session.GetSelectedEntity() == Last && Session.GetActiveScenePath() == Second.View() &&
                      Session.GetCommandHistory().GetUndoCount() == Steps && Session.IsSceneDirty(), "Invalid open preserves the active document");

    FEntity Entity;
    FTransform ReadBack;
    bOk &= ExpectCore(Session.ReloadActiveScene(Scheduler, Renderer) && !Session.CanUndo() && !Session.IsSceneDirty() &&
                      Session.GetScene()->TryFindEntity(Last, Entity) && Session.GetScene()->GetWorld().TryGetLocalTransform(Entity, ReadBack) &&
                      ReadBack == FTransform{}, "Reload reads the last saved version of the adopted document");
    bOk &= ExpectCore(Session.OpenScene(First.View(), Scheduler, Renderer) && !Session.IsSceneDirty() &&
                      !Session.GetScene()->TryFindEntity(Last, Entity) && Session.GetScene()->TryFindEntity(Extra, Entity) &&
                      Session.GetScene()->GetWorld().TryGetLocalTransform(Entity, ReadBack) && ReadBack == FTransform{},
                      "Reopening the original proves it was not overwritten");
    bOk &= ExpectCore(Session.CreateEmptyEntity(&Extra) && Session.NewScene(Scheduler, Renderer) &&
                      !Session.CanUndo() && Session.GetActiveScenePath().IsEmpty() && Session.GetSelectedEntity() != Extra &&
                      Session.IsSceneDirty(), "A fresh document clears old selection, history and path");
    return bOk;
}

bool TestSceneComponents()
{
    using Kind = EEditorComponentKind;
    FTestDirectory Files;
    FRenderFrameScheduler Scheduler;
    FSceneRenderer Renderer;
    FEditorSession Session;
    FSceneEntityId Id;
    if (!ExpectCore(Files.IsValid() && Session.NewScene(Scheduler, Renderer) && Session.CreateEmptyEntity(&Id),
                    "Create a component host in a fresh scene"))
    {
        return false;
    }
    FScene& Scene = *Session.GetScene();
    FWorld& World = Scene.GetWorld();
    FEntity Host;
    FSceneEntityId Main, Sun;
    if (!ExpectCore(Scene.TryFindEntity(Id, Host) && Scene.TryGetEntityId(World.GetCameraComponents()->GetEntities()[0], Main) &&
                    Scene.TryGetEntityId(World.GetDirectionalLightComponents()->GetEntities()[0], Sun), "Resolve component hosts"))
    {
        return false;
    }
    const auto Initial = Session.GetCommandHistory().GetUndoCount();
    bool bOk = ExpectCore(!Session.RemoveComponent(Main, Kind::Camera) && !Session.RemoveComponent(Id, Kind::Camera) &&
                          !Session.AddComponent(Id, Kind::Mesh) && Session.GetCommandHistory().GetUndoCount() == Initial,
                          "Reject last camera removal, absent components and missing bindings");
    const Kind Types[] = {Kind::Camera, Kind::DirectionalLight, Kind::SkyAtmosphere, Kind::SkyLight};
    for (const auto Type : Types)
    {
        if (!ExpectCore(Session.AddComponent(Id, Type) && !Session.AddComponent(Id, Type) &&
                        Session.RemoveComponent(Id, Type) && Session.Undo() && Session.Redo() && Session.Undo(),
                        "Only one component of each type, fully replayable"))
        {
            return false;
        }
    }
    auto Camera = [&]() { return World.GetComponent(*World.GetCameraComponents(), Host); };
    auto Light = [&]() { return World.GetComponent(*World.GetDirectionalLightComponents(), Host); };
    if (!ExpectCore(Camera() && !Camera()->bActive && Light() && !Light()->bActive &&
                    !World.GetComponent(*World.GetSkyAtmosphereComponents(), Host)->bActive &&
                    !World.GetComponent(*World.GetSkyLightComponents(), Host)->bActive &&
                    Session.GetSelectedEntity() == Id && Session.GetCommandHistory().GetUndoCount() == Initial + 4,
                    "Existing active components keep their roles and duplicate attempts do not enter history"))
    {
        return false;
    }

    FWorldCameraComponent Lens = *Camera();
    Lens.Priority = 3;
    Lens.bActive = true;
    Lens.NearPlane = 0.25f;
    FTransform Scaled;
    Scaled.Scale = Math::Vector3f(2.0f);
    bOk &= ExpectCore(Session.SetEntityTransform(Id, Scaled) && !Session.SetEntityCamera(Id, Lens) && !Camera()->bActive &&
                      Session.Undo() && Session.SetEntityCamera(Id, Lens), "Reject an invalid primary camera then retry");
    FTransform Original;
    bOk &= ExpectCore(!Session.SetEntityTransform(Id, Scaled) && World.TryGetLocalTransform(Host, Original) &&
                      Original == FTransform{}, "Reject scale on the new primary camera and retain its pose");
    bOk &= ExpectCore(Session.RemoveComponent(Main, Kind::Camera) && !Session.RemoveComponent(Id, Kind::Camera) &&
                      Session.Undo() && Session.RemoveComponent(Id, Kind::Camera) && Session.Undo() &&
                      Camera() && Camera()->Priority == 3 && Camera()->NearPlane == 0.25f && World.HasTransform(Host),
                      "Protect the remaining camera, restore authored parameters and preserve the host transform");

    FEntity SunEntity;
    bOk &= ExpectCore(Scene.TryFindEntity(Sun, SunEntity) && !World.HasTransform(SunEntity) &&
                      Session.AddComponent(Sun, Kind::Camera) && World.HasTransform(SunEntity) &&
                      Session.Undo() && !World.HasTransform(SunEntity) && Session.Redo() && World.HasTransform(SunEntity) &&
                      Session.Undo(), "A generated transform belongs to the same history step as its camera");
    bOk &= ExpectCore(Session.RemoveComponent(Sun, Kind::DirectionalLight) &&
                      Session.AddComponent(Sun, Kind::DirectionalLight) && Session.Undo(), "Add an active sun when no other is active");
    auto* OtherSun = World.GetComponent(*World.GetDirectionalLightComponents(), Host);
    if (!OtherSun)
    {
        return false;
    }
    OtherSun->bActive = true;
    const auto UndoSteps = Session.GetCommandHistory().GetUndoCount();
    bOk &= ExpectCore(!Session.Undo() && Session.GetCommandHistory().GetUndoCount() == UndoSteps &&
                      !World.GetComponent(*World.GetDirectionalLightComponents(), SunEntity),
                      "Failed restore cannot add a second active sun or consume history");
    World.GetComponent(*World.GetDirectionalLightComponents(), Host)->bActive = false;
    bOk &= ExpectCore(Session.Undo(), "Retry the same restore after the conflict clears");
    const String Path = Files.FilePath("Components.json");
    bOk &= ExpectCore(Session.SaveSceneAs(Path.View()).bSuccess && !Session.IsSceneDirty() &&
                      Session.RemoveComponent(Id, Kind::SkyLight) && Session.IsSceneDirty() && Session.Undo() &&
                      !Session.IsSceneDirty() && Session.ReloadActiveScene(Scheduler, Renderer), "Component save point and reload");
    FWorld& Loaded = Session.GetScene()->GetWorld();
    bOk &= ExpectCore(Session.GetScene()->TryFindEntity(Id, Host) && Loaded.GetComponent(*Loaded.GetCameraComponents(), Host) &&
                      Loaded.GetComponent(*Loaded.GetCameraComponents(), Host)->Priority == 3 &&
                      Loaded.GetComponent(*Loaded.GetDirectionalLightComponents(), Host) &&
                      Loaded.GetComponent(*Loaded.GetSkyAtmosphereComponents(), Host) &&
                      Loaded.GetComponent(*Loaded.GetSkyLightComponents(), Host), "All added components survive a scene round trip");
    return bOk;
}

const FEditorPropertyRow* FindPropertyRow(const FEditorInspection& View, EEditorCommandKind Kind, StringView Name)
{
    for (const auto& Row : View.Rows)
    {
        if (Row.Group->Kind == Kind && Row.Field->Info->Name == Name) return &Row;
    }
    return nullptr;
}

bool TestReflectedInspector()
{
    using Component = EEditorComponentKind;
    using Kind = EEditorCommandKind;
    FTestDirectory Files;
    FRenderFrameScheduler Scheduler;
    FSceneRenderer Renderer;
    FEditorSession Session;
    const auto& Inspector = Session.GetInspector();
    const auto& Registry = Inspector.GetRegistry();
    FSceneEntityId Id;
    FEditorInspection View;
    if (!ExpectCore(Files.IsValid() && Inspector.GetGroups().Size() == 6 && Registry.GetEnumCount() == 1 &&
                    Session.NewScene(Scheduler, Renderer) && Session.CreateEmptyEntity(&Id) &&
                    Session.AddComponent(Id, Component::DirectionalLight) && Session.AddComponent(Id, Component::Camera) &&
                    Session.AddComponent(Id, Component::SkyAtmosphere) && Session.AddComponent(Id, Component::SkyLight) &&
                    Inspector.Read(Session, Id, View) && View.Rows.Size() == 25, "Register and enumerate Inspector fields")) return false;

    const auto* Power = FindPropertyRow(View, Kind::DirectionalLight, "Intensity");
    const auto* Color = FindPropertyRow(View, Kind::DirectionalLight, "Color");
    const auto* Active = FindPropertyRow(View, Kind::DirectionalLight, "bActive");
    const auto* Sky = FindPropertyRow(View, Kind::SkyLight, "SourceMode");
    const auto* Haze = FindPropertyRow(View, Kind::SkyAtmosphere, "MieAnisotropy");
    const auto* Priority = FindPropertyRow(View, Kind::Camera, "Priority");
    const auto* Near = FindPropertyRow(View, Kind::Camera, "NearPlane");
    const auto* Position = FindPropertyRow(View, Kind::Transform, "Translation");
    const auto* Rotation = FindPropertyRow(View, Kind::Transform, "Rotation");
    if (!ExpectCore(Power && Color && Active && Sky && Haze && Priority && Near && Position && Rotation &&
                    Power->Field->Max == MaxDirectionalLightIntensity && Sky->Field->Enum && Sky->Field->Enum->Values.Size() == 2,
                    "Publish controls, directional range and reflected choices")) return false;
    for (const auto& Row : View.Rows)
    {
        const auto* Type = Registry.FindType(Row.Field->Key.Owner);
        if (!ExpectCore(Type && Type->FindProperty(Row.Field->Key.Property) == Row.Field->Info &&
                        Row.Value.Type == Row.Field->Info->ValueTypeId, "Every row resolves its reflected member")) return false;
    }

    const auto& History = Session.GetCommandHistory();
    const auto Initial = History.GetUndoCount();
    const auto Key = Power->Field->Key;
    auto Value = Power->Value;
    auto Mode = Sky->Value;
    auto Enable = Active->Value;
    auto Clip = Near->Value;
    Value.Scalar = MaxDirectionalLightIntensity + 1;
    Mode.Choice = 256;
    Enable.Boolean = true;
    Clip.Scalar = 2000;
    bool bOk = ExpectCore(!Inspector.Apply(Session, Id, Key, Value) && !Inspector.Apply(Session, Id, Key, Color->Value) &&
                          !Inspector.Apply(Session, {}, Key, Power->Value) &&
                          !Inspector.Apply(Session, Id, {Priority->Field->Key.Owner, Key.Property}, Power->Value) &&
                          !Inspector.Apply(Session, Id, Sky->Field->Key, Mode) && !Inspector.Apply(Session, Id, Active->Field->Key, Enable) &&
                          !Inspector.Apply(Session, Id, Near->Field->Key, Clip) && History.GetUndoCount() == Initial,
                          "Bad type, owner, entity, clipped camera, overflow enum and active light conflict leave no history");

    auto Tint = Color->Value;
    Tint.Vector = Math::Vector3f(0.2f, 0.4f, 0.6f);
    Value.Scalar = 3;
    bOk &= ExpectCore(Inspector.Apply(Session, Id, Key, Value, EEditorEditMode::Continuous), "Start reflected drag");
    Value.Scalar = 6;
    bOk &= ExpectCore(Inspector.Apply(Session, Id, Key, Value, EEditorEditMode::Continuous) &&
                      Inspector.Apply(Session, Id, Color->Field->Key, Tint, EEditorEditMode::Continuous), "Continue drag then edit color");
    Session.FinishEdit();
    FEntity Entity;
    if (!Session.GetScene()->TryFindEntity(Id, Entity)) return false;
    auto& World = Session.GetScene()->GetWorld();
    auto Light = [&]() { return World.GetComponent(*World.GetDirectionalLightComponents(), Entity); };
    bOk &= ExpectCore(History.GetUndoCount() == Initial + 2 && Session.Undo() && Light()->Intensity == 6 &&
                      Light()->Color == Color->Value.Vector && Session.Undo() && Light()->Intensity == Power->Value.Scalar &&
                      Session.Redo() && Session.Redo(), "Split gestures by property with independent undo and redo");
    bOk &= ExpectCore(Inspector.Reset(Session, Id, Key) && Light()->Intensity == FWorldDirectionalLightComponent{}.Intensity &&
                      Light()->Color == Tint.Vector && Inspector.Reset(Session, Id, Key) && History.GetUndoCount() == Initial + 3 &&
                      Session.Undo() && Light()->Intensity == 6, "Single-field reset preserves sibling and skips redundant edits");
    bOk &= ExpectCore(Session.RemoveComponent(Id, Component::DirectionalLight) && !Inspector.Apply(Session, Id, Key, Value) &&
                      !Inspector.Reset(Session, Id, Key) && Session.Undo() && Light()->Intensity == 6, "Reject a stale property after removal");

    auto P = Position->Value;
    P.Vector = Math::Vector3f(2, 3, 4);
    auto Q = Rotation->Value;
    Q.Rotation = Math::Quaternionf(0, 1, 0, 0);
    auto Rank = Priority->Value;
    Rank.Integer = 7;
    auto Air = Haze->Value;
    Air.Scalar = 0.3f;
    Mode.Choice = static_cast<uint64>(ESkyLightSourceMode::SpecifiedColor);
    const auto Path = Files.FilePath("Inspector.json");
    FEditorInspection Loaded;
    if (!ExpectCore(Inspector.Apply(Session, Id, Position->Field->Key, P) &&
                    Inspector.Apply(Session, Id, Rotation->Field->Key, Q) &&
                    Inspector.Apply(Session, Id, Priority->Field->Key, Rank) &&
                    Inspector.Apply(Session, Id, Haze->Field->Key, Air) &&
                    Inspector.Apply(Session, Id, Sky->Field->Key, Mode) && Session.SaveSceneAs(Path.View()).bSuccess &&
                    Session.ReloadActiveScene(Scheduler, Renderer) && Inspector.Read(Session, Id, Loaded) &&
                    Loaded.Rows.Size() == View.Rows.Size(), "Save and reload reflected scene edits")) return false;
    const auto Matches = [&](const FEditorPropertyRow* Source, auto Check) {
        const auto* Row = FindPropertyRow(Loaded, Source->Group->Kind, Source->Field->Info->Name);
        return Row && Row->Field->Key.Property == Source->Field->Key.Property && Check(Row->Value);
    };
    bOk &= ExpectCore(Matches(Power, [](const auto& V) { return V.Scalar == 6; }) &&
                      Matches(Color, [&](const auto& V) { return V.Vector == Tint.Vector; }) &&
                      Matches(Position, [&](const auto& V) { return V.Vector == P.Vector; }) &&
                      Matches(Rotation, [](const auto& V) { return V.Rotation.y == 1; }) &&
                      Matches(Priority, [](const auto& V) { return V.Integer == 7; }) &&
                      Matches(Haze, [&](const auto& V) { return V.Scalar == Air.Scalar; }) &&
                      Matches(Sky, [&](const auto& V) { return V.Choice == Mode.Choice; }) && !Session.IsSceneDirty(),
                      "Stable property identities and authored values after reload");
    return bOk;
}

bool TestHierarchyEditing()
{
    FTestDirectory Files;
    FRenderFrameScheduler Scheduler;
    FSceneRenderer Renderer;
    FEditorSession Session;
    FSceneEntityId Root, Child, Leaf, Camera, Sun, Sky;
    if (!ExpectCore(Files.IsValid() && Session.NewScene(Scheduler, Renderer) &&
                    Session.CreateEmptyEntity(&Root) && Session.CreateEmptyEntity(&Child) && Session.CreateEmptyEntity(&Leaf),
                    "Create hierarchy fixture")) return false;

    FScene& Scene = *Session.GetScene();
    FWorld& World = Scene.GetWorld();
    FEntity A, B, C;
    const FEntity Main = World.GetCameraComponents()->GetEntities()[0];
    const FEntity Light = World.GetDirectionalLightComponents()->GetEntities()[0];
    const FEntity Atmosphere = World.GetSkyAtmosphereComponents()->GetEntities()[0];
    if (!ExpectCore(Scene.TryFindEntity(Root, A) && Scene.TryFindEntity(Child, B) && Scene.TryFindEntity(Leaf, C) &&
                    Scene.TryGetEntityId(Main, Camera) && Scene.TryGetEntityId(Light, Sun) &&
                    Scene.TryGetEntityId(Atmosphere, Sky), "Find hierarchy entities")) return false;
    auto ParentIs = [](const FWorld& W, FEntity Entity, FEntity Parent) {
        FEntity Current;
        return W.TryGetTransformParent(Entity, Current) && Current == Parent;
    };
    const StringView Label = "\xe7\x81\xaf\xe6\x9e\xb6 ##1";
    bool bOk = ExpectCore(Session.RenameEntity(Root, Label) && Session.RenameEntity(Root, Label) &&
                          !Session.RenameEntity(Root, "bad\nname") && Session.Undo() && Scene.GetEntityName(A).IsEmpty() &&
                          Session.Redo() && Scene.GetEntityName(A) == Label && Session.RenameEntity(Root, {}) &&
                          Session.Undo() && Scene.GetEntityName(A) == Label, "Names undo, clear and reject malformed input");
    bOk &= ExpectCore(Session.ReparentEntity(Sun, Sky) && ParentIs(World, Light, Atmosphere) &&
                      Session.Undo() && !World.HasTransform(Light) && !World.HasTransform(Atmosphere) &&
                      Session.Redo() && ParentIs(World, Light, Atmosphere) && Session.Undo(),
                      "Undo removes only automatically created child and parent transforms");

    FTransform Scaled;
    Scaled.Scale = Math::Vector3f(2.0f);
    bOk &= ExpectCore(Session.SetEntityTransform(Root, Scaled) && Session.ReparentEntity(Camera, Root) &&
                      !Session.DeleteEntity(Root) && ParentIs(World, Main, A) && Session.Undo() && ParentIs(World, Main, {}) &&
                      Session.Undo(), "Protect a camera whose local scale compensates for an ancestor");
    FTransform ParentPose, Local;
    ParentPose.Translation[0] = 5.0f;
    ParentPose.Rotation = Math::Quaternionf::FromAxisAngle(Math::Vector3f(0.0f, 1.0f, 0.0f), 3.0f);
    ParentPose.Scale = Math::Vector3f(-2.0f, 2.0f, 2.0f);
    Math::Matrix4f Matrix;
    bOk &= ExpectCore(Session.SetEntityTransform(Root, ParentPose) && Session.ReparentEntity(Child, Root) &&
                      ParentIs(World, B, A) && World.TryGetWorldMatrix(B, Matrix) && Math::Abs(Matrix(0, 3)) < 1e-4f &&
                      Math::Abs(Matrix(2, 2) - 1.0f) < 1e-4f && Session.ReparentEntity(Child, {}) &&
                      ParentIs(World, B, {}) && Session.Undo() && ParentIs(World, B, A) &&
                      Session.Undo() && World.TryGetLocalTransform(B, Local) && Local == FTransform{},
                      "Keep world pose across rotation, reflection and detach, then undo to exact local pose");
    ParentPose.Scale = Math::Vector3f(2.0f, 1.0f, 1.0f);
    bOk &= ExpectCore(Session.SetEntityTransform(Root, ParentPose) && !Session.ReparentEntity(Child, Root) &&
                      ParentIs(World, B, {}) && !Session.ReparentEntity(Camera, Root, false) && ParentIs(World, Main, {}) &&
                      Session.ReparentEntity(Child, Root, false) && Session.ReparentEntity(Leaf, Child, false) &&
                      Session.RenameEntity(Leaf, "Lamp") && Session.ReparentEntity(Sun, Child, false),
                      "Reject shear and non-rigid camera before accepting a local-space subtree");
    const auto Steps = Session.GetCommandHistory().GetUndoCount();
    bOk &= ExpectCore(!Session.ReparentEntity(Root, Root) && !Session.ReparentEntity(Root, Leaf, false) &&
                      Session.ReparentEntity(Leaf, Child) && Session.GetCommandHistory().GetUndoCount() == Steps &&
                      ParentIs(World, A, {}) && ParentIs(World, C, B), "Cycle and no-op leave tree and history unchanged");
    const auto OriginalCount = Scene.GetEntities().Size();
    const String Path = Files.FilePath("Hierarchy.json");
    FEntity Copy;
    if (!ExpectCore(Session.SaveSceneAs(Path.View()).bSuccess && Session.DuplicateSubtree(Child) &&
                    Scene.GetEntities().Size() == OriginalCount + 3 && Session.GetCommandHistory().GetUndoCount() == Steps + 1 &&
                    Scene.TryFindEntity(Session.GetSelectedEntity(), Copy) && Copy != B && ParentIs(World, Copy, A),
                    "Duplicate selected subtree with original parent in one command")) return false;
    const auto CopyId = Session.GetSelectedEntity();
    FSceneEntityId CopiedLeaf;
    bool bInactiveLight = false;
    for (auto Entity : Scene.GetEntities())
    {
        if (!ParentIs(World, Entity, Copy)) continue;
        if (Scene.GetEntityName(Entity) == StringView("Lamp")) Scene.TryGetEntityId(Entity, CopiedLeaf);
        if (const auto* Component = World.GetComponent(*World.GetDirectionalLightComponents(), Entity))
        {
            bInactiveLight = !Component->bActive;
        }
    }
    bOk &= ExpectCore(CopiedLeaf.IsValid() && CopiedLeaf != Leaf && bInactiveLight && Session.IsSceneDirty() &&
                      Session.Undo() && !Session.IsSceneDirty() && Scene.GetEntities().Size() == OriginalCount &&
                      Session.GetSelectedEntity() == Child && Session.Redo() && Session.GetSelectedEntity() == CopyId &&
                      Scene.TryFindEntity(CopiedLeaf, C) && Scene.TryFindEntity(CopyId, Copy) && ParentIs(World, C, Copy),
                      "Replay restores distinct identities, copied names and inactive light across the save point");
    bOk &= ExpectCore(Session.DeleteEntity(CopyId) && Session.Undo() && Scene.TryFindEntity(CopyId, Copy) &&
                      !Scene.GetEntityName(Copy).IsEmpty() && ParentIs(World, C, Copy) && Session.SaveActiveScene().bSuccess &&
                      Session.ReloadActiveScene(Scheduler, Renderer), "Restore deleted named parent and reload");
    auto& Loaded = *Session.GetScene();
    bOk &= ExpectCore(Loaded.TryFindEntity(Root, A) && Loaded.GetEntityName(A) == Label && Loaded.TryFindEntity(CopyId, Copy) &&
                      Loaded.TryFindEntity(CopiedLeaf, C) && ParentIs(Loaded.GetWorld(), C, Copy) &&
                      Loaded.GetEntityName(C) == StringView("Lamp") && !Session.IsSceneDirty() && !Session.CanUndo(),
                      "Named copy survives persistence with its own children");
    Session.Shutdown(&Scheduler);
    return bOk;
}

bool TestContentGenerationResolution()
{
    FTestDirectory TempDir;
    const String Generation("generations/11111111-1111-4111-8111-111111111111");
    if (!ExpectCore(TempDir.CreateSubdirectory("generations") && TempDir.CreateSubdirectory(Generation) && TempDir.CreateSubdirectory(JoinEditorPath(Generation, "Assets")), "Create published generation directory"))
    {
        return false;
    }
    const String PointerPath = TempDir.FilePath("current.json");
    const String ScenePath = TempDir.FilePath(JoinEditorPath(Generation, "Scene.json"));

    const char PointerText[] = "{\"generation\":\"11111111-1111-4111-8111-111111111111\"}\n";
    const char SceneText[] = "{\"version\":2,\"entities\":[]}\n";
    bool bOk = true;
    bOk &= ExpectCore(WriteContentFileAtomically(PointerPath.View(), {reinterpret_cast<const uint8*>(PointerText), sizeof(PointerText) - 1}) == EFileSystemResult::Success,
                      "Write current.json");
    bOk &= ExpectCore(WriteContentFileAtomically(ScenePath.View(), {reinterpret_cast<const uint8*>(SceneText), sizeof(SceneText) - 1}) == EFileSystemResult::Success,
                      "Write generation Scene.json");

    FEditorContentGeneration Gen;
    FEditorContentGenerationDiagnostic Diag;
    bOk &= ExpectCore(ResolveEditorContentGeneration(TempDir.GetRoot(), Gen, Diag), "ResolveEditorContentGeneration succeeds");
    bOk &= ExpectCore(Gen.Id.ToString().View() == StringView("11111111-1111-4111-8111-111111111111"), "Generation UUID matches");

    return bOk;
}

bool TestViewportPickingGizmoAndFocus()
{
    bool bOk = true;

    UniquePtr<FScene> Scene;
    bOk &= ExpectCore(FScene::Create(Scene), "Create scene for picking/gizmo tests");

    FAssetRegistry Registry;
    FMeshAsset BoxMesh;
    BoxMesh.LocalBounds = FRenderBounds(Math::Vector3f(-0.5f, -0.5f, -0.5f), Math::Vector3f(0.5f, 0.5f, 0.5f));
    FAssetId BoxAssetId;
    bOk &= ExpectCore(FAssetId::TryGenerate(BoxAssetId), "Generate mesh asset UUID");
    TAssetRegistration<FMeshAsset> Reg;
    Reg.Id = BoxAssetId;
    Reg.SoftPath = "Game/TestBox";
    Reg.DisplayName = "TestBox";
    Reg.ProviderName = "EditorCoreTests";
    Reg.Object = &BoxMesh;
    Reg.Ownership = EAssetOwnership::Borrowed;
    FMeshAssetHandle BoxHandle;
    bOk &= ExpectCore(Registry.Register(Reg, BoxHandle) == EAssetRegisterResult::Success, "Register test mesh asset");

    // Camera at (0, 0, 5) looking down -Z
    FSceneEntityId CamId, ParentId, ChildId, LightId;
    bOk &= ExpectCore(FSceneEntityId::TryGenerate(CamId) && FSceneEntityId::TryGenerate(ParentId) &&
                      FSceneEntityId::TryGenerate(ChildId) && FSceneEntityId::TryGenerate(LightId),
                      "Generate entity UUIDs");

    FEntity CamE, ParentE, ChildE, LightE;
    bOk &= ExpectCore(Scene->TryCreateEntity(CamId, CamE), "Create camera");
    FTransform CamT;
    CamT.Translation = Math::Vector3f(0.0f, 0.0f, 5.0f);
    bOk &= ExpectCore(Scene->GetWorld().TryAddTransform(CamE, CamT) == EComponentMutationResult::Added, "Add camera transform");
    FWorldCameraComponent CamComp;
    CamComp.bActive = true;
    bOk &= ExpectCore(Scene->GetWorld().TryAddComponent(*Scene->GetWorld().GetCameraComponents(), CamE, CamComp) == EComponentMutationResult::Added, "Add camera component");

    // Parent rotated 90 deg around Y at (0, 0, 0), Child at local (0, 0, 0) with box mesh
    bOk &= ExpectCore(Scene->TryCreateEntity(ParentId, ParentE), "Create parent");
    FTransform ParentT;
    ParentT.Rotation = Math::Quaternionf::FromAxisAngle(Math::Vector3f(0.0f, 1.0f, 0.0f), 1.57079632679f);
    bOk &= ExpectCore(Scene->GetWorld().TryAddTransform(ParentE, ParentT) == EComponentMutationResult::Added, "Add parent transform");

    bOk &= ExpectCore(Scene->TryCreateEntity(ChildId, ChildE), "Create child box");
    bOk &= ExpectCore(Scene->GetWorld().TryAddTransform(ChildE, FTransform{}) == EComponentMutationResult::Added, "Add child transform");
    bOk &= ExpectCore(Scene->GetWorld().SetTransformParent(ChildE, ParentE) == ETransformParentResult::Reparented, "Parent child under rotated parent");
    FWorldMeshComponent MeshComp;
    MeshComp.Mesh = BoxHandle;
    bOk &= ExpectCore(Scene->GetWorld().TryAddComponent(*Scene->GetWorld().GetMeshComponents(), ChildE, MeshComp) == EComponentMutationResult::Added, "Add box mesh component");

    // Light off to the right at (3, 0, 0)
    bOk &= ExpectCore(Scene->TryCreateEntity(LightId, LightE), "Create light");
    FTransform LightT;
    LightT.Translation = Math::Vector3f(3.0f, 0.0f, 0.0f);
    bOk &= ExpectCore(Scene->GetWorld().TryAddTransform(LightE, LightT) == EComponentMutationResult::Added, "Add light transform");
    FWorldDirectionalLightComponent LightComp;
    bOk &= ExpectCore(Scene->GetWorld().TryAddComponent(*Scene->GetWorld().GetDirectionalLightComponents(), LightE, LightComp) == EComponentMutationResult::Added, "Add light component");

    FEditorSession Session;
    bOk &= ExpectCore(Session.MountHeadlessScene(Move(Scene)), "Mount scene");
    Session.GetCameraNavigation().Start(CamT.ToMatrix());

    FEditorViewportCameraState CamState;
    bOk &= ExpectCore(Session.BuildViewportCameraState(1280, 720, CamState), "Build viewport camera state");

    // 1. Projection <-> Ray unprojection roundtrip consistency
    const Math::Vector3f TargetPt(0.4f, -0.3f, 0.0f);
    Math::Vector2f ProjPx;
    FEditorRay Ray;
    bOk &= ExpectCore(FEditorViewportInteraction::TryProjectWorldPoint(CamState, TargetPt, ProjPx), "Project world point");
    bOk &= ExpectCore(FEditorViewportInteraction::TryBuildViewportRay(CamState, ProjPx[0], ProjPx[1], Ray), "Build ray from projected pixel");
    const float T = (TargetPt[2] - Ray.Origin[2]) / Ray.Direction[2];
    const Math::Vector3f Reconstructed = Ray.Origin + Ray.Direction * T;
    bOk &= ExpectCore((Reconstructed - TargetPt).Length() < 1e-4f, "Ray unprojection matches projection within 1e-4");

    FEditorViewportCameraState Elevated;
    Elevated.CameraToWorld(1, 3) = 2.0f;
    Math::Vector3f Drop;
    bOk &= ExpectCore(FEditorViewportInteraction::TryPlacementPoint(Elevated, 640, 540, Drop) &&
                      Math::Abs(Drop[1]) < 1e-5f && Drop[2] < 0.0f &&
                      FEditorViewportInteraction::TryPlacementPoint(Elevated, 640, 360, Drop) &&
                      Drop == Math::Vector3f(0, 2, -5) && !FEditorViewportInteraction::TryPlacementPoint(Elevated, -1, 0, Drop),
                      "Drop on ground, use fallback for parallel ray and reject out-of-view coordinates");

    // 2. Picking center hits Child box; picking far corner misses
    FSceneEntityId Picked;
    bOk &= ExpectCore(FEditorViewportInteraction::TryPickEntity(*Session.GetScene(), &Registry, CamState, 640.0f, 360.0f, Picked) && Picked == ChildId,
                      "Picking viewport center selects box entity");
    bOk &= ExpectCore(!FEditorViewportInteraction::TryPickEntity(*Session.GetScene(), &Registry, CamState, 20.0f, 20.0f, Picked),
                      "Picking empty corner returns false");

    // 3. Gizmo World-space +X drag on child under 90-deg Y-rotated parent converts world +X into parent-local +Z!
    FEditorViewportInteraction& Interaction = Session.GetViewportInteraction();
    Interaction.SetMode(EEditorGizmoMode::Translate);
    Interaction.SetSpace(EEditorGizmoSpace::World);
    Math::Vector2f AxisMidPx, AxisDragPx;
    bOk &= ExpectCore(FEditorViewportInteraction::TryProjectWorldPoint(CamState, Math::Vector3f(0.35f, 0.0f, 0.0f), AxisMidPx), "Project X axis handle");
    bOk &= ExpectCore(FEditorViewportInteraction::TryProjectWorldPoint(CamState, Math::Vector3f(1.35f, 0.0f, 0.0f), AxisDragPx), "Project X drag target");
    bOk &= ExpectCore(Interaction.BeginDrag(*Session.GetScene(), ChildId, CamState, AxisMidPx[0], AxisMidPx[1]), "Begin Translate X drag");
    bOk &= ExpectCore(Interaction.GetActiveAxis() == EEditorGizmoAxis::X, "Active axis is X");
    FTransform DraggedLocal;
    bOk &= ExpectCore(Interaction.UpdateDrag(*Session.GetScene(), ChildId, CamState, AxisDragPx[0], AxisDragPx[1], DraggedLocal), "Update Translate X drag");
    bOk &= ExpectCore(Session.SetEntityTransform(ChildId, DraggedLocal), "Apply dragged child transform");
    Math::Matrix4f ChildWorldMat;
    bOk &= ExpectCore(Session.GetScene()->GetWorld().TryGetWorldMatrix(ChildE, ChildWorldMat), "Query updated child world matrix");
    bOk &= ExpectCore(std::fabs(ChildWorldMat(0, 3) - 1.0f) < 0.05f && std::fabs(ChildWorldMat(2, 3)) < 0.05f,
                      "World-space +X drag moved rotated child by +1.0 along world X");

    FSceneEntityId EndedId;
    FTransform BeforeT, AfterT;
    bOk &= ExpectCore(Interaction.EndDrag(EndedId, BeforeT, AfterT) && EndedId == ChildId, "EndDrag reports changed transform");

    // 3b. Gizmo Rotate around Z ring changes orientation
    Interaction.SetMode(EEditorGizmoMode::Rotate);
    Interaction.SetSpace(EEditorGizmoSpace::World);
    const Math::Vector3f ChildCenter(ChildWorldMat(0, 3), ChildWorldMat(1, 3), ChildWorldMat(2, 3));
    const float GizmoDist = (Math::Vector3f(0.0f, 0.0f, 5.0f) - ChildCenter).Length();
    const float RingRadius = Math::Clamp(GizmoDist * 0.14f, 0.08f, 100.0f) * 0.9f;
    Math::Vector2f RingStartPx, RingEndPx;
    const float Diag = RingRadius * 0.70710678f;
    bOk &= ExpectCore(FEditorViewportInteraction::TryProjectWorldPoint(CamState, ChildCenter + Math::Vector3f(Diag, Diag, 0.0f), RingStartPx), "Project Z rotate ring start");
    bOk &= ExpectCore(FEditorViewportInteraction::TryProjectWorldPoint(CamState, ChildCenter + Math::Vector3f(-Diag, Diag, 0.0f), RingEndPx), "Project Z rotate ring end");
    bOk &= ExpectCore(Interaction.BeginDrag(*Session.GetScene(), ChildId, CamState, RingStartPx[0], RingStartPx[1]), "Begin Rotate drag");
    FTransform RotatedLocal;
    if (ExpectCore(Interaction.UpdateDrag(*Session.GetScene(), ChildId, CamState, RingEndPx[0], RingEndPx[1], RotatedLocal), "Update Rotate drag"))
    {
        bOk &= ExpectCore(Session.SetEntityTransform(ChildId, RotatedLocal), "Apply rotated child transform");
    }
    else
    {
        bOk = false;
    }
    bOk &= ExpectCore(Interaction.EndDrag(EndedId, BeforeT, AfterT) && EndedId == ChildId, "EndDrag reports changed rotation");

    // 3c. Gizmo Scale along center uniform handle scales entity
    Interaction.SetMode(EEditorGizmoMode::Scale);
    Math::Vector2f CenterPx;
    bOk &= ExpectCore(FEditorViewportInteraction::TryProjectWorldPoint(CamState, ChildCenter, CenterPx), "Project scale center handle");
    bOk &= ExpectCore(Interaction.BeginDrag(*Session.GetScene(), ChildId, CamState, CenterPx[0], CenterPx[1]), "Begin Scale drag");
    bOk &= ExpectCore(Interaction.GetActiveAxis() == EEditorGizmoAxis::Uniform, "Active scale axis is Uniform");
    FTransform ScaledLocal;
    bOk &= ExpectCore(Interaction.UpdateDrag(*Session.GetScene(), ChildId, CamState, CenterPx[0] + 60.0f, CenterPx[1], ScaledLocal), "Update Scale drag");
    bOk &= ExpectCore(ScaledLocal.Scale[0] > 1.2f && ScaledLocal.Scale[1] > 1.2f && ScaledLocal.Scale[2] > 1.2f, "Uniform scale drag grows scale");
    bOk &= ExpectCore(Session.SetEntityTransform(ChildId, ScaledLocal), "Apply scaled child transform");
    bOk &= ExpectCore(Interaction.EndDrag(EndedId, BeforeT, AfterT) && EndedId == ChildId, "EndDrag reports changed scale");
    Interaction.SetMode(EEditorGizmoMode::Translate);

    // 4. Overlay draw list generates grid + selection bounds + gizmo geometry
    FOverlayDrawList Overlay;
    Interaction.BuildOverlayDrawList(*Session.GetScene(), &Registry, ChildId, CamState, Overlay);
    bOk &= ExpectCore(!Overlay.DepthLines.IsEmpty() && !Overlay.TopLines.IsEmpty() && !Overlay.TopTriangles.IsEmpty(),
                      "Overlay draw list populates depth lines (grid+bounds) and top gizmo lines/triangles");

    // 5. Camera speed clamping & FocusSelectedEntity
    Session.GetCameraNavigation().AdjustMoveSpeedByWheel(100.0f);
    bOk &= ExpectCore(Session.GetCameraNavigation().GetMoveSpeed() <= FEditorCameraNavigation::MaxMoveSpeed + 1e-4f, "Wheel speed clamped to max");
    Session.GetCameraNavigation().AdjustMoveSpeedByWheel(-100.0f);
    bOk &= ExpectCore(Session.GetCameraNavigation().GetMoveSpeed() >= FEditorCameraNavigation::MinMoveSpeed - 1e-4f, "Wheel speed clamped to min");
    Session.SelectEntity(LightId);
    bOk &= ExpectCore(Session.FocusSelectedEntity(), "FocusSelectedEntity succeeds");
    const Math::Matrix4f& FocusedCam = Session.GetCameraNavigation().GetCameraToWorld();
    const Math::Vector3f FocusedPos(FocusedCam(0, 3), FocusedCam(1, 3), FocusedCam(2, 3));
    const Math::Vector3f FocusedFwd(-FocusedCam(0, 2), -FocusedCam(1, 2), -FocusedCam(2, 2));
    const Math::Vector3f ToLight = (Math::Vector3f(3.0f, 0.0f, 0.0f) - FocusedPos).Normalized();
    bOk &= ExpectCore(Math::Vector3f::Dot(FocusedFwd, ToLight) > 0.999f, "Focused camera looks directly at selected entity");

    return bOk;
}

bool TestHierarchyDeleteAndRestore()
{
    FTestDirectory TempDir;
    const String Path = TempDir.FilePath("Hierarchy.json");
    UniquePtr<FScene> Scene;
    if (!ExpectCore(FScene::Create(Scene), "Create hierarchy scene"))
    {
        return false;
    }
    enum : std::size_t { Root, Branch, First, Second, Leaf, Count };
    FSceneEntityId Ids[Count];
    FEntity Entities[Count];
    FTransform Locals[Count];
    FWorld& World = Scene->GetWorld();
    for (std::size_t Index = 0; Index < Count; ++Index)
    {
        Locals[Index].Translation[0] = static_cast<float>(Index + 1);
        if (!ExpectCore(FSceneEntityId::TryGenerate(Ids[Index]) && Scene->TryCreateEntity(Ids[Index], Entities[Index]) &&
                        World.TryAddTransform(Entities[Index], Locals[Index]) == EComponentMutationResult::Added, "Create hierarchy node"))
        {
            return false;
        }
    }
    const std::size_t Parents[Count] = {Count, Root, Branch, Branch, First};
    for (std::size_t Index = 1; Index < Count; ++Index)
    {
        if (!ExpectCore(World.SetTransformParent(Entities[Index], Entities[Parents[Index]]) == ETransformParentResult::Reparented,
                        "Build four-level hierarchy"))
        {
            return false;
        }
    }
    FWorldDirectionalLightComponent Sun;
    Sun.Intensity = 5.0f;
    if (!ExpectCore(World.TryAddComponent(*World.GetCameraComponents(), Entities[Root], FWorldCameraComponent{}) == EComponentMutationResult::Added &&
                    World.TryAddComponent(*World.GetDirectionalLightComponents(), Entities[Branch], Sun) == EComponentMutationResult::Added,
                    "Add camera and sun to hierarchy"))
    {
        return false;
    }
    FEditorSession Session;
    if (!ExpectCore(Session.MountHeadlessScene(Move(Scene), {}, Path.View()), "Mount hierarchy scene"))
    {
        return false;
    }
    auto CheckTree = [&](const FScene& Tree)
    {
        if (Tree.GetEntities().Size() != Count)
        {
            return false;
        }
        const auto& TreeWorld = Tree.GetWorld();
        for (std::size_t Index = 0; Index < Count; ++Index)
        {
            FEntity Current, Parent;
            FSceneEntityId ParentId;
            FTransform Local;
            if (!Tree.TryFindEntity(Ids[Index], Current) || !TreeWorld.TryGetLocalTransform(Current, Local) ||
                !(Local == Locals[Index]) || !TreeWorld.TryGetTransformParent(Current, Parent) ||
                (Index == Root ? Parent.IsValid() : (!Tree.TryGetEntityId(Parent, ParentId) || ParentId != Ids[Parents[Index]])))
            {
                return false;
            }
            if (Index == Branch)
            {
                const auto* Light = TreeWorld.GetComponent(*TreeWorld.GetDirectionalLightComponents(), Current);
                if (Light == nullptr || Light->Intensity != Sun.Intensity)
                {
                    return false;
                }
            }
        }
        return true;
    };
    auto Detached = [&]()
    {
        FEntity Parent;
        return !Session.GetScene()->TryFindEntity(Ids[Branch], Parent) && Session.GetScene()->GetEntities().Size() == Count - 1 &&
               World.TryGetTransformParent(Entities[First], Parent) && !Parent.IsValid() &&
               World.TryGetTransformParent(Entities[Second], Parent) && !Parent.IsValid() &&
               World.TryGetTransformParent(Entities[Leaf], Parent) && Parent == Entities[First];
    };
    bool bOk = true;
    bOk &= ExpectCore(Session.DeleteEntity(Ids[Branch]) && Detached(), "Deleting a branch detaches only its direct children");
    Session.SelectEntity(Ids[Leaf]);
    bOk &= ExpectCore(World.SetTransformParent(Entities[Second], Entities[Root]) == ETransformParentResult::Reparented &&
                      !Session.Undo() && Session.GetSelectedEntity() == Ids[Leaf] && Session.IsSceneDirty() && Session.CanUndo(),
                      "Do not overwrite a conflicting child parent");
    bOk &= ExpectCore(World.ClearTransformParent(Entities[Second]) == ETransformParentResult::Reparented && Detached(),
                      "Conflicting child leaves siblings and snapshot intact");
    bOk &= ExpectCore(World.TryAddComponent(*World.GetDirectionalLightComponents(), Entities[Root], Sun) == EComponentMutationResult::Added &&
                      !Session.Undo() && Detached() &&
                      World.RemoveComponent(*World.GetDirectionalLightComponents(), Entities[Root]) == EComponentRemoveResult::Removed,
                      "Restoration refuses to introduce a second active light");
    bOk &= ExpectCore(World.RemoveTransform(Entities[Root]) == EComponentRemoveResult::Removed &&
                      !Session.Undo() && Detached() && Session.GetSelectedEntity() == Ids[Leaf] &&
                      World.TryAddTransform(Entities[Root], Locals[Root]) == EComponentMutationResult::Added,
                      "Restoration requires the original parent transform");
    // The second attachment would close a cycle after the first one succeeds.
    bOk &= ExpectCore(World.SetTransformParent(Entities[Root], Entities[Second]) == ETransformParentResult::Reparented &&
                      !Session.Undo() && Detached() && Session.GetSelectedEntity() == Ids[Leaf] && Session.CanUndo(),
                      "Rollback a partial hierarchy restore");
    bOk &= ExpectCore(World.ClearTransformParent(Entities[Root]) == ETransformParentResult::Reparented &&
                      Session.Undo() && CheckTree(*Session.GetScene()) && !Session.IsSceneDirty(), "Retry restores UUIDs, light and local poses");
    bOk &= ExpectCore(Session.Redo() && Detached() && Session.Undo() && CheckTree(*Session.GetScene()), "Repeat delete and restore");
    FAssetRegistry Registry;
    UniquePtr<FScene> Reloaded;
    bOk &= ExpectCore(Session.SaveActiveScene().bSuccess &&
                      LoadScene(Path.View(), {nullptr, &Registry}, Reloaded) == ESceneOperationResult::Success && CheckTree(*Reloaded),
                      "Saved hierarchy reloads with identical relationships and components");
    return bOk;
}

bool TestUndoRedoCommandHistory()
{
    bool bOk = true;

    UniquePtr<FScene> Scene;
    bOk &= ExpectCore(FScene::Create(Scene), "Create scene for undo/redo tests");

    FSceneEntityId CamId;
    bOk &= ExpectCore(FSceneEntityId::TryGenerate(CamId), "Generate camera UUID");
    FEntity CamE;
    bOk &= ExpectCore(Scene->TryCreateEntity(CamId, CamE), "Create camera");
    bOk &= ExpectCore(Scene->GetWorld().TryAddTransform(CamE, FTransform{}) == EComponentMutationResult::Added, "Add camera transform");
    FWorldCameraComponent CamComp;
    CamComp.bActive = true;
    bOk &= ExpectCore(Scene->GetWorld().TryAddComponent(*Scene->GetWorld().GetCameraComponents(), CamE, CamComp) == EComponentMutationResult::Added, "Add camera comp");

    FEditorSession Session;
    bOk &= ExpectCore(Session.MountHeadlessScene(Move(Scene)), "Mount scene");
    bOk &= ExpectCore(!Session.CanUndo() && !Session.CanRedo(), "Fresh session has empty undo/redo history");

    // 1. Create entity -> Undo removes it -> Redo restores same UUID
    FSceneEntityId NewId;
    bOk &= ExpectCore(Session.CreateEmptyEntity(&NewId), "Create entity pushes command");
    bOk &= ExpectCore(Session.CanUndo() && !Session.CanRedo(), "CanUndo after create");

    // 2. Coalesced transform edit
    FTransform T0;
    FTransform T1;
    T1.Translation = Math::Vector3f(4.0f, 2.0f, -1.0f);
    bOk &= ExpectCore(Session.SetEntityTransform(NewId, T1, EEditorEditMode::Continuous), "Set transform");
    Session.ClearSelection();
    Session.SelectEntity(NewId);

    bOk &= ExpectCore(Session.GetCommandHistory().GetUndoCount() == 2, "2 undo entries (create + transform)");

    // 3. Delete entity -> Undo restores exact UUID + transform!
    bOk &= ExpectCore(Session.DeleteEntity(NewId), "Delete entity pushes command");
    FEntity Found;
    bOk &= ExpectCore(!Session.GetScene()->TryFindEntity(NewId, Found), "Deleted entity absent");
    bOk &= ExpectCore(Session.Undo(), "Undo delete restores entity");
    bOk &= ExpectCore(Session.GetScene()->TryFindEntity(NewId, Found), "Restored entity keeps original UUID");
    FTransform RestoredT;
    bOk &= ExpectCore(Session.GetScene()->GetWorld().TryGetLocalTransform(Found, RestoredT) && RestoredT.Translation == T1.Translation,
                      "Restored entity preserves transform");

    // 4. Undo transform -> reverts to T0; Redo -> back to T1
    bOk &= ExpectCore(Session.Undo(), "Undo transform");
    bOk &= ExpectCore(Session.GetScene()->GetWorld().TryGetLocalTransform(Found, RestoredT) && RestoredT.Translation == T0.Translation,
                      "Undo transform reverts to T0");
    bOk &= ExpectCore(Session.CanRedo(), "CanRedo after undo");

    // 5. New edit truncates Redo branch
    FTransform T2;
    T2.Translation = Math::Vector3f(-2.0f, 0.0f, 0.0f);
    bOk &= ExpectCore(Session.SetEntityTransform(NewId, T2), "Apply new transform");

    bOk &= ExpectCore(!Session.CanRedo(), "New edit truncates redo branch");

    // 6. Undo twice removes created entity completely; Redo restores it
    bOk &= ExpectCore(Session.Undo() && Session.Undo(), "Undo transform2 + create");
    bOk &= ExpectCore(!Session.GetScene()->TryFindEntity(NewId, Found), "Undo create destroys entity");
    bOk &= ExpectCore(Session.Redo() && Session.GetScene()->TryFindEntity(NewId, Found), "Redo create restores original UUID");

    FEditorCommandHistory Bounded(2);
    auto Append = [&](EEditorCommandKind Kind)
    {
        FEditorUndoCommand Cmd;
        Cmd.Kind = Kind;
        Cmd.EntityId = NewId;
        Cmd.AfterTransform = T1;
        Cmd.AfterPBR.Mask = FMaterialOverrides::MetallicFactor;
        Cmd.AfterPBR.Values.MetallicFactor = 0.25f;
        if (!Bounded.TryPrepare(Kind, NewId, EEditorEditMode::Single))
        {
            return false;
        }
        Bounded.Record(Move(Cmd), EEditorEditMode::Single);
        return true;
    };
    bOk &= ExpectCore(Append(EEditorCommandKind::Transform), "Record persistent revision");
    Bounded.MarkSaved();
    bOk &= ExpectCore(Append(EEditorCommandKind::MaterialPBR) && Bounded.IsDirty(), "Material overrides dirty scene");
    Bounded.CommitUndo();
    bOk &= ExpectCore(!Bounded.IsDirty() && Bounded.CanRedo(), "Undo overrides returns to savepoint");
    Bounded.CommitRedo();
    bOk &= ExpectCore(Bounded.IsDirty() && Append(EEditorCommandKind::Transform) &&
                      Bounded.GetUndoCount() == 2 && Bounded.IsDirty(), "Eviction retains independent revisions");
    Bounded.CommitUndo();
    Bounded.CommitUndo();
    bOk &= ExpectCore(!Bounded.IsDirty() && !Bounded.CanUndo(), "Saved revision reachable at oldest boundary");
    bOk &= ExpectCore(Append(EEditorCommandKind::Transform) && Append(EEditorCommandKind::Transform) &&
                      Append(EEditorCommandKind::Transform), "Evict saved revision");
    Bounded.CommitUndo();
    Bounded.CommitUndo();
    bOk &= ExpectCore(Bounded.IsDirty(), "Unreachable savepoint cannot be mistaken for the oldest version");

    // 7. Peer SkyAtmosphere & SkyLight editing, validation, Undo/Redo, and Scene v3 save round-trip
    {
        UniquePtr<FScene> SkyScene;
        bOk &= ExpectCore(FScene::Create(SkyScene), "Create scene for sky atmosphere/light editor tests");
        FSceneEntityId SkyCamId, AtmoId, SkyLightId;
        bOk &= ExpectCore(FSceneEntityId::TryGenerate(SkyCamId) && FSceneEntityId::TryGenerate(AtmoId) && FSceneEntityId::TryGenerate(SkyLightId),
                          "Generate sky scene entity UUIDs");
        FEntity SkyCamE, AtmoE, SkyLightE;
        bOk &= ExpectCore(SkyScene->TryCreateEntity(SkyCamId, SkyCamE) &&
                          SkyScene->TryCreateEntity(AtmoId, AtmoE) &&
                          SkyScene->TryCreateEntity(SkyLightId, SkyLightE),
                          "Create camera, skyAtmosphere, and skyLight entities");
        FWorld& SkyWorld = SkyScene->GetWorld();
        bOk &= ExpectCore(SkyWorld.TryAddTransform(SkyCamE, FTransform{}) == EComponentMutationResult::Added, "Add sky scene camera transform");
        FWorldCameraComponent SkyCamComp;
        SkyCamComp.bActive = true;
        bOk &= ExpectCore(SkyWorld.TryAddComponent(*SkyWorld.GetCameraComponents(), SkyCamE, SkyCamComp) == EComponentMutationResult::Added, "Add sky scene camera");

        FWorldSkyAtmosphereComponent AtmoComp;
        AtmoComp.bActive = true;
        bOk &= ExpectCore(SkyWorld.TryAddComponent(*SkyWorld.GetSkyAtmosphereComponents(), AtmoE, AtmoComp) == EComponentMutationResult::Added, "Add skyAtmosphere component");

        FWorldSkyLightComponent SkyLightComp;
        SkyLightComp.bActive = true;
        bOk &= ExpectCore(SkyWorld.TryAddComponent(*SkyWorld.GetSkyLightComponents(), SkyLightE, SkyLightComp) == EComponentMutationResult::Added, "Add skyLight component");

        FTestDirectory TempDir;
        if (!ExpectCore(TempDir.IsValid(), "Create sky scene save directory"))
        {
            return false;
        }
        const String SkySavePath = TempDir.FilePath("SkyScene.json");

        bOk &= ExpectCore(Session.MountHeadlessScene(Move(SkyScene), {}, SkySavePath.View()), "Mount sky scene");
        bOk &= ExpectCore(!Session.CanUndo() && !Session.CanRedo(), "Mount clears command history");

        FWorldSkyAtmosphereComponent NextAtmo = AtmoComp;
        NextAtmo.SkyLuminanceFactor = 2.25f;
        NextAtmo.MieAnisotropy = 0.65f;
        bOk &= ExpectCore(Session.SetEntitySkyAtmosphere(AtmoId, NextAtmo), "SetEntitySkyAtmosphere accepts valid parameters");


        FWorldSkyAtmosphereComponent BadAtmo = NextAtmo;
        BadAtmo.MieAnisotropy = 1.5f;
        bOk &= ExpectCore(!Session.SetEntitySkyAtmosphere(AtmoId, BadAtmo), "SetEntitySkyAtmosphere rejects out-of-range Mie anisotropy");

        FWorldSkyLightComponent NextSkyLight = SkyLightComp;
        NextSkyLight.SourceMode = ESkyLightSourceMode::SpecifiedColor;
        NextSkyLight.Intensity = 1.75f;
        NextSkyLight.TintColor = Math::Vector3f(0.8f, 0.9f, 1.0f);
        bOk &= ExpectCore(Session.SetEntitySkyLight(SkyLightId, NextSkyLight), "SetEntitySkyLight accepts valid parameters");


        FWorldSkyLightComponent BadSkyLight = NextSkyLight;
        BadSkyLight.Intensity = -0.5f;
        bOk &= ExpectCore(!Session.SetEntitySkyLight(SkyLightId, BadSkyLight), "SetEntitySkyLight rejects negative intensity");

        // Save Scene v3 and verify round-trip
        const FEditorSaveResult SkySaveRes = Session.SaveActiveScene();
        bOk &= ExpectCore(SkySaveRes.bSuccess, "SaveActiveScene writes Scene v3 cleanly");
        Array<uint8> SavedBytes;
        bOk &= ExpectCore(ReadContentFile(SkySavePath.View(), MaxSceneDocumentBytes, SavedBytes) == EFileSystemResult::Success, "Read back saved Scene v3");
        FSceneDocument DecodedV3;
        const StringView SavedJson(reinterpret_cast<const char*>(SavedBytes.Data()), SavedBytes.Size());
        bOk &= ExpectCore(DecodeSceneDocument(SavedJson, DecodedV3) == ESceneDocumentResult::Success && DecodedV3.Entities.Size() == 3, "Saved Scene v3 decodes with 3 peer entities");
        bool bFoundAtmosphere = false;
        bool bFoundSkyLight = false;
        for (const FSceneEntityRecord& Record : DecodedV3.Entities)
        {
            bFoundAtmosphere |= Record.Id == AtmoId && Record.bHasSkyAtmosphere && Record.SkyAtmosphere.SkyLuminanceFactor == NextAtmo.SkyLuminanceFactor;
            bFoundSkyLight |= Record.Id == SkyLightId && Record.bHasSkyLight && Record.SkyLight.SourceMode == NextSkyLight.SourceMode && Record.SkyLight.Intensity == NextSkyLight.Intensity;
        }
        bOk &= ExpectCore(bFoundAtmosphere && bFoundSkyLight, "Scene v3 preserves both sky components and their edited values");

        // Undo SkyLight -> Undo SkyAtmosphere -> Redo both
        bOk &= ExpectCore(Session.Undo(), "Undo SkyLight edit");
        const auto* CurSkyLight = Session.GetScene()->GetWorld().GetComponent(*Session.GetScene()->GetWorld().GetSkyLightComponents(), SkyLightE);
        bOk &= ExpectCore(CurSkyLight != nullptr && CurSkyLight->SourceMode == ESkyLightSourceMode::CaptureAtmosphere && CurSkyLight->Intensity == 1.0f,
                          "Undo restores original SkyLight component");

        bOk &= ExpectCore(Session.Undo(), "Undo SkyAtmosphere edit");
        const auto* CurAtmo = Session.GetScene()->GetWorld().GetComponent(*Session.GetScene()->GetWorld().GetSkyAtmosphereComponents(), AtmoE);
        bOk &= ExpectCore(CurAtmo != nullptr && CurAtmo->SkyLuminanceFactor == 1.0f,
                          "Undo restores original SkyAtmosphere component");

        bOk &= ExpectCore(Session.Redo() && Session.Redo(), "Redo SkyAtmosphere and SkyLight edits");
        bOk &= ExpectCore(CurAtmo->SkyLuminanceFactor == 2.25f && CurSkyLight->Intensity == 1.75f &&
                          CurSkyLight->SourceMode == ESkyLightSourceMode::SpecifiedColor,
                          "Redo reapplies SkyAtmosphere and SkyLight edits");
    }

    return bOk;
}

} // namespace

bool RunEditorMeshTests(FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer)
{
    FTestDirectory Files;
    auto WriteAsset = [&](FAssetId& Id, StringView Name, const auto& Payload) {
        Array<uint8> Bytes;
        String FileName(Name);
        FileName.Append(".leasset");
        const String Path = Files.FilePath(FileName.View());
        const String Logical = JoinEditorPath("Game", Name);
        return FAssetId::TryGenerate(Id) && EncodeAssetFile(Id, Logical.View(), Payload, Bytes) == EAssetFormatResult::Success &&
               WriteContentFileAtomically(Path.View(), Bytes.AsSpan()) == EFileSystemResult::Success;
    };
    FMeshAssetData Triangle;
    Triangle.Positions = {Math::Vector3f(-0.5f, -0.5f, 0.0f), Math::Vector3f(0.5f, -0.5f, 0.0f), Math::Vector3f(0.0f, 0.5f, 0.0f)};
    Triangle.Indices = {0, 2, 1};
    Triangle.BoundsMin = Math::Vector3f(-0.5f, -0.5f, 0.0f);
    Triangle.BoundsMax = Math::Vector3f(0.5f, 0.5f, 0.0f);
    FCpuTextureAsset Texture;
    Texture.Width = Texture.Height = 1;
    Texture.Pixels = {128, 128, 128, 255};
    FMaterialAssetData Textured;
    FAssetId Mesh, First, Second, NeedsUV;
    FAssetMount Mount{"Game", Files.GetRoot()};
    auto Catalog = TryMakeShared<FAssetCatalog>();
    UniquePtr<FScene> Seed;
    FEditorSession Session;
    FSceneEntityId Id;
    if (!ExpectCore(Files.IsValid() && WriteAsset(Mesh, "Triangle", Triangle) && WriteAsset(First, "First", FMaterialAssetData{}) &&
                    WriteAsset(Second, "Second", FMaterialAssetData{}) && WriteAsset(Textured.BaseColorTexture, "Color", Texture) &&
                    WriteAsset(NeedsUV, "NeedsUV", Textured) && Catalog && Catalog->Rebuild({&Mount, 1}) == EAssetLoadResult::Success &&
                    FScene::Create(Seed) && Session.MountHeadlessScene(Move(Seed), Catalog) &&
                    Session.NewScene(Scheduler, Renderer) && Session.CreateEmptyEntity(&Id), "Create mesh authoring fixture"))
    {
        return false;
    }

    FEditorMaterialView View;
    const auto Steps = Session.GetCommandHistory().GetUndoCount();
    const auto InitialView = Session.GetCameraNavigation().GetCameraToWorld();
    const auto ViewZ = [&]() { return Session.GetCameraNavigation().GetCameraToWorld()(2, 3); };
    bool bOk = ExpectCore(!Session.SetMeshBinding(Id, First, Mesh, Scheduler) &&
                          !Session.SetMeshBinding(Id, Mesh, {}, Scheduler) && !Session.SetMeshBinding(Id, Mesh, NeedsUV, Scheduler) &&
                          !Session.TryGetEntityMaterialView(Id, View) && ViewZ() == InitialView(2, 3) &&
                          Session.GetCommandHistory().GetUndoCount() == Steps,
                          "Reject swapped types, missing material and a UV mismatch without adding a mesh");
    auto Matches = [&](FAssetId Material) {
        return Session.TryGetEntityMaterialView(Id, View) && View.MeshId == Mesh && View.MaterialId == Material;
    };
    const FWorld& World = Session.GetScene()->GetWorld();
    FTransform MainCamera;
    bOk &= ExpectCore(Session.SetMeshBinding(Id, Mesh, First, Scheduler) && Matches(First) &&
                      ViewZ() < InitialView(2, 3) && World.TryGetLocalTransform(World.GetCameraComponents()->GetEntities()[0], MainCamera) &&
                      MainCamera.Translation[2] == InitialView(2, 3), "Frame the first mesh without changing the scene camera");
    Session.GetCameraNavigation().Start(InitialView);
    bOk &= ExpectCore(Session.SetMeshBinding(Id, Mesh, First, Scheduler) && Session.GetCommandHistory().GetUndoCount() == Steps + 1 &&
                      Session.Undo() && !Session.TryGetEntityMaterialView(Id, View) && Session.Redo() && Matches(First),
                      "Load a mesh once and undo or redo the whole binding");
    const String Path = Files.FilePath("Model.json");
    bOk &= ExpectCore(Session.SaveSceneAs(Path.View()).bSuccess && !Session.SetMeshBinding(Id, Mesh, NeedsUV, Scheduler) &&
                      Matches(First) && !Session.IsSceneDirty() && Session.SetMeshBinding(Id, Mesh, Second, Scheduler) && Matches(Second) &&
                      ViewZ() == InitialView(2, 3) && Session.Undo() && Matches(First) && !Session.IsSceneDirty() && Session.Redo() && Matches(Second),
                      "Failed replace preserves original binding and save point, successful replacement replays");
    bOk &= ExpectCore(Session.RemoveComponent(Id, EEditorComponentKind::Mesh) && !Session.TryGetEntityMaterialView(Id, View) &&
                      Session.Undo() && Matches(Second) && Session.SaveActiveScene().bSuccess &&
                      Session.ReloadActiveScene(Scheduler, Renderer) && Matches(Second) && !Session.CanUndo(),
                      "A restored mesh retains its new material across a registry replacement");
    bOk &= ExpectCore(Session.DuplicateSubtree(Id) && Session.GetSelectedEntity() != Id &&
                      Session.TryGetEntityMaterialView(Session.GetSelectedEntity(), View) && View.MeshId == Mesh &&
                      View.MaterialId == Second && Session.Undo() && Session.GetSelectedEntity() == Id && Matches(Second),
                      "Mesh copies reuse asset handles and undo independently");
    const auto& Inspector = Session.GetInspector();
    FEditorInspection Inspection;
    if (!ExpectCore(Inspector.Read(Session, Id, Inspection) && Inspection.MeshId == Mesh && Inspection.MaterialId == Second,
                    "Reflect bound assets")) return false;
    const auto* Roughness = FindPropertyRow(Inspection, EEditorCommandKind::MaterialPBR, "RoughnessFactor");
    if (!ExpectCore(Roughness != nullptr, "Reflect material roughness")) return false;
    const auto Key = Roughness->Field->Key;
    auto Value = Roughness->Value;
    Value.Scalar = Value.Scalar == 0.25f ? 0.5f : 0.25f;
    bOk &= ExpectCore(Inspector.Apply(Session, Id, Key, Value, EEditorEditMode::Single, &Scheduler) && Matches(Second) &&
                      View.CurrentFactors.RoughnessFactor == Value.Scalar && Inspector.Reset(Session, Id, Key, &Scheduler) &&
                      Matches(Second) && View.CurrentFactors.RoughnessFactor == View.DefaultFactors.RoughnessFactor &&
                      Session.Undo(&Scheduler) && Matches(Second) && View.CurrentFactors.RoughnessFactor == Value.Scalar &&
                      Session.Undo(&Scheduler) && Matches(Second) && View.CurrentFactors.RoughnessFactor == Roughness->Value.Scalar,
                      "Reflected PBR override, asset reset and undo respect the inherited value");
    const auto BeforePlace = Session.GetCommandHistory().GetUndoCount();
    const auto BeforeSelection = Session.GetSelectedEntity();
    const Math::Vector3f Position{1.0f, 0.0f, -2.0f};
    bOk &= ExpectCore(!Session.PlaceMesh(Mesh, NeedsUV, Position, Scheduler) && !Session.PlaceMesh(First, Mesh, Position, Scheduler) &&
                      Session.GetScene()->GetWorld().GetMeshComponents()->GetEntities().Size() == 1 &&
                      Session.GetSelectedEntity() == BeforeSelection && Session.GetCommandHistory().GetUndoCount() == BeforePlace &&
                      !Session.IsSceneDirty(), "Failed placements leave no partial entity, selection change or history");
    if (!ExpectCore(Session.PlaceMesh(Mesh, Second, Position, Scheduler), "Place mesh with chosen material")) return false;
    const auto Placed = Session.GetSelectedEntity();
    FEntity Found;
    FTransform Local;
    bOk &= ExpectCore(Placed != Id && Session.GetScene()->TryFindEntity(Placed, Found) &&
                      Session.GetScene()->GetWorld().TryGetLocalTransform(Found, Local) && Local.Translation == Position &&
                      !Session.GetScene()->GetEntityName(Found).IsEmpty() && Session.GetCommandHistory().GetUndoCount() == BeforePlace + 1 &&
                      Session.Undo() && !Session.GetScene()->TryFindEntity(Placed, Found) && !Session.IsSceneDirty() &&
                      Session.Redo() && Session.TryGetEntityMaterialView(Placed, View) && View.MaterialId == Second &&
                      Session.SaveActiveScene().bSuccess, "Single-step placement and redo keep the original UUID and transform");

    const auto Uploads = Session.GetTextureUploadCount();
    const auto Base = View.DefaultFactors;
    auto Invalid = Base;
    Invalid.OcclusionStrength = 2.0f;
    bOk &= ExpectCore(!Session.UpdateEntityMaterialPBRFactors(Id, Invalid) && !Session.IsSceneDirty() &&
                      Inspector.Apply(Session, Id, Key, Value, EEditorEditMode::Single, &Scheduler) && Session.IsSceneDirty() &&
                      Matches(Second) && View.Overrides.Mask == FMaterialOverrides::RoughnessFactor &&
                      Session.TryGetEntityMaterialView(Placed, View) && View.CurrentFactors == Base &&
                      Session.GetTextureUploadCount() == Uploads, "Editing one instance preserves its sibling and shared textures");
    {
        FWorldRenderSnapshot Snapshot;
        auto BothVisible = Math::Matrix4f::Identity();
        BothVisible(2, 3) = 6.0f;
        Session.GetCameraNavigation().Start(BothVisible);
        const auto& Proxies = Snapshot.GetRenderScene().Meshes;
        bOk &= ExpectCore(Session.BuildRenderSnapshot(0, 800, 600, Snapshot) == EWorldRenderSnapshotBuildResult::Success &&
                          Proxies.Size() == 2 && Proxies[0].Material == Proxies[1].Material && Proxies[0].Material->PBRFactors == Base &&
                          Proxies[0].MaterialOverrides.IsEmpty() != Proxies[1].MaterialOverrides.IsEmpty(),
                          "Shared material and per-mesh overrides reach the render snapshot separately");
    }
    bOk &= ExpectCore(Session.Undo() && !Session.IsSceneDirty() && Session.Redo() && Session.SaveActiveScene().bSuccess &&
                      Session.ReloadActiveScene(Scheduler, Renderer) && Matches(Second) &&
                      View.Overrides.Mask == FMaterialOverrides::RoughnessFactor && View.CurrentFactors.RoughnessFactor == Value.Scalar &&
                      Session.TryGetEntityMaterialView(Placed, View) && View.Overrides.IsEmpty() && View.CurrentFactors == Base,
                      "Savepoint, disk reload and registry replacement preserve only authored fields");
    bOk &= ExpectCore(!Session.ApplyMaterial(Id, NeedsUV, Scheduler) && !Session.IsSceneDirty() && Matches(Second) &&
                      !View.Overrides.IsEmpty() && Session.ApplyMaterial(Id, First, Scheduler) && Matches(First) &&
                      View.Overrides.IsEmpty() && Session.Undo() && Matches(Second) && View.CurrentFactors.RoughnessFactor == Value.Scalar,
                      "Material replacement clears overrides, rollback and undo restore them");
    if (!ExpectCore(Session.DuplicateSubtree(Id), "Duplicate instance")) return false;
    const auto Copy = Session.GetSelectedEntity();
    bOk &= ExpectCore(Session.TryGetEntityMaterialView(Copy, View) && View.CurrentFactors.RoughnessFactor == Value.Scalar &&
                      Session.ResetEntityMaterialPBRFactors(Copy) && Session.TryGetEntityMaterialView(Copy, View) && View.Overrides.IsEmpty() &&
                      Matches(Second) && View.CurrentFactors.RoughnessFactor == Value.Scalar && Session.DeleteEntity(Id) &&
                      Session.Undo() && Matches(Second) && View.CurrentFactors.RoughnessFactor == Value.Scalar &&
                      Inspector.Reset(Session, Id, Key, &Scheduler) && Matches(Second) && View.Overrides.IsEmpty(),
                      "Copy, reset, delete and undo operate on instance values");
    // Simulate a catalog refresh that made an authored metallic value equal to the asset default.
    auto& CurrentWorld = Session.GetScene()->GetWorld();
    if (!Session.GetScene()->TryFindEntity(Id, Found)) return false;
    auto* Component = CurrentWorld.GetComponent(*CurrentWorld.GetMeshComponents(), Found);
    if (!Component) return false;
    Component->MaterialOverrides = {FMaterialOverrides::MetallicFactor, Base};
    FEditorInspection Overridden;
    if (!ExpectCore(Inspector.Apply(Session, Id, Key, Value, EEditorEditMode::Single) &&
                    Inspector.Read(Session, Id, Overridden), "Reflect field inheritance after a catalog refresh")) return false;
    const auto* Metal = FindPropertyRow(Overridden, EEditorCommandKind::MaterialPBR, "MetallicFactor");
    const auto* Rough = FindPropertyRow(Overridden, EEditorCommandKind::MaterialPBR, "RoughnessFactor");
    bOk &= ExpectCore(Metal && Metal->bOverridden && Rough && Rough->bOverridden &&
                      Inspector.Reset(Session, Id, Key) && Matches(Second) && View.Overrides.Mask == FMaterialOverrides::MetallicFactor &&
                      Inspector.Reset(Session, Id, Metal->Field->Key) && Matches(Second) && View.Overrides.IsEmpty() &&
                      Session.Undo() && Matches(Second) && View.Overrides.Mask == FMaterialOverrides::MetallicFactor,
                      "A field equal to the new default remains authored until explicitly reset");
    const auto BeforePlay = Session.GetTextureUploadCount();
    auto* AuthorScene = Session.GetScene();
    if (!ExpectCore(Session.StartPlay(), "Enter play with material instances")) return false;
    FWorldRenderSnapshot PlaySnapshot;
    bOk &= ExpectCore(Session.GetScene() != AuthorScene && Matches(Second) && View.Overrides.Mask == FMaterialOverrides::MetallicFactor &&
                      !Session.SetMeshBinding(Id, Mesh, First, Scheduler) && !Session.PlaceMesh(Mesh, Second, Position, Scheduler) &&
                      !Session.ResetEntityMaterialPBRFactors(Id) && Session.TickWorld({77, 0.01, 99.0}) &&
                      Session.BuildRenderSnapshot(0, 960, 540, PlaySnapshot) == EWorldRenderSnapshotBuildResult::Success &&
                      Session.GetTextureUploadCount() == BeforePlay && Session.StopPlay() && Session.GetScene() == AuthorScene &&
                      Matches(Second) && View.Overrides.Mask == FMaterialOverrides::MetallicFactor,
                      "Play keeps sparse material values, blocks binding edits and reuses the GPU registry");
    Session.Shutdown(&Scheduler);
    return bOk;
}

bool RunEditorPlayTests();

bool RunEditorCoreTests()
{
    bool bOk = true;
    bOk &= TestLogBufferCaptureAndBound();
    bOk &= TestSessionEntityEditingAndSafeSave();
    bOk &= TestDocumentActions();
    bOk &= TestSceneDocuments();
    bOk &= RunEditorPlayTests();
    bOk &= TestSceneComponents();
    bOk &= TestHierarchyEditing();
    bOk &= TestReflectedInspector();
    bOk &= TestContentGenerationResolution();
    bOk &= TestViewportPickingGizmoAndFocus();
    bOk &= TestUndoRedoCommandHistory();
    bOk &= TestHierarchyDeleteAndRestore();
    return bOk;
}

} // namespace LE
