#pragma once

#include "Asset/RenderAssetTypes.h"
#include "RHI/RHITypes.h"
#include "Renderer/RenderScene.h"

namespace LE
{

class FRHIBuffer;
class FRHIBindGroup;
class FRHITexture;

// Renderer owns the complete GPU-facing definitions of the logical asset
// types declared by Asset. The payloads borrow RHI resources from their
// provider; FAssetRegistry never destroys those resources directly.
struct FMeshAsset
{
    FRHIBuffer* VertexBuffer = nullptr;
    uint32 VertexCount = 0;
    FRHIBuffer* IndexBuffer = nullptr;
    uint32 IndexCount = 0;
    EPixelFormat IndexFormat = EPixelFormat::Unknown;
    FRenderBounds LocalBounds;
    bool bHasUV = false;
    bool bHasNormals = false;
    bool bHasTangents = false;

    bool HasValidGeometry() const noexcept
    {
        return VertexBuffer != nullptr && VertexCount != 0 && IndexBuffer != nullptr && IndexCount != 0 && IsValidIndexFormat(IndexFormat);
    }
};

struct FMaterialPBRFactors
{
    Math::Vector3f BaseColor{1.0f, 1.0f, 1.0f};
    float MetallicFactor = 0.0f;
    float RoughnessFactor = 1.0f;
    float NormalScale = 1.0f;
    float OcclusionStrength = 1.0f;
    Math::Vector3f EmissiveFactor{0.0f, 0.0f, 0.0f};
};

struct FMaterialAsset
{
    ERenderMeshPassMask PassMask = ERenderMeshPassMask::All;
    // BasePass is opaque: RGB may be HDR but must be finite and non-negative;
    // alpha is intentionally ignored and emitted as one.
    Math::Vector4f BaseColor{1.0f};
    FMaterialPBRFactors PBRFactors;
    FMaterialPBRFactors DefaultPBRFactors;
    FRHIBuffer* MaterialUniformBuffer = nullptr;
    FRHITexture* BaseColorTexture = nullptr;
    FRHITexture* MetallicRoughnessTexture = nullptr;
    FRHITexture* NormalTexture = nullptr;
    FRHITexture* OcclusionTexture = nullptr;
    FRHITexture* EmissiveTexture = nullptr;
    FRHIBindGroup* MaterialBindGroup = nullptr;
    bool bRequiresUV = false;
    bool bHasNormalTexture = false;

    bool HasColorTexture() const noexcept { return BaseColorTexture != nullptr; }
    bool HasAnyTexture() const noexcept
    {
        return BaseColorTexture != nullptr || MetallicRoughnessTexture != nullptr || NormalTexture != nullptr ||
               OcclusionTexture != nullptr || EmissiveTexture != nullptr;
    }
    bool HasAllTextures() const noexcept
    {
        return BaseColorTexture != nullptr && MetallicRoughnessTexture != nullptr && NormalTexture != nullptr &&
               OcclusionTexture != nullptr && EmissiveTexture != nullptr;
    }
    bool HasConsistentTextureBinding() const noexcept
    {
        return MaterialBindGroup != nullptr ? HasAllTextures() : !HasAnyTexture();
    }
};

} // namespace LE
