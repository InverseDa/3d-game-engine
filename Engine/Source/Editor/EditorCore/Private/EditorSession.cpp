#include "EditorCore/EditorSession.h"

#include "CoreMinimal.h"
#include "Logger/Log.h"
#include "Math/MathUtility.h"
#include "Renderer/RenderFrameScheduler.h"
#include "Renderer/SceneRenderer.h"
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
        if (!Catalog || PublishScene(ScenePath.View(), Catalog, Scheduler, Renderer, false).Error != nullptr)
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
    Scene.Reset();
    Assets.Reset();
    CommandHistory.Clear();
    ViewportInteraction.CancelDrag();
    SelectedEntity = {};
    NavigationSceneCameraId = {};
    NavigationCameraId = {};
    bSceneDirty = false;
}

bool FEditorSession::MountHeadlessScene(UniquePtr<FScene> InScene, SharedPtr<FAssetCatalog> InCatalog, StringView InScenePath) noexcept
{
    if (!InScene)
    {
        return false;
    }
    Assets.Reset();
    if (InCatalog)
    {
        Assets = TryMakeUnique<FSceneAssets>(InCatalog);
    }
    Scene = std::move(InScene);
    CommandHistory.Clear();
    ViewportInteraction.CancelDrag();
    static_cast<void>(ActiveScenePath.TryAssign(InScenePath));
    bSceneDirty = false;
    ReconcileSelection();
    return true;
}

bool FEditorSession::OpenSample(EEditorSampleKind Sample, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept
{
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
        if (PublishScene(Generation.ScenePath.View(), Catalog, Scheduler, Renderer, false).Error != nullptr)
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
    if (PublishScene(ScenePath.View(), Catalog, Scheduler, Renderer, false).Error != nullptr)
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
    if (!Assets || !Assets->Catalog || ActiveScenePath.IsEmpty())
    {
        LE_LOG(LogEditor, Warn, "Cannot reload scene: no active scene mounted.");
        return false;
    }
    if (PublishScene(ActiveScenePath.View(), Assets->Catalog, Scheduler, Renderer, false).Error == nullptr)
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
    if (ContentPublicationRoot.IsEmpty())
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

    // If the active scene was pointing into the previous published generation's Scene.json
    // (default Lantern sample), advance to the new generation's Scene.json; otherwise keep
    // the separate author scene path (LIMITLESS_EDITOR_CONTENT workflow).
    String TargetScenePath;
    bool bUsingGeneratedScene = false;
    const StringView GenMarker("generations/");
    const StringView ActiveView = ActiveScenePath.View();
    if (ActiveView.Size() >= GenMarker.Size())
    {
        for (std::size_t Offset = 0; Offset + GenMarker.Size() <= ActiveView.Size(); ++Offset)
        {
            if (ActiveView.Substr(Offset, GenMarker.Size()) == GenMarker)
            {
                bUsingGeneratedScene = true;
                break;
            }
        }
    }
    if (!TargetScenePath.TryAssign(bUsingGeneratedScene ? Candidate.ScenePath.View() : ActiveScenePath.View()))
    {
        LogEditorContentRefresh("rejected", "scene_allocation_failed", Candidate.Id);
        return false;
    }

    const auto Result = PublishScene(TargetScenePath.View(), Catalog, Scheduler, Renderer, true);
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

FEditorSaveResult FEditorSession::SaveActiveScene(StringView OverridePath) noexcept
{
    FEditorSaveResult Result;
    if (!Scene)
    {
        static_cast<void>(Result.Message.TryAssign("No active scene is loaded."));
        LE_LOG(LogEditor, Error, "Scene save failed: {}", Result.Message.Data());
        return Result;
    }

    String TargetPath;
    if (!OverridePath.IsEmpty())
    {
        static_cast<void>(TargetPath.TryAssign(OverridePath));
    }
    else
    {
        static_cast<void>(TargetPath.TryAssign(ActiveScenePath.View()));
    }
    if (TargetPath.IsEmpty())
    {
        static_cast<void>(Result.Message.TryAssign("Active scene has no target file path."));
        LE_LOG(LogEditor, Error, "Scene save failed: {}", Result.Message.Data());
        return Result;
    }

    const FAssetRegistry& Registry = Assets ? Assets->GetRegistry() : HeadlessRegistry;
    String ValidationError;
    if (!ValidateBeforeSave(*Scene, Registry, ValidationError))
    {
        Result.Message = std::move(ValidationError);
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

    bSceneDirty = false;
    Result.bSuccess = true;
    static_cast<void>(Result.Message.TryAssign("Saved scene cleanly."));
    LE_LOG(LogEditor, Info, "Saved scene '{}'.", TargetPath.Data());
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

bool FEditorSession::TickWorld(const FWorldTickContext& Context) noexcept
{
    if (!Scene)
    {
        return false;
    }
    FWorld& World = Scene->GetWorld();
    const EWorldTickResult Begin = World.BeginTick(Context);
    if (Begin != EWorldTickResult::Success && Begin != EWorldTickResult::CompletedWithCommandFailures)
    {
        LE_LOG(LogEditor, Error, "Editor World could not begin tick: {}.", static_cast<uint32>(Begin));
        return false;
    }
    const auto UpdateResult = Begin == EWorldTickResult::Success ? World.UpdateNativeGameplaySystems() : ENativeGameplayUpdateResult::InvalidState;
    const auto End = World.EndTick();
    if (UpdateResult != ENativeGameplayUpdateResult::Success || End != EWorldTickResult::Success)
    {
        LE_LOG(LogEditor, Error, "Editor World update failed: {} / {}.", static_cast<uint32>(UpdateResult), static_cast<uint32>(End));
        return false;
    }
    return true;
}

bool FEditorSession::UpdateCameraNavigation(const FPlatformInputFrame& Input, double DeltaSeconds) noexcept
{
    return CameraNavigation.Update(Input, DeltaSeconds);
}

EWorldRenderSnapshotBuildResult FEditorSession::BuildRenderSnapshot(uint64 FrameIndex, uint32 ViewportWidth, uint32 ViewportHeight,
                                                                    FWorldRenderSnapshot& OutSnapshot,
                                                                    FWorldRenderSnapshotBuildReport* OutReport) const noexcept
{
    if (!Scene || !Assets)
    {
        return EWorldRenderSnapshotBuildResult::InvalidWorld;
    }
    FWorldRenderSnapshotBuildContext SnapshotContext;
    SnapshotContext.FrameIndex = FrameIndex;
    SnapshotContext.ViewportWidth = ViewportWidth;
    SnapshotContext.ViewportHeight = ViewportHeight;
    SnapshotContext.CameraOverride = {NavigationCameraId, CameraNavigation.GetCameraToWorld()};
    return WorldRenderer.BuildSnapshot(Scene->GetWorld(), Assets->GetRegistry(), SnapshotContext, OutSnapshot, OutReport);
}

void FEditorSession::SelectEntity(FSceneEntityId Id) noexcept
{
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
    if (!FSceneEntityId::TryGenerate(NewId))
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
    SelectedEntity = NewId;
    bSceneDirty = true;
    FEditorUndoCommand Cmd;
    Cmd.Kind = EEditorCommandKind::CreateEntity;
    static_cast<void>(Cmd.Description.TryAssign("Create Entity"));
    Cmd.EntityId = NewId;
    if (CaptureEntitySnapshot(NewId, Cmd.EntitySnapshot))
    {
        CommandHistory.Push(std::move(Cmd));
    }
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
    FEditorEntitySnapshot Snapshot;
    const bool bCaptured = CaptureEntitySnapshot(Id, Snapshot);
    if (!DestroyEntityWithoutHistory(Id))
    {
        return false;
    }
    if (bCaptured)
    {
        FEditorUndoCommand Cmd;
        Cmd.Kind = EEditorCommandKind::DeleteEntity;
        static_cast<void>(Cmd.Description.TryAssign("Delete Entity"));
        Cmd.EntityId = Id;
        Cmd.EntitySnapshot = std::move(Snapshot);
        CommandHistory.Push(std::move(Cmd));
    }
    LE_LOG(LogEditor, Info, "Deleted entity {}.", Id.ToString().Data());
    return true;
}

bool FEditorSession::SetEntityTransform(FSceneEntityId Id, const FTransform& Transform) noexcept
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
    const ETransformUpdateResult Result = Scene->GetWorld().SetLocalTransform(Entity, Transform);
    if (Result == ETransformUpdateResult::Updated)
    {
        bSceneDirty = true;
        return true;
    }
    return Result == ETransformUpdateResult::Unchanged;
}

bool FEditorSession::SetEntityDirectionalLight(FSceneEntityId Id, const FWorldDirectionalLightComponent& Light) noexcept
{
    if (!Scene || !Id.IsValid())
    {
        return false;
    }
    if (!IsFiniteVec3(Light.Direction) || !IsFiniteVec3(Light.Color) || !Math::IsFinite(Light.Intensity) ||
        Light.Intensity < 0.0f || Light.Direction.LengthSquared() <= 1e-8f ||
        Light.Color.Values[0] < 0.0f || Light.Color.Values[1] < 0.0f || Light.Color.Values[2] < 0.0f)
    {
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
    *Existing = Light;
    bSceneDirty = true;
    return true;
}

bool FEditorSession::SetEntityCamera(FSceneEntityId Id, const FWorldCameraComponent& Camera) noexcept
{
    if (!Scene || !Id.IsValid())
    {
        return false;
    }
    if (!Math::IsFinite(Camera.VerticalFieldOfViewRadians) || Camera.VerticalFieldOfViewRadians < 0.05f ||
        Camera.VerticalFieldOfViewRadians > 3.05f ||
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
    *Existing = Camera;
    bSceneDirty = true;
    return true;
}

bool FEditorSession::SetEntitySkyAtmosphere(FSceneEntityId Id, const FWorldSkyAtmosphereComponent& Atmosphere) noexcept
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
    if (Atmosphere.bActive)
    {
        const auto Entities = Storage->GetEntities();
        const auto Comps = Storage->GetComponents();
        for (std::size_t Index = 0; Index < Comps.Size(); ++Index)
        {
            if (Entities[Index] != Entity && World.IsAlive(Entities[Index]) && Comps[Index].bActive)
            {
                LE_LOG(LogEditor, Warn, "Cannot activate SkyAtmosphere: another SkyAtmosphere is already active in the scene.");
                return false;
            }
        }
    }
    *Existing = Atmosphere;
    bSceneDirty = true;
    return true;
}

bool FEditorSession::SetEntitySkyLight(FSceneEntityId Id, const FWorldSkyLightComponent& SkyLight) noexcept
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
    if (SkyLight.bActive)
    {
        const auto Entities = Storage->GetEntities();
        const auto Comps = Storage->GetComponents();
        for (std::size_t Index = 0; Index < Comps.Size(); ++Index)
        {
            if (Entities[Index] != Entity && World.IsAlive(Entities[Index]) && Comps[Index].bActive)
            {
                LE_LOG(LogEditor, Warn, "Cannot activate SkyLight: another SkyLight is already active in the scene.");
                return false;
            }
        }
    }
    *Existing = SkyLight;
    bSceneDirty = true;
    return true;
}

bool FEditorSession::TryGetEntityMaterialView(FSceneEntityId Id, FEditorMaterialView& OutView) const noexcept
{
    OutView = {};
    if (!Scene || !Assets || !Id.IsValid())
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryFindEntity(Id, Entity))
    {
        return false;
    }
    const auto* Meshes = Scene->GetWorld().GetMeshComponents();
    if (Meshes == nullptr)
    {
        return false;
    }
    const FWorldMeshComponent* MeshComp = Scene->GetWorld().GetComponent(*Meshes, Entity);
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
    OutView.CurrentFactors = Material->PBRFactors;
    OutView.DefaultFactors = Material->DefaultPBRFactors;
    OutView.bHasNormalTexture = Material->bHasNormalTexture;
    OutView.bHasColorTexture = Material->HasColorTexture();
    OutView.bValid = true;
    return true;
}

bool FEditorSession::UpdateEntityMaterialPBRFactors(FSceneEntityId Id, const FMaterialPBRFactors& Factors, FRenderFrameScheduler* Scheduler) noexcept
{
    if (!Scene || !Assets || !Id.IsValid())
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryFindEntity(Id, Entity))
    {
        return false;
    }
    const auto* Meshes = Scene->GetWorld().GetMeshComponents();
    if (Meshes == nullptr)
    {
        return false;
    }
    const FWorldMeshComponent* MeshComp = Scene->GetWorld().GetComponent(*Meshes, Entity);
    if (MeshComp == nullptr)
    {
        return false;
    }
    const FMaterialAsset* ConstMaterial = nullptr;
    if (Assets->GetRegistry().Resolve(MeshComp->Material, ConstMaterial) != EAssetResolveResult::Success || ConstMaterial == nullptr)
    {
        return false;
    }
    if (Scheduler != nullptr)
    {
        Scheduler->WaitForAllFrames();
    }
    // Assets is exclusively owned by FEditorSession and the underlying FMaterialAsset
    // created by FRenderAssetProvider is mutable at a safe frame boundary.
    auto* MutableMaterial = const_cast<FMaterialAsset*>(ConstMaterial);
    return FRenderAssetProvider::UpdateMaterialPBRFactors(*MutableMaterial, Factors);
}

bool FEditorSession::ResetEntityMaterialPBRFactors(FSceneEntityId Id, FRenderFrameScheduler* Scheduler) noexcept
{
    FEditorMaterialView View;
    if (!TryGetEntityMaterialView(Id, View) || !View.bValid)
    {
        return false;
    }
    const FMaterialPBRFactors Before = View.CurrentFactors;
    if (!UpdateEntityMaterialPBRFactors(Id, View.DefaultFactors, Scheduler))
    {
        return false;
    }
    RecordMaterialPBRChange(Id, Before, View.DefaultFactors, "Reset Material PBR");
    return true;
}

void FEditorSession::RecordTransformChange(const FSceneEntityId Id, const FTransform& Before, const FTransform& After,
                                           const StringView Description) noexcept
{
    if (!Id.IsValid() || Before == After)
    {
        return;
    }
    FEditorUndoCommand Cmd;
    Cmd.Kind = EEditorCommandKind::Transform;
    static_cast<void>(Cmd.Description.TryAssign(Description));
    Cmd.EntityId = Id;
    Cmd.BeforeTransform = Before;
    Cmd.AfterTransform = After;
    CommandHistory.Push(std::move(Cmd));
}

void FEditorSession::RecordDirectionalLightChange(const FSceneEntityId Id, const FWorldDirectionalLightComponent& Before,
                                                  const FWorldDirectionalLightComponent& After) noexcept
{
    if (!Id.IsValid())
    {
        return;
    }
    if (Before.Direction == After.Direction && Before.Color == After.Color &&
        Before.Intensity == After.Intensity && Before.bActive == After.bActive)
    {
        return;
    }
    FEditorUndoCommand Cmd;
    Cmd.Kind = EEditorCommandKind::DirectionalLight;
    static_cast<void>(Cmd.Description.TryAssign("Edit Directional Light"));
    Cmd.EntityId = Id;
    Cmd.BeforeLight = Before;
    Cmd.AfterLight = After;
    CommandHistory.Push(std::move(Cmd));
}

void FEditorSession::RecordCameraChange(const FSceneEntityId Id, const FWorldCameraComponent& Before,
                                        const FWorldCameraComponent& After) noexcept
{
    if (!Id.IsValid())
    {
        return;
    }
    if (Before.VerticalFieldOfViewRadians == After.VerticalFieldOfViewRadians &&
        Before.NearPlane == After.NearPlane && Before.FarPlane == After.FarPlane &&
        Before.Priority == After.Priority && Before.bActive == After.bActive)
    {
        return;
    }
    FEditorUndoCommand Cmd;
    Cmd.Kind = EEditorCommandKind::Camera;
    static_cast<void>(Cmd.Description.TryAssign("Edit Camera"));
    Cmd.EntityId = Id;
    Cmd.BeforeCamera = Before;
    Cmd.AfterCamera = After;
    CommandHistory.Push(std::move(Cmd));
}

void FEditorSession::RecordSkyAtmosphereChange(const FSceneEntityId Id, const FWorldSkyAtmosphereComponent& Before,
                                               const FWorldSkyAtmosphereComponent& After) noexcept
{
    if (!Id.IsValid())
    {
        return;
    }
    if (Before.RayleighScattering == After.RayleighScattering &&
        Before.MieScattering == After.MieScattering &&
        Before.GroundAlbedo == After.GroundAlbedo &&
        Before.MieAnisotropy == After.MieAnisotropy &&
        Before.AtmosphereHeightKm == After.AtmosphereHeightKm &&
        Before.SunDiscIntensity == After.SunDiscIntensity &&
        Before.SkyLuminanceFactor == After.SkyLuminanceFactor &&
        Before.bActive == After.bActive)
    {
        return;
    }
    FEditorUndoCommand Cmd;
    Cmd.Kind = EEditorCommandKind::SkyAtmosphere;
    static_cast<void>(Cmd.Description.TryAssign("Edit Sky Atmosphere"));
    Cmd.EntityId = Id;
    Cmd.BeforeSkyAtmosphere = Before;
    Cmd.AfterSkyAtmosphere = After;
    CommandHistory.Push(std::move(Cmd));
}

void FEditorSession::RecordSkyLightChange(const FSceneEntityId Id, const FWorldSkyLightComponent& Before,
                                          const FWorldSkyLightComponent& After) noexcept
{
    if (!Id.IsValid())
    {
        return;
    }
    if (Before.SourceMode == After.SourceMode &&
        Before.TintColor == After.TintColor &&
        Before.Intensity == After.Intensity &&
        Before.LowerHemisphereLuminance == After.LowerHemisphereLuminance &&
        Before.bActive == After.bActive)
    {
        return;
    }
    FEditorUndoCommand Cmd;
    Cmd.Kind = EEditorCommandKind::SkyLight;
    static_cast<void>(Cmd.Description.TryAssign("Edit Sky Light"));
    Cmd.EntityId = Id;
    Cmd.BeforeSkyLight = Before;
    Cmd.AfterSkyLight = After;
    CommandHistory.Push(std::move(Cmd));
}

void FEditorSession::RecordMaterialPBRChange(const FSceneEntityId Id, const FMaterialPBRFactors& Before,
                                             const FMaterialPBRFactors& After, const StringView Description) noexcept
{
    if (!Id.IsValid())
    {
        return;
    }
    if (Before.BaseColor == After.BaseColor && Before.MetallicFactor == After.MetallicFactor &&
        Before.RoughnessFactor == After.RoughnessFactor && Before.NormalScale == After.NormalScale &&
        Before.OcclusionStrength == After.OcclusionStrength && Before.EmissiveFactor == After.EmissiveFactor)
    {
        return;
    }
    FEditorUndoCommand Cmd;
    Cmd.Kind = EEditorCommandKind::MaterialPBR;
    static_cast<void>(Cmd.Description.TryAssign(Description));
    Cmd.EntityId = Id;
    Cmd.BeforePBR = Before;
    Cmd.AfterPBR = After;
    CommandHistory.Push(std::move(Cmd));
}

bool FEditorSession::Undo(FRenderFrameScheduler* Scheduler) noexcept
{
    if (!Scene)
    {
        return false;
    }
    ViewportInteraction.CancelDrag();
    const FEditorUndoCommand* const Cmd = CommandHistory.StepUndo();
    if (Cmd == nullptr)
    {
        return false;
    }
    bool bApplied = false;
    switch (Cmd->Kind)
    {
    case EEditorCommandKind::Transform:
        bApplied = SetEntityTransform(Cmd->EntityId, Cmd->BeforeTransform);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    case EEditorCommandKind::DirectionalLight:
        bApplied = SetEntityDirectionalLight(Cmd->EntityId, Cmd->BeforeLight);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    case EEditorCommandKind::Camera:
        bApplied = SetEntityCamera(Cmd->EntityId, Cmd->BeforeCamera);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    case EEditorCommandKind::CreateEntity:
        bApplied = DestroyEntityWithoutHistory(Cmd->EntityId);
        break;
    case EEditorCommandKind::DeleteEntity:
        bApplied = RestoreEntitySnapshot(Cmd->EntitySnapshot);
        break;
    case EEditorCommandKind::MaterialPBR:
        bApplied = UpdateEntityMaterialPBRFactors(Cmd->EntityId, Cmd->BeforePBR, Scheduler);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    case EEditorCommandKind::SkyAtmosphere:
        bApplied = SetEntitySkyAtmosphere(Cmd->EntityId, Cmd->BeforeSkyAtmosphere);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    case EEditorCommandKind::SkyLight:
        bApplied = SetEntitySkyLight(Cmd->EntityId, Cmd->BeforeSkyLight);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    }
    if (bApplied)
    {
        LE_LOG(LogEditor, Info, "Undo: {}", Cmd->Description.Data());
    }
    return bApplied;
}

bool FEditorSession::Redo(FRenderFrameScheduler* Scheduler) noexcept
{
    if (!Scene)
    {
        return false;
    }
    ViewportInteraction.CancelDrag();
    const FEditorUndoCommand* const Cmd = CommandHistory.StepRedo();
    if (Cmd == nullptr)
    {
        return false;
    }
    bool bApplied = false;
    switch (Cmd->Kind)
    {
    case EEditorCommandKind::Transform:
        bApplied = SetEntityTransform(Cmd->EntityId, Cmd->AfterTransform);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    case EEditorCommandKind::DirectionalLight:
        bApplied = SetEntityDirectionalLight(Cmd->EntityId, Cmd->AfterLight);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    case EEditorCommandKind::Camera:
        bApplied = SetEntityCamera(Cmd->EntityId, Cmd->AfterCamera);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    case EEditorCommandKind::CreateEntity:
        bApplied = RestoreEntitySnapshot(Cmd->EntitySnapshot);
        break;
    case EEditorCommandKind::DeleteEntity:
        bApplied = DestroyEntityWithoutHistory(Cmd->EntityId);
        break;
    case EEditorCommandKind::MaterialPBR:
        bApplied = UpdateEntityMaterialPBRFactors(Cmd->EntityId, Cmd->AfterPBR, Scheduler);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    case EEditorCommandKind::SkyAtmosphere:
        bApplied = SetEntitySkyAtmosphere(Cmd->EntityId, Cmd->AfterSkyAtmosphere);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    case EEditorCommandKind::SkyLight:
        bApplied = SetEntitySkyLight(Cmd->EntityId, Cmd->AfterSkyLight);
        if (bApplied) SelectEntity(Cmd->EntityId);
        break;
    }
    if (bApplied)
    {
        LE_LOG(LogEditor, Info, "Redo: {}", Cmd->Description.Data());
    }
    return bApplied;
}

bool FEditorSession::FocusSelectedEntity() noexcept
{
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
    if (!Scene || ViewportWidth == 0 || ViewportHeight == 0)
    {
        return false;
    }
    float VerticalFov = 1.0471975512f;
    float NearPlane = 0.1f;
    float FarPlane = 1000.0f;
    if (const auto* Cameras = Scene->GetWorld().GetCameraComponents())
    {
        const auto Entities = Cameras->GetEntities();
        const auto Comps = Cameras->GetComponents();
        bool bFound = false;
        int32 BestPriority = -2147483647 - 1;
        for (std::size_t Index = 0; Index < Comps.Size(); ++Index)
        {
            if (!Scene->GetWorld().IsAlive(Entities[Index]) || !Comps[Index].bActive)
            {
                continue;
            }
            if (!bFound || Comps[Index].Priority > BestPriority)
            {
                bFound = true;
                BestPriority = Comps[Index].Priority;
                VerticalFov = Comps[Index].VerticalFieldOfViewRadians;
                NearPlane = Comps[Index].NearPlane;
                FarPlane = Comps[Index].FarPlane;
            }
        }
    }

    const Math::Matrix4f& CamToWorld = CameraNavigation.GetCameraToWorld();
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
            static_cast<void>(OutItems.TryPushBack(std::move(Item)));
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
    const auto Result = PublishScene(ScenePath.View(), Catalog, Scheduler, Renderer, false);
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

FEditorSession::FScenePublicationResult FEditorSession::PublishScene(StringView Path, const SharedPtr<FAssetCatalog>& Catalog,
                                                                     FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer,
                                                                     bool bPreserveNavigation) noexcept
{
    String CandidatePath;
    if (!CandidatePath.TryAssign(Path))
    {
        LE_LOG(LogEditor, Error, "Could not store the candidate scene path.");
        return {"scene_allocation_failed"};
    }
    auto CandidateAssets = TryMakeUnique<FSceneAssets>(Catalog);
    UniquePtr<FScene> Candidate;
    FSceneOperationDiagnostic Diagnostic;
    const char* const PrintablePath = CandidatePath.Data();
    if (!CandidateAssets)
    {
        LE_LOG(LogEditor, Error, "Could not allocate a scene asset session for '{}'.", PrintablePath);
        return {"scene_allocation_failed"};
    }
    if (!Renderer.InitializeAssetProvider(CandidateAssets->Provider))
    {
        LE_LOG(LogEditor, Error, "Could not initialize material GPU resources for '{}'.", PrintablePath);
        return {"scene_asset_provider_failed"};
    }

    FMaterialResolveContext MaterialCtx{&CandidateAssets->Session, &CandidateAssets->Provider};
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
    (void)MaterialCtx;

    const FSceneAssetResolver Resolver{&Bridge, &CandidateAssets->GetRegistry(), &FResolveBridge::ResolveMesh, &FResolveBridge::ResolveMaterial};
    const auto Result = LoadScene(CandidatePath.View(), Resolver, Candidate, &Diagnostic);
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
    if (WorldRenderer.BuildSnapshot(CandidateWorld, CandidateAssets->GetRegistry(), PreviewContext, Preview, &PreviewReport) != EWorldRenderSnapshotBuildResult::Success)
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
        Scheduler.WaitForAllFrames();
    }

    const FWorldRenderCameraPose& CameraPose = Preview.GetAuthoredPrimaryCameraPose();
    FSceneEntityId CameraSceneId;
    static_cast<void>(Candidate->TryGetEntityId(CameraPose.Entity, CameraSceneId));
    const bool bKeepNavigation = bPreserveNavigation && CameraSceneId.IsValid() && CameraSceneId == NavigationSceneCameraId;
    NavigationSceneCameraId = CameraSceneId;

    Scene = std::move(Candidate);
    Assets = std::move(CandidateAssets);
    CommandHistory.Clear();
    ViewportInteraction.CancelDrag();
    ActiveScenePath.Swap(CandidatePath);
    NavigationCameraId = CameraPose.PrimitiveId;
    bSceneDirty = false;
    if (!bKeepNavigation)
    {
        CameraNavigation.Start(CameraPose.CameraToWorld);
    }
    ReconcileSelection();

    LE_LOG(LogEditor, Info, "Loaded scene '{}' with {} entities and {} visible meshes.",
           ActiveScenePath.Data(), Scene->GetWorld().GetEntityCount(), Preview.GetRenderScene().Meshes.Size());
    LE_LOG(LogEditor, Info, "Scene texture uploads at publication: {}.", Assets->Provider.GetTextureUploadCount());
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

bool FEditorSession::CaptureEntitySnapshot(const FSceneEntityId Id, FEditorEntitySnapshot& OutSnapshot) const noexcept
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
    FEntity Parent;
    if (World.TryGetTransformParent(Entity, Parent) && World.IsAlive(Parent))
    {
        static_cast<void>(Scene->TryGetEntityId(Parent, OutSnapshot.ParentId));
    }
    if (World.TryGetLocalTransform(Entity, OutSnapshot.Transform))
    {
        OutSnapshot.bHasTransform = true;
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

bool FEditorSession::RestoreEntitySnapshot(const FEditorEntitySnapshot& Snapshot) noexcept
{
    if (!Scene || !Snapshot.Id.IsValid())
    {
        return false;
    }
    FEntity Entity;
    if (!Scene->TryCreateEntity(Snapshot.Id, Entity))
    {
        return false;
    }
    FWorld& World = Scene->GetWorld();
    if (Snapshot.bHasTransform)
    {
        if (World.TryAddTransform(Entity, Snapshot.Transform) != EComponentMutationResult::Added)
        {
            World.DestroyEntity(Entity);
            return false;
        }
        if (Snapshot.ParentId.IsValid())
        {
            FEntity Parent;
            if (Scene->TryFindEntity(Snapshot.ParentId, Parent) && World.IsAlive(Parent))
            {
                static_cast<void>(World.SetTransformParent(Entity, Parent));
            }
        }
    }
    if (Snapshot.bHasMesh && World.GetMeshComponents() != nullptr)
    {
        static_cast<void>(World.TryAddComponent(*World.GetMeshComponents(), Entity, Snapshot.Mesh));
    }
    if (Snapshot.bHasCamera && World.GetCameraComponents() != nullptr)
    {
        static_cast<void>(World.TryAddComponent(*World.GetCameraComponents(), Entity, Snapshot.Camera));
    }
    if (Snapshot.bHasDirectionalLight && World.GetDirectionalLightComponents() != nullptr)
    {
        static_cast<void>(World.TryAddComponent(*World.GetDirectionalLightComponents(), Entity, Snapshot.DirectionalLight));
    }
    if (Snapshot.bHasSkyAtmosphere && World.GetSkyAtmosphereComponents() != nullptr)
    {
        static_cast<void>(World.TryAddComponent(*World.GetSkyAtmosphereComponents(), Entity, Snapshot.SkyAtmosphere));
    }
    if (Snapshot.bHasSkyLight && World.GetSkyLightComponents() != nullptr)
    {
        static_cast<void>(World.TryAddComponent(*World.GetSkyLightComponents(), Entity, Snapshot.SkyLight));
    }
    SelectedEntity = Snapshot.Id;
    bSceneDirty = true;
    return true;
}

bool FEditorSession::DestroyEntityWithoutHistory(const FSceneEntityId Id) noexcept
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
        return false;
    }
    if (!Scene->GetWorld().DestroyEntity(Entity))
    {
        return false;
    }
    if (SelectedEntity == Id)
    {
        SelectedEntity = {};
    }
    bSceneDirty = true;
    return true;
}

} // namespace LE
