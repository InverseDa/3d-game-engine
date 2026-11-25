#include "EditorCore/EditorContentGeneration.h"
#include "EditorCore/EditorLogBuffer.h"
#include "EditorCore/EditorSession.h"
#include "FileSystem/FileSystem.h"
#include "Logger/Log.h"
#include "Scene/Scene.h"

#include <cstdio>
#include <filesystem>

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
    Buffer.Detach();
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

    const auto TempDir = std::filesystem::temp_directory_path() / "limitless_editor_core_tests";
    std::error_code Ec;
    std::filesystem::create_directories(TempDir, Ec);
    const std::string SavePathStd = (TempDir / "TestScene.json").generic_string();
    const String SavePath(SavePathStd.c_str());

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

    std::filesystem::remove_all(TempDir, Ec);
    return bOk;
}

bool TestContentGenerationResolution()
{
    const auto TempDir = std::filesystem::temp_directory_path() / "limitless_editor_gen_tests";
    std::error_code Ec;
    std::filesystem::remove_all(TempDir, Ec);
    std::filesystem::create_directories(TempDir / "generations" / "11111111-1111-4111-8111-111111111111" / "Assets", Ec);

    const std::string RootStd = TempDir.generic_string();
    const std::string PointerPath = (TempDir / "current.json").generic_string();
    const std::string ScenePath = (TempDir / "generations" / "11111111-1111-4111-8111-111111111111" / "Scene.json").generic_string();

    const char PointerText[] = "{\"generation\":\"11111111-1111-4111-8111-111111111111\"}\n";
    const char SceneText[] = "{\"version\":2,\"entities\":[]}\n";
    bool bOk = true;
    bOk &= ExpectCore(WriteContentFileAtomically(PointerPath.c_str(), {reinterpret_cast<const uint8*>(PointerText), sizeof(PointerText) - 1}) == EFileSystemResult::Success,
                      "Write current.json");
    bOk &= ExpectCore(WriteContentFileAtomically(ScenePath.c_str(), {reinterpret_cast<const uint8*>(SceneText), sizeof(SceneText) - 1}) == EFileSystemResult::Success,
                      "Write generation Scene.json");

    FEditorContentGeneration Gen;
    FEditorContentGenerationDiagnostic Diag;
    bOk &= ExpectCore(ResolveEditorContentGeneration(RootStd.c_str(), Gen, Diag), "ResolveEditorContentGeneration succeeds");
    bOk &= ExpectCore(Gen.Id.ToString().View() == StringView("11111111-1111-4111-8111-111111111111"), "Generation UUID matches");

    std::filesystem::remove_all(TempDir, Ec);
    return bOk;
}

} // namespace

bool RunEditorCoreTests()
{
    bool bOk = true;
    bOk &= TestLogBufferCaptureAndBound();
    bOk &= TestSessionEntityEditingAndSafeSave();
    bOk &= TestContentGenerationResolution();
    return bOk;
}

} // namespace LE
