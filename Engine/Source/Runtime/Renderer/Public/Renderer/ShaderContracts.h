#pragma once

#include "CoreMinimal.h"
#include "RHI/RHITypes.h"

#include <cstddef>
#include <type_traits>

namespace LE
{

namespace ShaderBindings
{
inline constexpr uint32 BasePassViewSet = 0;
inline constexpr uint32 ViewUniformsBinding = 0;
inline constexpr uint32 ShadowDepthBinding = 1;
inline constexpr uint32 ShadowSamplerBinding = 2;

inline constexpr uint32 BasePassMaterialSet = 1;
inline constexpr uint32 MaterialUniformsBinding = 0;
inline constexpr uint32 BaseColorTextureBinding = 1;
inline constexpr uint32 MetallicRoughnessTextureBinding = 2;
inline constexpr uint32 NormalTextureBinding = 3;
inline constexpr uint32 OcclusionTextureBinding = 4;
inline constexpr uint32 EmissiveTextureBinding = 5;
inline constexpr uint32 MaterialSamplerBinding = 6;
inline constexpr uint32 MaterialTextureSlotCount = 5;

inline constexpr uint32 PostProcessSet = 0;
inline constexpr uint32 PostProcessSceneColorBinding = 0;
inline constexpr uint32 PostProcessSamplerBinding = 1;

inline constexpr uint32 CanvasSet = 0;
inline constexpr uint32 CanvasTextureBinding = 0;
inline constexpr uint32 CanvasSamplerBinding = 1;
} // namespace ShaderBindings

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
    Math::Vector4f ShadowParams{}; // x: DepthBias, yz: InvShadowResolution, w: ShadowEnabled
};

static_assert(sizeof(FViewUniforms) == 192, "FViewUniforms must match ViewBindings.lsi (192 bytes)");
static_assert(offsetof(FViewUniforms, CameraWorldPosition) == 64);
static_assert(offsetof(FViewUniforms, LightDirectionAndEnabled) == 80);
static_assert(offsetof(FViewUniforms, LightRadiance) == 96);
static_assert(offsetof(FViewUniforms, ShadowWorldToLight) == 112);
static_assert(offsetof(FViewUniforms, ShadowParams) == 176);
static_assert(std::is_trivially_copyable<FViewUniforms>::value);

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
