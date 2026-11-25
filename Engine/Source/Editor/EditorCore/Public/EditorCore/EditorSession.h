#pragma once

#include "Asset/AssetRegistry.h"
#include "AssetLoading/AssetLoading.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "EditorCore/EditorCameraNavigation.h"
#include "EditorCore/EditorCommandHistory.h"
#include "EditorCore/EditorContentGeneration.h"
#include "EditorCore/EditorLogBuffer.h"
#include "EditorCore/EditorShaderPreviewService.h"
#include "EditorCore/EditorViewportInteraction.h"
#include "Memory/SharedPtr.h"
#include "Memory/UniquePtr.h"
#include "Renderer/RenderAssetProvider.h"
#include "Scene/Scene.h"
#include "WorldRenderer/WorldRenderer.h"

namespace LE
{

class FRenderFrameScheduler;
class FSceneRenderer;

struct FEditorCatalogItem
{
    FAssetId Id;
    FAssetTypeId Type;
    String Path;
};

struct FEditorMaterialView
{
    FAssetId MeshId;
    FAssetId MaterialId;
    FMaterialPBRFactors CurrentFactors;
    FMaterialPBRFactors DefaultFactors;
    bool bHasNormalTexture = false;
    bool bHasColorTexture = false;
    bool bValid = false;
};

struct FEditorSaveResult
{
    bool bSuccess = false;
    String Message;
};

// Pure domain state and services for the Limitless Editor.
// Intentionally independent of ImGui or any concrete UI library.
class EDITORCORE_API FEditorSession final : public FNonCopyable
{
public:
    FEditorSession() noexcept;
    ~FEditorSession() noexcept;

    bool InitializeLogBuffer() noexcept;
    void ShutdownLogBuffer() noexcept;

    bool Startup(StringView ExecutableDirectory, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    void Shutdown(FRenderFrameScheduler* Scheduler = nullptr) noexcept;

    // Headless / test helper: mount an in-memory scene without GPU resources.
    bool MountHeadlessScene(UniquePtr<FScene> InScene, SharedPtr<FAssetCatalog> InCatalog = {}, StringView InScenePath = {}) noexcept;

    bool OpenSample(EEditorSampleKind Sample, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    bool ReloadActiveScene(FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    bool RefreshPublishedGeneration(FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    FEditorSaveResult SaveActiveScene(StringView OverridePath = {}) noexcept;

    void ConfirmFramePresented() noexcept;
    void UpdateShaderPreview(bool bRequested, Span<const char> Baseline, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    uint64 GetPendingShaderPreviewPresentation() const noexcept;
    void ConfirmShaderPreviewPresentation(uint64 RecordedRequest) noexcept;
    FEditorShaderPreviewStatus GetShaderPreviewStatus() const noexcept;

    bool TickWorld(const FWorldTickContext& Context) noexcept;
    bool UpdateCameraNavigation(const FPlatformInputFrame& Input, double DeltaSeconds) noexcept;
    EWorldRenderSnapshotBuildResult BuildRenderSnapshot(uint64 FrameIndex, uint32 ViewportWidth, uint32 ViewportHeight,
                                                        FWorldRenderSnapshot& OutSnapshot, FWorldRenderSnapshotBuildReport* OutReport = nullptr) const noexcept;

    // Entity selection & editing
    FSceneEntityId GetSelectedEntity() const noexcept { return SelectedEntity; }
    void SelectEntity(FSceneEntityId Id) noexcept;
    void ClearSelection() noexcept { SelectedEntity = {}; }
    bool CreateEmptyEntity(FSceneEntityId* OutId = nullptr) noexcept;
    bool DeleteEntity(FSceneEntityId Id) noexcept;
    bool DeleteSelectedEntity() noexcept { return DeleteEntity(SelectedEntity); }

    bool SetEntityTransform(FSceneEntityId Id, const FTransform& Transform) noexcept;
    bool SetEntityDirectionalLight(FSceneEntityId Id, const FWorldDirectionalLightComponent& Light) noexcept;
    bool SetEntityCamera(FSceneEntityId Id, const FWorldCameraComponent& Camera) noexcept;
    bool SetEntitySkyAtmosphere(FSceneEntityId Id, const FWorldSkyAtmosphereComponent& Atmosphere) noexcept;
    bool SetEntitySkyLight(FSceneEntityId Id, const FWorldSkyLightComponent& SkyLight) noexcept;

    bool TryGetEntityMaterialView(FSceneEntityId Id, FEditorMaterialView& OutView) const noexcept;
    bool UpdateEntityMaterialPBRFactors(FSceneEntityId Id, const FMaterialPBRFactors& Factors, FRenderFrameScheduler* Scheduler = nullptr) noexcept;
    bool ResetEntityMaterialPBRFactors(FSceneEntityId Id, FRenderFrameScheduler* Scheduler = nullptr) noexcept;

    // Undo / Redo command history
    void RecordTransformChange(FSceneEntityId Id, const FTransform& Before, const FTransform& After, StringView Description = "Transform") noexcept;
    void RecordDirectionalLightChange(FSceneEntityId Id, const FWorldDirectionalLightComponent& Before, const FWorldDirectionalLightComponent& After) noexcept;
    void RecordCameraChange(FSceneEntityId Id, const FWorldCameraComponent& Before, const FWorldCameraComponent& After) noexcept;
    void RecordSkyAtmosphereChange(FSceneEntityId Id, const FWorldSkyAtmosphereComponent& Before, const FWorldSkyAtmosphereComponent& After) noexcept;
    void RecordSkyLightChange(FSceneEntityId Id, const FWorldSkyLightComponent& Before, const FWorldSkyLightComponent& After) noexcept;
    void RecordMaterialPBRChange(FSceneEntityId Id, const FMaterialPBRFactors& Before, const FMaterialPBRFactors& After, StringView Description = "Material PBR") noexcept;
    bool Undo(FRenderFrameScheduler* Scheduler = nullptr) noexcept;
    bool Redo(FRenderFrameScheduler* Scheduler = nullptr) noexcept;
    bool CanUndo() const noexcept { return CommandHistory.CanUndo(); }
    bool CanRedo() const noexcept { return CommandHistory.CanRedo(); }
    StringView GetUndoDescription() const noexcept { return CommandHistory.GetUndoDescription(); }
    StringView GetRedoDescription() const noexcept { return CommandHistory.GetRedoDescription(); }
    const FEditorCommandHistory& GetCommandHistory() const noexcept { return CommandHistory; }

    // Viewport interaction & focus
    bool FocusSelectedEntity() noexcept;
    bool BuildViewportCameraState(uint32 ViewportWidth, uint32 ViewportHeight, FEditorViewportCameraState& OutCamera) const noexcept;
    FEditorViewportInteraction& GetViewportInteraction() noexcept { return ViewportInteraction; }
    const FEditorViewportInteraction& GetViewportInteraction() const noexcept { return ViewportInteraction; }

    // Read-only queries for views
    FScene* GetScene() noexcept { return Scene.Get(); }
    const FScene* GetScene() const noexcept { return Scene.Get(); }
    const FAssetRegistry* GetAssetRegistry() const noexcept;
    void CollectCatalogItems(Array<FEditorCatalogItem>& OutItems) const noexcept;
    FEditorLogBuffer& GetLogBuffer() noexcept { return LogBuffer; }
    const FEditorLogBuffer& GetLogBuffer() const noexcept { return LogBuffer; }
    FEditorCameraNavigation& GetCameraNavigation() noexcept { return CameraNavigation; }
    const FEditorCameraNavigation& GetCameraNavigation() const noexcept { return CameraNavigation; }
    StringView GetActiveScenePath() const noexcept { return ActiveScenePath.View(); }
    StringView GetPublicationRoot() const noexcept { return ContentPublicationRoot.View(); }
    FUuid GetActiveGeneration() const noexcept { return ActiveGeneration; }
    EEditorSampleKind GetActiveSample() const noexcept { return ActiveSample; }
    bool IsSceneDirty() const noexcept { return bSceneDirty; }
    std::size_t GetTextureUploadCount() const noexcept;

private:
    struct FSceneAssets;
    struct FScenePublicationResult
    {
        const char* Error = nullptr;
        bool bNavigationPreserved = false;
    };

    enum class EPresentationReport : uint8
    {
        None,
        Reloaded,
        Preserved,
    };

    bool InitializePublishedContent(StringView PublicationRoot, StringView AuthorSceneOverride,
                                    FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    bool ReadPublishedGeneration(StringView PublicationRoot, FEditorContentGeneration& OutGeneration) noexcept;
    FScenePublicationResult PublishScene(StringView Path, const SharedPtr<FAssetCatalog>& Catalog,
                                         FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer,
                                         bool bPreserveNavigation = false) noexcept;
    void LogEditorContentRefresh(const char* Status, const char* Code, FUuid Candidate, const char* Navigation = "preserved") const noexcept;
    bool ValidateBeforeSave(const FScene& TargetScene, const FAssetRegistry& Registry, String& OutError) const noexcept;
    bool IsLastActiveCamera(FEntity Entity) const noexcept;
    void ReconcileSelection() noexcept;
    bool CaptureEntitySnapshot(FSceneEntityId Id, FEditorEntitySnapshot& OutSnapshot) const noexcept;
    bool RestoreEntitySnapshot(const FEditorEntitySnapshot& Snapshot) noexcept;
    bool DestroyEntityWithoutHistory(FSceneEntityId Id) noexcept;

    FEditorLogBuffer LogBuffer;
    FEditorShaderPreviewService ShaderPreview;
    FEditorCameraNavigation CameraNavigation;
    FEditorViewportInteraction ViewportInteraction;
    FEditorCommandHistory CommandHistory;
    FWorldRenderer WorldRenderer;

    String ExecutableDirectory;
    String ContentPublicationRoot;
    String ActiveScenePath;
    FUuid ActiveGeneration;
    EEditorSampleKind ActiveSample = EEditorSampleKind::Lantern;

    UniquePtr<FSceneAssets> Assets;
    UniquePtr<FScene> Scene;
    FAssetRegistry HeadlessRegistry;

    FSceneEntityId SelectedEntity;
    FSceneEntityId NavigationSceneCameraId;
    FRenderPrimitiveId NavigationCameraId;

    EPresentationReport PendingPresentationReport = EPresentationReport::None;
    const char* PendingAssetNavigation = "preserved";
    bool bPendingAssetPresentation = false;
    bool bSceneDirty = false;
};

} // namespace LE
