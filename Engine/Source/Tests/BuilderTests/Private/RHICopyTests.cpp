#include "RHIMinimal.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace LE
{
namespace
{
int Expect(bool Condition, const char* Description)
{
    if (Condition)
    {
        return 0;
    }
    std::fprintf(stderr, "FAILED: RHI upload: %s\n", Description);
    return 1;
}

FRHITextureDesc MakeTextureDesc()
{
    FRHITextureDesc Desc;
    Desc.Width = 2;
    Desc.Height = 2;
    Desc.Format = EPixelFormat::R8G8B8A8_SRGB;
    Desc.bIsShaderResource = true;
    Desc.bIsTransferDestination = true;
    return Desc;
}

FRHIBufferDesc MakeBufferDesc()
{
    FRHIBufferDesc Desc;
    Desc.Size = 16;
    Desc.Usage = static_cast<uint32>(EResourceUsage::Upload);
    Desc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::TransferSrc);
    return Desc;
}

int RunCopyDescriptorTests()
{
    const FRHIBufferDesc Buffer = MakeBufferDesc();
    const FRHITextureDesc Texture = MakeTextureDesc();
    int Failures = Expect(IsBufferToTexture2DCopyValid(Buffer, Texture), "whole tightly packed RGBA8 copy");
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Texture, 1), "offset must be texel aligned");
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Texture, 4), "remaining bytes must fit extent");
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Texture, 20), "offset cannot exceed source size");
    FRHIBufferDesc NoTransfer = Buffer;
    NoTransfer.UsageFlag = static_cast<uint32>(EBufferUsageFlags::VertexBuffer);
    Failures += Expect(!IsBufferToTexture2DCopyValid(NoTransfer, Texture), "source requires TransferSrc");
    FRHITextureDesc Bad = Texture;
    Bad.bIsTransferDestination = false;
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Bad), "destination requires TransferDst");
    Bad = Texture;
    Bad.bIsShaderResource = false;
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Bad), "destination requires sampled usage");
    Bad = Texture;
    Bad.Format = EPixelFormat::B8G8R8A8_SRGB;
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Bad), "reject other channel layouts");
    Bad = Texture;
    Bad.MipLevels = 0;
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Bad), "reject zero mip levels");
    Bad = Texture;
    Bad.MipLevels = 3;
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Bad), "reject mip levels exceeding extent");

    FRHITextureDesc MultiMip = Texture;
    MultiMip.Width = 5;
    MultiMip.Height = 3;
    MultiMip.MipLevels = CalculateTextureMipLevelCount(5, 3);
    Failures += Expect(MultiMip.MipLevels == 3, "non-power-of-two 5x3 texture has 3 mip levels");
    Failures += Expect(CalculateMipDimension(5, 0) == 5 && CalculateMipDimension(5, 1) == 2 && CalculateMipDimension(5, 2) == 1, "mip width halves with floor and clamps at 1");
    Failures += Expect(CalculateMipDimension(3, 0) == 3 && CalculateMipDimension(3, 1) == 1 && CalculateMipDimension(3, 2) == 1, "mip height halves with floor and clamps at 1");
    FRHIBufferDesc MultiBuffer = Buffer;
    // 5x3 (60B) + 2x1 (8B) + 1x1 (4B) = 72B
    MultiBuffer.Size = 72;
    Failures += Expect(IsBufferToTexture2DCopyValid(MultiBuffer, MultiMip, 0, 0), "accept mip 0 copy in multi-mip chain");
    Failures += Expect(IsBufferToTexture2DCopyValid(MultiBuffer, MultiMip, 60, 1), "accept mip 1 copy at exact offset");
    Failures += Expect(IsBufferToTexture2DCopyValid(MultiBuffer, MultiMip, 68, 2), "accept mip 2 copy at exact offset");
    Failures += Expect(!IsBufferToTexture2DCopyValid(MultiBuffer, MultiMip, 72, 2), "reject mip 2 when remaining bytes are too small");
    Failures += Expect(!IsBufferToTexture2DCopyValid(MultiBuffer, MultiMip, 0, 3), "reject out-of-range mip level");

    FRHISamplerDesc Sampler;
    Sampler.bEnableAnisotropic = true;
    Sampler.MaxAnisotropy = 16.0f;
    const FRHISamplerDesc Clamped = ResolveSamplerAnisotropy(Sampler, 8.0f);
    Failures += Expect(Clamped.bEnableAnisotropic && Clamped.MaxAnisotropy == 8.0f, "clamp requested anisotropy to device limit");
    const FRHISamplerDesc Unsupported = ResolveSamplerAnisotropy(Sampler, 1.0f);
    Failures += Expect(!Unsupported.bEnableAnisotropic && Unsupported.MaxAnisotropy == 1.0f, "disable anisotropy when device limit is 1.0");
    Sampler.MaxAnisotropy = 0.0f;
    const FRHISamplerDesc MinClamped = ResolveSamplerAnisotropy(Sampler, 8.0f);
    Failures += Expect(MinClamped.bEnableAnisotropic && MinClamped.MaxAnisotropy == 1.0f, "clamp below-1 anisotropy to 1.0");
    Sampler.bEnableAnisotropic = false;
    Sampler.MaxAnisotropy = 8.0f;
    const FRHISamplerDesc Disabled = ResolveSamplerAnisotropy(Sampler, 16.0f);
    Failures += Expect(!Disabled.bEnableAnisotropic && Disabled.MaxAnisotropy == 1.0f, "normalize anisotropy when disabled");

    Bad = Texture;
    Bad.ArrayLayers = 2;
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Bad), "reject array layers");
    Bad = Texture;
    Bad.Depth = 2;
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Bad), "reject a volume");
    Bad = Texture;
    Bad.Width = 0;
    Failures += Expect(!IsBufferToTexture2DCopyValid(Buffer, Bad), "reject an empty extent");
    Bad = Texture;
    Bad.Width = UINT32_MAX;
    Bad.Height = UINT32_MAX;
    FRHIBufferDesc Huge = Buffer;
    Huge.Size = UINT64_MAX;
    return Failures + Expect(!IsBufferToTexture2DCopyValid(Huge, Bad), "texel byte check does not wrap");
}

struct FUploadFixture
{
    ~FUploadFixture()
    {
        // A failed completion query alone cannot authorize destruction.
        if (bPending)
        {
            const auto Idle = Device->GetGraphicsQueue()->WaitIdleChecked();
            if (Idle != ERHIFenceWaitResult::Success && Idle != ERHIFenceWaitResult::DeviceLost)
            {
                std::fprintf(stderr, "RHI upload test could not retire a submitted copy.\n");
                return;
            }
        }
        RHI::DestroyResource(Fence);
        RHI::DestroyResource(Commands);
        RHI::DestroyResource(Allocator);
        RHI::DestroyResource(AttachmentView);
        RHI::DestroyResource(Attachment);
        RHI::DestroyResource(Texture);
        RHI::DestroyResource(Buffer);
        RHI::DestroyResource(ForeignBuffer);
        RHI::DestroyResource(ForeignDevice);
        RHI::DestroyResource(Device);
    }

    FRHIDevice* Device = nullptr;
    FRHIBuffer* Buffer = nullptr;
    FRHITexture* Texture = nullptr;
    FRHICommandAllocator* Allocator = nullptr;
    FRHICommandList* Commands = nullptr;
    FRHIFence* Fence = nullptr;
    FRHITexture* Attachment = nullptr;
    FRHITextureView* AttachmentView = nullptr;
    FRHIDevice* ForeignDevice = nullptr;
    FRHIBuffer* ForeignBuffer = nullptr;
    bool bPending = false;
};

int RunVulkanCopyTests()
{
    FUploadFixture Fix;
    Fix.Device = RHI::CreateDevice();
    if (Fix.Device == nullptr || Fix.Device->GetGraphicsQueue() == nullptr)
    {
        return Expect(false, "create optional Vulkan upload test device");
    }
    Fix.Buffer = Fix.Device->CreateBuffer(MakeBufferDesc());
    Fix.Texture = Fix.Device->CreateTexture(MakeTextureDesc());
    Fix.Allocator = Fix.Device->CreateCommandAllocator();
    Fix.Commands = Fix.Allocator == nullptr ? nullptr : Fix.Device->CreateCommandList(Fix.Allocator);
    Fix.Fence = Fix.Device->CreateFence();
    auto AttachmentDesc = MakeTextureDesc();
    AttachmentDesc.bIsTransferDestination = false;
    AttachmentDesc.bIsRenderTarget = true;
    Fix.Attachment = Fix.Device->CreateTexture(AttachmentDesc);
    FRHITextureViewDesc ViewDesc;
    ViewDesc.Texture = Fix.Attachment;
    Fix.AttachmentView = Fix.Attachment == nullptr ? nullptr : Fix.Device->CreateTextureView(ViewDesc);
    Fix.ForeignDevice = RHI::CreateDevice();
    Fix.ForeignBuffer = Fix.ForeignDevice == nullptr ? nullptr : Fix.ForeignDevice->CreateBuffer(MakeBufferDesc());
    if (Fix.Buffer == nullptr || Fix.Texture == nullptr || Fix.Commands == nullptr || Fix.Fence == nullptr || Fix.AttachmentView == nullptr || Fix.ForeignBuffer == nullptr)
    {
        return Expect(false, "construct required Vulkan upload resources");
    }

    FRHISubmitInfo Submit;
    Submit.CmdList = Fix.Commands;
    Submit.FenceToSignal = Fix.Fence;
    auto* const Queue = Fix.Device->GetGraphicsQueue();
    int Failures = Expect(Fix.Fence->WaitChecked(0) == ERHIFenceWaitResult::Timeout, "new unsignaled fence reports timeout");
    Failures += Expect(Queue->Submit(Submit) == ERHIQueueSubmitResult::InvalidArguments, "reject non-executable command list");
    Failures += Expect(!Fix.Commands->CopyBufferToTexture2D(Fix.Buffer, Fix.Texture), "reject recording outside an active command list");
    if (!Fix.Commands->BeginChecked())
    {
        return Failures + Expect(false, "begin checked recording");
    }
    Failures += Expect(!Fix.Commands->CopyBufferToTexture2D(Fix.Buffer, Fix.Texture), "reject copying before destination transition");
    Failures += Expect(!Fix.Commands->TextureUploadBarrier(Fix.Texture, ERHIResourceState::CopyDestination, ERHIResourceState::ShaderResource), "reject finishing before copying");
    FRHIBarrierBatch Barriers;
    FRHITextureBarrierDesc ColorBarrier;
    ColorBarrier.Texture = Fix.Attachment;
    ColorBarrier.BeforeState = ERHIResourceState::Undefined;
    ColorBarrier.AfterState = ERHIResourceState::RenderTarget;
    Barriers.TextureBarriers.PushBack(ColorBarrier);
    Fix.Commands->ResourceBarriers(Barriers);
    FRHIRenderPassDesc Render;
    Render.ColorAttachmentCount = 1;
    Render.ColorAttachments[0].RenderTarget = Fix.AttachmentView;
    Render.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Clear;
    Render.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
    Fix.Commands->BeginRenderPass(Render);
    Failures += Expect(!Fix.Commands->TextureUploadBarrier(Fix.Texture, ERHIResourceState::Undefined, ERHIResourceState::CopyDestination), "reject starting upload in dynamic rendering");
    Fix.Commands->EndRenderPass();
    if (!Fix.Commands->TextureUploadBarrier(Fix.Texture, ERHIResourceState::Undefined, ERHIResourceState::CopyDestination))
    {
        return Failures + Expect(false, "record first texture transition");
    }
    Failures += Expect(!Fix.Commands->EndChecked(), "reject unfinished upload");
    Failures += Expect(!Fix.Commands->CopyBufferToTexture2D(Fix.ForeignBuffer, Fix.Texture), "reject staging buffer from a different device");
    constexpr uint8 Pixels[] = {255, 0, 0, 255, 0, 128, 0, 255, 0, 0, 64, 255, 255, 255, 0, 255};
    void* const Mapped = Fix.Buffer->Map(0, sizeof(Pixels));
    if (Mapped == nullptr)
    {
        return Failures + Expect(false, "map coherent staging memory");
    }
    std::memcpy(Mapped, Pixels, sizeof(Pixels));
    Failures += Expect(!Fix.Commands->CopyBufferToTexture2D(Fix.Buffer, Fix.Texture), "reject a staging buffer still mapped by caller");
    Fix.Buffer->Unmap();
    if (!Fix.Commands->CopyBufferToTexture2D(Fix.Buffer, Fix.Texture) || !Fix.Commands->TextureUploadBarrier(Fix.Texture, ERHIResourceState::CopyDestination, ERHIResourceState::ShaderResource) || !Fix.Commands->EndChecked() || Queue->Submit(Submit) != ERHIQueueSubmitResult::Success)
    {
        return Failures + Expect(false, "record and submit a valid full-image copy");
    }
    Fix.bPending = true;
    const auto Completion = Fix.Fence->WaitChecked();
    Fix.bPending = Completion != ERHIFenceWaitResult::Success && Completion != ERHIFenceWaitResult::DeviceLost;
    Failures += Expect(Completion == ERHIFenceWaitResult::Success, "copy completed on Vulkan queue");

    // Multi-mip upload contract and sampler anisotropy clamping on Vulkan.
    FRHISamplerDesc SamplerDesc;
    SamplerDesc.bEnableAnisotropic = true;
    SamplerDesc.MaxAnisotropy = 64.0f;
    FRHISampler* const Sampler = Fix.Device->CreateSampler(SamplerDesc);
    if (Sampler != nullptr)
    {
        const float DeviceLimit = Fix.Device->GetMaxSamplerAnisotropy();
        Failures += Expect(Sampler->GetDesc().MaxAnisotropy <= DeviceLimit && Sampler->GetDesc().MaxAnisotropy >= 1.0f, "Vulkan sampler clamps anisotropy to device capability");
        RHI::DestroyResource(Sampler);
    }
    else
    {
        Failures += Expect(false, "create anisotropic Vulkan sampler");
    }

    FRHITextureDesc MipTexDesc = MakeTextureDesc();
    MipTexDesc.Width = 4;
    MipTexDesc.Height = 4;
    MipTexDesc.MipLevels = 3;
    FRHIBufferDesc MipBufDesc = MakeBufferDesc();
    MipBufDesc.Size = 64 + 16 + 4;
    FRHITexture* const MipTex = Fix.Device->CreateTexture(MipTexDesc);
    FRHIBuffer* const MipBuf = Fix.Device->CreateBuffer(MipBufDesc);
    if (MipTex != nullptr && MipBuf != nullptr && Fix.Allocator->Reset() && Fix.Commands->BeginChecked())
    {
        Fix.Fence->Reset();
        if (Fix.Commands->TextureUploadBarrier(MipTex, ERHIResourceState::Undefined, ERHIResourceState::CopyDestination))
        {
            Failures += Expect(!Fix.Commands->CopyBufferToTexture2D(MipBuf, MipTex, 64, 1), "reject out-of-order mip 1 before mip 0");
            Failures += Expect(Fix.Commands->CopyBufferToTexture2D(MipBuf, MipTex, 0, 0), "copy mip 0");
            Failures += Expect(!Fix.Commands->TextureUploadBarrier(MipTex, ERHIResourceState::CopyDestination, ERHIResourceState::ShaderResource), "reject finishing barrier before all mips are copied");
            Failures += Expect(Fix.Commands->CopyBufferToTexture2D(MipBuf, MipTex, 64, 1), "copy mip 1");
            Failures += Expect(Fix.Commands->CopyBufferToTexture2D(MipBuf, MipTex, 80, 2), "copy mip 2");
            Failures += Expect(!Fix.Commands->CopyBufferToTexture2D(MipBuf, MipTex, 80, 3), "reject out-of-bounds mip 3");
            if (Fix.Commands->TextureUploadBarrier(MipTex, ERHIResourceState::CopyDestination, ERHIResourceState::ShaderResource) && Fix.Commands->EndChecked() && Queue->Submit(Submit) == ERHIQueueSubmitResult::Success)
            {
                Fix.bPending = true;
                const auto MipCompletion = Fix.Fence->WaitChecked();
                Fix.bPending = MipCompletion != ERHIFenceWaitResult::Success && MipCompletion != ERHIFenceWaitResult::DeviceLost;
                Failures += Expect(MipCompletion == ERHIFenceWaitResult::Success, "multi-mip copy completed on Vulkan queue");
            }
            else
            {
                Failures += Expect(false, "finish and submit multi-mip copy");
            }
        }
        else
        {
            Failures += Expect(false, "record initial multi-mip upload barrier");
        }
    }
    else
    {
        Failures += Expect(false, "allocate multi-mip Vulkan upload resources");
    }
    RHI::DestroyResource(MipTex);
    RHI::DestroyResource(MipBuf);

    // Cubemap creation, cube view, and per-face/per-mip 2D render target view on Vulkan.
    FRHITextureDesc CubeDesc;
    CubeDesc.Name = "TestHDRCube";
    CubeDesc.Width = 32;
    CubeDesc.Height = 32;
    CubeDesc.MipLevels = 3;
    CubeDesc.ArrayLayers = 6;
    CubeDesc.Format = EPixelFormat::R16G16B16A16_FLOAT;
    CubeDesc.bIsRenderTarget = true;
    CubeDesc.bIsShaderResource = true;
    CubeDesc.bIsCubeMap = true;
    FRHITexture* const CubeTex = Fix.Device->CreateTexture(CubeDesc);
    FRHITextureViewDesc CubeViewDesc;
    CubeViewDesc.Texture = CubeTex;
    CubeViewDesc.MipSlice = 0;
    CubeViewDesc.MipLevels = 3;
    CubeViewDesc.ArraySlice = 0;
    CubeViewDesc.ArrayLayers = 6;
    CubeViewDesc.bIsCubeMap = true;
    FRHITextureView* const CubeView = CubeTex == nullptr ? nullptr : Fix.Device->CreateTextureView(CubeViewDesc);
    FRHITextureViewDesc FaceViewDesc;
    FaceViewDesc.Texture = CubeTex;
    FaceViewDesc.MipSlice = 1;
    FaceViewDesc.MipLevels = 1;
    FaceViewDesc.ArraySlice = 3;
    FaceViewDesc.ArrayLayers = 1;
    FaceViewDesc.bIsCubeMap = false;
    FRHITextureView* const FaceView = CubeTex == nullptr ? nullptr : Fix.Device->CreateTextureView(FaceViewDesc);
    Failures += Expect(CubeTex != nullptr && CubeView != nullptr && FaceView != nullptr, "create HDR cubemap, cube view, and per-face 2D mip view");
    RHI::DestroyResource(FaceView);
    RHI::DestroyResource(CubeView);
    RHI::DestroyResource(CubeTex);

    return Failures;
}
} // namespace

int RunRHICopyTests()
{
    const char* const Vulkan = std::getenv("LIMITLESS_TEST_VULKAN_UPLOAD");
    const int DescriptorFailures = RunCopyDescriptorTests();
    if (Vulkan == nullptr || std::strcmp(Vulkan, "1") != 0)
    {
        return DescriptorFailures;
    }
    LE_INIT()
    return DescriptorFailures + RunVulkanCopyTests();
}
} // namespace LE
