#pragma once

#include "Asset/AssetRegistry.h"
#include "AssetLoading/AssetLoading.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "EditorCore/EditorCameraNavigation.h"
#include "EditorCore/EditorCommandHistory.h"
#include "EditorCore/EditorContentGeneration.h"
#include "EditorCore/EditorInspector.h"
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
    FMaterialOverrides Overrides;
    bool bHasNormalTexture = false;
    bool bHasColorTexture = false;
    bool bValid = false;
};

enum class EEditorDocumentKind : uint8
{
    Sample,
    Untitled,
    Author,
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

    bool NewScene(FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    bool OpenScene(StringView Path, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    bool OpenSample(EEditorSampleKind Sample, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    bool ReloadActiveScene(FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    bool RefreshPublishedGeneration(FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    FEditorSaveResult SaveSceneAs(StringView Path) noexcept;
    // An override writes a copy. Only SaveSceneAs changes the document target.
    FEditorSaveResult SaveActiveScene(StringView OverridePath = {}) noexcept;

    void ConfirmFramePresented() noexcept;
    void UpdateShaderPreview(bool bRequested, Span<const char> Baseline, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    uint64 GetPendingShaderPreviewPresentation() const noexcept;
    void ConfirmShaderPreviewPresentation(uint64 RecordedRequest) noexcept;
    FEditorShaderPreviewStatus GetShaderPreviewStatus() const noexcept;

    // Copies persisted components from memory. System provider contexts are borrowed
    // until StopPlay, and must belong to this run rather than the author world.
    bool StartPlay(Span<const FNativeGameplaySystemDescriptor> Systems = {}) noexcept;
    bool StopPlay() noexcept;
    bool IsPlaying() const noexcept { return static_cast<bool>(Play.Scene); }
    uint64 GetPlayFrameCount() const noexcept { return Play.Frames; }
    double GetPlayElapsedSeconds() const noexcept { return Play.Elapsed; }
    bool TickWorld(const FWorldTickContext& Context) noexcept;
    bool UpdateCameraNavigation(const FPlatformInputFrame& Input, double DeltaSeconds) noexcept;
    EWorldRenderSnapshotBuildResult BuildRenderSnapshot(uint64 FrameIndex, uint32 ViewportWidth, uint32 ViewportHeight,
                                                        FWorldRenderSnapshot& OutSnapshot, FWorldRenderSnapshotBuildReport* OutReport = nullptr) noexcept;

    // Entity selection & editing
    FSceneEntityId GetSelectedEntity() const noexcept { return IsPlaying() ? Play.Selection : SelectedEntity; }
    void SelectEntity(FSceneEntityId Id) noexcept;
    void ClearSelection() noexcept { SelectEntity({}); }
    bool CreateEmptyEntity(FSceneEntityId* OutId = nullptr) noexcept;
    bool RenameEntity(FSceneEntityId Id, StringView Name) noexcept;
    bool ReparentEntity(FSceneEntityId Id, FSceneEntityId ParentId, bool bKeepWorld = true) noexcept;
    bool DuplicateSubtree(FSceneEntityId Id) noexcept;
    bool DeleteEntity(FSceneEntityId Id) noexcept;
    bool DeleteSelectedEntity() noexcept { return DeleteEntity(SelectedEntity); }

    // Mesh requires a complete binding. SetMeshBinding adds it or replaces both references atomically.
    bool AddComponent(FSceneEntityId Id, EEditorComponentKind Kind) noexcept;
    bool RemoveComponent(FSceneEntityId Id, EEditorComponentKind Kind) noexcept;
    bool PlaceMesh(FAssetId MeshId, FAssetId MaterialId, const Math::Vector3f& Position, FRenderFrameScheduler& Scheduler) noexcept;
    bool ApplyMaterial(FSceneEntityId Id, FAssetId MaterialId, FRenderFrameScheduler& Scheduler) noexcept;
    bool SetMeshBinding(FSceneEntityId Id, FAssetId MeshId, FAssetId MaterialId, FRenderFrameScheduler& Scheduler) noexcept;
    bool IsLastActiveCamera(FEntity Entity) const noexcept;

    const FEditorInspector& GetInspector() const noexcept { return Inspector; }

    // Single edits commit immediately. Call FinishEdit on release for a continuous gesture.
    bool SetEntityTransform(FSceneEntityId Id, const FTransform& Transform, FEditorEdit Edit = EEditorEditMode::Single) noexcept;
    bool SetEntityDirectionalLight(FSceneEntityId Id, const FWorldDirectionalLightComponent& Light, FEditorEdit Edit = EEditorEditMode::Single) noexcept;
    bool SetEntityCamera(FSceneEntityId Id, const FWorldCameraComponent& Camera, FEditorEdit Edit = EEditorEditMode::Single) noexcept;
    bool SetEntitySkyAtmosphere(FSceneEntityId Id, const FWorldSkyAtmosphereComponent& Atmosphere, FEditorEdit Edit = EEditorEditMode::Single) noexcept;
    bool SetEntitySkyLight(FSceneEntityId Id, const FWorldSkyLightComponent& SkyLight, FEditorEdit Edit = EEditorEditMode::Single) noexcept;

    bool TryGetEntityMaterialView(FSceneEntityId Id, FEditorMaterialView& OutView) const noexcept;
    bool UpdateEntityMaterialPBRFactors(FSceneEntityId Id, const FMaterialPBRFactors& Factors, FRenderFrameScheduler* Scheduler = nullptr, FEditorEdit Edit = EEditorEditMode::Single,
                                        uint8 Fields = FMaterialOverrides::All) noexcept;
    bool ResetEntityMaterialPBRFactors(FSceneEntityId Id, FRenderFrameScheduler* Scheduler = nullptr) noexcept;

    // Undo / Redo command history
    void FinishEdit() noexcept { CommandHistory.FinishEdit(); }
    bool Undo(FRenderFrameScheduler* Scheduler = nullptr) noexcept;
    bool Redo(FRenderFrameScheduler* Scheduler = nullptr) noexcept;
    bool CanUndo() const noexcept { return !IsPlaying() && CommandHistory.CanUndo(); }
    bool CanRedo() const noexcept { return !IsPlaying() && CommandHistory.CanRedo(); }
    StringView GetUndoDescription() const noexcept { return CommandHistory.GetUndoDescription(); }
    StringView GetRedoDescription() const noexcept { return CommandHistory.GetRedoDescription(); }
    const FEditorCommandHistory& GetCommandHistory() const noexcept { return CommandHistory; }

    // Viewport interaction & focus
    bool FocusSelectedEntity() noexcept;
    bool BuildViewportCameraState(uint32 ViewportWidth, uint32 ViewportHeight, FEditorViewportCameraState& OutCamera) const noexcept;
    FEditorViewportInteraction& GetViewportInteraction() noexcept { return ViewportInteraction; }
    const FEditorViewportInteraction& GetViewportInteraction() const noexcept { return ViewportInteraction; }

    // Read-only queries for views
    FScene* GetScene() noexcept { return IsPlaying() ? Play.Scene.Get() : Scene.Get(); }
    const FScene* GetScene() const noexcept { return IsPlaying() ? Play.Scene.Get() : Scene.Get(); }
    const FAssetRegistry* GetAssetRegistry() const noexcept;
    void CollectCatalogItems(Array<FEditorCatalogItem>& OutItems) const noexcept;
    FEditorLogBuffer& GetLogBuffer() noexcept { return LogBuffer; }
    const FEditorLogBuffer& GetLogBuffer() const noexcept { return LogBuffer; }
    FEditorCameraNavigation& GetCameraNavigation() noexcept { return IsPlaying() ? Play.Navigation : CameraNavigation; }
    const FEditorCameraNavigation& GetCameraNavigation() const noexcept { return IsPlaying() ? Play.Navigation : CameraNavigation; }
    StringView GetActiveScenePath() const noexcept { return ActiveScenePath.View(); }
    StringView GetPublicationRoot() const noexcept { return ContentPublicationRoot.View(); }
    FUuid GetActiveGeneration() const noexcept { return ActiveGeneration; }
    EEditorSampleKind GetActiveSample() const noexcept { return ActiveSample; }
    EEditorDocumentKind GetDocumentKind() const noexcept { return DocumentKind; }
    bool RequiresSaveAs() const noexcept { return DocumentKind != EEditorDocumentKind::Author || ActiveScenePath.IsEmpty(); }
    bool IsSceneDirty() const noexcept { return DocumentKind == EEditorDocumentKind::Untitled || CommandHistory.IsDirty(); }
    bool CanReload() const noexcept { return !IsPlaying() && Scene && !ActiveScenePath.IsEmpty(); }
    bool CanRefresh() const noexcept { return CanReload() && !ContentPublicationRoot.IsEmpty(); }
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
    FEditorSaveResult WriteScene(StringView Path, bool bAdoptPath) noexcept;
    FScenePublicationResult PublishScene(EEditorDocumentKind Kind, StringView Path, SharedPtr<FAssetCatalog> Catalog,
                                         FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer,
                                         bool bPreserveNavigation = false) noexcept;
    void LogEditorContentRefresh(const char* Status, const char* Code, FUuid Candidate, const char* Navigation = "preserved") const noexcept;
    bool ValidateBeforeSave(const FScene& TargetScene, const FAssetRegistry& Registry, String& OutError) const noexcept;
    bool ApplyComponentEdit(const FEditorUndoCommand& Cmd, bool bUndo) noexcept;
    bool CommitComponentEdit(FEditorUndoCommand& Cmd, StringView Description) noexcept;
    bool ValidateRenderState(bool bFollowCamera = false) noexcept;
    void ReconcileSelection() noexcept;
    bool CaptureEntitySnapshot(FSceneEntityId Id, FEditorEntitySnapshot& OutSnapshot, bool bCaptureChildren = true) const noexcept;
    bool ApplyParentEdit(const FEditorUndoCommand& Cmd, bool bUndo) noexcept;
    bool ApplyCopies(const FEditorUndoCommand& Cmd, bool bUndo) noexcept;
    bool AffectsPrimaryCamera(FEntity Entity) const noexcept;
    bool ResolveMeshBinding(FAssetId MeshId, FAssetId MaterialId, FWorldMeshComponent& Binding,
                            FRenderFrameScheduler& Scheduler, String* Name = nullptr) noexcept;
    bool SetMaterialOverrides(FSceneEntityId Id, const FMaterialOverrides& Overrides, FEditorEdit Edit = EEditorEditMode::Single) noexcept;
    bool RestoreEntitySnapshot(const FEditorEntitySnapshot& Snapshot, FEntity* OutEntity = nullptr) noexcept;
    bool Replay(bool bUndo, FRenderFrameScheduler* Scheduler) noexcept;
    bool PrepareEdit(FEditorUndoCommand& Cmd, EEditorCommandKind Kind, FSceneEntityId Id,
                     FEditorEdit Edit, StringView Description) noexcept;
    void RecordEdit(FEditorUndoCommand&& Cmd, EEditorEditMode Mode) noexcept;
    bool DestroyEntityWithoutHistory(const FEditorEntitySnapshot& Snapshot) noexcept;

    FEditorLogBuffer LogBuffer;
    FEditorShaderPreviewService ShaderPreview;
    FEditorCameraNavigation CameraNavigation;
    FEditorViewportInteraction ViewportInteraction;
    FEditorCommandHistory CommandHistory;
    FEditorInspector Inspector;
    FWorldRenderer WorldRenderer;

    String ExecutableDirectory;
    String ContentPublicationRoot;
    String ActiveScenePath;
    EEditorDocumentKind DocumentKind = EEditorDocumentKind::Author;
    FUuid ActiveGeneration;
    EEditorSampleKind ActiveSample = EEditorSampleKind::Lantern;

    UniquePtr<FSceneAssets> Assets;
    UniquePtr<FScene> Scene;
    FAssetRegistry HeadlessRegistry;

    struct FPlayState
    {
        UniquePtr<FScene> Scene;
        FEditorCameraNavigation Navigation;
        FRenderPrimitiveId Camera;
        FSceneEntityId CameraEntity;
        FSceneEntityId Selection;
        uint64 Frames = 0;
        double Elapsed = 0;
        bool bFreeCamera = false;
    };
    FPlayState Play;
    void FollowPlayCamera(const FWorldRenderCameraPose& Pose) noexcept;

    FSceneEntityId SelectedEntity;
    FSceneEntityId NavigationSceneCameraId;
    FRenderPrimitiveId NavigationCameraId;

    EPresentationReport PendingPresentationReport = EPresentationReport::None;
    const char* PendingAssetNavigation = "preserved";
    bool bPendingAssetPresentation = false;
    bool bReplaying = false;
};

} // namespace LE
