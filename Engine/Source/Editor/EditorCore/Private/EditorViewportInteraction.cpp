#include "EditorCore/EditorViewportInteraction.h"

#include "Math/MathUtility.h"
#include "Renderer/RenderAssets.h"

#include <cmath>
#include <limits>

namespace LE
{

namespace
{

constexpr float Pi = 3.14159265358979323846f;
constexpr float TwoPi = 6.28318530717958647692f;
constexpr float GizmoHitThresholdPx = 11.0f;
constexpr float GizmoScreenScaleFactor = 0.14f;

constexpr uint32 ColorAxisX = PackOverlayColorRGBA8(235, 75, 75, 255);
constexpr uint32 ColorAxisY = PackOverlayColorRGBA8(80, 210, 95, 255);
constexpr uint32 ColorAxisZ = PackOverlayColorRGBA8(75, 145, 245, 255);
constexpr uint32 ColorHover = PackOverlayColorRGBA8(255, 215, 64, 255);
constexpr uint32 ColorUniform = PackOverlayColorRGBA8(235, 238, 245, 255);
constexpr uint32 ColorSelectionBounds = PackOverlayColorRGBA8(245, 185, 66, 255);
constexpr uint32 ColorLightMarker = PackOverlayColorRGBA8(255, 224, 110, 255);
constexpr uint32 ColorSkyMarker = PackOverlayColorRGBA8(110, 195, 255, 255);
constexpr uint32 ColorGridMinor = PackOverlayColorRGBA8(64, 68, 76, 170);
constexpr uint32 ColorGridAxisX = PackOverlayColorRGBA8(150, 58, 58, 220);
constexpr uint32 ColorGridAxisZ = PackOverlayColorRGBA8(58, 96, 155, 220);

Math::Vector3f MatrixColumn3(const Math::Matrix4f& M, const std::size_t Column) noexcept
{
    return Math::Vector3f(M(0, Column), M(1, Column), M(2, Column));
}

Math::Vector3f TransformPoint(const Math::Matrix4f& M, const Math::Vector3f& P) noexcept
{
    return Math::Vector3f(
        M(0, 0) * P[0] + M(0, 1) * P[1] + M(0, 2) * P[2] + M(0, 3),
        M(1, 0) * P[0] + M(1, 1) * P[1] + M(1, 2) * P[2] + M(1, 3),
        M(2, 0) * P[0] + M(2, 1) * P[1] + M(2, 2) * P[2] + M(2, 3));
}

Math::Vector3f TransformVector(const Math::Matrix4f& M, const Math::Vector3f& V) noexcept
{
    return Math::Vector3f(
        M(0, 0) * V[0] + M(0, 1) * V[1] + M(0, 2) * V[2],
        M(1, 0) * V[0] + M(1, 1) * V[1] + M(1, 2) * V[2],
        M(2, 0) * V[0] + M(2, 1) * V[1] + M(2, 2) * V[2]);
}

float DistancePointToSegment2D(const Math::Vector2f& P, const Math::Vector2f& A, const Math::Vector2f& B) noexcept
{
    const Math::Vector2f AB = B - A;
    const float LenSq = AB[0] * AB[0] + AB[1] * AB[1];
    if (LenSq <= 1e-6f)
    {
        const Math::Vector2f D = P - A;
        return std::sqrt(D[0] * D[0] + D[1] * D[1]);
    }
    const float T = Math::Clamp(((P[0] - A[0]) * AB[0] + (P[1] - A[1]) * AB[1]) / LenSq, 0.0f, 1.0f);
    const Math::Vector2f Closest(A[0] + AB[0] * T, A[1] + AB[1] * T);
    const Math::Vector2f D = P - Closest;
    return std::sqrt(D[0] * D[0] + D[1] * D[1]);
}

bool TryIntersectRayPlane(const FEditorRay& Ray, const Math::Vector3f& PlanePoint, const Math::Vector3f& PlaneNormal, Math::Vector3f& OutHit) noexcept
{
    const float Denom = Math::Vector3f::Dot(Ray.Direction, PlaneNormal);
    if (std::fabs(Denom) < 1e-5f)
    {
        return false;
    }
    const float T = Math::Vector3f::Dot(PlanePoint - Ray.Origin, PlaneNormal) / Denom;
    if (!Math::IsFinite(T) || T < 0.0f)
    {
        return false;
    }
    OutHit = Ray.Origin + Ray.Direction * T;
    return true;
}

bool TryClosestPointOnAxisToRay(const FEditorRay& Ray, const Math::Vector3f& AxisOrigin, const Math::Vector3f& AxisDir, float& OutAxisParam) noexcept
{
    // Solves closest point parameter s on line L(s) = AxisOrigin + s * AxisDir to Ray(t) = Ray.Origin + t * Ray.Direction.
    const Math::Vector3f W0 = AxisOrigin - Ray.Origin;
    const float B = Math::Vector3f::Dot(AxisDir, Ray.Direction);
    const float D = Math::Vector3f::Dot(AxisDir, W0);
    const float E = Math::Vector3f::Dot(Ray.Direction, W0);
    const float Denom = 1.0f - B * B;
    if (std::fabs(Denom) < 1e-5f)
    {
        return false;
    }
    const float S = (B * E - D) / Denom;
    if (!Math::IsFinite(S))
    {
        return false;
    }
    OutAxisParam = S;
    return true;
}

bool TryIntersectRaySphere(const FEditorRay& Ray, const Math::Vector3f& Center, const float Radius, float& OutDistance) noexcept
{
    const Math::Vector3f Oc = Ray.Origin - Center;
    const float B = Math::Vector3f::Dot(Oc, Ray.Direction);
    const float C = Math::Vector3f::Dot(Oc, Oc) - Radius * Radius;
    const float Disc = B * B - C;
    if (Disc < 0.0f)
    {
        return false;
    }
    const float SqrtDisc = std::sqrt(Disc);
    float T = -B - SqrtDisc;
    if (T < 0.0f)
    {
        T = -B + SqrtDisc;
    }
    if (T < 0.0f || !Math::IsFinite(T))
    {
        return false;
    }
    OutDistance = T;
    return true;
}

void BuildOrthonormalBasis(const Math::Vector3f& Axis, Math::Vector3f& OutU, Math::Vector3f& OutV) noexcept
{
    const Math::Vector3f Ref = std::fabs(Axis[1]) < 0.9f ? Math::Vector3f(0.0f, 1.0f, 0.0f) : Math::Vector3f(1.0f, 0.0f, 0.0f);
    OutU = Math::Vector3f::Cross(Ref, Axis).Normalized();
    OutV = Math::Vector3f::Cross(Axis, OutU).Normalized();
}

void AddConeTriangles(FOverlayDrawList& List, const Math::Vector3f& BaseCenter, const Math::Vector3f& Axis,
                      const float Radius, const float Height, const uint32 Color) noexcept
{
    Math::Vector3f U, V;
    BuildOrthonormalBasis(Axis, U, V);
    const Math::Vector3f Tip = BaseCenter + Axis * Height;
    constexpr int Segments = 12;
    for (int Index = 0; Index < Segments; ++Index)
    {
        const float A0 = (TwoPi * static_cast<float>(Index)) / static_cast<float>(Segments);
        const float A1 = (TwoPi * static_cast<float>(Index + 1)) / static_cast<float>(Segments);
        const Math::Vector3f P0 = BaseCenter + (U * std::cos(A0) + V * std::sin(A0)) * Radius;
        const Math::Vector3f P1 = BaseCenter + (U * std::cos(A1) + V * std::sin(A1)) * Radius;
        List.AddTriangle(Tip, P0, P1, Color, false);
        List.AddTriangle(BaseCenter, P1, P0, Color, false);
    }
}

void AddBoxTriangles(FOverlayDrawList& List, const Math::Vector3f& Center, const Math::Vector3f Axes[3],
                     const float HalfExtent, const uint32 Color) noexcept
{
    const Math::Vector3f Ex = Axes[0] * HalfExtent;
    const Math::Vector3f Ey = Axes[1] * HalfExtent;
    const Math::Vector3f Ez = Axes[2] * HalfExtent;
    const Math::Vector3f C[8] = {
        Center - Ex - Ey - Ez, Center + Ex - Ey - Ez, Center + Ex + Ey - Ez, Center - Ex + Ey - Ez,
        Center - Ex - Ey + Ez, Center + Ex - Ey + Ez, Center + Ex + Ey + Ez, Center - Ex + Ey + Ez,
    };
    const int Faces[6][4] = {
        {0, 1, 2, 3}, {4, 5, 6, 7},
        {0, 1, 5, 4}, {2, 3, 7, 6},
        {1, 2, 6, 5}, {3, 0, 4, 7},
    };
    for (const auto& F : Faces)
    {
        List.AddTriangle(C[F[0]], C[F[1]], C[F[2]], Color, false);
        List.AddTriangle(C[F[0]], C[F[2]], C[F[3]], Color, false);
    }
}

void AddWireBox(FOverlayDrawList& List, const Math::Vector3f Corners[8], const uint32 Color, const bool bDepthTested) noexcept
{
    constexpr int Edges[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    for (const auto& E : Edges)
    {
        List.AddLine(Corners[E[0]], Corners[E[1]], Color, bDepthTested);
    }
}

} // namespace

bool FEditorViewportInteraction::TryBuildViewportRay(const FEditorViewportCameraState& Camera, const float LocalMouseX,
                                                     const float LocalMouseY, FEditorRay& OutRay) noexcept
{
    if (Camera.ViewportWidth == 0 || Camera.ViewportHeight == 0 ||
        !Math::IsFinite(Camera.VerticalFovRadians) || Camera.VerticalFovRadians <= 0.0f || Camera.VerticalFovRadians >= Pi ||
        !Math::IsFinite(LocalMouseX) || !Math::IsFinite(LocalMouseY))
    {
        return false;
    }
    const float U = LocalMouseX / static_cast<float>(Camera.ViewportWidth);
    const float V = LocalMouseY / static_cast<float>(Camera.ViewportHeight);
    const float NdcX = 2.0f * U - 1.0f;
    const float NdcY = 1.0f - 2.0f * V; // Screen-top V=0 -> +Y
    const float Aspect = static_cast<float>(Camera.ViewportWidth) / static_cast<float>(Camera.ViewportHeight);
    const float TanHalfFov = std::tan(Camera.VerticalFovRadians * 0.5f);

    const Math::Vector3f Right = MatrixColumn3(Camera.CameraToWorld, 0);
    const Math::Vector3f Up = MatrixColumn3(Camera.CameraToWorld, 1);
    const Math::Vector3f Back = MatrixColumn3(Camera.CameraToWorld, 2);
    const Math::Vector3f Origin = MatrixColumn3(Camera.CameraToWorld, 3);

    const Math::Vector3f Dir = (Right * (NdcX * Aspect * TanHalfFov) + Up * (NdcY * TanHalfFov) - Back).Normalized();
    if (Dir.LengthSquared() < 1e-6f)
    {
        return false;
    }
    OutRay.Origin = Origin;
    OutRay.Direction = Dir;
    return true;
}

bool FEditorViewportInteraction::TryPlacementPoint(const FEditorViewportCameraState& Camera, float X, float Y, Math::Vector3f& OutPosition) noexcept
{
    FEditorRay Ray;
    if (X < 0 || Y < 0 || X >= Camera.ViewportWidth || Y >= Camera.ViewportHeight || !TryBuildViewportRay(Camera, X, Y, Ray)) return false;
    // Avoid placing at the eye or very far away when looking along the ground plane.
    const float Distance = Math::Abs(Ray.Direction[1]) > 1e-5f ? -Ray.Origin[1] / Ray.Direction[1] : 0.0f;
    const bool bOnGround = Distance >= 0.1f && Distance <= 1000.0f;
    OutPosition = Ray.Origin + Ray.Direction * (bOnGround ? Distance : 5.0f);
    if (bOnGround) OutPosition[1] = 0.0f;
    return Math::IsFinite(OutPosition[0]) && Math::IsFinite(OutPosition[1]) && Math::IsFinite(OutPosition[2]);
}

bool FEditorViewportInteraction::TryProjectWorldPoint(const FEditorViewportCameraState& Camera, const Math::Vector3f& WorldPoint,
                                                      Math::Vector2f& OutPixel) noexcept
{
    if (Camera.ViewportWidth == 0 || Camera.ViewportHeight == 0)
    {
        return false;
    }
    const Math::Vector4f Clip = Camera.ViewProjection * Math::Vector4f(WorldPoint[0], WorldPoint[1], WorldPoint[2], 1.0f);
    if (!Math::IsFinite(Clip[3]) || Clip[3] <= 1e-5f)
    {
        return false;
    }
    const float InvW = 1.0f / Clip[3];
    const float NdcX = Clip[0] * InvW;
    const float NdcY = Clip[1] * InvW; // Vulkan negative-Y projection: -1 top, +1 bottom
    const float NdcZ = Clip[2] * InvW;
    if (!Math::IsFinite(NdcX) || !Math::IsFinite(NdcY) || !Math::IsFinite(NdcZ) || NdcZ < 0.0f || NdcZ > 1.0f)
    {
        return false;
    }
    OutPixel[0] = (NdcX * 0.5f + 0.5f) * static_cast<float>(Camera.ViewportWidth);
    OutPixel[1] = (NdcY * 0.5f + 0.5f) * static_cast<float>(Camera.ViewportHeight);
    return true;
}

bool FEditorViewportInteraction::TryInvertAffineMatrix(const Math::Matrix4f& M, Math::Matrix4f& OutInverse) noexcept
{
    const float A00 = M(0, 0), A01 = M(0, 1), A02 = M(0, 2);
    const float A10 = M(1, 0), A11 = M(1, 1), A12 = M(1, 2);
    const float A20 = M(2, 0), A21 = M(2, 1), A22 = M(2, 2);

    const float C00 = A11 * A22 - A12 * A21;
    const float C01 = -(A10 * A22 - A12 * A20);
    const float C02 = A10 * A21 - A11 * A20;
    const float C10 = -(A01 * A22 - A02 * A21);
    const float C11 = A00 * A22 - A02 * A20;
    const float C12 = -(A00 * A21 - A01 * A20);
    const float C20 = A01 * A12 - A02 * A11;
    const float C21 = -(A00 * A12 - A02 * A10);
    const float C22 = A00 * A11 - A01 * A10;

    const float Det = A00 * C00 + A01 * C01 + A02 * C02;
    if (!Math::IsFinite(Det) || std::fabs(Det) < 1e-12f)
    {
        return false;
    }
    const float InvDet = 1.0f / Det;

    Math::Matrix4f Inv = Math::Matrix4f::Identity();
    Inv(0, 0) = C00 * InvDet; Inv(0, 1) = C10 * InvDet; Inv(0, 2) = C20 * InvDet;
    Inv(1, 0) = C01 * InvDet; Inv(1, 1) = C11 * InvDet; Inv(1, 2) = C21 * InvDet;
    Inv(2, 0) = C02 * InvDet; Inv(2, 1) = C12 * InvDet; Inv(2, 2) = C22 * InvDet;

    const float Tx = M(0, 3), Ty = M(1, 3), Tz = M(2, 3);
    Inv(0, 3) = -(Inv(0, 0) * Tx + Inv(0, 1) * Ty + Inv(0, 2) * Tz);
    Inv(1, 3) = -(Inv(1, 0) * Tx + Inv(1, 1) * Ty + Inv(1, 2) * Tz);
    Inv(2, 3) = -(Inv(2, 0) * Tx + Inv(2, 1) * Ty + Inv(2, 2) * Tz);
    OutInverse = Inv;
    return true;
}

bool FEditorViewportInteraction::TryIntersectRayAABB(const FEditorRay& Ray, const FRenderBounds& Bounds, float& OutDistance) noexcept
{
    if (!Bounds.IsValid())
    {
        return false;
    }
    float TMin = 0.0f;
    float TMax = (std::numeric_limits<float>::max)();
    for (std::size_t Axis = 0; Axis < 3; ++Axis)
    {
        const float Orig = Ray.Origin[Axis];
        const float Dir = Ray.Direction[Axis];
        if (std::fabs(Dir) < 1e-8f)
        {
            if (Orig < Bounds.Min[Axis] || Orig > Bounds.Max[Axis])
            {
                return false;
            }
            continue;
        }
        const float InvD = 1.0f / Dir;
        float T0 = (Bounds.Min[Axis] - Orig) * InvD;
        float T1 = (Bounds.Max[Axis] - Orig) * InvD;
        if (T0 > T1)
        {
            const float Tmp = T0;
            T0 = T1;
            T1 = Tmp;
        }
        TMin = Math::Max(TMin, T0);
        TMax = Math::Min(TMax, T1);
        if (TMax < TMin)
        {
            return false;
        }
    }
    OutDistance = TMin;
    return Math::IsFinite(OutDistance) && OutDistance >= 0.0f;
}

bool FEditorViewportInteraction::TryComputeEntityWorldBounds(const FScene& Scene, const FAssetRegistry* const Registry,
                                                             const FSceneEntityId EntityId, FRenderBounds& OutBounds) noexcept
{
    if (!EntityId.IsValid())
    {
        return false;
    }
    FEntity Entity;
    if (!Scene.TryFindEntity(EntityId, Entity) || !Scene.GetWorld().IsAlive(Entity))
    {
        return false;
    }
    const FWorld& World = Scene.GetWorld();
    Math::Matrix4f WorldMat = Math::Matrix4f::Identity();
    if (!World.TryGetWorldMatrix(Entity, WorldMat))
    {
        return false;
    }

    if (Registry != nullptr)
    {
        if (const auto* Meshes = World.GetMeshComponents())
        {
            if (const auto* MeshComp = World.GetComponent(*Meshes, Entity))
            {
                const FMeshAsset* Mesh = nullptr;
                if (Registry->Resolve(MeshComp->Mesh, Mesh) == EAssetResolveResult::Success && Mesh != nullptr && Mesh->LocalBounds.IsValid())
                {
                    const Math::Vector3f Center = (Mesh->LocalBounds.Min + Mesh->LocalBounds.Max) * 0.5f;
                    const Math::Vector3f Extent = (Mesh->LocalBounds.Max - Mesh->LocalBounds.Min) * 0.5f;
                    Math::Vector3f WorldCenter;
                    Math::Vector3f WorldExtent;
                    for (std::size_t Row = 0; Row < 3; ++Row)
                    {
                        WorldCenter[Row] = WorldMat(Row, 3);
                        WorldExtent[Row] = 0.0f;
                        for (std::size_t Col = 0; Col < 3; ++Col)
                        {
                            const float Coeff = WorldMat(Row, Col);
                            WorldCenter[Row] += Coeff * Center[Col];
                            WorldExtent[Row] += std::fabs(Coeff) * Extent[Col];
                        }
                    }
                    OutBounds = FRenderBounds(WorldCenter - WorldExtent, WorldCenter + WorldExtent);
                    return OutBounds.IsValid();
                }
            }
        }
    }

    const Math::Vector3f Pos = MatrixColumn3(WorldMat, 3);
    const Math::Vector3f DefaultHalf(0.5f, 0.5f, 0.5f);
    OutBounds = FRenderBounds(Pos - DefaultHalf, Pos + DefaultHalf);
    return OutBounds.IsValid();
}

bool FEditorViewportInteraction::TryPickEntity(const FScene& Scene, const FAssetRegistry* const Registry,
                                               const FEditorViewportCameraState& Camera, const float LocalMouseX,
                                               const float LocalMouseY, FSceneEntityId& OutEntityId) noexcept
{
    OutEntityId = {};
    FEditorRay WorldRay;
    if (!TryBuildViewportRay(Camera, LocalMouseX, LocalMouseY, WorldRay))
    {
        return false;
    }

    const FWorld& World = Scene.GetWorld();
    const auto Entities = Scene.GetEntities();
    const auto Ids = Scene.GetEntityIds();
    const auto* Meshes = World.GetMeshComponents();
    const auto* Lights = World.GetDirectionalLightComponents();
    const auto* SkyAtmos = World.GetSkyAtmosphereComponents();
    const auto* SkyLights = World.GetSkyLightComponents();
    const auto* Cameras = World.GetCameraComponents();
    const Math::Vector3f CamPos = MatrixColumn3(Camera.CameraToWorld, 3);

    float BestDistance = (std::numeric_limits<float>::max)();
    FSceneEntityId BestId;

    for (std::size_t Index = 0; Index < Entities.Size(); ++Index)
    {
        const FEntity Entity = Entities[Index];
        if (!World.IsAlive(Entity))
        {
            continue;
        }
        Math::Matrix4f WorldMat = Math::Matrix4f::Identity();
        if (!World.TryGetWorldMatrix(Entity, WorldMat))
        {
            continue;
        }

        bool bTestedMesh = false;
        if (Meshes != nullptr && Registry != nullptr)
        {
            if (const auto* MeshComp = World.GetComponent(*Meshes, Entity))
            {
                const FMeshAsset* Mesh = nullptr;
                if (Registry->Resolve(MeshComp->Mesh, Mesh) == EAssetResolveResult::Success && Mesh != nullptr && Mesh->LocalBounds.IsValid())
                {
                    bTestedMesh = true;
                    Math::Matrix4f InvWorld;
                    if (TryInvertAffineMatrix(WorldMat, InvWorld))
                    {
                        FEditorRay LocalRay;
                        LocalRay.Origin = TransformPoint(InvWorld, WorldRay.Origin);
                        const Math::Vector3f LocalDirUnnorm = TransformVector(InvWorld, WorldRay.Direction);
                        const float LocalDirLen = LocalDirUnnorm.Length();
                        if (LocalDirLen > 1e-8f)
                        {
                            LocalRay.Direction = LocalDirUnnorm * (1.0f / LocalDirLen);
                            float LocalDist = 0.0f;
                            if (TryIntersectRayAABB(LocalRay, Mesh->LocalBounds, LocalDist))
                            {
                                const float WorldDist = LocalDist / LocalDirLen;
                                if (WorldDist < BestDistance)
                                {
                                    BestDistance = WorldDist;
                                    BestId = Ids[Index];
                                }
                            }
                        }
                    }
                }
            }
        }

        if (!bTestedMesh)
        {
            const bool bIsLight = Lights != nullptr && World.GetComponent(*Lights, Entity) != nullptr;
            const bool bIsSkyAtmo = SkyAtmos != nullptr && World.GetComponent(*SkyAtmos, Entity) != nullptr;
            const bool bIsSkyLight = SkyLights != nullptr && World.GetComponent(*SkyLights, Entity) != nullptr;
            const bool bIsCamera = Cameras != nullptr && World.GetComponent(*Cameras, Entity) != nullptr;
            if (bIsLight || bIsSkyAtmo || bIsSkyLight || bIsCamera)
            {
                const Math::Vector3f Pos = MatrixColumn3(WorldMat, 3);
                const float DistFromCam = (Pos - CamPos).Length();
                // Avoid picking a camera entity sitting directly on top of the active viewpoint.
                if (DistFromCam > 0.35f)
                {
                    const float MarkerRadius = Math::Clamp(DistFromCam * 0.05f, 0.15f, 2.0f);
                    float HitDist = 0.0f;
                    if (TryIntersectRaySphere(WorldRay, Pos, MarkerRadius, HitDist) && HitDist < BestDistance)
                    {
                        BestDistance = HitDist;
                        BestId = Ids[Index];
                    }
                }
            }
        }
    }

    if (BestId.IsValid())
    {
        OutEntityId = BestId;
        return true;
    }
    return false;
}

void FEditorViewportInteraction::SetMode(const EEditorGizmoMode InMode) noexcept
{
    if (Mode != InMode)
    {
        CancelDrag();
        Mode = InMode;
        HoveredAxis = EEditorGizmoAxis::None;
    }
}

bool FEditorViewportInteraction::ResolveGizmoFrame(const FScene& Scene, const FSceneEntityId SelectedId,
                                                   const FEditorViewportCameraState& Camera, Math::Vector3f& OutOrigin,
                                                   Math::Vector3f OutAxes[3], float& OutScale) const noexcept
{
    if (!SelectedId.IsValid() || Mode == EEditorGizmoMode::Select)
    {
        return false;
    }
    FEntity Entity;
    if (!Scene.TryFindEntity(SelectedId, Entity) || !Scene.GetWorld().IsAlive(Entity))
    {
        return false;
    }
    Math::Matrix4f WorldMat = Math::Matrix4f::Identity();
    if (!Scene.GetWorld().TryGetWorldMatrix(Entity, WorldMat))
    {
        return false;
    }
    OutOrigin = MatrixColumn3(WorldMat, 3);
    if (Space == EEditorGizmoSpace::Local || Mode == EEditorGizmoMode::Scale)
    {
        for (std::size_t Axis = 0; Axis < 3; ++Axis)
        {
            Math::Vector3f Col = MatrixColumn3(WorldMat, Axis);
            OutAxes[Axis] = Col.LengthSquared() > 1e-8f ? Col.Normalized() : Math::Vector3f(Axis == 0 ? 1.0f : 0.0f, Axis == 1 ? 1.0f : 0.0f, Axis == 2 ? 1.0f : 0.0f);
        }
    }
    else
    {
        OutAxes[0] = Math::Vector3f(1.0f, 0.0f, 0.0f);
        OutAxes[1] = Math::Vector3f(0.0f, 1.0f, 0.0f);
        OutAxes[2] = Math::Vector3f(0.0f, 0.0f, 1.0f);
    }

    const Math::Vector3f CamPos = MatrixColumn3(Camera.CameraToWorld, 3);
    const float Dist = (OutOrigin - CamPos).Length();
    OutScale = Math::Clamp(Dist * GizmoScreenScaleFactor, 0.08f, 100.0f);
    return true;
}

EEditorGizmoAxis FEditorViewportInteraction::HitTestGizmo(const FScene& Scene, const FSceneEntityId SelectedId,
                                                          const FEditorViewportCameraState& Camera,
                                                          const float LocalMouseX, const float LocalMouseY) const noexcept
{
    Math::Vector3f Origin;
    Math::Vector3f Axes[3];
    float Scale = 1.0f;
    if (!ResolveGizmoFrame(Scene, SelectedId, Camera, Origin, Axes, Scale))
    {
        return EEditorGizmoAxis::None;
    }

    const Math::Vector2f Mouse(LocalMouseX, LocalMouseY);
    Math::Vector2f ScreenOrigin;
    if (!TryProjectWorldPoint(Camera, Origin, ScreenOrigin))
    {
        return EEditorGizmoAxis::None;
    }

    float BestDist = GizmoHitThresholdPx;
    EEditorGizmoAxis BestAxis = EEditorGizmoAxis::None;

    if (Mode == EEditorGizmoMode::Scale)
    {
        const Math::Vector2f Diff = Mouse - ScreenOrigin;
        const float CenterDist = std::sqrt(Diff[0] * Diff[0] + Diff[1] * Diff[1]);
        if (CenterDist <= GizmoHitThresholdPx)
        {
            return EEditorGizmoAxis::Uniform;
        }
    }

    if (Mode == EEditorGizmoMode::Translate)
    {
        // Test planar handles first (small offset quads at 0.30*Scale along two axes).
        constexpr EEditorGizmoAxis PlaneAxes[3] = {EEditorGizmoAxis::XY, EEditorGizmoAxis::XZ, EEditorGizmoAxis::YZ};
        constexpr int PlanePairs[3][2] = {{0, 1}, {0, 2}, {1, 2}};
        for (int P = 0; P < 3; ++P)
        {
            const Math::Vector3f Center = Origin + (Axes[PlanePairs[P][0]] + Axes[PlanePairs[P][1]]) * (Scale * 0.30f);
            Math::Vector2f ScreenCenter;
            if (TryProjectWorldPoint(Camera, Center, ScreenCenter))
            {
                const Math::Vector2f Diff = Mouse - ScreenCenter;
                const float D = std::sqrt(Diff[0] * Diff[0] + Diff[1] * Diff[1]);
                if (D < BestDist)
                {
                    BestDist = D;
                    BestAxis = PlaneAxes[P];
                }
            }
        }
    }

    if (Mode == EEditorGizmoMode::Translate || Mode == EEditorGizmoMode::Scale)
    {
        constexpr EEditorGizmoAxis SingleAxes[3] = {EEditorGizmoAxis::X, EEditorGizmoAxis::Y, EEditorGizmoAxis::Z};
        for (int A = 0; A < 3; ++A)
        {
            Math::Vector2f ScreenTip;
            if (TryProjectWorldPoint(Camera, Origin + Axes[A] * Scale, ScreenTip))
            {
                const float D = DistancePointToSegment2D(Mouse, ScreenOrigin, ScreenTip);
                if (D < BestDist)
                {
                    BestDist = D;
                    BestAxis = SingleAxes[A];
                }
            }
        }
        return BestAxis;
    }

    if (Mode == EEditorGizmoMode::Rotate)
    {
        const Math::Vector3f CamPos = MatrixColumn3(Camera.CameraToWorld, 3);
        const Math::Vector3f ViewDir = (CamPos - Origin).Normalized();
        constexpr EEditorGizmoAxis SingleAxes[3] = {EEditorGizmoAxis::X, EEditorGizmoAxis::Y, EEditorGizmoAxis::Z};
        constexpr int Segments = 32;
        for (int A = 0; A < 3; ++A)
        {
            if (std::fabs(Math::Vector3f::Dot(ViewDir, Axes[A])) < 0.08f)
            {
                continue;
            }
            const Math::Vector3f U = Axes[(A + 1) % 3];
            const Math::Vector3f V = Axes[(A + 2) % 3];
            for (int S = 0; S < Segments; ++S)
            {
                const float A0 = (TwoPi * static_cast<float>(S)) / static_cast<float>(Segments);
                const float A1 = (TwoPi * static_cast<float>(S + 1)) / static_cast<float>(Segments);
                const Math::Vector3f P0 = Origin + (U * std::cos(A0) + V * std::sin(A0)) * (Scale * 0.9f);
                const Math::Vector3f P1 = Origin + (U * std::cos(A1) + V * std::sin(A1)) * (Scale * 0.9f);
                Math::Vector2f S0, S1;
                if (TryProjectWorldPoint(Camera, P0, S0) && TryProjectWorldPoint(Camera, P1, S1))
                {
                    const float D = DistancePointToSegment2D(Mouse, S0, S1);
                    if (D < BestDist)
                    {
                        BestDist = D;
                        BestAxis = SingleAxes[A];
                    }
                }
            }
        }
    }

    return BestAxis;
}

void FEditorViewportInteraction::UpdateHover(const FScene& Scene, const FSceneEntityId SelectedId,
                                             const FEditorViewportCameraState& Camera,
                                             const float LocalMouseX, const float LocalMouseY) noexcept
{
    if (bDragging)
    {
        return;
    }
    HoveredAxis = HitTestGizmo(Scene, SelectedId, Camera, LocalMouseX, LocalMouseY);
}

bool FEditorViewportInteraction::BeginDrag(const FScene& Scene, const FSceneEntityId SelectedId,
                                           const FEditorViewportCameraState& Camera,
                                           const float LocalMouseX, const float LocalMouseY) noexcept
{
    CancelDrag();
    const EEditorGizmoAxis Axis = HitTestGizmo(Scene, SelectedId, Camera, LocalMouseX, LocalMouseY);
    if (Axis == EEditorGizmoAxis::None)
    {
        return false;
    }

    FEntity Entity;
    FTransform LocalTransform;
    if (!Scene.TryFindEntity(SelectedId, Entity) || !Scene.GetWorld().TryGetLocalTransform(Entity, LocalTransform))
    {
        return false;
    }

    Math::Vector3f Origin;
    Math::Vector3f Axes[3];
    float Scale = 1.0f;
    if (!ResolveGizmoFrame(Scene, SelectedId, Camera, Origin, Axes, Scale))
    {
        return false;
    }

    FEditorRay Ray;
    if (!TryBuildViewportRay(Camera, LocalMouseX, LocalMouseY, Ray))
    {
        return false;
    }

    Math::Matrix4f ParentWorld = Math::Matrix4f::Identity();
    FEntity Parent;
    if (Scene.GetWorld().TryGetTransformParent(Entity, Parent) && Scene.GetWorld().IsAlive(Parent))
    {
        static_cast<void>(Scene.GetWorld().TryGetWorldMatrix(Parent, ParentWorld));
    }
    Math::Matrix4f ParentWorldInv = Math::Matrix4f::Identity();
    if (!TryInvertAffineMatrix(ParentWorld, ParentWorldInv))
    {
        return false;
    }

    if (Mode == EEditorGizmoMode::Translate || Mode == EEditorGizmoMode::Scale)
    {
        if (Axis == EEditorGizmoAxis::X || Axis == EEditorGizmoAxis::Y || Axis == EEditorGizmoAxis::Z)
        {
            const int Idx = static_cast<int>(Axis) - static_cast<int>(EEditorGizmoAxis::X);
            if (!TryClosestPointOnAxisToRay(Ray, Origin, Axes[Idx], DragStartAxisParam))
            {
                return false;
            }
        }
        else if (Axis == EEditorGizmoAxis::XY || Axis == EEditorGizmoAxis::XZ || Axis == EEditorGizmoAxis::YZ)
        {
            DragPlaneNormal = Axis == EEditorGizmoAxis::XY ? Axes[2] : (Axis == EEditorGizmoAxis::XZ ? Axes[1] : Axes[0]);
            if (!TryIntersectRayPlane(Ray, Origin, DragPlaneNormal, DragStartHitPoint))
            {
                return false;
            }
        }
    }
    else if (Mode == EEditorGizmoMode::Rotate)
    {
        const int Idx = static_cast<int>(Axis) - static_cast<int>(EEditorGizmoAxis::X);
        if (Idx < 0 || Idx > 2)
        {
            return false;
        }
        DragPlaneNormal = Axes[Idx];
        Math::Vector3f Hit;
        if (!TryIntersectRayPlane(Ray, Origin, DragPlaneNormal, Hit))
        {
            return false;
        }
        const Math::Vector3f V = Hit - Origin;
        if (V.LengthSquared() < 1e-8f)
        {
            return false;
        }
        DragStartHitPoint = Hit;
        DragStartRotateDir = V.Normalized();
    }

    bDragging = true;
    ActiveAxis = Axis;
    HoveredAxis = Axis;
    DragEntityId = SelectedId;
    DragStartLocalTransform = LocalTransform;
    DragCurrentLocalTransform = LocalTransform;
    DragParentWorld = ParentWorld;
    DragParentWorldInverse = ParentWorldInv;
    DragStartWorldOrigin = Origin;
    DragWorldAxes[0] = Axes[0];
    DragWorldAxes[1] = Axes[1];
    DragWorldAxes[2] = Axes[2];
    DragGizmoScale = Scale;
    DragStartMouseX = LocalMouseX;
    DragStartMouseY = LocalMouseY;
    return true;
}

bool FEditorViewportInteraction::UpdateDrag(const FScene& Scene, const FSceneEntityId SelectedId,
                                            const FEditorViewportCameraState& Camera,
                                            const float LocalMouseX, const float LocalMouseY,
                                            FTransform& OutLocalTransform) noexcept
{
    if (!bDragging || SelectedId != DragEntityId)
    {
        return false;
    }
    (void)Scene;

    FEditorRay Ray;
    if (!TryBuildViewportRay(Camera, LocalMouseX, LocalMouseY, Ray))
    {
        return false;
    }

    FTransform Result = DragStartLocalTransform;

    if (Mode == EEditorGizmoMode::Translate)
    {
        Math::Vector3f WorldDelta{0.0f, 0.0f, 0.0f};
        if (ActiveAxis == EEditorGizmoAxis::X || ActiveAxis == EEditorGizmoAxis::Y || ActiveAxis == EEditorGizmoAxis::Z)
        {
            const int Idx = static_cast<int>(ActiveAxis) - static_cast<int>(EEditorGizmoAxis::X);
            float Param = DragStartAxisParam;
            if (!TryClosestPointOnAxisToRay(Ray, DragStartWorldOrigin, DragWorldAxes[Idx], Param))
            {
                return false;
            }
            WorldDelta = DragWorldAxes[Idx] * (Param - DragStartAxisParam);
        }
        else if (ActiveAxis == EEditorGizmoAxis::XY || ActiveAxis == EEditorGizmoAxis::XZ || ActiveAxis == EEditorGizmoAxis::YZ)
        {
            Math::Vector3f Hit;
            if (!TryIntersectRayPlane(Ray, DragStartWorldOrigin, DragPlaneNormal, Hit))
            {
                return false;
            }
            WorldDelta = Hit - DragStartHitPoint;
        }
        const Math::Vector3f LocalDelta = TransformVector(DragParentWorldInverse, WorldDelta);
        Result.Translation = DragStartLocalTransform.Translation + LocalDelta;
    }
    else if (Mode == EEditorGizmoMode::Rotate)
    {
        Math::Vector3f Hit;
        if (!TryIntersectRayPlane(Ray, DragStartWorldOrigin, DragPlaneNormal, Hit))
        {
            return false;
        }
        const Math::Vector3f CurrentVec = Hit - DragStartWorldOrigin;
        if (CurrentVec.LengthSquared() < 1e-8f)
        {
            return false;
        }
        const Math::Vector3f CurrentDir = CurrentVec.Normalized();
        const float CosA = Math::Clamp(Math::Vector3f::Dot(DragStartRotateDir, CurrentDir), -1.0f, 1.0f);
        const float SinA = Math::Vector3f::Dot(DragPlaneNormal, Math::Vector3f::Cross(DragStartRotateDir, CurrentDir));
        const float Angle = std::atan2(SinA, CosA);

        // Convert world rotation axis into parent space so child rotation aligns with the dragged world ring.
        const Math::Vector3f ParentAxisRaw = TransformVector(DragParentWorldInverse, DragPlaneNormal);
        const Math::Vector3f ParentAxis = ParentAxisRaw.LengthSquared() > 1e-8f ? ParentAxisRaw.Normalized() : DragPlaneNormal;
        const Math::Quaternionf DeltaQ = Math::Quaternionf::FromAxisAngle(ParentAxis, Angle);
        Result.Rotation = (DeltaQ * DragStartLocalTransform.NormalizedRotation()).Normalized();
    }
    else if (Mode == EEditorGizmoMode::Scale)
    {
        constexpr float MinScale = 0.001f;
        if (ActiveAxis == EEditorGizmoAxis::Uniform)
        {
            const float PixelDelta = (LocalMouseX - DragStartMouseX) - (LocalMouseY - DragStartMouseY);
            const float Factor = Math::Max(MinScale, 1.0f + PixelDelta * 0.005f);
            Result.Scale = Math::Vector3f(
                Math::Max(MinScale, DragStartLocalTransform.Scale[0] * Factor),
                Math::Max(MinScale, DragStartLocalTransform.Scale[1] * Factor),
                Math::Max(MinScale, DragStartLocalTransform.Scale[2] * Factor));
        }
        else if (ActiveAxis == EEditorGizmoAxis::X || ActiveAxis == EEditorGizmoAxis::Y || ActiveAxis == EEditorGizmoAxis::Z)
        {
            const int Idx = static_cast<int>(ActiveAxis) - static_cast<int>(EEditorGizmoAxis::X);
            float Param = DragStartAxisParam;
            if (!TryClosestPointOnAxisToRay(Ray, DragStartWorldOrigin, DragWorldAxes[Idx], Param))
            {
                return false;
            }
            const float Factor = Math::Max(MinScale, 1.0f + (Param - DragStartAxisParam) / Math::Max(DragGizmoScale, 0.05f));
            Result.Scale[Idx] = Math::Max(MinScale, DragStartLocalTransform.Scale[Idx] * Factor);
        }
    }

    DragCurrentLocalTransform = Result;
    OutLocalTransform = Result;
    return true;
}

bool FEditorViewportInteraction::EndDrag(FSceneEntityId& OutEntityId, FTransform& OutBeforeTransform, FTransform& OutAfterTransform) noexcept
{
    if (!bDragging)
    {
        return false;
    }
    const bool bChanged = DragCurrentLocalTransform != DragStartLocalTransform;
    OutEntityId = DragEntityId;
    OutBeforeTransform = DragStartLocalTransform;
    OutAfterTransform = DragCurrentLocalTransform;
    CancelDrag();
    return bChanged;
}

void FEditorViewportInteraction::CancelDrag() noexcept
{
    bDragging = false;
    ActiveAxis = EEditorGizmoAxis::None;
    DragEntityId = {};
}

void FEditorViewportInteraction::BuildOverlayDrawList(const FScene& Scene, const FAssetRegistry* const Registry,
                                                      const FSceneEntityId SelectedId,
                                                      const FEditorViewportCameraState& Camera,
                                                      FOverlayDrawList& OutDrawList) const noexcept
{
    OutDrawList.Clear();

    // 1. World reference grid on Y = 0 (depth-tested)
    if (bShowGrid)
    {
        constexpr int HalfCells = 10;
        const float Extent = static_cast<float>(HalfCells);
        for (int I = -HalfCells; I <= HalfCells; ++I)
        {
            const float F = static_cast<float>(I);
            const uint32 ColorZ = (I == 0) ? ColorGridAxisZ : ColorGridMinor;
            const uint32 ColorX = (I == 0) ? ColorGridAxisX : ColorGridMinor;
            OutDrawList.AddLine(Math::Vector3f(F, 0.0f, -Extent), Math::Vector3f(F, 0.0f, Extent), ColorZ, true);
            OutDrawList.AddLine(Math::Vector3f(-Extent, 0.0f, F), Math::Vector3f(Extent, 0.0f, F), ColorX, true);
        }
    }

    // 2. Selected entity oriented wireframe bounds & directional light indicator (depth-tested)
    if (SelectedId.IsValid())
    {
        FEntity Entity;
        if (Scene.TryFindEntity(SelectedId, Entity) && Scene.GetWorld().IsAlive(Entity))
        {
            const FWorld& World = Scene.GetWorld();
            Math::Matrix4f WorldMat = Math::Matrix4f::Identity();
            if (World.TryGetWorldMatrix(Entity, WorldMat))
            {
                bool bDrewBounds = false;
                if (Registry != nullptr)
                {
                    if (const auto* Meshes = World.GetMeshComponents())
                    {
                        if (const auto* MeshComp = World.GetComponent(*Meshes, Entity))
                        {
                            const FMeshAsset* Mesh = nullptr;
                            if (Registry->Resolve(MeshComp->Mesh, Mesh) == EAssetResolveResult::Success && Mesh != nullptr && Mesh->LocalBounds.IsValid())
                            {
                                const Math::Vector3f& Mn = Mesh->LocalBounds.Min;
                                const Math::Vector3f& Mx = Mesh->LocalBounds.Max;
                                const Math::Vector3f Corners[8] = {
                                    TransformPoint(WorldMat, Math::Vector3f(Mn[0], Mn[1], Mn[2])),
                                    TransformPoint(WorldMat, Math::Vector3f(Mx[0], Mn[1], Mn[2])),
                                    TransformPoint(WorldMat, Math::Vector3f(Mx[0], Mx[1], Mn[2])),
                                    TransformPoint(WorldMat, Math::Vector3f(Mn[0], Mx[1], Mn[2])),
                                    TransformPoint(WorldMat, Math::Vector3f(Mn[0], Mn[1], Mx[2])),
                                    TransformPoint(WorldMat, Math::Vector3f(Mx[0], Mn[1], Mx[2])),
                                    TransformPoint(WorldMat, Math::Vector3f(Mx[0], Mx[1], Mx[2])),
                                    TransformPoint(WorldMat, Math::Vector3f(Mn[0], Mx[1], Mx[2])),
                                };
                                AddWireBox(OutDrawList, Corners, ColorSelectionBounds, true);
                                bDrewBounds = true;
                            }
                        }
                    }
                }
                if (!bDrewBounds)
                {
                    if (const auto* Lights = World.GetDirectionalLightComponents())
                    {
                        if (const auto* Light = World.GetComponent(*Lights, Entity))
                        {
                            const Math::Vector3f Pos = MatrixColumn3(WorldMat, 3);
                            const Math::Vector3f Dir = Light->Direction.LengthSquared() > 1e-8f ? Light->Direction.Normalized() : Math::Vector3f(0.0f, -1.0f, 0.0f);
                            OutDrawList.AddLine(Pos, Pos + Dir * 1.5f, ColorLightMarker, true);
                        }
                    }
                    const bool bIsSkyAtmo = World.GetSkyAtmosphereComponents() != nullptr && World.GetComponent(*World.GetSkyAtmosphereComponents(), Entity) != nullptr;
                    const bool bIsSkyLight = World.GetSkyLightComponents() != nullptr && World.GetComponent(*World.GetSkyLightComponents(), Entity) != nullptr;
                    if (bIsSkyAtmo || bIsSkyLight)
                    {
                        const Math::Vector3f Pos = MatrixColumn3(WorldMat, 3);
                        constexpr float R = 0.45f;
                        constexpr int Segs = 24;
                        for (int S = 0; S < Segs; ++S)
                        {
                            const float A0 = (TwoPi * static_cast<float>(S)) / static_cast<float>(Segs);
                            const float A1 = (TwoPi * static_cast<float>(S + 1)) / static_cast<float>(Segs);
                            const float C0 = std::cos(A0) * R, S0 = std::sin(A0) * R;
                            const float C1 = std::cos(A1) * R, S1 = std::sin(A1) * R;
                            OutDrawList.AddLine(Pos + Math::Vector3f(C0, 0.0f, S0), Pos + Math::Vector3f(C1, 0.0f, S1), ColorSkyMarker, true);
                            OutDrawList.AddLine(Pos + Math::Vector3f(C0, S0, 0.0f), Pos + Math::Vector3f(C1, S1, 0.0f), ColorSkyMarker, true);
                            OutDrawList.AddLine(Pos + Math::Vector3f(0.0f, C0, S0), Pos + Math::Vector3f(0.0f, C1, S1), ColorSkyMarker, true);
                        }
                    }
                }
            }
        }
    }

    // 3. Engine-native 3D Transform Gizmo (Always-On-Top layer)
    Math::Vector3f Origin;
    Math::Vector3f Axes[3];
    float Scale = 1.0f;
    if (!ResolveGizmoFrame(Scene, SelectedId, Camera, Origin, Axes, Scale))
    {
        return;
    }

    const EEditorGizmoAxis HighlightAxis = bDragging ? ActiveAxis : HoveredAxis;
    const uint32 BaseColors[3] = {ColorAxisX, ColorAxisY, ColorAxisZ};
    constexpr EEditorGizmoAxis SingleAxes[3] = {EEditorGizmoAxis::X, EEditorGizmoAxis::Y, EEditorGizmoAxis::Z};

    if (Mode == EEditorGizmoMode::Translate)
    {
        for (int A = 0; A < 3; ++A)
        {
            const bool bActive = HighlightAxis == SingleAxes[A];
            const uint32 Color = bActive ? ColorHover : BaseColors[A];
            const Math::Vector3f ShaftEnd = Origin + Axes[A] * (Scale * 0.82f);
            OutDrawList.AddLine(Origin, ShaftEnd, Color, false);
            AddConeTriangles(OutDrawList, ShaftEnd, Axes[A], Scale * 0.065f, Scale * 0.22f, Color);
        }

        // Planar handles (XY, XZ, YZ)
        constexpr EEditorGizmoAxis PlaneAxes[3] = {EEditorGizmoAxis::XY, EEditorGizmoAxis::XZ, EEditorGizmoAxis::YZ};
        constexpr int PlanePairs[3][2] = {{0, 1}, {0, 2}, {1, 2}};
        const uint32 PlaneColors[3] = {
            PackOverlayColorRGBA8(75, 145, 245, 140),
            PackOverlayColorRGBA8(80, 210, 95, 140),
            PackOverlayColorRGBA8(235, 75, 75, 140),
        };
        for (int P = 0; P < 3; ++P)
        {
            const uint32 Color = (HighlightAxis == PlaneAxes[P]) ? PackOverlayColorRGBA8(255, 215, 64, 200) : PlaneColors[P];
            const Math::Vector3f U = Axes[PlanePairs[P][0]];
            const Math::Vector3f V = Axes[PlanePairs[P][1]];
            const Math::Vector3f P00 = Origin + (U + V) * (Scale * 0.20f);
            const Math::Vector3f P10 = Origin + U * (Scale * 0.40f) + V * (Scale * 0.20f);
            const Math::Vector3f P11 = Origin + (U + V) * (Scale * 0.40f);
            const Math::Vector3f P01 = Origin + U * (Scale * 0.20f) + V * (Scale * 0.40f);
            OutDrawList.AddTriangle(P00, P10, P11, Color, false);
            OutDrawList.AddTriangle(P00, P11, P01, Color, false);
        }
    }
    else if (Mode == EEditorGizmoMode::Rotate)
    {
        constexpr int Segments = 48;
        const float Radius = Scale * 0.9f;
        for (int A = 0; A < 3; ++A)
        {
            const bool bActive = HighlightAxis == SingleAxes[A];
            const uint32 Color = bActive ? ColorHover : BaseColors[A];
            const Math::Vector3f U = Axes[(A + 1) % 3];
            const Math::Vector3f V = Axes[(A + 2) % 3];
            for (int S = 0; S < Segments; ++S)
            {
                const float A0 = (TwoPi * static_cast<float>(S)) / static_cast<float>(Segments);
                const float A1 = (TwoPi * static_cast<float>(S + 1)) / static_cast<float>(Segments);
                const Math::Vector3f P0 = Origin + (U * std::cos(A0) + V * std::sin(A0)) * Radius;
                const Math::Vector3f P1 = Origin + (U * std::cos(A1) + V * std::sin(A1)) * Radius;
                OutDrawList.AddLine(P0, P1, Color, false);
            }
        }
    }
    else if (Mode == EEditorGizmoMode::Scale)
    {
        for (int A = 0; A < 3; ++A)
        {
            const bool bActive = HighlightAxis == SingleAxes[A];
            const uint32 Color = bActive ? ColorHover : BaseColors[A];
            const Math::Vector3f Tip = Origin + Axes[A] * (Scale * 0.90f);
            OutDrawList.AddLine(Origin, Tip, Color, false);
            AddBoxTriangles(OutDrawList, Tip, Axes, Scale * 0.06f, Color);
        }
        const uint32 CenterColor = (HighlightAxis == EEditorGizmoAxis::Uniform) ? ColorHover : ColorUniform;
        AddBoxTriangles(OutDrawList, Origin, Axes, Scale * 0.07f, CenterColor);
    }
}

} // namespace LE
