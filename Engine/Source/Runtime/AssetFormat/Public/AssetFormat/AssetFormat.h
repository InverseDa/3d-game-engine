#pragma once

#include "Asset/RenderAssetTypes.h"
#include "Asset/TextureAssetTypes.h"
#include "Containers/Array.h"
#include "Containers/Span.h"
#include "Math/MathUtility.h"
#include "Math/Vector.h"

namespace LE
{

inline constexpr uint32 AssetFileVersion = 1;
inline constexpr uint32 TexturedAssetFileVersion = 2;
inline constexpr uint32 MeshNormalsAssetFileVersion = 3;
inline constexpr uint32 PBRMaterialAssetFileVersion = 3;
inline constexpr uint32 MeshTangentsAssetFileVersion = 4;
inline constexpr std::size_t MaxAssetFileBytes = 128 * 1024 * 1024;
inline constexpr std::size_t MaxAssetPathBytes = 1024;
inline constexpr std::size_t MaxAssetFileHeaderBytes = 48 + MaxAssetPathBytes;
inline constexpr uint32 MaxAssetMeshVertices = 1'000'000;
inline constexpr uint32 MaxAssetMeshIndices = 3'000'000;
inline constexpr uint32 MaxAssetTextureDimension = 4096;

struct FAssetFileHeaderView
{
    FAssetId Id;
    FAssetTypeId TypeId;
    StringView Path;
    std::size_t PayloadOffset = 0;
    std::size_t PayloadSize = 0;
    uint32 Version = 0;
};

struct FMeshAssetData
{
    explicit FMeshAssetData(IAllocator& Allocator = GetDefaultAllocator()) noexcept
        : Positions(Allocator), Indices(Allocator), UVs(Allocator), Normals(Allocator), Tangents(Allocator)
    {
    }

    Array<Math::Vector3f> Positions;
    Array<uint32> Indices;
    // Empty or one top-left-origin coordinate per vertex.
    Array<Math::Vector2f> UVs;
    // Empty for v1/v2, or one unit-length authored normal per vertex.
    Array<Math::Vector3f> Normals;
    // Empty for v1/v2/v3, or one unit-length tangent (xyz) + handedness sign (w = +/-1) per vertex.
    Array<Math::Vector4f> Tangents;
    Math::Vector3f BoundsMin;
    Math::Vector3f BoundsMax;
};

inline bool IsValidAssetMeshNormal(const Math::Vector3f& Normal) noexcept
{
    const double X = Normal.Values[0];
    const double Y = Normal.Values[1];
    const double Z = Normal.Values[2];
    const double SquaredLength = X * X + Y * Y + Z * Z;
    return Math::IsFinite(SquaredLength) && Math::Abs(SquaredLength - 1.0) <= 1e-4;
}

inline bool IsValidAssetMeshTangent(const Math::Vector4f& Tangent) noexcept
{
    const double X = Tangent.Values[0];
    const double Y = Tangent.Values[1];
    const double Z = Tangent.Values[2];
    const float W = Tangent.Values[3];
    const double SquaredLength = X * X + Y * Y + Z * Z;
    return Math::IsFinite(SquaredLength) && Math::Abs(SquaredLength - 1.0) <= 1e-4 && (W == 1.0f || W == -1.0f);
}

struct FMaterialAssetData
{
    Math::Vector3f BaseColor{1.0f};
    float MetallicFactor = 0.0f;
    float RoughnessFactor = 1.0f;
    float NormalScale = 1.0f;
    float OcclusionStrength = 1.0f;
    Math::Vector3f EmissiveFactor{0.0f};
    FAssetId BaseColorTexture;
    FAssetId MetallicRoughnessTexture;
    FAssetId NormalTexture;
    FAssetId OcclusionTexture;
    FAssetId EmissiveTexture;

    bool HasAnyTexture() const noexcept
    {
        return BaseColorTexture.IsValid() || MetallicRoughnessTexture.IsValid() || NormalTexture.IsValid() ||
               OcclusionTexture.IsValid() || EmissiveTexture.IsValid();
    }
};

struct FCpuTextureAsset
{
    explicit FCpuTextureAsset(IAllocator& Allocator = GetDefaultAllocator()) noexcept : Pixels(Allocator) {}

    uint32 Width = 0;
    uint32 Height = 0;
    Array<uint8> Pixels;
};

struct FMaterialTextureSet
{
    const FCpuTextureAsset* BaseColor = nullptr;
    const FCpuTextureAsset* MetallicRoughness = nullptr;
    const FCpuTextureAsset* Normal = nullptr;
    const FCpuTextureAsset* Occlusion = nullptr;
    const FCpuTextureAsset* Emissive = nullptr;
};

enum class EAssetFormatResult : uint8
{
    Success = 0,
    InvalidHeader,
    UnsupportedVersion,
    InvalidIdentity,
    InvalidPath,
    TypeMismatch,
    LimitExceeded,
    InvalidPayload,
    AllocationFailed,
};

// Header-only callers provide up to MaxAssetFileHeaderBytes from the start of
// the file and its full byte length. Path borrows that prefix on success.
// All codec operations preserve their outputs on failure.
ASSETFORMAT_API EAssetFormatResult ReadAssetFileHeader(Span<const uint8> Prefix, std::size_t FileSize, FAssetFileHeaderView& Out, IAllocator& Allocator = GetDefaultAllocator()) noexcept;

inline EAssetFormatResult ReadAssetFileHeader(const Span<const uint8> Bytes, FAssetFileHeaderView& Out, IAllocator& Allocator = GetDefaultAllocator()) noexcept
{
    return ReadAssetFileHeader(Bytes, Bytes.Size(), Out, Allocator);
}

ASSETFORMAT_API EAssetFormatResult EncodeAssetFile(FAssetId Id, StringView Path, const FMeshAssetData& Mesh, Array<uint8>& Out) noexcept;
ASSETFORMAT_API EAssetFormatResult EncodeAssetFile(FAssetId Id, StringView Path, const FMaterialAssetData& Material, Array<uint8>& Out) noexcept;
ASSETFORMAT_API EAssetFormatResult EncodeAssetFile(FAssetId Id, StringView Path, const FCpuTextureAsset& Texture, Array<uint8>& Out) noexcept;

ASSETFORMAT_API EAssetFormatResult DecodeAssetFile(Span<const uint8> Bytes, FMeshAssetData& Out) noexcept;
ASSETFORMAT_API EAssetFormatResult DecodeAssetFile(Span<const uint8> Bytes, FMaterialAssetData& Out) noexcept;
ASSETFORMAT_API EAssetFormatResult DecodeAssetFile(Span<const uint8> Bytes, FCpuTextureAsset& Out) noexcept;

} // namespace LE
