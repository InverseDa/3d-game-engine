#include "Asset/AssetRegistry.h"
#include "AssetFormat/AssetFormat.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandAllocator.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHISampler.h"
#include "RHI/RHITexture.h"
#include "Renderer/RenderAssetProvider.h"
#include "Renderer/ShaderContracts.h"
#include "World/World.h"
#include "WorldRenderer/WorldRenderer.h"

#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>

namespace LE
{
namespace
{

constexpr std::size_t VertexBytes = 3 * sizeof(FBasePassVertex);
constexpr std::size_t IndexBytes = 3 * sizeof(uint32);

bool ExpectProvider(const bool Condition, const char* Name)
{
    if (!Condition)
    {
        std::fprintf(stderr, "FAILED: RenderAssetProvider: %s\n", Name);
    }
    return Condition;
}

struct FUploadTrace
{
    unsigned Created = 0;
    unsigned Mapped = 0;
    unsigned Unmapped = 0;
    unsigned Destroyed = 0;
    unsigned ImagesDestroyed = 0;
    unsigned ViewsCreated = 0;
    unsigned ViewsDestroyed = 0;
    unsigned BindingsDestroyed = 0;
    unsigned ListsDestroyed = 0;
    unsigned AllocatorsDestroyed = 0;
    unsigned FencesDestroyed = 0;
    uint32 Steps = 0;
    uint32 CopiedMipCount = 0;
    uint32 LastViewMipLevels = 0;
    unsigned FailedRecordStep = 0;
    bool bFailSubmit = false;
    bool bFailWait = false;
    bool bLostOnSubmit = false;
    bool bFailDrain = false;
    bool bCopyMatched = false;
    Array<uint8> Uploaded;
    FRHISamplerDesc LastSamplerDesc;
};

class FUploadTestBuffer final : public FRHIBuffer
{
public:
    FUploadTestBuffer(const FRHIBufferDesc& InDesc, FUploadTrace& InTrace, const bool FailMap) : Desc(InDesc), Trace(InTrace), bFailMap(FailMap)
    {
        Bytes.Resize(static_cast<std::size_t>(InDesc.Size));
    }

    ~FUploadTestBuffer() override { ++Trace.Destroyed; }

    void* Map(const uint64 Offset, const uint64 Size) override
    {
        ++Trace.Mapped;
        return !bFailMap && Offset == 0 && Size == Desc.Size && Size <= Bytes.Size() ? Bytes.Data() : nullptr;
    }

    void Unmap() override { ++Trace.Unmapped; }
    const FRHIBufferDesc& GetDesc() const override { return Desc; }

    Array<uint8> Bytes;

private:
    FRHIBufferDesc Desc;
    FUploadTrace& Trace;
    bool bFailMap;
};

class FUploadTestTexture final : public FRHITexture
{
public:
    FUploadTestTexture(const FRHITextureDesc& InDesc, FUploadTrace& InTrace) : Desc(InDesc), Trace(InTrace) {}
    ~FUploadTestTexture() override { ++Trace.ImagesDestroyed; }
    const FRHITextureDesc& GetDesc() const override { return Desc; }

private:
    FRHITextureDesc Desc;
    FUploadTrace& Trace;
};

class FUploadTestView final : public FRHITextureView
{
public:
    FUploadTestView(const FRHITextureViewDesc& InDesc, FUploadTrace& InTrace) : Desc(InDesc), Trace(InTrace) {}
    ~FUploadTestView() override { ++Trace.ViewsDestroyed; }
    FRHITexture* GetTexture() const override { return Desc.Texture; }
    const FRHITextureViewDesc& GetDesc() const override { return Desc; }

private:
    FRHITextureViewDesc Desc;
    FUploadTrace& Trace;
};

class FUploadTestAllocator final : public FRHICommandAllocator
{
public:
    explicit FUploadTestAllocator(FUploadTrace& InTrace) : Trace(InTrace) {}
    ~FUploadTestAllocator() override { ++Trace.AllocatorsDestroyed; }
    bool Reset() override { return true; }

private:
    FUploadTrace& Trace;
};

class FUploadTestFence final : public FRHIFence
{
public:
    explicit FUploadTestFence(FUploadTrace& InTrace) : Trace(InTrace) {}
    ~FUploadTestFence() override { ++Trace.FencesDestroyed; }
    void Reset() override {}
    void Wait(uint64) override {}
    bool IsSignaled() override { return !Trace.bFailWait; }
    ERHIFenceWaitResult WaitChecked(uint64) override
    {
        if (Trace.Steps == 123456)
        {
            Trace.Steps = 1234567;
        }
        return Trace.bFailWait ? ERHIFenceWaitResult::Timeout : ERHIFenceWaitResult::Success;
    }

private:
    FUploadTrace& Trace;
};

class FUploadTestCommands final : public FRHICommandList
{
public:
    explicit FUploadTestCommands(FUploadTrace& InTrace) : Trace(InTrace) {}
    ~FUploadTestCommands() override { ++Trace.ListsDestroyed; }
    void Begin() override {}
    void End() override {}
    bool BeginChecked() override
    {
        NextMip = 0;
        Trace.CopiedMipCount = 0;
        return Step(1);
    }
    bool EndChecked() override { return Step(5); }
    bool TextureUploadBarrier(FRHITexture* Texture, ERHIResourceState Before, ERHIResourceState After) override
    {
        if (Texture == nullptr)
        {
            return false;
        }
        if (Before == ERHIResourceState::Undefined && After == ERHIResourceState::CopyDestination)
        {
            return Step(2);
        }
        if (Before == ERHIResourceState::CopyDestination && After == ERHIResourceState::ShaderResource)
        {
            return NextMip == Texture->GetDesc().MipLevels && Step(4);
        }
        return false;
    }
    bool CopyBufferToTexture2D(FRHIBuffer* Source, FRHITexture* Destination, uint64 Offset, uint32 MipLevel) override
    {
        if (Source == nullptr || Destination == nullptr || MipLevel != NextMip)
        {
            return false;
        }
        const auto& Desc = Destination->GetDesc();
        const bool bValid = IsBufferToTexture2DCopyValid(Source->GetDesc(), Desc, Offset, MipLevel) &&
                            (Desc.Format == EPixelFormat::R8G8B8A8_SRGB || Desc.Format == EPixelFormat::R8G8B8A8_UNORM);
        if (!bValid)
        {
            return false;
        }
        if (MipLevel == 0)
        {
            const auto& SrcBytes = static_cast<FUploadTestBuffer*>(Source)->Bytes;
            if (Trace.Uploaded.IsEmpty())
            {
                Trace.Uploaded.Resize(SrcBytes.Size());
                if (!SrcBytes.IsEmpty())
                {
                    std::memcpy(Trace.Uploaded.Data(), SrcBytes.Data(), SrcBytes.Size());
                }
            }
            Trace.bCopyMatched = true;
            if (!Step(3))
            {
                return false;
            }
        }
        ++NextMip;
        Trace.CopiedMipCount = NextMip;
        return true;
    }
    void ResourceBarriers(const FRHIBarrierBatch&) override {}
    void BeginRenderPass(const FRHIRenderPassDesc&) override {}
    void EndRenderPass() override {}
    void SetGraphicsPipeline(FRHIPipeline_Graphics*) override {}
    void SetViewport(const FRHIViewport&) override {}
    void SetScissorRect(const FRHIScissorRect&) override {}
    void SetVertexBuffer(uint32, FRHIBuffer*, uint64) override {}
    void SetIndexBuffer(FRHIBuffer*, uint64, EPixelFormat) override {}
    void SetBindGroup(uint32, FRHIBindGroup*) override {}
    void SetPushConstants(EShaderStage, const void*, uint32) override {}
    void Draw(uint32, uint32, uint32) override {}
    void DrawIndexed(uint32, uint32, uint32, int32, uint32) override {}

private:
    bool Step(unsigned Index)
    {
        Trace.Steps = Index == 1 ? 1 : Trace.Steps * 10 + Index;
        return Trace.FailedRecordStep != Index;
    }
    uint32 NextMip = 0;
    FUploadTrace& Trace;
};

class FUploadTestQueue final : public FRHIQueue
{
public:
    explicit FUploadTestQueue(FUploadTrace& InTrace) : Trace(InTrace) {}
    ERHIQueueSubmitResult Submit(const FRHISubmitInfo& SubmitInfo) override
    {
        if (Trace.Steps != 12345 || SubmitInfo.CmdList == nullptr || SubmitInfo.FenceToSignal == nullptr)
        {
            return ERHIQueueSubmitResult::InvalidArguments;
        }
        Trace.Steps = 123456;
        if (Trace.bLostOnSubmit)
        {
            return ERHIQueueSubmitResult::DeviceLost;
        }
        return Trace.bFailSubmit ? ERHIQueueSubmitResult::Error : ERHIQueueSubmitResult::Success;
    }
    void WaitIdle() override {}
    ERHIFenceWaitResult WaitIdleChecked() override
    {
        ++DrainCalls;
        return Trace.bFailDrain ? ERHIFenceWaitResult::Error : ERHIFenceWaitResult::Success;
    }
    EQueueType GetType() const override { return EQueueType::Graphics; }
    unsigned DrainCalls = 0;

private:
    FUploadTrace& Trace;
};

class FUploadTestLayout final : public FRHIBindGroupLayout
{
public:
    explicit FUploadTestLayout(const FRHIBindGroupLayoutDesc& InDesc) : Desc(InDesc) {}
    const FRHIBindGroupLayoutDesc& GetDesc() const override { return Desc; }

private:
    FRHIBindGroupLayoutDesc Desc;
};

class FUploadTestBindGroup final : public FRHIBindGroup
{
public:
    FUploadTestBindGroup(const FRHIBindGroupDesc& InDesc, FUploadTrace& InTrace) : Desc(InDesc), Trace(InTrace) {}
    ~FUploadTestBindGroup() override { ++Trace.BindingsDestroyed; }
    const FRHIBindGroupDesc& GetDesc() const override { return Desc; }

private:
    FRHIBindGroupDesc Desc;
    FUploadTrace& Trace;
};

class FUploadTestSampler final : public FRHISampler
{
public:
    explicit FUploadTestSampler(const FRHISamplerDesc& InDesc) : Desc(InDesc) {}
    const FRHISamplerDesc& GetDesc() const override { return Desc; }

private:
    FRHISamplerDesc Desc;
};

class FUploadTestDevice final : public FRHIDevice
{
public:
    FRHIBuffer* CreateBuffer(const FRHIBufferDesc& Desc) override
    {
        ++Attempts;
        if (Attempts == FailCreate)
        {
            return nullptr;
        }
        ++Trace.Created;
        return new FUploadTestBuffer(Desc, Trace, Attempts == FailMap);
    }

    FRHIQueue* GetGraphicsQueue() const override { return &Queue; }
    float GetMaxSamplerAnisotropy() const noexcept override { return MaxAnisotropyLimit; }
    FRHITexture* CreateTexture(const FRHITextureDesc& Desc) override { return bFailImage ? nullptr : new FUploadTestTexture(Desc, Trace); }
    FRHITextureView* CreateTextureView(const FRHITextureViewDesc& Desc) override
    {
        if (bFailView || Trace.Steps != 1234567 || Trace.bFailWait)
        {
            return nullptr;
        }
        ++Trace.ViewsCreated;
        Trace.LastViewMipLevels = Desc.MipLevels;
        return new FUploadTestView(Desc, Trace);
    }
    FRHIShader* CreateShaderFromFile(EShaderStage, const void*, uint64, const String&) override { return nullptr; }
    FRHIPipeline_Graphics* CreateGraphicsPipeline(const FRHIPipelineDesc_Graphics&) override { return nullptr; }
    FRHICommandAllocator* CreateCommandAllocator(EQueueType) override { return bFailCommands ? nullptr : new FUploadTestAllocator(Trace); }
    FRHICommandList* CreateCommandList(FRHICommandAllocator* Allocator) override { return Allocator == nullptr ? nullptr : new FUploadTestCommands(Trace); }
    FRHISemaphore* CreateBinarySemaphore() override { return nullptr; }
    FRHIFence* CreateFence(bool) override { return new FUploadTestFence(Trace); }
    FRHISwapchain* CreateSwapchain(const FRHISwapchainDesc&) override { return nullptr; }
    FRHIBindGroup* CreateBindGroup(const FRHIBindGroupDesc& Desc) override
    {
        if (bFailBinding || Desc.Items.Size() != 7 ||
            Desc.Items[0].Binding != ShaderBindings::MaterialUniformsBinding || Desc.Items[0].Buffer == nullptr || Desc.Items[0].Range != sizeof(FMaterialUniforms) ||
            Desc.Items[1].Binding != ShaderBindings::BaseColorTextureBinding || Desc.Items[1].TextureView == nullptr ||
            Desc.Items[2].Binding != ShaderBindings::MetallicRoughnessTextureBinding || Desc.Items[2].TextureView == nullptr ||
            Desc.Items[3].Binding != ShaderBindings::NormalTextureBinding || Desc.Items[3].TextureView == nullptr ||
            Desc.Items[4].Binding != ShaderBindings::OcclusionTextureBinding || Desc.Items[4].TextureView == nullptr ||
            Desc.Items[5].Binding != ShaderBindings::EmissiveTextureBinding || Desc.Items[5].TextureView == nullptr ||
            Desc.Items[6].Binding != ShaderBindings::MaterialSamplerBinding || Desc.Items[6].Sampler == nullptr)
        {
            return nullptr;
        }
        return new FUploadTestBindGroup(Desc, Trace);
    }
    FRHIBindGroupLayout* CreateBindGroupLayout(const FRHIBindGroupLayoutDesc& Desc) override { return new FUploadTestLayout(Desc); }
    FRHISampler* CreateSampler(const FRHISamplerDesc& Desc) override
    {
        const FRHISamplerDesc Resolved = ResolveSamplerAnisotropy(Desc, MaxAnisotropyLimit);
        Trace.LastSamplerDesc = Resolved;
        if (Resolved.MinFilter != ESamplerFilter::Linear || Resolved.MagFilter != ESamplerFilter::Linear || Resolved.MipmapMode != ESamplerMipmapMode::Linear || Resolved.AddressU != ESamplerAddressMode::ClampToEdge || Resolved.AddressV != ESamplerAddressMode::ClampToEdge || Resolved.MaxLOD < 1.0f)
        {
            return nullptr;
        }
        return new FUploadTestSampler(Resolved);
    }

    FUploadTrace Trace;
    mutable FUploadTestQueue Queue{Trace};
    float MaxAnisotropyLimit = 16.0f;
    unsigned Attempts = 0;
    unsigned FailCreate = 0;
    unsigned FailMap = 0;
    bool bFailImage = false;
    bool bFailView = false;
    bool bFailCommands = false;
    bool bFailBinding = false;
};

struct FProviderFixture
{
    explicit FProviderFixture(const float InMaxAnisotropy = 16.0f)
    {
        Device.MaxAnisotropyLimit = InMaxAnisotropy;
        Layout = CreateBasePassMaterialLayout(Device);
        bInitialized = Provider.Initialize(&Device, Layout);
    }

    ~FProviderFixture()
    {
        Provider.Shutdown();
        RHI::DestroyResource(Layout);
    }

    FUploadTestDevice Device;
    FRHIBindGroupLayout* Layout = nullptr;
    FRenderAssetProvider Provider;
    bool bInitialized = false;
};

FMeshAssetData MakeMesh()
{
    FMeshAssetData Data;
    Data.Positions = {
        Math::Vector3f(-0.5f, -0.5f, 0.0f),
        Math::Vector3f(0.5f, -0.5f, 0.0f),
        Math::Vector3f(0.0f, 0.5f, 0.0f),
    };
    Data.Indices = {0, 2, 1};
    Data.BoundsMin = Math::Vector3f(-0.5f, -0.5f, 0.0f);
    Data.BoundsMax = Math::Vector3f(0.5f, 0.5f, 0.0f);
    return Data;
}

bool TestMipmapChainAndAnisotropy()
{
    bool Passed = true;

    // 1x1 texture produces exactly 1 mip unchanged.
    {
        constexpr uint8 Pixel[] = {12, 34, 56, 255};
        Array<uint8> Packed;
        Array<uint64> Offsets;
        Passed &= ExpectProvider(BuildTextureMipmapChain(1, 1, {Pixel, sizeof(Pixel)}, ETextureUploadSemantic::SRGBColor, Packed, Offsets) && Offsets.Size() == 1 && Offsets[0] == 0 && Packed.Size() == 4 && std::memcmp(Packed.Data(), Pixel, 4) == 0, "1x1 mipmap chain preserves single texel");
    }

    // 2x2 black + white checkerboard averages in linear space (0.5 linear -> 188 SRGB, not 128).
    {
        constexpr uint8 Checker[] = {
            255, 255, 255, 255, 0, 0, 0, 255,
            0, 0, 0, 255, 255, 255, 255, 255,
        };
        Array<uint8> Packed;
        Array<uint64> Offsets;
        const bool bBuilt = BuildTextureMipmapChain(2, 2, {Checker, sizeof(Checker)}, ETextureUploadSemantic::SRGBColor, Packed, Offsets);
        const bool bLinearAverage = bBuilt && Offsets.Size() == 2 && Offsets[0] == 0 && Offsets[1] == 16 && Packed.Size() == 20 &&
            Packed[16] >= 187 && Packed[16] <= 189 && Packed[17] == Packed[16] && Packed[18] == Packed[16] && Packed[19] == 255;
        Passed &= ExpectProvider(bLinearAverage, "2x2 SRGB mipmap averages in linear space");

        // LinearData semantic averages directly to 128 (0.5 linear UNORM, no SRGB encoding).
        const bool bBuiltLinear = BuildTextureMipmapChain(2, 2, {Checker, sizeof(Checker)}, ETextureUploadSemantic::LinearData, Packed, Offsets);
        Passed &= ExpectProvider(bBuiltLinear && Offsets.Size() == 2 && Packed[16] >= 127 && Packed[16] <= 128 && Packed[17] == Packed[16] && Packed[18] == Packed[16], "2x2 LinearData mipmap averages directly without SRGB curve");
    }

    // 2x2 LinearNormal mipmap re-normalizes averaged tangent-space normals.
    {
        constexpr uint8 Normals[] = {
            255, 128, 128, 255, 128, 128, 255, 255,
            255, 128, 128, 255, 128, 128, 255, 255,
        };
        Array<uint8> Packed;
        Array<uint64> Offsets;
        const bool bBuilt = BuildTextureMipmapChain(2, 2, {Normals, sizeof(Normals)}, ETextureUploadSemantic::LinearNormal, Packed, Offsets);
        // Average of (+1, 0, 0) and (0, 0, +1) normalized -> (0.7071, 0, 0.7071) -> ~(218, 128, 218, 255).
        Passed &= ExpectProvider(bBuilt && Offsets.Size() == 2 && Packed[16] >= 216 && Packed[16] <= 220 && Packed[17] >= 127 && Packed[17] <= 128 && Packed[18] >= 216 && Packed[18] <= 220 && Packed[19] == 255, "2x2 LinearNormal mipmap re-normalizes filtered vectors");
    }

    // 5x3 non-power-of-two produces 3 mips (5x3=60B, 2x1=8B, 1x1=4B -> total 72B).
    {
        Array<uint8> Pixels;
        Pixels.Resize(5 * 3 * 4);
        for (std::size_t Index = 0; Index < Pixels.Size(); Index += 4)
        {
            Pixels[Index + 0] = 255;
            Pixels[Index + 1] = 128;
            Pixels[Index + 2] = 0;
            Pixels[Index + 3] = 255;
        }
        Array<uint8> Packed;
        Array<uint64> Offsets;
        const bool bBuilt = BuildTextureMipmapChain(5, 3, Pixels.AsSpan(), ETextureUploadSemantic::SRGBColor, Packed, Offsets);
        Passed &= ExpectProvider(bBuilt && Offsets.Size() == 3 && Offsets[0] == 0 && Offsets[1] == 60 && Offsets[2] == 68 && Packed.Size() == 72 && Packed[68] == 255 && Packed[69] == 128 && Packed[70] == 0 && Packed[71] == 255, "5x3 non-power-of-two mipmap chain has exact offsets and preserves uniform color");
    }

    // Anisotropy clamping across device limits (16x -> 8x, 4x -> 4x, 1x -> disabled).
    {
        FProviderFixture High(16.0f);
        Passed &= ExpectProvider(High.bInitialized && High.Device.Trace.LastSamplerDesc.bEnableAnisotropic && High.Device.Trace.LastSamplerDesc.MaxAnisotropy == 8.0f, "provider caps material sampler anisotropy at 8x");
        FProviderFixture Mid(4.0f);
        Passed &= ExpectProvider(Mid.bInitialized && Mid.Device.Trace.LastSamplerDesc.bEnableAnisotropic && Mid.Device.Trace.LastSamplerDesc.MaxAnisotropy == 4.0f, "provider clamps material sampler anisotropy to device limit 4x");
        FProviderFixture None(1.0f);
        Passed &= ExpectProvider(None.bInitialized && !None.Device.Trace.LastSamplerDesc.bEnableAnisotropic && None.Device.Trace.LastSamplerDesc.MaxAnisotropy == 1.0f, "provider disables anisotropy when device reports 1x limit");
    }
    return Passed;
}

bool TestNormalVertexUploads()
{
    FProviderFixture Fixture;
    if (!ExpectProvider(Fixture.bInitialized, "material provider accepts Set 1 material layout"))
    {
        return false;
    }
    FMeshAssetData Data = MakeMesh();
    const Math::Vector3f ExpectedNormals[] = {
        Math::Vector3f(0.0f, 0.0f, 1.0f),
        Math::Vector3f(0.0f, 0.6f, -0.8f),
        Math::Vector3f(-1.0f, 0.0f, 0.0f),
    };
    Data.UVs = {Math::Vector2f(0.0f, 1.0f), Math::Vector2f(1.0f, 1.0f), Math::Vector2f(0.5f, 0.0f)};
    FAssetId Id;
    if (!FAssetId::TryParse("aef10000-0000-4000-8000-000000000001", Id))
    {
        return false;
    }

    bool Passed = true;
    for (const bool bAuthoredNormals : {false, true})
    {
        if (bAuthoredNormals)
        {
            Data.Normals = {ExpectedNormals[0], ExpectedNormals[1], ExpectedNormals[2]};
        }
        Array<uint8> Cooked;
        FAssetFileHeaderView Header;
        FMeshAssetData Decoded;
        const bool bDecoded = EncodeAssetFile(Id, "Tests/Provider.mesh", Data, Cooked) == EAssetFormatResult::Success && ReadAssetFileHeader(Cooked.AsSpan(), Header) == EAssetFormatResult::Success && Header.Version == (bAuthoredNormals ? MeshNormalsAssetFileVersion : TexturedAssetFileVersion) && DecodeAssetFile(Cooked.AsSpan(), Decoded) == EAssetFormatResult::Success;
        FMeshAsset* Mesh = bDecoded ? FRenderAssetProvider::CreateMesh(&Fixture.Provider, Decoded) : nullptr;
        if (!ExpectProvider(Mesh != nullptr, "provider constructs baked mesh with and without authored normals"))
        {
            return false;
        }
        const auto* const Vertices = static_cast<const FUploadTestBuffer*>(Mesh->VertexBuffer);
        FBasePassVertex Uploaded[3];
        std::memcpy(Uploaded, Vertices->Bytes.Data(), sizeof(Uploaded));
        bool bMatched = Mesh->bHasUV && Mesh->bHasNormals == bAuthoredNormals && !Mesh->bHasTangents && Vertices->GetDesc().Size == sizeof(Uploaded);
        for (std::size_t Index = 0; Index < 3; ++Index)
        {
            bMatched = bMatched && Uploaded[Index].Position == Data.Positions[Index] && Uploaded[Index].UV == Data.UVs[Index] && Uploaded[Index].Normal == (bAuthoredNormals ? ExpectedNormals[Index] : Math::Vector3f{}) && Uploaded[Index].Tangent == Math::Vector4f(1.0f, 0.0f, 0.0f, 1.0f);
        }
        Passed &= ExpectProvider(bMatched, "GPU vertex bytes carry authored v3 normals or zero legacy normals");
        FRenderAssetProvider::DestroyMesh(&Fixture.Provider, Mesh);
    }

    {
        const Math::Vector4f ExpectedTangents[] = {
            Math::Vector4f(1.0f, 0.0f, 0.0f, 1.0f),
            Math::Vector4f(1.0f, 0.0f, 0.0f, -1.0f),
            Math::Vector4f(0.0f, 1.0f, 0.0f, 1.0f),
        };
        Data.Tangents = {ExpectedTangents[0], ExpectedTangents[1], ExpectedTangents[2]};
        Array<uint8> Cooked;
        FAssetFileHeaderView Header;
        FMeshAssetData Decoded;
        const bool bDecoded = EncodeAssetFile(Id, "Tests/Provider.mesh", Data, Cooked) == EAssetFormatResult::Success && ReadAssetFileHeader(Cooked.AsSpan(), Header) == EAssetFormatResult::Success && Header.Version == MeshTangentsAssetFileVersion && DecodeAssetFile(Cooked.AsSpan(), Decoded) == EAssetFormatResult::Success;
        FMeshAsset* Mesh = bDecoded ? FRenderAssetProvider::CreateMesh(&Fixture.Provider, Decoded) : nullptr;
        bool bMatched = Mesh != nullptr && Mesh->bHasUV && Mesh->bHasNormals && Mesh->bHasTangents;
        if (Mesh != nullptr)
        {
            const auto* const Vertices = static_cast<const FUploadTestBuffer*>(Mesh->VertexBuffer);
            FBasePassVertex Uploaded[3];
            std::memcpy(Uploaded, Vertices->Bytes.Data(), sizeof(Uploaded));
            for (std::size_t Index = 0; Index < 3; ++Index)
            {
                bMatched = bMatched && Uploaded[Index].Tangent == ExpectedTangents[Index];
            }
            FRenderAssetProvider::DestroyMesh(&Fixture.Provider, Mesh);
        }
        Passed &= ExpectProvider(bMatched, "GPU vertex bytes carry authored v4 tangents and handedness");
        const unsigned AttemptsBeforeInvalidTangent = Fixture.Device.Attempts;
        Data.Tangents[1] = Math::Vector4f(1.0f, 0.0f, 0.0f, 0.5f);
        FMeshAsset* InvalidTangentMesh = FRenderAssetProvider::CreateMesh(&Fixture.Provider, Data);
        Passed &= ExpectProvider(InvalidTangentMesh == nullptr && Fixture.Device.Attempts == AttemptsBeforeInvalidTangent, "invalid tangent handedness never allocates GPU buffers");
        FRenderAssetProvider::DestroyMesh(&Fixture.Provider, InvalidTangentMesh);
        Data.Tangents.Clear();
    }

    const unsigned AttemptsBeforeInvalidData = Fixture.Device.Attempts;
    Data.Normals = {ExpectedNormals[0], ExpectedNormals[1]};
    FMeshAsset* Mesh = FRenderAssetProvider::CreateMesh(&Fixture.Provider, Data);
    Passed &= ExpectProvider(Mesh == nullptr && Fixture.Device.Attempts == AttemptsBeforeInvalidData, "malformed vertex normal count never allocates GPU buffers");
    FRenderAssetProvider::DestroyMesh(&Fixture.Provider, Mesh);

    Data.Normals = {ExpectedNormals[0], Math::Vector3f{}, ExpectedNormals[2]};
    Mesh = FRenderAssetProvider::CreateMesh(&Fixture.Provider, Data);
    Passed &= ExpectProvider(Mesh == nullptr && Fixture.Device.Attempts == AttemptsBeforeInvalidData, "zero normal never allocates GPU buffers");
    FRenderAssetProvider::DestroyMesh(&Fixture.Provider, Mesh);

    Data.Normals[1] = Math::Vector3f(0.0f, std::numeric_limits<float>::infinity(), 0.0f);
    Mesh = FRenderAssetProvider::CreateMesh(&Fixture.Provider, Data);
    Passed &= ExpectProvider(Mesh == nullptr && Fixture.Device.Attempts == AttemptsBeforeInvalidData, "non-finite normal never allocates GPU buffers");
    FRenderAssetProvider::DestroyMesh(&Fixture.Provider, Mesh);
    return Passed;
}

bool TestFailedUploads()
{
    FMeshAssetData Data = MakeMesh();
    Data.Normals = {Math::Vector3f(0.0f, 0.0f, 1.0f), Math::Vector3f(0.0f, 0.0f, 1.0f), Math::Vector3f(0.0f, 0.0f, 1.0f)};
    FProviderFixture Fixture;
    if (!Fixture.bInitialized)
    {
        return false;
    }
    auto& Device = Fixture.Device;
    auto& Provider = Fixture.Provider;
    Device.FailCreate = 2;
    FMeshAsset* Mesh = FRenderAssetProvider::CreateMesh(&Provider, Data);
    const bool SecondFailed = Mesh == nullptr && Device.Trace.Created == 1 && Device.Trace.Mapped == 1 && Device.Trace.Unmapped == 1 && Device.Trace.Destroyed == 1;
    FRenderAssetProvider::DestroyMesh(&Provider, Mesh);
    bool Passed = ExpectProvider(SecondFailed, "failed index buffer creation destroys the uploaded vertex buffer");

    Device.FailMap = Device.Attempts + 2;
    Mesh = FRenderAssetProvider::CreateMesh(&Provider, Data);
    const bool IndexMapFailed = Mesh == nullptr && Device.Trace.Created == 3 && Device.Trace.Mapped == 3 && Device.Trace.Unmapped == 2 && Device.Trace.Destroyed == 3;
    FRenderAssetProvider::DestroyMesh(&Provider, Mesh);
    Passed &= ExpectProvider(IndexMapFailed, "failed index mapping destroys both buffers");

    const unsigned AttemptsBeforeInvalidData = Device.Attempts;
    Data.Indices[1] = 3;
    Mesh = FRenderAssetProvider::CreateMesh(&Provider, Data);
    Passed &= ExpectProvider(Mesh == nullptr && Device.Attempts == AttemptsBeforeInvalidData, "invalid mesh data is rejected before RHI allocation");
    FRenderAssetProvider::DestroyMesh(&Provider, Mesh);
    return Passed;
}

bool AddWorldObjects(FWorld& World, FMeshAssetHandle MeshHandle, FMaterialAssetHandle MaterialHandle)
{
    auto* const Meshes = World.GetMeshComponents();
    auto* const Cameras = World.GetCameraComponents();
    if (Meshes == nullptr || Cameras == nullptr)
    {
        return false;
    }
    FEntity Camera;
    FTransform CameraPose;
    CameraPose.Translation = Math::Vector3f(0.0f, 0.0f, 3.0f);
    if (!World.TryCreateEntity(Camera) || World.TryAddTransform(Camera, CameraPose) != EComponentMutationResult::Added || World.TryAddComponent(*Cameras, Camera, FWorldCameraComponent{}) != EComponentMutationResult::Added)
    {
        return false;
    }
    for (const float X : {-0.6f, 0.6f})
    {
        FEntity Entity;
        FTransform Pose;
        Pose.Translation.Values[0] = X;
        FWorldMeshComponent Component;
        Component.Mesh = MeshHandle;
        Component.Material = MaterialHandle;
        if (!World.TryCreateEntity(Entity) || World.TryAddTransform(Entity, Pose) != EComponentMutationResult::Added || World.TryAddComponent(*Meshes, Entity, std::move(Component)) != EComponentMutationResult::Added)
        {
            return false;
        }
    }
    return true;
}

bool TestSharedMaterialAcrossExtents()
{
    FProviderFixture Fixture;
    if (!Fixture.bInitialized)
    {
        return false;
    }
    auto& Device = Fixture.Device;
    auto& Provider = Fixture.Provider;
    FMeshAssetData MeshData = MakeMesh();
    FMaterialAssetData MaterialData;
    MaterialData.BaseColor = Math::Vector3f(0.25f, 2.0f, 0.5f);
    FAssetId MeshId;
    FAssetId MaterialId;
    if (!FAssetId::TryParse("e8100000-0000-4000-8000-000000000001", MeshId) || !FAssetId::TryParse("e8100000-0000-4000-8000-000000000002", MaterialId))
    {
        return false;
    }

    FAssetRegistry Registry;
    FMeshAsset* const Mesh = FRenderAssetProvider::CreateMesh(&Provider, MeshData);
    if (!ExpectProvider(Mesh != nullptr, "decoded mesh creates a GPU payload"))
    {
        return false;
    }
    FMeshAssetHandle MeshHandle;
    TAssetRegistration<FMeshAsset> MeshRegistration;
    MeshRegistration.Id = MeshId;
    MeshRegistration.SoftPath = "Game/Test/Mesh.leasset";
    MeshRegistration.DisplayName = "Mesh";
    MeshRegistration.ProviderName = "Test.RenderAssetProvider";
    MeshRegistration.Object = Mesh;
    MeshRegistration.Ownership = EAssetOwnership::OwnedByProviderThunk;
    MeshRegistration.Destroy = &FRenderAssetProvider::DestroyMesh;
    MeshRegistration.ProviderContext = &Provider;
    if (!ExpectProvider(Registry.Register(MeshRegistration, MeshHandle) == EAssetRegisterResult::Success, "registry accepts the owned render mesh"))
    {
        FRenderAssetProvider::DestroyMesh(&Provider, Mesh);
        return false;
    }
    FMaterialAsset* const Material = FRenderAssetProvider::CreateMaterial(&Provider, MaterialData, FMaterialTextureSet{});
    if (!ExpectProvider(Material != nullptr && Material->MaterialUniformBuffer != nullptr, "decoded material creates its Set 1 uniform buffer and binding"))
    {
        return false;
    }
    FMaterialUniforms MaterialUbo;
    std::memcpy(&MaterialUbo, static_cast<const FUploadTestBuffer*>(Material->MaterialUniformBuffer)->Bytes.Data(), sizeof(MaterialUbo));
    FMaterialAssetHandle MaterialHandle;
    TAssetRegistration<FMaterialAsset> MaterialRegistration;
    MaterialRegistration.Id = MaterialId;
    MaterialRegistration.SoftPath = "Game/Test/Material.leasset";
    MaterialRegistration.DisplayName = "Material";
    MaterialRegistration.ProviderName = "Test.RenderAssetProvider";
    MaterialRegistration.Object = Material;
    MaterialRegistration.Ownership = EAssetOwnership::OwnedByProviderThunk;
    MaterialRegistration.Destroy = &FRenderAssetProvider::DestroyMaterial;
    MaterialRegistration.ProviderContext = &Provider;
    if (!ExpectProvider(Registry.Register(MaterialRegistration, MaterialHandle) == EAssetRegisterResult::Success, "registry accepts the owned render material"))
    {
        FRenderAssetProvider::DestroyMaterial(&Provider, Material);
        return false;
    }

    const auto* const Vertices = static_cast<const FUploadTestBuffer*>(Mesh->VertexBuffer);
    const auto* const Indices = static_cast<const FUploadTestBuffer*>(Mesh->IndexBuffer);
    FBasePassVertex FirstVertex;
    std::memcpy(&FirstVertex, Vertices->Bytes.Data(), sizeof(FirstVertex));
    // Mapped/Unmapped: VB + IB + 3 fallback texture stagings (SRGB white, Linear white, Flat normal) + material UBO = 6.
    bool Passed = ExpectProvider(Mesh->IndexFormat == EPixelFormat::R32_UINT && Mesh->IndexCount == 3 && Mesh->VertexCount == 3 && Vertices->GetDesc().Size == VertexBytes && Indices->GetDesc().Size == IndexBytes && Vertices->GetDesc().UsageFlag == static_cast<uint32>(EBufferUsageFlags::VertexBuffer) && Indices->GetDesc().UsageFlag == static_cast<uint32>(EBufferUsageFlags::IndexBuffer) && FirstVertex.Position == MeshData.Positions[0] && FirstVertex.Color == Math::Vector3f(1.0f) && std::memcmp(Indices->Bytes.Data(), MeshData.Indices.Data(), IndexBytes) == 0 && MaterialUbo.BaseColorFactor == Math::Vector4f(0.25f, 2.0f, 0.5f, 0.0f) && MaterialUbo.PBRFactors == Math::Vector4f(0.0f, 1.0f, 1.0f, 1.0f) && Device.Trace.Mapped == 6 && Device.Trace.Unmapped == 6, "payload uploads white vertices, R32 indices, fallback PBR textures, and material uniforms");

    {
        FWorld World;
        if (!ExpectProvider(AddWorldObjects(World, MeshHandle, MaterialHandle), "two entities share the same render mesh and material"))
        {
            return false;
        }
        FWorldRenderer Bridge;
        uint64 FrameIndex = 0;
        for (const uint32 Width : {1280u, 640u})
        {
            FWorldRenderSnapshotBuildContext Context;
            Context.FrameIndex = FrameIndex++;
            Context.ViewportWidth = Width;
            Context.ViewportHeight = 720;
            FWorldRenderSnapshot Snapshot;
            const auto Status = Bridge.BuildSnapshot(World, Registry, Context, Snapshot);
            bool BothVisible = Status == EWorldRenderSnapshotBuildResult::Success && Snapshot.GetRenderScene().Meshes.Size() == 2;
            if (BothVisible)
            {
                for (const FRenderMeshProxy& Proxy : Snapshot.GetRenderScene().Meshes)
                {
                    BothVisible &= Proxy.MaterialAssetId == MaterialId && Proxy.Mesh == Mesh && Proxy.Material == Material &&
                                   Proxy.Material->BaseColor == Math::Vector4f(0.25f, 2.0f, 0.5f, 1.0f);
                }
            }
            Passed &= ExpectProvider(BothVisible, "both entities reference the same mesh and material after extent changes");
        }
    }

    // Destroyed: 3 fallback stagings + Material UBO (1) + VB (1) + IB (1) = 6.
    Passed &= ExpectProvider(Registry.Unregister(MaterialHandle) == EAssetUnregisterResult::Success && Registry.Unregister(MeshHandle) == EAssetUnregisterResult::Success && Device.Trace.Destroyed == 6, "registry releases provider-owned buffers and material before the borrowed layout");
    return Passed;
}

bool TestFailedTextureUpload()
{
    FProviderFixture Fixture;
    if (!Fixture.bInitialized)
    {
        return false;
    }
    auto& Provider = Fixture.Provider;
    auto& Device = Fixture.Device;
    auto& Trace = Device.Trace;
    FCpuTextureAsset Texture;
    Texture.Width = 1;
    Texture.Height = 1;
    Texture.Pixels = {12, 34, 56, 78};
    FMaterialAssetData Data;
    if (!FAssetId::TryParse("e8100000-0000-4000-8000-000000000003", Data.BaseColorTexture))
    {
        return false;
    }
    auto Rejected = [&](ETextureUploadResult Result) {
        auto* Material = FRenderAssetProvider::CreateMaterial(&Provider, Data, FMaterialTextureSet{&Texture});
        bool bPass = Material == nullptr && Provider.GetLastTextureUploadResult() == Result;
        FRenderAssetProvider::DestroyMaterial(&Provider, Material);
        return bPass;
    };
    bool Passed = true;
    Device.FailCreate = Device.Attempts + 1;
    Passed &= ExpectProvider(Rejected(ETextureUploadResult::StagingCreationFailed), "staging creation failure rejects upload");
    Device.FailMap = Device.Attempts + 1;
    Passed &= ExpectProvider(Rejected(ETextureUploadResult::StagingMappingFailed), "staging map failure rejects upload");
    Device.bFailImage = true;
    Passed &= ExpectProvider(Rejected(ETextureUploadResult::TextureCreationFailed), "image creation failure rejects upload");
    Device.bFailImage = false;
    Device.bFailCommands = true;
    Passed &= ExpectProvider(Rejected(ETextureUploadResult::CommandCreationFailed), "command creation failure rejects upload");
    Device.bFailCommands = false;
    for (unsigned Step = 1; Step <= 5; ++Step)
    {
        Trace.FailedRecordStep = Step;
        Passed &= ExpectProvider(Rejected(ETextureUploadResult::RecordingFailed) && Trace.ViewsCreated == 0, "every checked recording failure prevents submission or publication");
    }
    Trace.FailedRecordStep = 0;
    Trace.bFailSubmit = true;
    Passed &= ExpectProvider(Rejected(ETextureUploadResult::SubmissionFailed) && Trace.ViewsCreated == 0, "submit failure prevents texture publication");
    Trace.bFailSubmit = false;
    Device.bFailView = true;
    Passed &= ExpectProvider(Rejected(ETextureUploadResult::ViewCreationFailed), "view creation failure releases completed upload");
    Device.bFailView = false;

    Trace.bFailWait = true;
    const unsigned DestroyedBuffers = Trace.Destroyed;
    const unsigned DestroyedImages = Trace.ImagesDestroyed;
    const unsigned DestroyedLists = Trace.ListsDestroyed;
    const unsigned DestroyedAllocators = Trace.AllocatorsDestroyed;
    const unsigned DestroyedFences = Trace.FencesDestroyed;
    Passed &= ExpectProvider(Rejected(ETextureUploadResult::CompletionFailed) && Rejected(ETextureUploadResult::CompletionFailed) && Trace.Destroyed == DestroyedBuffers && Trace.ImagesDestroyed == DestroyedImages && Trace.ListsDestroyed == DestroyedLists && Trace.AllocatorsDestroyed == DestroyedAllocators && Trace.FencesDestroyed == DestroyedFences && Trace.ViewsCreated == 0 && Device.Queue.DrainCalls == 0, "unconfirmed completion retains all submitted resources and blocks another upload");
    Trace.bFailWait = false;
    Trace.Uploaded.Clear();
    auto* Material = FRenderAssetProvider::CreateMaterial(&Provider, Data, FMaterialTextureSet{&Texture});
    // Destroyed: retired pending staging (1) + authored staging (1) + 3 fallback stagings (3) = 5.
    Passed &= ExpectProvider(Material != nullptr && Trace.Steps == 1234567 && Trace.bCopyMatched && Trace.Uploaded.Size() == Texture.Pixels.Size() && std::memcmp(Texture.Pixels.Data(), Trace.Uploaded.Data(), Texture.Pixels.Size()) == 0 && Trace.Destroyed == DestroyedBuffers + 5 && Trace.ImagesDestroyed == DestroyedImages + 1 && Provider.GetTextureUploadCount() == 1 && Device.Queue.DrainCalls == 0, "completed retired upload permits a checked retry with exact pixel bytes and no global wait");
    FRenderAssetProvider::DestroyMaterial(&Provider, Material);

    Trace.bFailWait = true;
    const unsigned BeforeTerminalCleanup = Trace.ImagesDestroyed;
    Passed &= ExpectProvider(Rejected(ETextureUploadResult::CompletionFailed) && Trace.ImagesDestroyed == BeforeTerminalCleanup, "retain the pending image for terminal retirement");
    Provider.Shutdown();
    // Shutdown releases pending image (1) + 3 built-in fallback images (3) = 4.
    Passed &= ExpectProvider(Device.Queue.DrainCalls == 1 && Trace.ImagesDestroyed == BeforeTerminalCleanup + 4, "checked terminal queue drain releases the pending image and session fallbacks");
    return Passed;
}

bool TestSharedAuthoredTexture()
{
    FProviderFixture Fixture;
    if (!Fixture.bInitialized)
    {
        return false;
    }
    auto& Provider = Fixture.Provider;
    auto& Device = Fixture.Device;
    auto& Trace = Device.Trace;
    FCpuTextureAsset Texture;
    Texture.Width = 4;
    Texture.Height = 4;
    Texture.Pixels.Resize(4 * 4 * 4);
    for (std::size_t Index = 0; Index < Texture.Pixels.Size(); Index += 4)
    {
        Texture.Pixels[Index + 0] = 200;
        Texture.Pixels[Index + 1] = 100;
        Texture.Pixels[Index + 2] = 50;
        Texture.Pixels[Index + 3] = 255;
    }
    FMaterialAssetData Data;
    FAssetId OrmId;
    FAssetId NormalId;
    if (!FAssetId::TryParse("e8100000-0000-4000-8000-000000000003", Data.BaseColorTexture) ||
        !FAssetId::TryParse("e8100000-0000-4000-8000-000000000004", OrmId) ||
        !FAssetId::TryParse("e8100000-0000-4000-8000-000000000005", NormalId))
    {
        return false;
    }
    Data.MetallicRoughnessTexture = OrmId;
    Data.OcclusionTexture = OrmId;
    Data.NormalTexture = NormalId;
    const FMaterialTextureSet Textures{&Texture, &Texture, &Texture, &Texture, nullptr};
    FMaterialAsset* A = FRenderAssetProvider::CreateMaterial(&Provider, Data, Textures);
    Data.BaseColor = Math::Vector3f(0.5f, 0.8f, 0.9f);
    FMaterialAsset* B = FRenderAssetProvider::CreateMaterial(&Provider, Data, Textures);
    // Authored uploads: BaseColor (SRGB) + ORM shared by MR & AO (LinearData) + Normal (LinearNormal) = 3; plus 1 fallback WhiteSRGB for Emissive => ViewsCreated == 4.
    bool Passed = ExpectProvider(A != nullptr && B != nullptr && A->MaterialBindGroup != B->MaterialBindGroup && A->MaterialUniformBuffer != B->MaterialUniformBuffer &&
        A->BaseColorTexture == B->BaseColorTexture && A->MetallicRoughnessTexture == A->OcclusionTexture &&
        A->BaseColorTexture->GetDesc().Format == EPixelFormat::R8G8B8A8_SRGB &&
        A->MetallicRoughnessTexture->GetDesc().Format == EPixelFormat::R8G8B8A8_UNORM &&
        A->NormalTexture->GetDesc().Format == EPixelFormat::R8G8B8A8_UNORM &&
        A->BaseColorTexture->GetDesc().MipLevels == 3 && A->bRequiresUV && B->bRequiresUV &&
        Provider.GetTextureUploadCount() == 3 && Trace.ViewsCreated == 4,
        "multiple PBR materials share SRGB, LinearData ORM, and LinearNormal multi-mip images");
    Device.bFailBinding = true;
    FMaterialAsset* Failed = FRenderAssetProvider::CreateMaterial(&Provider, Data, Textures);
    Passed &= ExpectProvider(Failed == nullptr && Provider.GetLastTextureUploadResult() == ETextureUploadResult::BindingCreationFailed && Trace.ImagesDestroyed == 0, "binding failure releases only its candidate reference");
    FRenderAssetProvider::DestroyMaterial(&Provider, Failed);
    FRenderAssetProvider::DestroyMaterial(&Provider, A);
    Passed &= ExpectProvider(Trace.BindingsDestroyed == 1 && Trace.ImagesDestroyed == 0, "returning a failed registration's payload leaves shared PBR images used by another material");
    FRenderAssetProvider::DestroyMaterial(&Provider, B);
    Passed &= ExpectProvider(Trace.BindingsDestroyed == 2 && Trace.ViewsDestroyed == 3 && Trace.ImagesDestroyed == 3, "last reference releases all 3 shared authored PBR views and images");
    return Passed;
}

} // namespace

bool RunRenderAssetProviderTests()
{
    bool Passed = TestMipmapChainAndAnisotropy();
    Passed &= TestFailedUploads();
    Passed &= TestNormalVertexUploads();
    Passed &= TestSharedMaterialAcrossExtents();
    Passed &= TestFailedTextureUpload();
    Passed &= TestSharedAuthoredTexture();
    return Passed;
}

} // namespace LE
