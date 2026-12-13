#pragma once

#include "CoreMinimal.h"
#include "RHI/RHITypes.h"

#include <cstddef>
#include <type_traits>

namespace LE
{

struct ShaderBindings final
{
    ShaderBindings() = delete;

    static constexpr uint32 BasePassViewSet = 0;
    static constexpr uint32 ViewUniformsBinding = 0;
    static constexpr uint32 ShadowDepthBinding = 1;
    static constexpr uint32 ShadowSamplerBinding = 2;
    static constexpr uint32 IBLIrradianceBinding = 3;
    static constexpr uint32 IBLPrefilteredBinding = 4;
    static constexpr uint32 IBLBRDFLUTBinding = 5;
    static constexpr uint32 IBLSamplerBinding = 6;

    static constexpr uint32 BasePassMaterialSet = 1;
    static constexpr uint32 MaterialUniformsBinding = 0;
    static constexpr uint32 BaseColorTextureBinding = 1;
    static constexpr uint32 MetallicRoughnessTextureBinding = 2;
    static constexpr uint32 NormalTextureBinding = 3;
    static constexpr uint32 OcclusionTextureBinding = 4;
    static constexpr uint32 EmissiveTextureBinding = 5;
    static constexpr uint32 MaterialSamplerBinding = 6;
    static constexpr uint32 MaterialTextureSlotCount = 5;

    static constexpr uint32 SkySet = 0;
    static constexpr uint32 SkyUniformsBinding = 0;

    static constexpr uint32 IBLConvolveSet = 0;
    static constexpr uint32 IBLSourceEnvBinding = 0;
    static constexpr uint32 IBLSourceSamplerBinding = 1;

    static constexpr uint32 PostProcessSet = 0;
    static constexpr uint32 PostProcessSceneColorBinding = 0;
    static constexpr uint32 PostProcessSamplerBinding = 1;

    static constexpr uint32 CanvasSet = 0;
    static constexpr uint32 CanvasTextureBinding = 0;
    static constexpr uint32 CanvasSamplerBinding = 1;
};

inline constexpr EPixelFormat SceneColorFormat = EPixelFormat::R16G16B16A16_FLOAT;
inline constexpr EPixelFormat SceneDepthFormat = EPixelFormat::D32_FLOAT;
inline constexpr EPixelFormat ViewportColorFormat = EPixelFormat::R8G8B8A8_SRGB;

// Mirrors Engine/Shaders/Contracts/ViewBindings.lsi (Set 0, Binding 0).
struct alignas(16) FViewUniforms
{
    Math::Matrix4f ViewProjection = Math::Matrix4f::Identity();
    Math::Vector4f CameraWorldPosition{0.0f, 0.0f, 0.0f, 1.0f};
    Math::Vector4f LightDirectionAndEnabled{};
    Math::Vector4f LightRadiance{};
    Math::Matrix4f ShadowWorldToLight = Math::Matrix4f::Identity();
    Math::Vector4f ShadowParams{};             // x: DepthBias, yz: InvShadowResolution, w: ShadowEnabled
    Math::Vector4f SkyLightTintAndIntensity{}; // xyz: Tint * Intensity, w: bSkyLightEnabled (1.0 or 0.0)
    Math::Vector4f IBLParams{};                // x: MaxPrefilterMip, yzw: reserved
};

static_assert(sizeof(FViewUniforms) == 224, "FViewUniforms must match ViewBindings.lsi (224 bytes)");
static_assert(offsetof(FViewUniforms, CameraWorldPosition) == 64);
static_assert(offsetof(FViewUniforms, LightDirectionAndEnabled) == 80);
static_assert(offsetof(FViewUniforms, LightRadiance) == 96);
static_assert(offsetof(FViewUniforms, ShadowWorldToLight) == 112);
static_assert(offsetof(FViewUniforms, ShadowParams) == 176);
static_assert(offsetof(FViewUniforms, SkyLightTintAndIntensity) == 192);
static_assert(offsetof(FViewUniforms, IBLParams) == 208);
static_assert(std::is_trivially_copyable<FViewUniforms>::value);

// Mirrors Engine/Shaders/Contracts/SkyBindings.lsi (Set 0, Binding 0).
struct alignas(16) FSkyUniforms
{
    Math::Matrix4f InvViewProj = Math::Matrix4f::Identity();
    Math::Vector4f SunDirectionAndEnabled{};      // xyz: unit direction TO sun, w: bSunEnabled
    Math::Vector4f SunRadianceAndDiscIntensity{}; // xyz: linear sun radiance, w: SunDiscIntensity
    Math::Vector4f RayleighScatteringAndHeight{}; // xyz: Rayleigh coeffs, w: AtmosphereHeightKm
    Math::Vector4f MieScatteringAndAnisotropy{};  // xyz: Mie coeffs, w: MieAnisotropy (g)
    Math::Vector4f GroundAlbedoAndLuminance{};    // xyz: GroundAlbedo, w: SkyLuminanceFactor
    Math::Vector4f SkyLightColorAndLowerHemi{};   // xyz: SkyLight tint color, w: LowerHemisphereLuminance
};

static_assert(sizeof(FSkyUniforms) == 160, "FSkyUniforms must match SkyBindings.lsi (160 bytes)");
static_assert(offsetof(FSkyUniforms, SunDirectionAndEnabled) == 64);
static_assert(offsetof(FSkyUniforms, SunRadianceAndDiscIntensity) == 80);
static_assert(offsetof(FSkyUniforms, RayleighScatteringAndHeight) == 96);
static_assert(offsetof(FSkyUniforms, MieScatteringAndAnisotropy) == 112);
static_assert(offsetof(FSkyUniforms, GroundAlbedoAndLuminance) == 128);
static_assert(offsetof(FSkyUniforms, SkyLightColorAndLowerHemi) == 144);
static_assert(std::is_trivially_copyable<FSkyUniforms>::value);

// Mirrors Engine/Shaders/Passes/SkyEnvBakePS.lsf (Push Constant, 16 bytes).
struct FSkyEnvBakeConstants
{
    uint32 FaceIndex = 0;
    uint32 SourceMode = 0; // 0: CaptureAtmosphere, 1: SpecifiedColor
    float LowerHemisphereLuminance = 0.15f;
    float Reserved = 0.0f;
};

static_assert(sizeof(FSkyEnvBakeConstants) == 16, "FSkyEnvBakeConstants must match SkyEnvBakePS.lsf (16 bytes)");
static_assert(std::is_trivially_copyable<FSkyEnvBakeConstants>::value);

// Mirrors Engine/Shaders/Passes/IBLConvolvePS.lsf (Push Constant, 16 bytes).
struct FIBLConvolveConstants
{
    uint32 FaceIndex = 0;
    uint32 Mode = 0; // 0: Diffuse Irradiance, 1: GGX Prefiltered Specular
    float Roughness = 0.0f;
    uint32 SampleCount = 64;
};

static_assert(sizeof(FIBLConvolveConstants) == 16, "FIBLConvolveConstants must match IBLConvolvePS.lsf (16 bytes)");
static_assert(std::is_trivially_copyable<FIBLConvolveConstants>::value);

// Mirrors Engine/Shaders/Contracts/MaterialBindings.lsi (Set 1, Binding 0).
struct alignas(16) FMaterialUniforms
{
    Math::Vector4f BaseColorFactor{1.0f, 1.0f, 1.0f, 0.0f}; // xyz: BaseColor, w: bHasNormalTexture (1.0 or 0.0)
    Math::Vector4f PBRFactors{0.0f, 1.0f, 1.0f, 1.0f};      // x: Metallic, y: Roughness, z: NormalScale, w: OcclusionStrength
    Math::Vector4f EmissiveFactor{0.0f, 0.0f, 0.0f, 0.0f};  // xyz: EmissiveFactor, w: reserved
};

static_assert(sizeof(FMaterialUniforms) == 48, "FMaterialUniforms must match MaterialBindings.lsi (48 bytes)");
static_assert(offsetof(FMaterialUniforms, PBRFactors) == 16);
static_assert(offsetof(FMaterialUniforms, EmissiveFactor) == 32);
static_assert(std::is_trivially_copyable<FMaterialUniforms>::value);

// Mirrors Engine/Shaders/Contracts/ObjectConstants.lsi (Push Constant, 112 bytes <= 128B).
struct alignas(16) FObjectConstants
{
    Math::Matrix4f LocalToWorld = Math::Matrix4f::Identity();
    // NormalToWorldRows[0].w = bHasNormals (1.0 or 0.0)
    // NormalToWorldRows[1].w = bHasTangents (1.0 or 0.0)
    Math::Vector4f NormalToWorldRows[3]{};
};

static_assert(sizeof(FObjectConstants) == 112, "FObjectConstants must match ObjectConstants.lsi (112 bytes)");
static_assert(offsetof(FObjectConstants, NormalToWorldRows) == 64);
static_assert(std::is_trivially_copyable<FObjectConstants>::value);

// Mirrors Engine/Shaders/Contracts/CanvasBindings.lsi (Push Constant, 20 bytes).
struct FCanvasConstants
{
    Math::Vector2f Scale{0.0f, 0.0f};
    Math::Vector2f Translate{0.0f, 0.0f};
    uint32 Flags = 0; // bit 0: decode vertex RGB from SRGB to linear
};

static_assert(sizeof(FCanvasConstants) == 20, "FCanvasConstants must match CanvasBindings.lsi (20 bytes)");
static_assert(offsetof(FCanvasConstants, Translate) == 8);
static_assert(offsetof(FCanvasConstants, Flags) == 16);
static_assert(std::is_trivially_copyable<FCanvasConstants>::value);

// Mirrors Engine/Shaders/Contracts/OverlayBindings.lsi (Push Constant, 64 bytes).
struct alignas(16) FOverlayConstants
{
    Math::Matrix4f ViewProjection = Math::Matrix4f::Identity();
};

static_assert(sizeof(FOverlayConstants) == 64, "FOverlayConstants must match OverlayBindings.lsi (64 bytes)");
static_assert(std::is_trivially_copyable<FOverlayConstants>::value);

} // namespace LE
