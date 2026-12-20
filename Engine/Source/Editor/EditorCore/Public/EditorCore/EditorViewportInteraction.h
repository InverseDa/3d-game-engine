#pragma once

#include "Asset/AssetRegistry.h"
#include "CoreMinimal.h"
#include "Renderer/OverlayPass.h"
#include "Renderer/RenderScene.h"
#include "Scene/Scene.h"

namespace LE
{

enum class EEditorGizmoMode : uint8
{
    Select = 0,
    Translate,
    Rotate,
    Scale,
};

enum class EEditorGizmoSpace : uint8
{
    World = 0,
    Local,
};

enum class EEditorGizmoAxis : uint8
{
    None = 0,
    X,
    Y,
    Z,
    XY,
    XZ,
    YZ,
    Uniform,
};

struct FEditorRay
{
    Math::Vector3f Origin{0.0f, 0.0f, 0.0f};
    Math::Vector3f Direction{0.0f, 0.0f, -1.0f};
};

struct FEditorViewportCameraState
{
    Math::Matrix4f CameraToWorld = Math::Matrix4f::Identity();
    Math::Matrix4f ViewProjection = Math::Matrix4f::Identity();
    float VerticalFovRadians = 1.04719755f;
    uint32 ViewportWidth = 1280;
    uint32 ViewportHeight = 720;
};

// Pure C++ 3D picking, transform gizmo interaction, and world overlay geometry
// generator. Completely decoupled from ImGui or any concrete UI library.
class EDITORCORE_API FEditorViewportInteraction final
{
public:
    static bool TryBuildViewportRay(const FEditorViewportCameraState& Camera, float LocalMouseX, float LocalMouseY, FEditorRay& OutRay) noexcept;
    static bool TryPlacementPoint(const FEditorViewportCameraState& Camera, float X, float Y, Math::Vector3f& OutPosition) noexcept;
    static bool TryProjectWorldPoint(const FEditorViewportCameraState& Camera, const Math::Vector3f& WorldPoint, Math::Vector2f& OutPixel) noexcept;
    static bool TryInvertAffineMatrix(const Math::Matrix4f& Matrix, Math::Matrix4f& OutInverse) noexcept;
    static bool TryIntersectRayAABB(const FEditorRay& Ray, const FRenderBounds& Bounds, float& OutDistance) noexcept;
    static bool TryComputeEntityWorldBounds(const FScene& Scene, const FAssetRegistry* Registry, FSceneEntityId EntityId, FRenderBounds& OutBounds) noexcept;
    static bool TryPickEntity(const FScene& Scene, const FAssetRegistry* Registry, const FEditorViewportCameraState& Camera,
                              float LocalMouseX, float LocalMouseY, FSceneEntityId& OutEntityId) noexcept;

    EEditorGizmoMode GetMode() const noexcept { return Mode; }
    void SetMode(EEditorGizmoMode InMode) noexcept;

    EEditorGizmoSpace GetSpace() const noexcept { return Space; }
    void SetSpace(EEditorGizmoSpace InSpace) noexcept { Space = InSpace; }

    bool IsGridVisible() const noexcept { return bShowGrid; }
    void SetGridVisible(bool bVisible) noexcept { bShowGrid = bVisible; }

    EEditorGizmoAxis GetHoveredAxis() const noexcept { return HoveredAxis; }
    EEditorGizmoAxis GetActiveAxis() const noexcept { return ActiveAxis; }
    bool IsDragging() const noexcept { return bDragging; }

    EEditorGizmoAxis HitTestGizmo(const FScene& Scene, FSceneEntityId SelectedId, const FEditorViewportCameraState& Camera,
                                  float LocalMouseX, float LocalMouseY) const noexcept;
    void UpdateHover(const FScene& Scene, FSceneEntityId SelectedId, const FEditorViewportCameraState& Camera,
                     float LocalMouseX, float LocalMouseY) noexcept;

    bool BeginDrag(const FScene& Scene, FSceneEntityId SelectedId, const FEditorViewportCameraState& Camera,
                   float LocalMouseX, float LocalMouseY) noexcept;
    bool UpdateDrag(const FScene& Scene, FSceneEntityId SelectedId, const FEditorViewportCameraState& Camera,
                    float LocalMouseX, float LocalMouseY, FTransform& OutLocalTransform) noexcept;
    bool EndDrag(FSceneEntityId& OutEntityId, FTransform& OutBeforeTransform, FTransform& OutAfterTransform) noexcept;
    void CancelDrag() noexcept;

    void BuildOverlayDrawList(const FScene& Scene, const FAssetRegistry* Registry, FSceneEntityId SelectedId,
                              const FEditorViewportCameraState& Camera, FOverlayDrawList& OutDrawList) const noexcept;

private:
    bool ResolveGizmoFrame(const FScene& Scene, FSceneEntityId SelectedId, const FEditorViewportCameraState& Camera,
                           Math::Vector3f& OutOrigin, Math::Vector3f OutAxes[3], float& OutScale) const noexcept;

    EEditorGizmoMode Mode = EEditorGizmoMode::Translate;
    EEditorGizmoSpace Space = EEditorGizmoSpace::World;
    EEditorGizmoAxis HoveredAxis = EEditorGizmoAxis::None;
    EEditorGizmoAxis ActiveAxis = EEditorGizmoAxis::None;
    bool bShowGrid = true;
    bool bDragging = false;

    FSceneEntityId DragEntityId;
    FTransform DragStartLocalTransform;
    FTransform DragCurrentLocalTransform;
    Math::Matrix4f DragParentWorld = Math::Matrix4f::Identity();
    Math::Matrix4f DragParentWorldInverse = Math::Matrix4f::Identity();
    Math::Vector3f DragStartWorldOrigin{0.0f, 0.0f, 0.0f};
    Math::Vector3f DragWorldAxes[3]{Math::Vector3f(1.0f, 0.0f, 0.0f), Math::Vector3f(0.0f, 1.0f, 0.0f), Math::Vector3f(0.0f, 0.0f, 1.0f)};
    Math::Vector3f DragPlaneNormal{0.0f, 1.0f, 0.0f};
    Math::Vector3f DragStartHitPoint{0.0f, 0.0f, 0.0f};
    Math::Vector3f DragStartRotateDir{1.0f, 0.0f, 0.0f};
    float DragStartAxisParam = 0.0f;
    float DragGizmoScale = 1.0f;
    float DragStartMouseX = 0.0f;
    float DragStartMouseY = 0.0f;
};

} // namespace LE
