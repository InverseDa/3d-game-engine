#include "EditorCore/EditorSession.h"

#include "CoreMinimal.h"
#include "Logger/Log.h"
#include "Math/MathUtility.h"
#include "Renderer/RenderFrameScheduler.h"
#include "Renderer/SceneRenderer.h"
#include "Templates/Move.h"
#include "World/DirectionalLight.h"
#include "World/SkyAtmosphere.h"
#include "World/SkyLight.h"

#include <cmath>
#include <cstdlib>

namespace LE
{

LE_DECLARE_LOG_CATEGORY_EXTERN(LogEditor);

struct FEditorSession::FSceneAssets final
{
    explicit FSceneAssets(const SharedPtr<FAssetCatalog>& InCatalog) noexcept
        : Catalog(InCatalog),
          Session(*Catalog, {{&Provider, &FRenderAssetProvider::CreateMesh, &FRenderAssetProvider::DestroyMesh},
                             {&Provider, &FRenderAssetProvider::CreateMaterial, &FRenderAssetProvider::DestroyMaterial}})
    {
    }

    const FAssetRegistry& GetRegistry() const noexcept { return Session.GetRegistry(); }

    // Session borrows its immutable catalog and provider. Destroy Session first.
    SharedPtr<FAssetCatalog> Catalog;
    FRenderAssetProvider Provider;
    FAssetLoadSession Session;
};

namespace
{

bool BuildNewScene(UniquePtr<FScene>& OutScene) noexcept
{
    UniquePtr<FScene> Candidate;
    if (!FScene::Create(Candidate))
    {
        return false;
    }
    FWorld& World = Candidate->GetWorld();
    auto Add = [&](auto* Storage, const auto& Component, FEntity& Entity)
    {
        FSceneEntityId Id;
        return Storage && FSceneEntityId::TryGenerate(Id) && Candidate->TryCreateEntity(Id, Entity) &&
               World.TryAddComponent(*Storage, Entity, Component) == EComponentMutationResult::Added;
    };

    FEntity Camera, Sun, Sky, Ambient;
    FTransform Pose;
    Pose.Translation = Math::Vector3f(0.0f, 2.0f, 6.0f);
    Pose.Rotation = Math::Quaternionf::FromAxisAngle(Math::Vector3f(1.0f, 0.0f, 0.0f), -0.3f);
    FWorldCameraComponent Lens;
    FWorldDirectionalLightComponent Light;
    Light.Direction = Math::Vector3f(-0.5f, -1.0f, -0.35f);
    if (!Lens.DebugName.TryAssign("Main Camera") || !Add(World.GetCameraComponents(), Lens, Camera) ||
        World.TryAddTransform(Camera, Pose) != EComponentMutationResult::Added ||
        !Add(World.GetDirectionalLightComponents(), Light, Sun) ||
        !Add(World.GetSkyAtmosphereComponents(), FWorldSkyAtmosphereComponent{}, Sky) ||
        !Add(World.GetSkyLightComponents(), FWorldSkyLightComponent{}, Ambient))
    {
        return false;
    }
    OutScene = Move(Candidate);
    return true;
}

void LogAssetFailure(const FAssetLoadDiagnostic& Diagnostic) noexcept
{
    LE_LOG(LogEditor, Error, "Content asset '{}' ({}), dependency {}: load={}, file={}, format={}.",
           Diagnostic.Path.Data(), Diagnostic.Id.ToString().Data(), Diagnostic.DependencyId.ToString().Data(),
           static_cast<uint32>(Diagnostic.Result), DescribeFileSystemResult(Diagnostic.FileResult),
           static_cast<uint32>(Diagnostic.FormatResult));
}

bool ResolveMeshCallback(void* Context, FAssetId Id, FMeshAssetHandle& Out) noexcept
{
    FAssetLoadDiagnostic Diagnostic;
    const auto Result = static_cast<FAssetLoadSession*>(Context)->Load(Id, Out, &Diagnostic);
    if (Result != EAssetLoadResult::Success)
    {
        LogAssetFailure(Diagnostic);
    }
    return Result == EAssetLoadResult::Success;
}

struct FMaterialResolveContext
{
    FAssetLoadSession* Session = nullptr;
    FRenderAssetProvider* Provider = nullptr;
};

bool ResolveMaterialCallback(void* Context, FAssetId Id, FMaterialAssetHandle& Out) noexcept
{
    FAssetLoadDiagnostic Diagnostic;
    auto& Resolve = *static_cast<FMaterialResolveContext*>(Context);
    const auto Result = Resolve.Session->Load(Id, Out, &Diagnostic);
    if (Result != EAssetLoadResult::Success)
    {
        LogAssetFailure(Diagnostic);
        if (Result == EAssetLoadResult::ProviderFailed && Resolve.Provider != nullptr)
        {
            LE_LOG(LogEditor, Error, "Material GPU construction: {}.",
                   DescribeTextureUploadResult(Resolve.Provider->GetLastTextureUploadResult()));
        }
    }
    return Result == EAssetLoadResult::Success;
}

SharedPtr<FAssetCatalog> BuildContentCatalog(StringView AssetRoot, const char*& Error) noexcept
{
    auto Catalog = TryMakeShared<FAssetCatalog>();
    if (!Catalog)
    {
        LE_LOG(LogEditor, Error, "Could not allocate a content catalog.");
        Error = "catalog_allocation_failed";
        return {};
    }
    const FAssetMount Mount{"Game", AssetRoot};
    FAssetLoadDiagnostic Diagnostic;
    if (Catalog->Rebuild({&Mount, 1}, &Diagnostic) != EAssetLoadResult::Success)
    {
        LogAssetFailure(Diagnostic);
        Error = "asset_catalog_error";
        return {};
    }
    return Catalog;
}

EFileSystemResult ResolveAuthorScenePath(StringView Path, String& Out) noexcept
{
    std::size_t NameOffset = Path.Size();
    while (NameOffset != 0)
    {
        const char Character = Path[NameOffset - 1];
#if PLATFORM_WINDOWS
        if (Character == '/' || Character == '\\')
#else
        if (Character == '/')
#endif
        {
            break;
        }
        --NameOffset;
    }
    if (NameOffset == 0 || NameOffset == Path.Size())
    {
        return EFileSystemResult::InvalidPath;
    }
    return ResolveContentFile(Path.Substr(0, NameOffset), Path.Substr(NameOffset, Path.Size() - NameOffset), Out);
}

template <typename T> bool HasOtherActive(const TComponentStorage<T>* Storage, FEntity Except = {}) noexcept
{
    if (Storage == nullptr)
    {
        return false;
    }
    const auto Entities = Storage->GetEntities();
    const auto Components = Storage->GetComponents();
    for (std::size_t Index = 0; Index < Components.Size(); ++Index)
    {
        if (Entities[Index] != Except && Components[Index].bActive)
        {
            return true;
        }
    }
    return false;
}

bool IsFiniteVec3(const Math::Vector3f& V) noexcept
{
    return Math::IsFinite(V.Values[0]) && Math::IsFinite(V.Values[1]) && Math::IsFinite(V.Values[2]);
}

bool IsFiniteTransform(const FTransform& Transform) noexcept
{
    return IsFiniteVec3(Transform.Translation) &&
           IsFiniteVec3(Transform.Scale) &&
           Math::IsFinite(Transform.Rotation.x) &&
           Math::IsFinite(Transform.Rotation.y) &&
           Math::IsFinite(Transform.Rotation.z) &&
           Math::IsFinite(Transform.Rotation.w) &&
           (std::fabs(Transform.Rotation.x) + std::fabs(Transform.Rotation.y) +
            std::fabs(Transform.Rotation.z) + std::fabs(Transform.Rotation.w)) > 0.0f;
}

const char* GetSampleDirectoryName(EEditorSampleKind Sample) noexcept
{
    switch (Sample)
    {
    case EEditorSampleKind::Lantern:
        return "LanternContent";
    case EEditorSampleKind::SolidGeometry:
        return "SolidGeometryContent";
    case EEditorSampleKind::DirectionalLight:
        return "DirectionalLightContent";
    case EEditorSampleKind::Demo:
        return "DemoContent";
    }
    return "DemoContent";
}

struct FMeshNormalLookupContext
{
    const FAssetRegistry* Registry = nullptr;
};

bool HasMeshNormalsCallback(const void* Context, FAssetId MeshId) noexcept
{
    const auto& Lookup = *static_cast<const FMeshNormalLookupContext*>(Context);
    if (Lookup.Registry == nullptr)
    {
        return false;
    }
    FMeshAssetHandle Handle;
    if (Lookup.Registry->TryFindById(MeshId, Handle) != EAssetFindResult::Success)
    {
        return false;
    }
    const FMeshAsset* Mesh = nullptr;
    if (Lookup.Registry->Resolve(Handle, Mesh) != EAssetResolveResult::Success || Mesh == nullptr)
    {
        return false;
    }
    return Mesh->bHasNormals;
}

} // namespace

FEditorSession::FEditorSession() noexcept = default;
FEditorSession::~FEditorSession() noexcept
{
    Shutdown();
    ShutdownLogBuffer();
}

bool FEditorSession::InitializeLogBuffer() noexcept
{
    return LogBuffer.Attach();
}

void FEditorSession::ShutdownLogBuffer() noexcept
{
    LogBuffer.Detach();
}

bool FEditorSession::Startup(StringView InExecutableDirectory, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept
{
    if (IsPlaying()) return false;
    static_cast<void>(ExecutableDirectory.TryAssign(InExecutableDirectory));

    if (const char* const EditorContent = std::getenv("LIMITLESS_EDITOR_CONTENT"))
    {
        const char* const AuthorScene = std::getenv("LIMITLESS_DEMO_SCENE");
        return InitializePublishedContent(EditorContent, AuthorScene != nullptr ? StringView(AuthorScene) : StringView(), Scheduler, Renderer);
    }

    const char* const RootOverride = std::getenv("LIMITLESS_DEMO_CONTENT");
    const char* const SceneOverride = std::getenv("LIMITLESS_DEMO_SCENE");
    if (RootOverride != nullptr || SceneOverride != nullptr)
    {
        const String ContentRoot = RootOverride != nullptr ? String(RootOverride) : JoinEditorPath(ExecutableDirectory.View(), "DemoContent");
        const String AssetRoot = JoinEditorPath(ContentRoot.View(), "Assets");
        const char* CatalogError = nullptr;
        const auto Catalog = BuildContentCatalog(AssetRoot.View(), CatalogError);
        const String ScenePath = SceneOverride != nullptr ? String(SceneOverride) : JoinEditorPath(ContentRoot.View(), "Scene.json");
        if (!Catalog || PublishScene(SceneOverride ? EEditorDocumentKind::Author : EEditorDocumentKind::Sample,
                                     ScenePath.View(), Catalog, Scheduler, Renderer).Error != nullptr)
        {
            return false;
        }
        ContentPublicationRoot.Clear();
        ActiveGeneration = {};
        ActiveSample = EEditorSampleKind::Demo;
        return true;
    }

    // Default Editor experience: open full-PBR Lantern if staged, otherwise fall back to DemoContent.
    if (OpenSample(EEditorSampleKind::Lantern, Scheduler, Renderer))
    {
        return true;
    }
    LE_LOG(LogEditor, Warn, "Default Lantern sample unavailable; falling back to DemoContent.");
    return OpenSample(EEditorSampleKind::Demo, Scheduler, Renderer);
}

void FEditorSession::Shutdown(FRenderFrameScheduler* Scheduler) noexcept
{
    ShaderPreview.Shutdown();
    if (Scheduler != nullptr)
    {
        Scheduler->WaitForAllFrames();
    }
    Play = {};
    Scene.Reset();
    Assets.Reset();
    CommandHistory.Clear();
    ViewportInteraction.CancelDrag();
    SelectedEntity = {};
    NavigationSceneCameraId = {};
    NavigationCameraId = {};
    ActiveScenePath.Clear();
    ContentPublicationRoot.Clear();
    ActiveGeneration = {};
    DocumentKind = EEditorDocumentKind::Author;
}

bool FEditorSession::MountHeadlessScene(UniquePtr<FScene> InScene, SharedPtr<FAssetCatalog> InCatalog, StringView InScenePath) noexcept
{
    if (IsPlaying()) return false;
    if (!InScene)
    {
        return false;
    }
    Assets.Reset();
    if (InCatalog)
    {
        Assets = TryMakeUnique<FSceneAssets>(InCatalog);
    }
    Scene = Move(InScene);
    CommandHistory.Clear();
    ViewportInteraction.CancelDrag();
    static_cast<void>(ActiveScenePath.TryAssign(InScenePath));
    ContentPublicationRoot.Clear();
    ActiveGeneration = {};
    DocumentKind = EEditorDocumentKind::Author;
    ReconcileSelection();
    return true;
}

bool FEditorSession::NewScene(FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept
{
    return PublishScene(EEditorDocumentKind::Untitled, {}, Assets ? Assets->Catalog : SharedPtr<FAssetCatalog>{},
                        Scheduler, Renderer).Error == nullptr;
}

bool FEditorSession::OpenScene(StringView Path, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept
{
    if (IsPlaying()) return false;
    String Resolved;
    const auto FileResult = ResolveAuthorScenePath(Path, Resolved);
    if (FileResult != EFileSystemResult::Success)
    {
        LE_LOG(LogEditor, Error, "Cannot open scene '{}': {}.", String(Path).Data(), DescribeFileSystemResult(FileResult));
        return false;
    }
    return PublishScene(EEditorDocumentKind::Author, Resolved.View(), Assets ? Assets->Catalog : SharedPtr<FAssetCatalog>{},
                        Scheduler, Renderer).Error == nullptr;
}

bool FEditorSession::OpenSample(EEditorSampleKind Sample, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept
{
    if (IsPlaying()) return false;
    if (ExecutableDirectory.IsEmpty())
    {
        LE_LOG(LogEditor, Error, "Cannot open sample '{}': executable directory is not configured.", GetEditorSampleDisplayName(Sample));
        return false;
    }
    const String SampleRoot = JoinEditorPath(ExecutableDirectory.View(), GetSampleDirectoryName(Sample));

    if (Sample == EEditorSampleKind::Lantern)
    {
        FEditorContentGeneration Generation;
        FEditorContentGenerationDiagnostic Diagnostic;
        if (!ResolveEditorContentGeneration(SampleRoot.View(), Generation, Diagnostic))
        {
            LE_LOG(LogEditor, Warn, "Sample '{}' at '{}' is unavailable: {} ({}).",
                   GetEditorSampleDisplayName(Sample), SampleRoot.Data(), Diagnostic.Message,
                   DescribeFileSystemResult(Diagnostic.FileResult));
            return false;
        }
        const char* CatalogError = nullptr;
        const auto Catalog = BuildContentCatalog(Generation.AssetRoot.View(), CatalogError);
        if (!Catalog)
        {
            return false;
        }
        if (PublishScene(EEditorDocumentKind::Sample, Generation.ScenePath.View(), Catalog, Scheduler, Renderer).Error != nullptr)
        {
            return false;
        }
        static_cast<void>(ContentPublicationRoot.TryAssign(SampleRoot.View()));
        ActiveGeneration = Generation.Id;
        ActiveSample = Sample;
        return true;
    }

    const String AssetRoot = JoinEditorPath(SampleRoot.View(), "Assets");
    const String ScenePath = JoinEditorPath(SampleRoot.View(), "Scene.json");
    const char* CatalogError = nullptr;
    const auto Catalog = BuildContentCatalog(AssetRoot.View(), CatalogError);
    if (!Catalog)
    {
        return false;
    }
    if (PublishScene(EEditorDocumentKind::Sample, ScenePath.View(), Catalog, Scheduler, Renderer).Error != nullptr)
    {
        return false;
    }
    ContentPublicationRoot.Clear();
    ActiveGeneration = {};
    ActiveSample = Sample;
    return true;
}

bool FEditorSession::ReloadActiveScene(FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept
{
    if (!CanReload())
    {
        LE_LOG(LogEditor, Warn, "Cannot reload scene: no active scene mounted.");
        return false;
    }
    if (PublishScene(DocumentKind, ActiveScenePath.View(), Assets ? Assets->Catalog : SharedPtr<FAssetCatalog>{}, Scheduler, Renderer).Error == nullptr)
    {
        LE_LOG(LogEditor, Info, "Scene reload accepted '{}'.", ActiveScenePath.Data());
        PendingPresentationReport = EPresentationReport::Reloaded;
        return true;
    }
    LE_LOG(LogEditor, Info, "Scene reload rejected '{}'; keeping the active scene.", ActiveScenePath.Data());
    PendingPresentationReport = EPresentationReport::Preserved;
    return false;
}

bool FEditorSession::RefreshPublishedGeneration(FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept
{
    if (!CanRefresh())
    {
        LogEditorContentRefresh("rejected", "publication_not_configured", {});
        return false;
    }

    FEditorContentGeneration Candidate;
    if (!ReadPublishedGeneration(ContentPublicationRoot.View(), Candidate))
    {
        return false;
    }
    if (Candidate.Id == ActiveGeneration)
    {
        LogEditorContentRefresh("unchanged", "same_generation", Candidate.Id);
        return false;
    }
    if (bPendingAssetPresentation)
    {
        LogEditorContentRefresh("rejected", "refresh_pending", Candidate.Id);
        return false;
    }

    const char* CatalogError = nullptr;
    const auto Catalog = BuildContentCatalog(Candidate.AssetRoot.View(), CatalogError);
    if (!Catalog)
    {
        LogEditorContentRefresh("rejected", CatalogError, Candidate.Id);
        return false;
    }

    const StringView Path = DocumentKind == EEditorDocumentKind::Sample ? Candidate.ScenePath.View() : ActiveScenePath.View();
    const auto Result = PublishScene(DocumentKind, Path, Catalog, Scheduler, Renderer, true);
    if (Result.Error != nullptr)
    {
        LogEditorContentRefresh("rejected", Result.Error, Candidate.Id);
        return false;
    }
    ActiveGeneration = Candidate.Id;
    PendingAssetNavigation = Result.bNavigationPreserved ? "preserved" : "reseeded";
    bPendingAssetPresentation = true;
    return true;
}

FEditorSaveResult FEditorSession::SaveSceneAs(StringView Path) noexcept
{
    return WriteScene(Path, true);
}

FEditorSaveResult FEditorSession::SaveActiveScene(StringView OverridePath) noexcept
{
    if (OverridePath.IsEmpty() && RequiresSaveAs())
    {
        return {false, String("Choose a file with Save Scene As.")};
    }
    return WriteScene(OverridePath.IsEmpty() ? ActiveScenePath.View() : OverridePath, false);
}

FEditorSaveResult FEditorSession::WriteScene(StringView Path, bool bAdoptPath) noexcept
{
    if (IsPlaying()) return {false, String("Stop Play before saving.")};
    FinishEdit();
    FEditorSaveResult Result;
    if (!Scene)
    {
        static_cast<void>(Result.Message.TryAssign("No active scene is loaded."));
        LE_LOG(LogEditor, Error, "Scene save failed: {}", Result.Message.Data());
        return Result;
    }

    // Allocate the new name before touching the destination. Publication after the atomic write cannot fail.
    String TargetPath;
    if (Path.IsEmpty() || !TargetPath.TryAssign(Path))
    {
        static_cast<void>(Result.Message.TryAssign("Active scene has no target file path."));
        LE_LOG(LogEditor, Error, "Scene save failed: {}", Result.Message.Data());
        return Result;
    }

    const FAssetRegistry& Registry = Assets ? Assets->GetRegistry() : HeadlessRegistry;
    String ValidationError;
    if (!ValidateBeforeSave(*Scene, Registry, ValidationError))
    {
        Result.Message = Move(ValidationError);
        LE_LOG(LogEditor, Error, "Scene save preflight rejected '{}': {}", TargetPath.Data(), Result.Message.Data());
        return Result;
    }

    FSceneOperationDiagnostic SaveDiagnostic;
    const ESceneOperationResult SaveStatus = SaveScene(TargetPath.View(), *Scene, Registry, &SaveDiagnostic);
    if (SaveStatus != ESceneOperationResult::Success)
    {
        static_cast<void>(Result.Message.TryAssign(DescribeSceneOperationResult(SaveStatus)));
        LE_LOG(LogEditor, Error, "Scene save '{}' failed: {} ({}).",
               TargetPath.Data(), DescribeSceneOperationResult(SaveStatus),
               DescribeFileSystemResult(SaveDiagnostic.FileResult));
        return Result;
    }

    if (bAdoptPath)
    {
        ActiveScenePath.Swap(TargetPath);
        DocumentKind = EEditorDocumentKind::Author;
        CommandHistory.MarkSaved();
    }
    else if (TargetPath.View() == ActiveScenePath.View())
    {
        CommandHistory.MarkSaved();
    }
    Result.bSuccess = true;
    static_cast<void>(Result.Message.TryAssign("Saved scene cleanly."));
    LE_LOG(LogEditor, Info, "Saved scene '{}'.", bAdoptPath ? ActiveScenePath.Data() : TargetPath.Data());
    return Result;
}

void FEditorSession::ConfirmFramePresented() noexcept
{
    if (PendingPresentationReport == EPresentationReport::Reloaded)
    {
        LE_LOG(LogEditor, Info, "Presented reloaded scene '{}'.", ActiveScenePath.Data());
    }
    else if (PendingPresentationReport == EPresentationReport::Preserved)
    {
        LE_LOG(LogEditor, Info, "Presented the preserved scene with {} texture uploads.", GetTextureUploadCount());
    }
    PendingPresentationReport = EPresentationReport::None;

    if (bPendingAssetPresentation)
    {
        LogEditorContentRefresh("presented", "ok", ActiveGeneration, PendingAssetNavigation);
        bPendingAssetPresentation = false;
    }
}

void FEditorSession::UpdateShaderPreview(bool bRequested, Span<const char> Baseline, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept
{
    ShaderPreview.Update(bRequested, Baseline, Scheduler, Renderer);
}

uint64 FEditorSession::GetPendingShaderPreviewPresentation() const noexcept
{
    return ShaderPreview.GetPendingPresentation();
}

void FEditorSession::ConfirmShaderPreviewPresentation(uint64 RecordedRequest) noexcept
{
    ShaderPreview.ConfirmPresentation(RecordedRequest);
}

FEditorShaderPreviewStatus FEditorSession::GetShaderPreviewStatus() const noexcept
{
    return ShaderPreview.GetStatus();
}

void FEditorSession::SelectEntity(FSceneEntityId Id) noexcept
{
    if (IsPlaying())
    {
        FEntity RuntimeEntity;
        Play.Selection = Play.Scene->TryFindEntity(Id, RuntimeEntity) ? Id : FSceneEntityId{};
        return;
    }
    if (Id != SelectedEntity)
    {
        FinishEdit();
    }
    if (!Scene || !Id.IsValid())
    {
        SelectedEntity = {};
        return;
    }
    FEntity Entity;
    if (Scene->TryFindEntity(Id, Entity) && Scene->GetWorld().IsAlive(Entity))
    {
        SelectedEntity = Id;
    }
    else
    {
        SelectedEntity = {};
    }
}

bool FEditorSession::CreateEmptyEntity(FSceneEntityId* OutId) noexcept
{
    if (!Scene)
    {
        return false;
    }
    FSceneEntityId NewId;
    FEditorUndoCommand Cmd;
    if (!FSceneEntityId::TryGenerate(NewId) ||
        !PrepareEdit(Cmd, EEditorCommandKind::CreateEntity, NewId, EEditorEditMode::Single, "Create Entity"))
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryCreateEntity(NewId, Entity))
    {
        return false;
    }
    if (Scene->GetWorld().TryAddTransform(Entity, FTransform{}) != EComponentMutationResult::Added)
    {
        Scene->GetWorld().DestroyEntity(Entity);
        return false;
    }
    Cmd.EntitySnapshot.Id = NewId;
    Cmd.EntitySnapshot.bHasTransform = true;
    RecordEdit(Move(Cmd), EEditorEditMode::Single);
    SelectedEntity = NewId;
    if (OutId != nullptr)
    {
        *OutId = NewId;
    }
    LE_LOG(LogEditor, Info, "Created empty entity {}.", NewId.ToString().Data());
    return true;
}

bool FEditorSession::DeleteEntity(FSceneEntityId Id) noexcept
{
    if (!Scene || !Id.IsValid())
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryFindEntity(Id, Entity) || !Scene->GetWorld().IsAlive(Entity))
    {
        return false;
    }
    if (IsLastActiveCamera(Entity))
    {
        LE_LOG(LogEditor, Warn, "Cannot delete entity {}: it is the only active camera in the scene.", Id.ToString().Data());
        return false;
    }
    FEditorUndoCommand Cmd;
    if (!PrepareEdit(Cmd, EEditorCommandKind::DeleteEntity, Id, EEditorEditMode::Single, "Delete Entity") ||
        !CaptureEntitySnapshot(Id, Cmd.EntitySnapshot) || !DestroyEntityWithoutHistory(Cmd.EntitySnapshot))
    {
        return false;
    }
    RecordEdit(Move(Cmd), EEditorEditMode::Single);
    LE_LOG(LogEditor, Info, "Deleted entity {}.", Id.ToString().Data());
    return true;
}

bool FEditorSession::AddComponent(FSceneEntityId Id, EEditorComponentKind Kind) noexcept
{
    if (!Scene)
    {
        return false;
    }
    const FWorld& World = Scene->GetWorld();
    FEditorUndoCommand Cmd;
    Cmd.Kind = EEditorCommandKind::AddComponent;
    Cmd.ComponentKind = Kind;
    Cmd.EntityId = Id;
    auto& Data = Cmd.EntitySnapshot;
    switch (Kind)
    {
    case EEditorComponentKind::Camera:
        Data.Camera.bActive = !HasOtherActive(World.GetCameraComponents());
        return CommitComponentEdit(Cmd, "Add Camera");
    case EEditorComponentKind::DirectionalLight:
        Data.DirectionalLight.bActive = !HasOtherActive(World.GetDirectionalLightComponents());
        Data.DirectionalLight.Direction = Math::Vector3f(-0.5f, -1.0f, -0.35f);
        return CommitComponentEdit(Cmd, "Add Directional Light");
    case EEditorComponentKind::SkyAtmosphere:
        Data.SkyAtmosphere.bActive = !HasOtherActive(World.GetSkyAtmosphereComponents());
        return CommitComponentEdit(Cmd, "Add Sky Atmosphere");
    case EEditorComponentKind::SkyLight:
        Data.SkyLight.bActive = !HasOtherActive(World.GetSkyLightComponents());
        return CommitComponentEdit(Cmd, "Add Sky Light");
    case EEditorComponentKind::Mesh:
        return false; // Use SetMeshBinding with both asset IDs.
    }
    return false;
}

bool FEditorSession::ResolveMeshBinding(FAssetId MeshId, FAssetId MaterialId, FWorldMeshComponent& Binding,
                                        FRenderFrameScheduler& Scheduler, String* Name) noexcept
{
    if (IsPlaying()) return false;
    if (!Assets || !Assets->Catalog) return false;
    FAssetCatalogEntry MeshEntry, MaterialEntry;
    if (Assets->Catalog->Find(MeshId, MeshEntry) != EAssetLoadResult::Success ||
        MeshEntry.Type != GetAssetTypeId<FMeshAsset>() ||
        Assets->Catalog->Find(MaterialId, MaterialEntry) != EAssetLoadResult::Success ||
        MaterialEntry.Type != GetAssetTypeId<FMaterialAsset>())
    {
        LE_LOG(LogEditor, Warn, "Choose a mesh and material from the mounted catalog.");
        return false;
    }
    if (Name)
    {
        StringView Leaf = MeshEntry.Path;
        auto Start = Leaf.Size();
        while (Start && Leaf[Start - 1] != '/' && Leaf[Start - 1] != '\\') --Start;
        Leaf = Leaf.Substr(Start, Leaf.Size() - Start);
        if (!Name->TryAssign(IsValidSceneEntityName(Leaf) ? Leaf : StringView("Mesh"))) return false;
    }
    Scheduler.WaitForAllFrames();
    FMaterialResolveContext MaterialContext{&Assets->Session, &Assets->Provider};
    if (!ResolveMeshCallback(&Assets->Session, MeshId, Binding.Mesh) ||
        !ResolveMaterialCallback(&MaterialContext, MaterialId, Binding.Material))
    {
        return false;
    }
    return true;
}

bool FEditorSession::PlaceMesh(FAssetId MeshId, FAssetId MaterialId, const Math::Vector3f& Position,
                               FRenderFrameScheduler& Scheduler) noexcept
{
    if (!Scene || !Math::IsFinite(Position[0]) || !Math::IsFinite(Position[1]) || !Math::IsFinite(Position[2])) return false;
    FEditorUndoCommand Cmd;
    auto& Snapshot = Cmd.EntitySnapshot;
    Snapshot.bHasTransform = true;
    Snapshot.Transform.Translation = Position;
    Snapshot.bHasMesh = true;
    if (!ResolveMeshBinding(MeshId, MaterialId, Snapshot.Mesh, Scheduler, &Snapshot.Name) ||
        !FSceneEntityId::TryGenerate(Snapshot.Id) ||
        !PrepareEdit(Cmd, EEditorCommandKind::CreateEntity, Snapshot.Id, EEditorEditMode::Single, "Place Mesh")) return false;

    const auto Previous = SelectedEntity;
    FEntity Entity;
    if (!RestoreEntitySnapshot(Snapshot, &Entity)) return false;
    if (!ValidateRenderState())
    {
        Scene->GetWorld().DestroyEntity(Entity);
        SelectedEntity = Previous;
        return false;
    }
    RecordEdit(Move(Cmd), EEditorEditMode::Single);
    static_cast<void>(FocusSelectedEntity());
    return true;
}

bool FEditorSession::ApplyMaterial(FSceneEntityId Id, FAssetId MaterialId, FRenderFrameScheduler& Scheduler) noexcept
{
    FEditorMaterialView View;
    if (!TryGetEntityMaterialView(Id, View) || !SetMeshBinding(Id, View.MeshId, MaterialId, Scheduler)) return false;
    SelectEntity(Id);
    return true;
}

bool FEditorSession::SetMeshBinding(FSceneEntityId Id, FAssetId MeshId, FAssetId MaterialId,
                                     FRenderFrameScheduler& Scheduler) noexcept
{
    FEntity Entity;
    if (!Scene || !Assets || !Scene->TryFindEntity(Id, Entity))
    {
        return false;
    }
    FWorld& World = Scene->GetWorld();
    const auto* Existing = World.GetComponent(*World.GetMeshComponents(), Entity);
    FEditorUndoCommand Cmd;
    Cmd.EntityId = Id;
    Cmd.ComponentKind = EEditorComponentKind::Mesh;
    Cmd.Kind = Existing ? EEditorCommandKind::ReplaceMesh : EEditorCommandKind::AddComponent;
    auto& Binding = Existing ? Cmd.ReplacementMesh : Cmd.EntitySnapshot.Mesh;
    if (Existing)
    {
        Cmd.EntitySnapshot.Mesh = *Existing;
        Binding = *Existing;
    }
    if (!ResolveMeshBinding(MeshId, MaterialId, Binding, Scheduler)) return false;
    if (Existing && !(Existing->Material == Binding.Material)) Binding.MaterialOverrides = {};
    if (Existing && Existing->Mesh == Binding.Mesh && Existing->Material == Binding.Material)
    {
        return true;
    }
    const bool bFrameFirstMesh = Id == SelectedEntity && World.GetMeshComponents()->GetEntities().IsEmpty();
    if (!CommitComponentEdit(Cmd, Existing ? "Replace Mesh Binding" : "Add Mesh"))
    {
        return false;
    }
    // Imported assets can be much larger than the initial view. Only move the editor camera.
    if (bFrameFirstMesh)
    {
        static_cast<void>(FocusSelectedEntity());
    }
    return true;
}

bool FEditorSession::SetEntityTransform(FSceneEntityId Id, const FTransform& Transform, FEditorEdit Edit) noexcept
{
    if (!Scene || !Id.IsValid() || !IsFiniteTransform(Transform))
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryFindEntity(Id, Entity))
    {
        return false;
    }
    FWorld& World = Scene->GetWorld();
    FEditorUndoCommand Cmd;
    if (!World.TryGetLocalTransform(Entity, Cmd.BeforeTransform) ||
        !PrepareEdit(Cmd, EEditorCommandKind::Transform, Id, Edit, "Edit Transform"))
    {
        return false;
    }
    const ETransformUpdateResult Result = World.SetLocalTransform(Entity, Transform);
    if (Result == ETransformUpdateResult::Updated)
    {
        // World canonicalizes the transform before publishing it.
        World.TryGetLocalTransform(Entity, Cmd.AfterTransform);
        const bool bCameraMoved = AffectsPrimaryCamera(Entity);
        if (NavigationCameraId.IsValid() && (bCameraMoved || !(Cmd.BeforeTransform.Scale == Cmd.AfterTransform.Scale)) &&
            !ValidateRenderState(bCameraMoved))
        {
            World.SetLocalTransform(Entity, Cmd.BeforeTransform);
            return false;
        }
        RecordEdit(Move(Cmd), Edit.Mode);
        return true;
    }
    return Result == ETransformUpdateResult::Unchanged;
}

bool FEditorSession::SetEntityDirectionalLight(FSceneEntityId Id, const FWorldDirectionalLightComponent& Light, FEditorEdit Edit) noexcept
{
    if (!Scene || !Id.IsValid())
    {
        return false;
    }
    const auto Error = ValidateDirectionalLightParameters(Light.Direction, Light.Color, Light.Intensity);
    if (Error != EDirectionalLightParameterError::None)
    {
        LE_LOG(LogEditor, Warn, "Invalid directional light. Use a nonzero direction, RGB in [0, 1] and intensity in [0, {}].", MaxDirectionalLightIntensity);
        return false;
    }
    FEntity Entity;
    if (!Scene->TryFindEntity(Id, Entity))
    {
        return false;
    }
    auto* Storage = Scene->GetWorld().GetDirectionalLightComponents();
    if (Storage == nullptr)
    {
        return false;
    }
    auto* Existing = Scene->GetWorld().GetComponent(*Storage, Entity);
    if (Existing == nullptr)
    {
        return false;
    }
    if (Light.bActive && HasOtherActive(Storage, Entity))
    {
        LE_LOG(LogEditor, Warn, "Cannot activate a second directional light. Disable the active one first.");
        return false;
    }
    FEditorUndoCommand Cmd;
    if (!PrepareEdit(Cmd, EEditorCommandKind::DirectionalLight, Id, Edit, "Edit Directional Light"))
    {
        return false;
    }
    Cmd.BeforeLight = *Existing;
    *Existing = Light;
    if (Existing->bActive && !Cmd.BeforeLight.bActive && !ValidateRenderState())
    {
        *Existing = Cmd.BeforeLight;
        return false;
    }
    Cmd.AfterLight = *Existing;
    RecordEdit(Move(Cmd), Edit.Mode);
    return true;
}

bool FEditorSession::SetEntityCamera(FSceneEntityId Id, const FWorldCameraComponent& Camera, FEditorEdit Edit) noexcept
{
    if (!Scene || !Id.IsValid())
    {
        return false;
    }
    // An authored camera outside the Inspector slider range must still be undoable.
    constexpr float Pi = 3.14159265f;
    if (!Math::IsFinite(Camera.VerticalFieldOfViewRadians) || Camera.VerticalFieldOfViewRadians <= 0.0f ||
        Camera.VerticalFieldOfViewRadians >= Pi ||
        !Math::IsFinite(Camera.NearPlane) || Camera.NearPlane <= 0.0f ||
        !Math::IsFinite(Camera.FarPlane) || Camera.FarPlane <= Camera.NearPlane)
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryFindEntity(Id, Entity))
    {
        return false;
    }
    auto* Storage = Scene->GetWorld().GetCameraComponents();
    if (Storage == nullptr)
    {
        return false;
    }
    auto* Existing = Scene->GetWorld().GetComponent(*Storage, Entity);
    if (Existing == nullptr)
    {
        return false;
    }
    if (Existing->bActive && !Camera.bActive && IsLastActiveCamera(Entity))
    {
        LE_LOG(LogEditor, Warn, "Cannot deactivate the last active camera in the scene.");
        return false;
    }
    FEditorUndoCommand Cmd;
    if (!PrepareEdit(Cmd, EEditorCommandKind::Camera, Id, Edit, "Edit Camera"))
    {
        return false;
    }
    Cmd.BeforeCamera = *Existing;
    *Existing = Camera;
    if ((Camera.bActive || Cmd.BeforeCamera.bActive) && !ValidateRenderState())
    {
        *Existing = Cmd.BeforeCamera;
        return false;
    }
    Cmd.AfterCamera = *Existing;
    RecordEdit(Move(Cmd), Edit.Mode);
    return true;
}

bool FEditorSession::SetEntitySkyAtmosphere(FSceneEntityId Id, const FWorldSkyAtmosphereComponent& Atmosphere, FEditorEdit Edit) noexcept
{
    if (!Scene || !Id.IsValid() ||
        ValidateSkyAtmosphereParameters(Atmosphere.RayleighScattering, Atmosphere.MieScattering, Atmosphere.GroundAlbedo,
                                        Atmosphere.MieAnisotropy, Atmosphere.AtmosphereHeightKm,
                                        Atmosphere.SunDiscIntensity, Atmosphere.SkyLuminanceFactor) != ESkyAtmosphereParameterError::None)
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryFindEntity(Id, Entity))
    {
        return false;
    }
    FWorld& World = Scene->GetWorld();
    auto* Storage = World.GetSkyAtmosphereComponents();
    if (Storage == nullptr)
    {
        return false;
    }
    auto* Existing = World.GetComponent(*Storage, Entity);
    if (Existing == nullptr)
    {
        return false;
    }
    if (Atmosphere.bActive && HasOtherActive(Storage, Entity))
    {
        LE_LOG(LogEditor, Warn, "Cannot activate SkyAtmosphere: another SkyAtmosphere is already active in the scene.");
        return false;
    }
    FEditorUndoCommand Cmd;
    if (!PrepareEdit(Cmd, EEditorCommandKind::SkyAtmosphere, Id, Edit, "Edit Sky Atmosphere"))
    {
        return false;
    }
    Cmd.BeforeSkyAtmosphere = *Existing;
    *Existing = Atmosphere;
    Cmd.AfterSkyAtmosphere = *Existing;
    RecordEdit(Move(Cmd), Edit.Mode);
    return true;
}

bool FEditorSession::SetEntitySkyLight(FSceneEntityId Id, const FWorldSkyLightComponent& SkyLight, FEditorEdit Edit) noexcept
{
    if (!Scene || !Id.IsValid() ||
        ValidateSkyLightParameters(SkyLight.SourceMode, SkyLight.TintColor, SkyLight.Intensity,
                                   SkyLight.LowerHemisphereLuminance) != ESkyLightParameterError::None)
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryFindEntity(Id, Entity))
    {
        return false;
    }
    FWorld& World = Scene->GetWorld();
    auto* Storage = World.GetSkyLightComponents();
    if (Storage == nullptr)
    {
        return false;
    }
    auto* Existing = World.GetComponent(*Storage, Entity);
    if (Existing == nullptr)
    {
        return false;
    }
    if (SkyLight.bActive && HasOtherActive(Storage, Entity))
    {
        LE_LOG(LogEditor, Warn, "Cannot activate SkyLight: another SkyLight is already active in the scene.");
        return false;
    }
    FEditorUndoCommand Cmd;
    if (!PrepareEdit(Cmd, EEditorCommandKind::SkyLight, Id, Edit, "Edit Sky Light"))
    {
        return false;
    }
    Cmd.BeforeSkyLight = *Existing;
    *Existing = SkyLight;
    if (Existing->bActive && !Cmd.BeforeSkyLight.bActive && !ValidateRenderState())
    {
        *Existing = Cmd.BeforeSkyLight;
        return false;
    }
    Cmd.AfterSkyLight = *Existing;
    RecordEdit(Move(Cmd), Edit.Mode);
    return true;
}

bool FEditorSession::TryGetEntityMaterialView(FSceneEntityId Id, FEditorMaterialView& OutView) const noexcept
{
    OutView = {};
    const FScene* Active = GetScene();
    if (!Active || !Assets || !Id.IsValid())
    {
        return false;
    }
    FEntity Entity;
    if (!Active->TryFindEntity(Id, Entity))
    {
        return false;
    }
    const auto* Meshes = Active->GetWorld().GetMeshComponents();
    if (Meshes == nullptr)
    {
        return false;
    }
    const FWorldMeshComponent* MeshComp = Active->GetWorld().GetComponent(*Meshes, Entity);
    if (MeshComp == nullptr)
    {
        return false;
    }
    const FAssetRegistry& Registry = Assets->GetRegistry();
    static_cast<void>(Registry.TryGetAssetId(MeshComp->Mesh, OutView.MeshId));
    static_cast<void>(Registry.TryGetAssetId(MeshComp->Material, OutView.MaterialId));
    const FMaterialAsset* Material = nullptr;
    if (Registry.Resolve(MeshComp->Material, Material) != EAssetResolveResult::Success || Material == nullptr)
    {
        return false;
    }
    OutView.Overrides = MeshComp->MaterialOverrides;
    OutView.CurrentFactors = OutView.Overrides.Resolve(Material->PBRFactors);
    OutView.DefaultFactors = Material->PBRFactors;
    OutView.bHasNormalTexture = Material->bHasNormalTexture;
    OutView.bHasColorTexture = Material->HasColorTexture();
    OutView.bValid = true;
    return true;
}

bool FEditorSession::UpdateEntityMaterialPBRFactors(FSceneEntityId Id, const FMaterialPBRFactors& Factors,
                                                     FRenderFrameScheduler*, FEditorEdit Edit, uint8 Fields) noexcept
{
    FEditorMaterialView View;
    const FMaterialOverrides Patch{Fields, Factors};
    if (!Patch.IsValid() || !TryGetEntityMaterialView(Id, View)) return false;
    auto Result = FMaterialOverrides::Difference(View.DefaultFactors, Patch.Resolve(View.CurrentFactors));
    // An asset refresh can make an explicit value equal to its new default.
    // Only the edited fields may lose their override in that case.
    Result.Mask |= View.Overrides.Mask & ~Fields;
    return SetMaterialOverrides(Id, Result, Edit);
}

bool FEditorSession::SetMaterialOverrides(FSceneEntityId Id, const FMaterialOverrides& Overrides, FEditorEdit Edit) noexcept
{
    FEntity Entity;
    if (!Scene || !Assets || !Overrides.IsValid() || !Scene->TryFindEntity(Id, Entity)) return false;
    auto& World = Scene->GetWorld();
    auto* Mesh = World.GetComponent(*World.GetMeshComponents(), Entity);
    if (!Mesh) return false;
    FEditorUndoCommand Cmd;
    if (!PrepareEdit(Cmd, EEditorCommandKind::MaterialPBR, Id, Edit, "Edit Material Instance")) return false;
    Cmd.BeforePBR = Mesh->MaterialOverrides;
    Cmd.AfterPBR = Overrides;
    Mesh->MaterialOverrides = Overrides;
    RecordEdit(Move(Cmd), Edit.Mode);
    return true;
}

bool FEditorSession::ResetEntityMaterialPBRFactors(FSceneEntityId Id, FRenderFrameScheduler*) noexcept
{
    return SetMaterialOverrides(Id, {});
}

bool FEditorSession::PrepareEdit(FEditorUndoCommand& Cmd, EEditorCommandKind Kind, FSceneEntityId Id,
                                 FEditorEdit Edit, StringView Description) noexcept
{
    if (IsPlaying()) return false;
    Cmd.Kind = Kind;
    Cmd.EntityId = Id;
    Cmd.Property = Edit.Property;
    if (bReplaying) return true;
    if (!CommandHistory.TryPrepare(Kind, Id, Edit) || !Cmd.Description.TryAssign(Description)) return false;
    return Edit.Label.IsEmpty() || (Cmd.Description.TryAppend(" / ") && Cmd.Description.TryAppend(Edit.Label));
}

void FEditorSession::RecordEdit(FEditorUndoCommand&& Cmd, EEditorEditMode Mode) noexcept
{
    if (!bReplaying)
    {
        CommandHistory.Record(Move(Cmd), Mode);
    }
}

bool FEditorSession::Undo(FRenderFrameScheduler* Scheduler) noexcept
{
    return Replay(true, Scheduler);
}

bool FEditorSession::Redo(FRenderFrameScheduler* Scheduler) noexcept
{
    return Replay(false, Scheduler);
}

bool FEditorSession::Replay(bool bUndo, FRenderFrameScheduler*) noexcept
{
    if (IsPlaying()) return false;
    if (!Scene)
    {
        return false;
    }
    FinishEdit();
    ViewportInteraction.CancelDrag();
    const FEditorUndoCommand* const Cmd = bUndo ? CommandHistory.PeekUndo() : CommandHistory.PeekRedo();
    if (Cmd == nullptr)
    {
        return false;
    }

    bReplaying = true;
    bool bApplied = false;
    switch (Cmd->Kind)
    {
    case EEditorCommandKind::Transform:
        bApplied = SetEntityTransform(Cmd->EntityId, bUndo ? Cmd->BeforeTransform : Cmd->AfterTransform);
        break;
    case EEditorCommandKind::DirectionalLight:
        bApplied = SetEntityDirectionalLight(Cmd->EntityId, bUndo ? Cmd->BeforeLight : Cmd->AfterLight);
        break;
    case EEditorCommandKind::Camera:
        bApplied = SetEntityCamera(Cmd->EntityId, bUndo ? Cmd->BeforeCamera : Cmd->AfterCamera);
        break;
    case EEditorCommandKind::SkyAtmosphere:
        bApplied = SetEntitySkyAtmosphere(Cmd->EntityId, bUndo ? Cmd->BeforeSkyAtmosphere : Cmd->AfterSkyAtmosphere);
        break;
    case EEditorCommandKind::SkyLight:
        bApplied = SetEntitySkyLight(Cmd->EntityId, bUndo ? Cmd->BeforeSkyLight : Cmd->AfterSkyLight);
        break;
    case EEditorCommandKind::MaterialPBR:
        bApplied = SetMaterialOverrides(Cmd->EntityId, bUndo ? Cmd->BeforePBR : Cmd->AfterPBR);
        break;
    case EEditorCommandKind::AddComponent:
    case EEditorCommandKind::RemoveComponent:
    case EEditorCommandKind::ReplaceMesh:
        bApplied = ApplyComponentEdit(*Cmd, bUndo);
        break;
    case EEditorCommandKind::RenameEntity:
        bApplied = RenameEntity(Cmd->EntityId, (bUndo ? Cmd->BeforeName : Cmd->AfterName).View());
        break;
    case EEditorCommandKind::ReparentEntity:
        bApplied = ApplyParentEdit(*Cmd, bUndo);
        break;
    case EEditorCommandKind::DuplicateSubtree:
        bApplied = ApplyCopies(*Cmd, bUndo);
        break;
    case EEditorCommandKind::CreateEntity:
    case EEditorCommandKind::DeleteEntity:
        bApplied = (bUndo == (Cmd->Kind == EEditorCommandKind::DeleteEntity))
                       ? RestoreEntitySnapshot(Cmd->EntitySnapshot)
                       : DestroyEntityWithoutHistory(Cmd->EntitySnapshot);
        break;
    }
    bReplaying = false;
    if (!bApplied)
    {
        LE_LOG(LogEditor, Warn, "Could not {} '{}'.", bUndo ? "undo" : "redo", Cmd->Description.Data());
        return false;
    }
    if (bUndo)
    {
        CommandHistory.CommitUndo();
    }
    else
    {
        CommandHistory.CommitRedo();
    }
    if (Cmd->Kind != EEditorCommandKind::CreateEntity && Cmd->Kind != EEditorCommandKind::DeleteEntity &&
        Cmd->Kind != EEditorCommandKind::DuplicateSubtree)
    {
        SelectEntity(Cmd->EntityId);
    }
    LE_LOG(LogEditor, Info, "{}: {}", bUndo ? "Undo" : "Redo", Cmd->Description.Data());
    return true;
}

bool FEditorSession::FocusSelectedEntity() noexcept
{
    if (IsPlaying()) return false;
    if (!Scene || !SelectedEntity.IsValid())
    {
        return false;
    }
    FRenderBounds Bounds;
    if (!FEditorViewportInteraction::TryComputeEntityWorldBounds(*Scene, GetAssetRegistry(), SelectedEntity, Bounds))
    {
        return false;
    }
    const Math::Vector3f Center = (Bounds.Min + Bounds.Max) * 0.5f;
    const Math::Vector3f HalfExtent = (Bounds.Max - Bounds.Min) * 0.5f;
    const float Radius = HalfExtent.Length();
    CameraNavigation.FocusTarget(Center, Radius);
    return true;
}

bool FEditorSession::BuildViewportCameraState(const uint32 ViewportWidth, const uint32 ViewportHeight,
                                              FEditorViewportCameraState& OutCamera) const noexcept
{
    const auto* Active = GetScene();
    const auto PrimaryId = IsPlaying() ? Play.CameraEntity : NavigationSceneCameraId;
    if (!Active || ViewportWidth == 0 || ViewportHeight == 0)
    {
        return false;
    }
    float VerticalFov = 1.0471975512f;
    float NearPlane = 0.1f;
    float FarPlane = 1000.0f;
    if (const auto* Cameras = Active->GetWorld().GetCameraComponents())
    {
        const auto Entities = Cameras->GetEntities();
        const auto Comps = Cameras->GetComponents();
        bool bFound = false;
        int32 BestPriority = -2147483647 - 1;
        for (std::size_t Index = 0; Index < Comps.Size(); ++Index)
        {
            if (!Active->GetWorld().IsAlive(Entities[Index]) || !Comps[Index].bActive)
            {
                continue;
            }
            FSceneEntityId CameraId;
            const bool bPrimary = Active->TryGetEntityId(Entities[Index], CameraId) && CameraId == PrimaryId;
            if (bPrimary || !bFound || Comps[Index].Priority > BestPriority)
            {
                bFound = true;
                BestPriority = Comps[Index].Priority;
                VerticalFov = Comps[Index].VerticalFieldOfViewRadians;
                NearPlane = Comps[Index].NearPlane;
                FarPlane = Comps[Index].FarPlane;
                if (bPrimary)
                {
                    break;
                }
            }
        }
    }

    const Math::Matrix4f& CamToWorld = GetCameraNavigation().GetCameraToWorld();
    const Math::Vector3f Right(CamToWorld(0, 0), CamToWorld(1, 0), CamToWorld(2, 0));
    const Math::Vector3f Up(CamToWorld(0, 1), CamToWorld(1, 1), CamToWorld(2, 1));
    const Math::Vector3f Back(CamToWorld(0, 2), CamToWorld(1, 2), CamToWorld(2, 2));
    const Math::Vector3f Pos(CamToWorld(0, 3), CamToWorld(1, 3), CamToWorld(2, 3));

    Math::Matrix4f View = Math::Matrix4f::Identity();
    for (std::size_t Col = 0; Col < 3; ++Col)
    {
        View(0, Col) = Right[Col];
        View(1, Col) = Up[Col];
        View(2, Col) = Back[Col];
    }
    View(0, 3) = -Math::Vector3f::Dot(Right, Pos);
    View(1, 3) = -Math::Vector3f::Dot(Up, Pos);
    View(2, 3) = -Math::Vector3f::Dot(Back, Pos);

    const float Aspect = static_cast<float>(ViewportWidth) / static_cast<float>(ViewportHeight);
    const float TanHalfFov = std::tan(VerticalFov * 0.5f);
    if (!Math::IsFinite(Aspect) || Aspect <= 0.0f || !Math::IsFinite(TanHalfFov) || TanHalfFov <= 0.0f || NearPlane <= 0.0f || FarPlane <= NearPlane)
    {
        return false;
    }

    Math::Matrix4f Projection;
    Projection(0, 0) = 1.0f / (Aspect * TanHalfFov);
    Projection(1, 1) = -1.0f / TanHalfFov;
    Projection(2, 2) = FarPlane / (NearPlane - FarPlane);
    Projection(2, 3) = (FarPlane * NearPlane) / (NearPlane - FarPlane);
    Projection(3, 2) = -1.0f;

    OutCamera.CameraToWorld = CamToWorld;
    OutCamera.ViewProjection = Projection * View;
    OutCamera.VerticalFovRadians = VerticalFov;
    OutCamera.ViewportWidth = ViewportWidth;
    OutCamera.ViewportHeight = ViewportHeight;
    return true;
}

const FAssetRegistry* FEditorSession::GetAssetRegistry() const noexcept
{
    return Assets ? &Assets->GetRegistry() : &HeadlessRegistry;
}

void FEditorSession::CollectCatalogItems(Array<FEditorCatalogItem>& OutItems) const noexcept
{
    OutItems.Clear();
    if (!Assets || !Assets->Catalog)
    {
        return;
    }
    const FAssetCatalog& Catalog = *Assets->Catalog;
    const std::size_t Count = Catalog.GetEntryCount();
    static_cast<void>(OutItems.TryReserve(Count));
    for (std::size_t Index = 0; Index < Count; ++Index)
    {
        FAssetCatalogEntry Entry;
        if (!Catalog.TryGetEntryAt(Index, Entry))
        {
            continue;
        }
        FEditorCatalogItem Item;
        Item.Id = Entry.Id;
        Item.Type = Entry.Type;
        if (Item.Path.TryAssign(Entry.Path))
        {
            static_cast<void>(OutItems.TryPushBack(Move(Item)));
        }
    }
}

std::size_t FEditorSession::GetTextureUploadCount() const noexcept
{
    return Assets ? Assets->Provider.GetTextureUploadCount() : 0;
}

bool FEditorSession::InitializePublishedContent(StringView PublicationRoot, StringView AuthorSceneOverride,
                                                FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept
{
    if (AuthorSceneOverride.IsEmpty())
    {
        LE_LOG(LogEditor, Error, "Editor content requires LIMITLESS_DEMO_SCENE pointing to a separate absolute author scene path.");
        LogEditorContentRefresh("rejected", "author_scene_required", {});
        return false;
    }
    if (!ContentPublicationRoot.TryAssign(PublicationRoot))
    {
        LogEditorContentRefresh("rejected", "generation_out_of_memory", {});
        return false;
    }
    FEditorContentGeneration Generation;
    if (!ReadPublishedGeneration(ContentPublicationRoot.View(), Generation))
    {
        return false;
    }
    String ScenePath;
    const auto SceneFile = ResolveAuthorScenePath(AuthorSceneOverride, ScenePath);
    if (SceneFile != EFileSystemResult::Success || ScenePath.View() == Generation.ScenePath.View())
    {
        LE_LOG(LogEditor, Error, "Editor author scene '{}': expected a separate absolute author scene file ({}).",
               String(AuthorSceneOverride).Data(), DescribeFileSystemResult(SceneFile));
        LogEditorContentRefresh("rejected", "author_scene_invalid", Generation.Id);
        return false;
    }

    const char* CatalogError = nullptr;
    const auto Catalog = BuildContentCatalog(Generation.AssetRoot.View(), CatalogError);
    if (!Catalog)
    {
        LogEditorContentRefresh("rejected", CatalogError, Generation.Id);
        return false;
    }
    const auto Result = PublishScene(EEditorDocumentKind::Author, ScenePath.View(), Catalog, Scheduler, Renderer);
    if (Result.Error != nullptr)
    {
        LogEditorContentRefresh("rejected", Result.Error, Generation.Id);
        return false;
    }
    ActiveGeneration = Generation.Id;
    LogEditorContentRefresh("mounted", "ok", ActiveGeneration, "reseeded");
    return true;
}

bool FEditorSession::ReadPublishedGeneration(StringView PublicationRoot, FEditorContentGeneration& OutGeneration) noexcept
{
    FEditorContentGenerationDiagnostic Diagnostic;
    if (ResolveEditorContentGeneration(PublicationRoot, OutGeneration, Diagnostic))
    {
        return true;
    }
    LE_LOG(LogEditor, Error, "Editor content source '{}': {} ({}).",
           String(PublicationRoot).Data(), Diagnostic.Message, DescribeFileSystemResult(Diagnostic.FileResult));
    LogEditorContentRefresh("rejected", Diagnostic.Code, Diagnostic.GenerationId);
    return false;
}

FEditorSession::FScenePublicationResult FEditorSession::PublishScene(EEditorDocumentKind Kind, StringView Path, SharedPtr<FAssetCatalog> Catalog,
                                                                     FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer,
                                                                     bool bPreserveNavigation) noexcept
{
    if (IsPlaying()) return {"play_in_progress"};
    String CandidatePath;
    if (!CandidatePath.TryAssign(Path))
    {
        LE_LOG(LogEditor, Error, "Could not store the candidate scene path.");
        return {"scene_allocation_failed"};
    }
    UniquePtr<FSceneAssets> CandidateAssets;
    if (Catalog)
    {
        CandidateAssets = TryMakeUnique<FSceneAssets>(Catalog);
    }
    UniquePtr<FScene> Candidate;
    FSceneOperationDiagnostic Diagnostic;
    const char* const PrintablePath = Kind == EEditorDocumentKind::Untitled ? "Untitled" : CandidatePath.Data();
    if (Catalog && !CandidateAssets)
    {
        LE_LOG(LogEditor, Error, "Could not allocate a scene asset session for '{}'.", PrintablePath);
        return {"scene_allocation_failed"};
    }
    if (CandidateAssets && !Renderer.InitializeAssetProvider(CandidateAssets->Provider))
    {
        LE_LOG(LogEditor, Error, "Could not initialize material GPU resources for '{}'.", PrintablePath);
        return {"scene_asset_provider_failed"};
    }

    // We need a small bridge because FSceneAssetResolver passes one void* context to both ResolveMesh and ResolveMaterial.
    struct FResolveBridge
    {
        FSceneAssets* Assets = nullptr;
        static bool ResolveMesh(void* Context, FAssetId Id, FMeshAssetHandle& Out) noexcept
        {
            return ResolveMeshCallback(&static_cast<FResolveBridge*>(Context)->Assets->Session, Id, Out);
        }
        static bool ResolveMaterial(void* Context, FAssetId Id, FMaterialAssetHandle& Out) noexcept
        {
            auto* Bridge = static_cast<FResolveBridge*>(Context);
            FMaterialResolveContext Ctx{&Bridge->Assets->Session, &Bridge->Assets->Provider};
            return ResolveMaterialCallback(&Ctx, Id, Out);
        }
    } Bridge{CandidateAssets.Get()};
    // Headless sessions have no asset catalog. They still use the full camera and lighting preflight.
    const FAssetRegistry& Registry = CandidateAssets ? CandidateAssets->GetRegistry() : HeadlessRegistry;
    FSceneAssetResolver Resolver{nullptr, &Registry};
    if (CandidateAssets)
    {
        Resolver = {&Bridge, &Registry, &FResolveBridge::ResolveMesh, &FResolveBridge::ResolveMaterial};
    }
    ESceneOperationResult Result = ESceneOperationResult::Success;
    if (Kind == EEditorDocumentKind::Untitled)
    {
        if (!BuildNewScene(Candidate))
        {
            LE_LOG(LogEditor, Error, "Could not create a new scene.");
            return {"scene_creation_failed"};
        }
    }
    else
    {
        Result = LoadScene(CandidatePath.View(), Resolver, Candidate, &Diagnostic);
    }
    if (Result != ESceneOperationResult::Success)
    {
        LE_LOG(LogEditor, Error, "Scene '{}': {} ({}:{} {}, entity {}, field {}, asset {}, file {}).",
               PrintablePath, DescribeSceneOperationResult(Result), Diagnostic.Document.Line, Diagnostic.Document.Column,
               DescribeSceneDocumentResult(Diagnostic.Document.Result), Diagnostic.Entity.ToString().Data(),
               String(Diagnostic.Document.Field).Data(), Diagnostic.Asset.ToString().Data(),
               DescribeFileSystemResult(Diagnostic.FileResult));
        switch (Result)
        {
        case ESceneOperationResult::InvalidDocument:
            return {"scene_document_error"};
        case ESceneOperationResult::FileReadFailed:
            return {"scene_file_error"};
        case ESceneOperationResult::AssetResolutionFailed:
        case ESceneOperationResult::InvalidAssetHandle:
            return {"scene_asset_error"};
        default:
            return {"scene_load_failed"};
        }
    }

    FWorld& CandidateWorld = Candidate->GetWorld();
    if (CandidateWorld.CompileNativeGameplaySystemSchedule() != ENativeGameplayScheduleResult::Success)
    {
        LE_LOG(LogEditor, Error, "Could not compile gameplay schedule for '{}'.", PrintablePath);
        return {"scene_schedule_failed"};
    }

    FWorldRenderSnapshot Preview;
    FWorldRenderSnapshotBuildReport PreviewReport;
    FWorldRenderSnapshotBuildContext PreviewContext;
    const FSceneRenderTargetDesc ViewportTarget = Renderer.GetViewportDesc();
    PreviewContext.ViewportWidth = ViewportTarget.Width > 0 ? ViewportTarget.Width : 1280;
    PreviewContext.ViewportHeight = ViewportTarget.Height > 0 ? ViewportTarget.Height : 720;
    if (WorldRenderer.BuildSnapshot(CandidateWorld, Registry, PreviewContext, Preview, &PreviewReport) != EWorldRenderSnapshotBuildResult::Success)
    {
        LE_LOG(LogEditor, Error, "Scene '{}' is not renderable: {} (mesh {}).",
               PrintablePath, static_cast<uint32>(PreviewReport.Result), PreviewReport.MeshIndex);
        return {"scene_preflight_failed"};
    }

    if (Scene)
    {
        if (Scene->GetWorld().GetTickState() != EWorldTickState::Idle)
        {
            return {"scene_world_busy"};
        }
        if (Assets)
        {
            Scheduler.WaitForAllFrames();
        }
    }

    const FWorldRenderCameraPose& CameraPose = Preview.GetAuthoredPrimaryCameraPose();
    FSceneEntityId CameraSceneId;
    static_cast<void>(Candidate->TryGetEntityId(CameraPose.Entity, CameraSceneId));
    const bool bKeepNavigation = bPreserveNavigation && CameraSceneId.IsValid() && CameraSceneId == NavigationSceneCameraId;
    NavigationSceneCameraId = CameraSceneId;

    Scene = Move(Candidate);
    Assets = Move(CandidateAssets);
    CommandHistory.Clear();
    ViewportInteraction.CancelDrag();
    ActiveScenePath.Swap(CandidatePath);
    DocumentKind = Kind;
    if (Kind == EEditorDocumentKind::Untitled)
    {
        SelectedEntity = {};
    }
    NavigationCameraId = CameraPose.PrimitiveId;
    if (!bKeepNavigation)
    {
        CameraNavigation.Start(CameraPose.CameraToWorld);
    }
    ReconcileSelection();

    LE_LOG(LogEditor, Info, "Loaded scene '{}' with {} entities and {} visible meshes.",
           Kind == EEditorDocumentKind::Untitled ? "Untitled" : ActiveScenePath.Data(),
           Scene->GetWorld().GetEntityCount(), Preview.GetRenderScene().Meshes.Size());
    LE_LOG(LogEditor, Info, "Scene texture uploads at publication: {}.", GetTextureUploadCount());
    return {nullptr, bKeepNavigation};
}

void FEditorSession::LogEditorContentRefresh(const char* Status, const char* Code, const FUuid Candidate, const char* Navigation) const noexcept
{
    LE_LOG(LogEditor, Info, "Editor content refresh {{\"status\":\"{}\",\"code\":\"{}\",\"active\":\"{}\",\"candidate\":\"{}\",\"navigation\":\"{}\"}}",
           Status, Code, ActiveGeneration.ToString().Data(), Candidate.ToString().Data(), Navigation);
}

bool FEditorSession::ValidateBeforeSave(const FScene& TargetScene, const FAssetRegistry& Registry, String& OutError) const noexcept
{
    FSceneDocument Captured;
    FSceneOperationDiagnostic CaptureDiag;
    const ESceneOperationResult CaptureResult = CaptureScene(TargetScene, Registry, Captured, &CaptureDiag);
    if (CaptureResult != ESceneOperationResult::Success)
    {
        static_cast<void>(OutError.TryAssign(DescribeSceneOperationResult(CaptureResult)));
        return false;
    }

    FSceneDocumentDiagnostic DocDiag;
    const ESceneDocumentResult DocResult = ValidateSceneDocument(Captured, &DocDiag);
    if (DocResult != ESceneDocumentResult::Success)
    {
        static_cast<void>(OutError.TryAssign(DescribeSceneDocumentResult(DocResult)));
        return false;
    }

    const FMeshNormalLookupContext Lookup{&Registry};
    const FSceneMeshNormalResolver NormalResolver{&Lookup, &HasMeshNormalsCallback};
    FSceneOperationDiagnostic TransformDiag;
    const ESceneOperationResult TransformResult = ValidateSceneMeshTransforms(Captured, NormalResolver, &TransformDiag);
    if (TransformResult != ESceneOperationResult::Success)
    {
        static_cast<void>(OutError.TryAssign(DescribeSceneOperationResult(TransformResult)));
        return false;
    }

    return true;
}

bool FEditorSession::IsLastActiveCamera(FEntity Entity) const noexcept
{
    if (!Scene)
    {
        return false;
    }
    const auto* Cameras = Scene->GetWorld().GetCameraComponents();
    if (Cameras == nullptr)
    {
        return false;
    }
    const FWorldCameraComponent* TargetCamera = Scene->GetWorld().GetComponent(*Cameras, Entity);
    if (TargetCamera == nullptr || !TargetCamera->bActive)
    {
        return false;
    }
    uint32 ActiveCount = 0;
    const auto Entities = Cameras->GetEntities();
    const auto Components = Cameras->GetComponents();
    for (std::size_t Index = 0; Index < Components.Size(); ++Index)
    {
        if (Scene->GetWorld().IsAlive(Entities[Index]) && Components[Index].bActive)
        {
            ++ActiveCount;
        }
    }
    return ActiveCount <= 1;
}

void FEditorSession::ReconcileSelection() noexcept
{
    if (!Scene)
    {
        SelectedEntity = {};
        return;
    }
    if (SelectedEntity.IsValid())
    {
        FEntity Existing;
        if (Scene->TryFindEntity(SelectedEntity, Existing) && Scene->GetWorld().IsAlive(Existing))
        {
            return;
        }
    }
    SelectedEntity = {};
    // Select the first mesh entity by default for immediate Inspector feedback.
    const auto* Meshes = Scene->GetWorld().GetMeshComponents();
    if (Meshes != nullptr && !Meshes->GetEntities().IsEmpty())
    {
        FSceneEntityId FirstMeshId;
        if (Scene->TryGetEntityId(Meshes->GetEntities()[0], FirstMeshId))
        {
            SelectedEntity = FirstMeshId;
            return;
        }
    }
    const auto Ids = Scene->GetEntityIds();
    if (!Ids.IsEmpty())
    {
        SelectedEntity = Ids[0];
    }
}

bool FEditorSession::CaptureEntitySnapshot(const FSceneEntityId Id, FEditorEntitySnapshot& OutSnapshot, bool bCaptureChildren) const noexcept
{
    OutSnapshot = {};
    if (!Scene || !Id.IsValid())
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryFindEntity(Id, Entity) || !Scene->GetWorld().IsAlive(Entity))
    {
        return false;
    }
    const FWorld& World = Scene->GetWorld();
    OutSnapshot.Id = Id;
    if (!OutSnapshot.Name.TryAssign(Scene->GetEntityName(Entity)))
    {
        return false;
    }
    if (World.HasTransform(Entity))
    {
        FEntity Parent;
        if (!World.TryGetLocalTransform(Entity, OutSnapshot.Transform) || !World.TryGetTransformParent(Entity, Parent) ||
            (Parent.IsValid() && !Scene->TryGetEntityId(Parent, OutSnapshot.ParentId)))
        {
            return false;
        }
        OutSnapshot.bHasTransform = true;
    }
    if (bCaptureChildren && OutSnapshot.bHasTransform)
    {
        const auto Entities = Scene->GetEntities();
        const auto Ids = Scene->GetEntityIds();
        for (std::size_t Index = 0; Index < Entities.Size(); ++Index)
        {
            FEntity ChildParent;
            if (World.TryGetTransformParent(Entities[Index], ChildParent) && ChildParent == Entity &&
                !OutSnapshot.ChildIds.TryPushBack(Ids[Index]))
            {
                return false;
            }
        }
    }
    if (const auto* Meshes = World.GetMeshComponents())
    {
        if (const auto* Comp = World.GetComponent(*Meshes, Entity))
        {
            OutSnapshot.bHasMesh = true;
            OutSnapshot.Mesh = *Comp;
        }
    }
    if (const auto* Cameras = World.GetCameraComponents())
    {
        if (const auto* Comp = World.GetComponent(*Cameras, Entity))
        {
            OutSnapshot.bHasCamera = true;
            OutSnapshot.Camera = *Comp;
        }
    }
    if (const auto* Lights = World.GetDirectionalLightComponents())
    {
        if (const auto* Comp = World.GetComponent(*Lights, Entity))
        {
            OutSnapshot.bHasDirectionalLight = true;
            OutSnapshot.DirectionalLight = *Comp;
        }
    }
    if (const auto* SkyAtmos = World.GetSkyAtmosphereComponents())
    {
        if (const auto* Comp = World.GetComponent(*SkyAtmos, Entity))
        {
            OutSnapshot.bHasSkyAtmosphere = true;
            OutSnapshot.SkyAtmosphere = *Comp;
        }
    }
    if (const auto* SkyLights = World.GetSkyLightComponents())
    {
        if (const auto* Comp = World.GetComponent(*SkyLights, Entity))
        {
            OutSnapshot.bHasSkyLight = true;
            OutSnapshot.SkyLight = *Comp;
        }
    }
    return true;
}

bool FEditorSession::RestoreEntitySnapshot(const FEditorEntitySnapshot& Snapshot, FEntity* OutEntity) noexcept
{
    if (!Scene || !Snapshot.Id.IsValid())
    {
        return false;
    }
    FWorld& World = Scene->GetWorld();
    if ((Snapshot.bHasDirectionalLight && Snapshot.DirectionalLight.bActive && HasOtherActive(World.GetDirectionalLightComponents())) ||
        (Snapshot.bHasSkyAtmosphere && Snapshot.SkyAtmosphere.bActive && HasOtherActive(World.GetSkyAtmosphereComponents())) ||
        (Snapshot.bHasSkyLight && Snapshot.SkyLight.bActive && HasOtherActive(World.GetSkyLightComponents())))
    {
        return false;
    }
    FEntity Parent;
    if (Snapshot.ParentId.IsValid() && (!Scene->TryFindEntity(Snapshot.ParentId, Parent) || !World.HasTransform(Parent)))
    {
        return false;
    }
    Array<FEntity> Children;
    if (!Children.TryReserve(Snapshot.ChildIds.Size()))
    {
        return false;
    }
    for (const FSceneEntityId ChildId : Snapshot.ChildIds)
    {
        FEntity Child, CurrentParent;
        if (!Scene->TryFindEntity(ChildId, Child) || !World.TryGetTransformParent(Child, CurrentParent) || CurrentParent.IsValid())
        {
            return false;
        }
        Children.PushBack(Child);
    }

    FEntity Entity;
    if (!Scene->TryCreateEntity(Snapshot.Id, Entity))
    {
        return false;
    }
    auto AddComponent = [&](auto* Storage, const auto& Component)
    {
        return Storage != nullptr && World.TryAddComponent(*Storage, Entity, Component) == EComponentMutationResult::Added;
    };
    if ((!Snapshot.Name.IsEmpty() && !Scene->TrySetEntityName(Entity, Snapshot.Name.View())) ||
        (Snapshot.bHasTransform && World.TryAddTransform(Entity, Snapshot.Transform) != EComponentMutationResult::Added) ||
        (Parent.IsValid() && World.SetTransformParent(Entity, Parent) != ETransformParentResult::Reparented) ||
        (Snapshot.bHasMesh && !AddComponent(World.GetMeshComponents(), Snapshot.Mesh)) ||
        (Snapshot.bHasCamera && !AddComponent(World.GetCameraComponents(), Snapshot.Camera)) ||
        (Snapshot.bHasDirectionalLight && !AddComponent(World.GetDirectionalLightComponents(), Snapshot.DirectionalLight)) ||
        (Snapshot.bHasSkyAtmosphere && !AddComponent(World.GetSkyAtmosphereComponents(), Snapshot.SkyAtmosphere)) ||
        (Snapshot.bHasSkyLight && !AddComponent(World.GetSkyLightComponents(), Snapshot.SkyLight)))
    {
        World.DestroyEntity(Entity);
        return false;
    }
    for (const FEntity Child : Children)
    {
        if (World.SetTransformParent(Child, Entity) != ETransformParentResult::Reparented)
        {
            // All children were roots before this attempt. Destruction detaches them without changing local poses.
            World.DestroyEntity(Entity);
            return false;
        }
    }
    if (NavigationCameraId.IsValid() && ((Snapshot.bHasCamera && Snapshot.Camera.bActive) || !Children.IsEmpty()) &&
        !ValidateRenderState(AffectsPrimaryCamera(Entity)))
    {
        World.DestroyEntity(Entity);
        return false;
    }
    if (OutEntity) *OutEntity = Entity;
    SelectedEntity = Snapshot.Id;
    return true;
}

bool FEditorSession::DestroyEntityWithoutHistory(const FEditorEntitySnapshot& Snapshot) noexcept
{
    const auto Id = Snapshot.Id;
    if (!Scene || !Id.IsValid())
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryFindEntity(Id, Entity) || !Scene->GetWorld().IsAlive(Entity))
    {
        return false;
    }
    if (IsLastActiveCamera(Entity))
    {
        return false;
    }
    // Deletion promotes direct children to roots. Check the resulting camera pose
    // before destroying the only copy of the parent and its components.
    FWorld& World = Scene->GetWorld();
    if (NavigationCameraId.IsValid() && (!Snapshot.ChildIds.IsEmpty() || Id == NavigationSceneCameraId))
    {
        const bool bFollow = AffectsPrimaryCamera(Entity);
        Array<FEntity> Children;
        if (!Children.TryReserve(Snapshot.ChildIds.Size())) return false;
        for (const auto ChildId : Snapshot.ChildIds)
        {
            FEntity Child, Parent;
            if (!Scene->TryFindEntity(ChildId, Child) || !World.TryGetTransformParent(Child, Parent) || Parent != Entity)
                return false;
            Children.PushBack(Child);
        }
        for (const FEntity Child : Children) World.ClearTransformParent(Child);
        auto* Camera = World.GetComponent(*World.GetCameraComponents(), Entity);
        const bool bActive = Camera && Camera->bActive;
        if (Camera) Camera->bActive = false;
        const bool bValid = ValidateRenderState(bFollow);
        if (Camera) Camera->bActive = bActive;
        if (!bValid)
        {
            for (const FEntity Child : Children) World.SetTransformParent(Child, Entity);
            return false;
        }
    }
    if (!World.DestroyEntity(Entity))
    {
        return false;
    }
    if (SelectedEntity == Id)
    {
        SelectedEntity = {};
    }
    return true;
}

} // namespace LE
