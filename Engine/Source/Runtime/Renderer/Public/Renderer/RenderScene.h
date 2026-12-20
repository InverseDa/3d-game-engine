#pragma once

#include "Asset/RenderAssetTypes.h"
#include "Asset/MaterialParameters.h"
#include "CoreMinimal.h"

#include <cmath>
#include <cstddef>
#include <limits>
#include <type_traits>

namespace LE
{

struct FMeshAsset;
struct FMaterialAsset;

enum class ERenderMeshPassMask : uint8
{
    None = 0,
    BackBuffer = 1 << 0,
    SceneColor = 1 << 1,
    All = BackBuffer | SceneColor,
};

inline constexpr ERenderMeshPassMask operator|(ERenderMeshPassMask Lhs, ERenderMeshPassMask Rhs)
{
    return static_cast<ERenderMeshPassMask>(static_cast<uint8>(Lhs) | static_cast<uint8>(Rhs));
}

inline constexpr bool HasRenderMeshPass(ERenderMeshPassMask Value, ERenderMeshPassMask Flag)
{
    return (static_cast<uint8>(Value) & static_cast<uint8>(Flag)) != 0;
}

// Renderer-neutral identity. WorldRenderer currently maps Scope to the source
// World domain and Value to the packed Entity generation/index pair.
struct FRenderPrimitiveId
{
    uint64 Scope = 0;
    uint64 Value = 0;

    bool IsValid() const noexcept { return Scope != 0 && Value != 0; }

    friend bool operator==(const FRenderPrimitiveId& Left, const FRenderPrimitiveId& Right) noexcept { return Left.Scope == Right.Scope && Left.Value == Right.Value; }

    friend bool operator!=(const FRenderPrimitiveId& Left, const FRenderPrimitiveId& Right) noexcept { return !(Left == Right); }
};

template <> struct DefaultHash<FRenderPrimitiveId>
{
    std::size_t operator()(const FRenderPrimitiveId& Id) const noexcept
    {
        const std::size_t ScopeHash = DefaultHash<uint64>{}(Id.Scope);
        const std::size_t ValueHash = DefaultHash<uint64>{}(Id.Value);
        return ScopeHash ^ (ValueHash + static_cast<std::size_t>(0x9e3779b9U) + (ScopeHash << 6) + (ScopeHash >> 2));
    }
};

static_assert(std::is_trivially_copyable<FRenderPrimitiveId>::value, "render primitive IDs must remain trivially copyable runtime values");

// Axis-aligned bounds. The default sentinel is intentionally invalid so an
// asset provider must publish real local bounds before WorldRenderer accepts it.
struct FRenderBounds
{
    FRenderBounds() noexcept : Min((std::numeric_limits<float>::max)()), Max((std::numeric_limits<float>::lowest)()) {}

    FRenderBounds(const Math::Vector3f& InMin, const Math::Vector3f& InMax) noexcept : Min(InMin), Max(InMax) {}

    bool IsValid() const noexcept
    {
        for (std::size_t Axis = 0; Axis < 3; ++Axis)
        {
            if (!std::isfinite(Min.Values[Axis]) || !std::isfinite(Max.Values[Axis]) || Min.Values[Axis] > Max.Values[Axis])
            {
                return false;
            }
        }
        return true;
    }

    Math::Vector3f Min;
    Math::Vector3f Max;
};

struct FRenderPrimitive
{
    FRenderPrimitive() noexcept = default;
    explicit FRenderPrimitive(IAllocator& Allocator) noexcept : DebugName(Allocator) {}

    FRenderPrimitiveId PrimitiveId;
    LE::String DebugName;
    FRenderBounds WorldBounds;
};

struct FRenderMeshProxy : public FRenderPrimitive
{
    FRenderMeshProxy() noexcept = default;
    explicit FRenderMeshProxy(IAllocator& Allocator) noexcept : FRenderPrimitive(Allocator) {}

    Math::Matrix4f LocalToWorld = Math::Matrix4f::Identity();
    Math::Matrix3f NormalToWorld = Math::Matrix3f::Identity();
    // The published asset session must outlive recording and submitted work.
    const FMeshAsset* Mesh = nullptr;
    const FMaterialAsset* Material = nullptr;
    uint64 SortKey = 0;
    FAssetId MaterialAssetId;
    FMaterialAssetHandle MaterialHandle;
    FMaterialOverrides MaterialOverrides;
};

struct FRenderShadowCaster
{
    const FMeshAsset* Mesh = nullptr;
    Math::Matrix4f LocalToWorld = Math::Matrix4f::Identity();
    FRenderBounds WorldBounds;
};

struct FRenderLightProxy : public FRenderPrimitive
{
    using FRenderPrimitive::FRenderPrimitive;

    Math::Vector3f DirectionToLight;
    Math::Vector3f Radiance;
};

struct FRenderSkyAtmosphereProxy
{
    FRenderPrimitiveId PrimitiveId;
    Math::Vector3f RayleighScattering{0.005802f, 0.013558f, 0.033100f};
    Math::Vector3f MieScattering{0.003996f, 0.003996f, 0.003996f};
    Math::Vector3f GroundAlbedo{0.18f, 0.17f, 0.16f};
    float MieAnisotropy = 0.80f;
    float AtmosphereHeightKm = 60.0f;
    float SunDiscIntensity = 18.0f;
    float SkyLuminanceFactor = 1.0f;
};

enum class ERenderSkyLightSourceMode : uint8
{
    CaptureAtmosphere = 0,
    SpecifiedColor = 1,
};

struct FRenderSkyLightProxy
{
    FRenderPrimitiveId PrimitiveId;
    ERenderSkyLightSourceMode SourceMode = ERenderSkyLightSourceMode::CaptureAtmosphere;
    Math::Vector3f TintColor{1.0f, 1.0f, 1.0f};
    float Intensity = 1.0f;
    float LowerHemisphereLuminance = 0.15f;
};

struct FRenderCameraProxy : public FRenderPrimitive
{
    FRenderCameraProxy() noexcept = default;
    explicit FRenderCameraProxy(IAllocator& Allocator) noexcept : FRenderPrimitive(Allocator) {}

    Math::Matrix4f View = Math::Matrix4f::Identity();
    Math::Matrix4f Projection = Math::Matrix4f::Identity();
    Math::Matrix4f ViewProjection = Math::Matrix4f::Identity();
    Math::Vector3f WorldPosition{};
    uint32 ViewportWidth = 0;
    uint32 ViewportHeight = 0;
};

class RENDERER_API FRenderScene
{
public:
    FRenderScene() noexcept = default;

    explicit FRenderScene(IAllocator& Allocator) noexcept : Meshes(Allocator), ShadowCasters(Allocator), Lights(Allocator), Cameras(Allocator) {}

    void Reset()
    {
        Meshes.Clear();
        ShadowCasters.Clear();
        Lights.Clear();
        Cameras.Clear();
        SkyAtmosphere = {};
        bHasSkyAtmosphere = false;
        SkyLight = {};
        bHasSkyLight = false;
    }

    IAllocator& GetAllocator() const noexcept { return Meshes.GetAllocator(); }

public:
    LE::Array<FRenderMeshProxy> Meshes;
    LE::Array<FRenderShadowCaster> ShadowCasters;
    LE::Array<FRenderLightProxy> Lights;
    LE::Array<FRenderCameraProxy> Cameras;
    FRenderSkyAtmosphereProxy SkyAtmosphere;
    bool bHasSkyAtmosphere = false;
    FRenderSkyLightProxy SkyLight;
    bool bHasSkyLight = false;
};

} // namespace LE
