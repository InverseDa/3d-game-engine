#include "EditorCore/EditorContentGeneration.h"
#include "EditorCore/EditorLogBuffer.h"
#include "EditorCore/EditorSession.h"
#include "EditorCore/EditorViewportInteraction.h"
#include "FileSystem/FileSystem.h"
#include "Logger/Log.h"
#include "Renderer/RenderAssets.h"
#include "Scene/Scene.h"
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
    bOk &= ExpectCore(Session.MountHeadlessScene(std::move(Scene), {}, SavePath.View()), "Mount headless scene");
    bOk &= ExpectCore(Session.GetSelectedEntity().IsValid(), "Initial selection populated");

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

    // Delete created entity
    bOk &= ExpectCore(Session.DeleteEntity(CreatedId), "Delete created entity succeeds");
    bOk &= ExpectCore(!Session.GetSelectedEntity().IsValid(), "Selection cleared after deleting selected entity");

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
    bOk &= ExpectCore(Session.MountHeadlessScene(std::move(Scene)), "Mount scene");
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
    bOk &= ExpectCore(Session.MountHeadlessScene(std::move(Scene)), "Mount scene");
    bOk &= ExpectCore(!Session.CanUndo() && !Session.CanRedo(), "Fresh session has empty undo/redo history");

    // 1. Create entity -> Undo removes it -> Redo restores same UUID
    FSceneEntityId NewId;
    bOk &= ExpectCore(Session.CreateEmptyEntity(&NewId), "Create entity pushes command");
    bOk &= ExpectCore(Session.CanUndo() && !Session.CanRedo(), "CanUndo after create");

    // 2. Coalesced transform edit
    FTransform T0;
    FTransform T1;
    T1.Translation = Math::Vector3f(4.0f, 2.0f, -1.0f);
    bOk &= ExpectCore(Session.SetEntityTransform(NewId, T1), "Set transform");
    Session.RecordTransformChange(NewId, T0, T1, "Translate Entity");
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
    Session.RecordTransformChange(NewId, T0, T2, "Translate Entity 2");
    bOk &= ExpectCore(!Session.CanRedo(), "New edit truncates redo branch");

    // 6. Undo twice removes created entity completely; Redo restores it
    bOk &= ExpectCore(Session.Undo() && Session.Undo(), "Undo transform2 + create");
    bOk &= ExpectCore(!Session.GetScene()->TryFindEntity(NewId, Found), "Undo create destroys entity");
    bOk &= ExpectCore(Session.Redo() && Session.GetScene()->TryFindEntity(NewId, Found), "Redo create restores original UUID");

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

        bOk &= ExpectCore(Session.MountHeadlessScene(std::move(SkyScene), {}, SkySavePath.View()), "Mount sky scene");
        bOk &= ExpectCore(!Session.CanUndo() && !Session.CanRedo(), "Mount clears command history");

        FWorldSkyAtmosphereComponent NextAtmo = AtmoComp;
        NextAtmo.SkyLuminanceFactor = 2.25f;
        NextAtmo.MieAnisotropy = 0.65f;
        bOk &= ExpectCore(Session.SetEntitySkyAtmosphere(AtmoId, NextAtmo), "SetEntitySkyAtmosphere accepts valid parameters");
        Session.RecordSkyAtmosphereChange(AtmoId, AtmoComp, NextAtmo);

        FWorldSkyAtmosphereComponent BadAtmo = NextAtmo;
        BadAtmo.MieAnisotropy = 1.5f;
        bOk &= ExpectCore(!Session.SetEntitySkyAtmosphere(AtmoId, BadAtmo), "SetEntitySkyAtmosphere rejects out-of-range Mie anisotropy");

        FWorldSkyLightComponent NextSkyLight = SkyLightComp;
        NextSkyLight.SourceMode = ESkyLightSourceMode::SpecifiedColor;
        NextSkyLight.Intensity = 1.75f;
        NextSkyLight.TintColor = Math::Vector3f(0.8f, 0.9f, 1.0f);
        bOk &= ExpectCore(Session.SetEntitySkyLight(SkyLightId, NextSkyLight), "SetEntitySkyLight accepts valid parameters");
        Session.RecordSkyLightChange(SkyLightId, SkyLightComp, NextSkyLight);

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

bool RunEditorCoreTests()
{
    bool bOk = true;
    bOk &= TestLogBufferCaptureAndBound();
    bOk &= TestSessionEntityEditingAndSafeSave();
    bOk &= TestContentGenerationResolution();
    bOk &= TestViewportPickingGizmoAndFocus();
    bOk &= TestUndoRedoCommandHistory();
    return bOk;
}

} // namespace LE
