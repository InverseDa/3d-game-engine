#pragma once

#include "Renderer/RenderAssets.h"

namespace LE
{

class FRHIDevice;
class FRHIBindGroupLayout;
struct FMeshAssetData;
struct FMaterialAssetData;
struct FMaterialTextureSet;
struct FCpuTextureAsset;

struct FBasePassVertex
{
    Math::Vector3f Position;
    Math::Vector3f Color;
    Math::Vector2f UV;
    Math::Vector3f Normal;
    Math::Vector4f Tangent;
};

static_assert(sizeof(FBasePassVertex) == 60, "FBasePassVertex must be tightly packed (60 bytes)");
static_assert(std::is_standard_layout<FBasePassVertex>::value && std::is_trivially_copyable<FBasePassVertex>::value);

enum class ETextureUploadSemantic : uint8
{
    SRGBColor = 0,
    LinearData = 1,
    LinearNormal = 2,
};

enum class ETextureUploadResult : uint8
{
    Success,
    InvalidInput,
    StagingCreationFailed,
    StagingMappingFailed,
    TextureCreationFailed,
    CommandCreationFailed,
    RecordingFailed,
    SubmissionFailed,
    CompletionFailed,
    DeviceLost,
    ViewCreationFailed,
    CacheAllocationFailed,
    BindingCreationFailed,
};

RENDERER_API const char* DescribeTextureUploadResult(ETextureUploadResult Result) noexcept;
RENDERER_API FRHIBindGroupLayout* CreateBasePassMaterialLayout(FRHIDevice& Device) noexcept;
RENDERER_API bool BuildTextureMipmapChain(uint32 Width, uint32 Height, Span<const uint8> Level0Pixels, ETextureUploadSemantic Semantic, Array<uint8>& OutPackedMips, Array<uint64>& OutMipOffsets) noexcept;

// Owns a scene's GPU texture cache and sampler. The device and layout
// outlive the provider. Drain submitted frames then release registry objects
// before shutting down the provider.
class RENDERER_API FRenderAssetProvider final : public FNonCopyable
{
public:
    FRenderAssetProvider() noexcept = default;
    ~FRenderAssetProvider() noexcept;

    bool Initialize(FRHIDevice* Device, FRHIBindGroupLayout* Layout) noexcept;
    void Shutdown() noexcept;
    ETextureUploadResult GetLastTextureUploadResult() const noexcept { return LastResult; }
    // Counts completed uploads for authored asset IDs during this session.
    std::size_t GetTextureUploadCount() const noexcept { return TextureUploads; }

    static FMeshAsset* CreateMesh(void* Context, const FMeshAssetData& Data) noexcept;
    static void DestroyMesh(void* Context, void* Object) noexcept;
    static FMaterialAsset* CreateMaterial(void* Context, const FMaterialAssetData& Data, const FMaterialTextureSet& Textures) noexcept;
    static void DestroyMaterial(void* Context, void* Object) noexcept;

    // Updates a live material's 48-byte PBR uniform buffer at a safe frame boundary
    // without re-uploading any textures or rebuilding its Set 1 bind group.
    static bool UpdateMaterialPBRFactors(FMaterialAsset& Material, const FMaterialPBRFactors& Factors) noexcept;

private:
    struct FSession;
    FSession* Session = nullptr;
    ETextureUploadResult LastResult = ETextureUploadResult::Success;
    std::size_t TextureUploads = 0;
};

} // namespace LE
