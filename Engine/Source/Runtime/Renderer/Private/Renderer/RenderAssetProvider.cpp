#include "Renderer/RenderAssetProvider.h"

#include "AssetFormat/AssetFormat.h"
#include "Containers/StaticArray.h"
#include "Memory/UniquePtr.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandAllocator.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHISampler.h"
#include "RHI/RHITexture.h"
#include "Renderer/RenderResourceOwnership.h"
#include "Renderer/ShaderContracts.h"

#include <cstring>
#include <new>
#include <utility>

namespace LE
{
namespace
{

constexpr float DefaultMaxMaterialAnisotropy = 8.0f;
constexpr std::size_t TextureSemanticCount = 3;

EPixelFormat FormatForSemantic(const ETextureUploadSemantic Semantic) noexcept
{
    return Semantic == ETextureUploadSemantic::SRGBColor ? EPixelFormat::R8G8B8A8_SRGB : EPixelFormat::R8G8B8A8_UNORM;
}

const StaticArray<float, 256>& GetSRGBToLinearTable() noexcept
{
    static const StaticArray<float, 256> Table = []() {
        StaticArray<float, 256> Result{};
        for (uint32 Index = 0; Index < 256; ++Index)
        {
            const float Normalized = static_cast<float>(Index) / 255.0f;
            Result[Index] = Normalized <= 0.04045f ? (Normalized / 12.92f) : Math::Pow((Normalized + 0.055f) / 1.055f, 2.4f);
        }
        return Result;
    }();
    return Table;
}

uint8 EncodeLinearToSRGBByte(float Linear) noexcept
{
    const float Clamped = Math::Clamp(Linear, 0.0f, 1.0f);
    const float SRGB = Clamped <= 0.0031308f ? (Clamped * 12.92f) : (1.055f * Math::Pow(Clamped, 1.0f / 2.4f) - 0.055f);
    return static_cast<uint8>(Math::Clamp(Math::Round(SRGB * 255.0f), 0.0f, 255.0f));
}

uint8 EncodeLinearToUNORMByte(float Linear) noexcept
{
    return static_cast<uint8>(Math::Clamp(Math::Round(Math::Clamp(Linear, 0.0f, 1.0f) * 255.0f), 0.0f, 255.0f));
}

UniquePtr<FRHIBuffer> CreateUploadBuffer(FRHIDevice& Device, const char* Name, const uint64 Size, const EBufferUsageFlags Usage) noexcept
{
    FRHIBufferDesc Desc;
    if (!Desc.Name.TryAssign(Name))
    {
        return {};
    }
    Desc.Size = Size;
    Desc.Usage = static_cast<uint32>(EResourceUsage::Upload);
    Desc.UsageFlag = static_cast<uint32>(Usage);
    return OwnRHI(Device.CreateBuffer(Desc));
}

bool ValidateMesh(const FMeshAssetData& Data, const FRenderBounds& Bounds) noexcept
{
    if (Data.Positions.IsEmpty() || Data.Positions.Size() > MaxAssetMeshVertices || Data.Indices.IsEmpty() ||
        Data.Indices.Size() > MaxAssetMeshIndices || Data.Indices.Size() % 3 != 0 || !Bounds.IsValid() ||
        (!Data.UVs.IsEmpty() && Data.UVs.Size() != Data.Positions.Size()) ||
        (!Data.Normals.IsEmpty() && Data.Normals.Size() != Data.Positions.Size()) ||
        (!Data.Tangents.IsEmpty() && (Data.Normals.IsEmpty() || Data.Tangents.Size() != Data.Positions.Size())))
    {
        return false;
    }
    for (const Math::Vector2f& UV : Data.UVs)
    {
        if (!Math::IsFinite(UV.Values[0]) || !Math::IsFinite(UV.Values[1]))
        {
            return false;
        }
    }
    for (const Math::Vector3f& Normal : Data.Normals)
    {
        if (!IsValidAssetMeshNormal(Normal))
        {
            return false;
        }
    }
    for (const Math::Vector4f& Tangent : Data.Tangents)
    {
        if (!IsValidAssetMeshTangent(Tangent))
        {
            return false;
        }
    }
    for (const Math::Vector3f& Position : Data.Positions)
    {
        for (std::size_t Axis = 0; Axis < Math::Vector3f::Dimension; ++Axis)
        {
            const float Value = Position.Values[Axis];
            if (!Math::IsFinite(Value) || Value < Bounds.Min.Values[Axis] || Value > Bounds.Max.Values[Axis])
            {
                return false;
            }
        }
    }
    for (const uint32 Index : Data.Indices)
    {
        if (Index >= Data.Positions.Size())
        {
            return false;
        }
    }
    return true;
}

struct FOwnedRenderMesh final : FMeshAsset
{
    UniquePtr<FRHIBuffer> OwnedVertices;
    UniquePtr<FRHIBuffer> OwnedIndices;
};

struct FTextureResources
{
    UniquePtr<FRHITexture> Image;
    UniquePtr<FRHITextureView> View;
    std::size_t References = 0;
};

// Member destruction frees the list before its allocator and the image
// after the list. Commands recorded but never submitted need no wait.
struct FTextureSubmission
{
    UniquePtr<FRHITexture> Image;
    UniquePtr<FRHIBuffer> Staging;
    UniquePtr<FRHICommandAllocator> Allocator;
    UniquePtr<FRHICommandList> List;
    UniquePtr<FRHIFence> Fence;
};

struct FAcquiredTextureRef
{
    FAssetId Id;
    ETextureUploadSemantic Semantic = ETextureUploadSemantic::SRGBColor;
};

struct FOwnedRenderMaterial final : FMaterialAsset
{
    FAcquiredTextureRef AcquiredTextures[ShaderBindings::MaterialTextureSlotCount]{};
    std::size_t AcquiredTextureCount = 0;
    UniquePtr<FRHIBuffer> OwnedUniformBuffer;
    UniquePtr<FRHIBindGroup> Binding;
};

bool HasMaterialLayout(const FRHIBindGroupLayout& Layout) noexcept
{
    const auto& Desc = Layout.GetDesc();
    if (Desc.SetIndex != ShaderBindings::BasePassMaterialSet || Desc.Bindings.Size() != 7)
    {
        return false;
    }
    const auto& Uniforms = Desc.Bindings[0];
    const auto& BaseColor = Desc.Bindings[1];
    const auto& MetallicRoughness = Desc.Bindings[2];
    const auto& Normal = Desc.Bindings[3];
    const auto& Occlusion = Desc.Bindings[4];
    const auto& Emissive = Desc.Bindings[5];
    const auto& Sampler = Desc.Bindings[6];
    return Uniforms.Binding == ShaderBindings::MaterialUniformsBinding && Uniforms.Type == ERHIBindGroupItemType::UniformBuffer && Uniforms.Count == 1 && Uniforms.StageFlags == EShaderStage::Pixel &&
        BaseColor.Binding == ShaderBindings::BaseColorTextureBinding && BaseColor.Type == ERHIBindGroupItemType::SampledImage && BaseColor.Count == 1 && BaseColor.StageFlags == EShaderStage::Pixel &&
        MetallicRoughness.Binding == ShaderBindings::MetallicRoughnessTextureBinding && MetallicRoughness.Type == ERHIBindGroupItemType::SampledImage && MetallicRoughness.Count == 1 && MetallicRoughness.StageFlags == EShaderStage::Pixel &&
        Normal.Binding == ShaderBindings::NormalTextureBinding && Normal.Type == ERHIBindGroupItemType::SampledImage && Normal.Count == 1 && Normal.StageFlags == EShaderStage::Pixel &&
        Occlusion.Binding == ShaderBindings::OcclusionTextureBinding && Occlusion.Type == ERHIBindGroupItemType::SampledImage && Occlusion.Count == 1 && Occlusion.StageFlags == EShaderStage::Pixel &&
        Emissive.Binding == ShaderBindings::EmissiveTextureBinding && Emissive.Type == ERHIBindGroupItemType::SampledImage && Emissive.Count == 1 && Emissive.StageFlags == EShaderStage::Pixel &&
        Sampler.Binding == ShaderBindings::MaterialSamplerBinding && Sampler.Type == ERHIBindGroupItemType::Sampler && Sampler.Count == 1 && Sampler.StageFlags == EShaderStage::Pixel;
}

bool ValidateMaterialData(const FMaterialAssetData& Data, const FMaterialTextureSet& Textures) noexcept
{
    for (const float Component : Data.BaseColor.Values)
    {
        if (!Math::IsFinite(Component) || Component < 0.0f)
        {
            return false;
        }
    }
    for (const float Component : Data.EmissiveFactor.Values)
    {
        if (!Math::IsFinite(Component) || Component < 0.0f)
        {
            return false;
        }
    }
    if (!Math::IsFinite(Data.MetallicFactor) || Data.MetallicFactor < 0.0f || Data.MetallicFactor > 1.0f ||
        !Math::IsFinite(Data.RoughnessFactor) || Data.RoughnessFactor < 0.0f || Data.RoughnessFactor > 1.0f ||
        !Math::IsFinite(Data.NormalScale) || Data.NormalScale < 0.0f ||
        !Math::IsFinite(Data.OcclusionStrength) || Data.OcclusionStrength < 0.0f || Data.OcclusionStrength > 1.0f)
    {
        return false;
    }
    return Data.BaseColorTexture.IsValid() == (Textures.BaseColor != nullptr) &&
           Data.MetallicRoughnessTexture.IsValid() == (Textures.MetallicRoughness != nullptr) &&
           Data.NormalTexture.IsValid() == (Textures.Normal != nullptr) &&
           Data.OcclusionTexture.IsValid() == (Textures.Occlusion != nullptr) &&
           Data.EmissiveTexture.IsValid() == (Textures.Emissive != nullptr);
}

} // namespace

bool BuildTextureMipmapChain(const uint32 Width, const uint32 Height, const Span<const uint8> Level0Pixels, const ETextureUploadSemantic Semantic, Array<uint8>& OutPackedMips, Array<uint64>& OutMipOffsets) noexcept
{
    OutPackedMips.Clear();
    OutMipOffsets.Clear();
    if (Width == 0 || Height == 0 || Width > MaxAssetTextureDimension || Height > MaxAssetTextureDimension || Level0Pixels.Size() != static_cast<std::size_t>(Width) * Height * 4)
    {
        return false;
    }

    const uint32 MipLevels = CalculateTextureMipLevelCount(Width, Height);
    if (MipLevels == 0 || !OutMipOffsets.TryReserve(MipLevels))
    {
        return false;
    }
    uint64 TotalBytes = 0;
    for (uint32 Level = 0; Level < MipLevels; ++Level)
    {
        if (!OutMipOffsets.TryPushBack(TotalBytes))
        {
            OutMipOffsets.Clear();
            return false;
        }
        const uint64 MipWidth = CalculateMipDimension(Width, Level);
        const uint64 MipHeight = CalculateMipDimension(Height, Level);
        TotalBytes += MipWidth * MipHeight * 4u;
    }
    if (!OutPackedMips.TryResize(static_cast<std::size_t>(TotalBytes)))
    {
        OutMipOffsets.Clear();
        return false;
    }

    std::memcpy(OutPackedMips.Data(), Level0Pixels.Data(), Level0Pixels.Size());
    const auto& SRGBToLinear = GetSRGBToLinearTable();
    for (uint32 Level = 1; Level < MipLevels; ++Level)
    {
        const uint32 PrevWidth = CalculateMipDimension(Width, Level - 1);
        const uint32 PrevHeight = CalculateMipDimension(Height, Level - 1);
        const uint32 DstWidth = CalculateMipDimension(Width, Level);
        const uint32 DstHeight = CalculateMipDimension(Height, Level);
        const uint8* const Src = OutPackedMips.Data() + static_cast<std::size_t>(OutMipOffsets[Level - 1]);
        uint8* const Dst = OutPackedMips.Data() + static_cast<std::size_t>(OutMipOffsets[Level]);
        const bool bOddWidth = (PrevWidth & 1u) != 0 && PrevWidth > 1u;
        const bool bOddHeight = (PrevHeight & 1u) != 0 && PrevHeight > 1u;

        for (uint32 DstY = 0; DstY < DstHeight; ++DstY)
        {
            const uint32 SrcY0 = DstY * 2u;
            const uint32 SrcY1 = (DstY + 1u == DstHeight && bOddHeight) ? Math::Min(PrevHeight, SrcY0 + 3u) : Math::Min(PrevHeight, SrcY0 + 2u);
            for (uint32 DstX = 0; DstX < DstWidth; ++DstX)
            {
                const uint32 SrcX0 = DstX * 2u;
                const uint32 SrcX1 = (DstX + 1u == DstWidth && bOddWidth) ? Math::Min(PrevWidth, SrcX0 + 3u) : Math::Min(PrevWidth, SrcX0 + 2u);
                float SumR = 0.0f;
                float SumG = 0.0f;
                float SumB = 0.0f;
                float SumA = 0.0f;
                uint32 Count = 0;
                for (uint32 SrcY = SrcY0; SrcY < SrcY1; ++SrcY)
                {
                    for (uint32 SrcX = SrcX0; SrcX < SrcX1; ++SrcX)
                    {
                        const std::size_t SrcOffset = (static_cast<std::size_t>(SrcY) * PrevWidth + SrcX) * 4u;
                        if (Semantic == ETextureUploadSemantic::SRGBColor)
                        {
                            SumR += SRGBToLinear[Src[SrcOffset + 0]];
                            SumG += SRGBToLinear[Src[SrcOffset + 1]];
                            SumB += SRGBToLinear[Src[SrcOffset + 2]];
                        }
                        else if (Semantic == ETextureUploadSemantic::LinearNormal)
                        {
                            SumR += (static_cast<float>(Src[SrcOffset + 0]) / 255.0f) * 2.0f - 1.0f;
                            SumG += (static_cast<float>(Src[SrcOffset + 1]) / 255.0f) * 2.0f - 1.0f;
                            SumB += (static_cast<float>(Src[SrcOffset + 2]) / 255.0f) * 2.0f - 1.0f;
                        }
                        else
                        {
                            SumR += static_cast<float>(Src[SrcOffset + 0]) / 255.0f;
                            SumG += static_cast<float>(Src[SrcOffset + 1]) / 255.0f;
                            SumB += static_cast<float>(Src[SrcOffset + 2]) / 255.0f;
                        }
                        SumA += static_cast<float>(Src[SrcOffset + 3]) / 255.0f;
                        ++Count;
                    }
                }
                const float InvCount = 1.0f / static_cast<float>(Count);
                const std::size_t DstOffset = (static_cast<std::size_t>(DstY) * DstWidth + DstX) * 4u;
                if (Semantic == ETextureUploadSemantic::SRGBColor)
                {
                    Dst[DstOffset + 0] = EncodeLinearToSRGBByte(SumR * InvCount);
                    Dst[DstOffset + 1] = EncodeLinearToSRGBByte(SumG * InvCount);
                    Dst[DstOffset + 2] = EncodeLinearToSRGBByte(SumB * InvCount);
                    Dst[DstOffset + 3] = EncodeLinearToUNORMByte(SumA * InvCount);
                }
                else if (Semantic == ETextureUploadSemantic::LinearNormal)
                {
                    float NX = SumR * InvCount;
                    float NY = SumG * InvCount;
                    float NZ = SumB * InvCount;
                    const float Len = Math::Sqrt(NX * NX + NY * NY + NZ * NZ);
                    if (Math::IsFinite(Len) && Len > 1e-6f)
                    {
                        NX /= Len;
                        NY /= Len;
                        NZ /= Len;
                    }
                    else
                    {
                        NX = 0.0f;
                        NY = 0.0f;
                        NZ = 1.0f;
                    }
                    Dst[DstOffset + 0] = EncodeLinearToUNORMByte(NX * 0.5f + 0.5f);
                    Dst[DstOffset + 1] = EncodeLinearToUNORMByte(NY * 0.5f + 0.5f);
                    Dst[DstOffset + 2] = EncodeLinearToUNORMByte(NZ * 0.5f + 0.5f);
                    Dst[DstOffset + 3] = 255;
                }
                else
                {
                    Dst[DstOffset + 0] = EncodeLinearToUNORMByte(SumR * InvCount);
                    Dst[DstOffset + 1] = EncodeLinearToUNORMByte(SumG * InvCount);
                    Dst[DstOffset + 2] = EncodeLinearToUNORMByte(SumB * InvCount);
                    Dst[DstOffset + 3] = EncodeLinearToUNORMByte(SumA * InvCount);
                }
            }
        }
    }
    return true;
}

struct FRenderAssetProvider::FSession
{
    FSession(FRHIDevice& InDevice, FRHIBindGroupLayout& InLayout) noexcept : Device(InDevice), Layout(InLayout) {}

    ETextureUploadResult Upload(uint32 Width, uint32 Height, Span<const uint8> Pixels, ETextureUploadSemantic Semantic, FTextureResources& Out) noexcept
    {
        if (bDeviceLost)
        {
            return ETextureUploadResult::DeviceLost;
        }
        if (Pending.Fence)
        {
            const auto Completion = Pending.Fence->WaitChecked(0);
            if (Completion == ERHIFenceWaitResult::DeviceLost)
            {
                bDeviceLost = true;
                return ETextureUploadResult::DeviceLost;
            }
            if (Completion != ERHIFenceWaitResult::Success)
            {
                return ETextureUploadResult::CompletionFailed;
            }
            RetirePending();
        }
        if (Width == 0 || Height == 0 || Width > MaxAssetTextureDimension || Height > MaxAssetTextureDimension || Pixels.Size() != static_cast<std::size_t>(Width) * Height * 4)
        {
            return ETextureUploadResult::InvalidInput;
        }

        Array<uint8> PackedMips;
        Array<uint64> MipOffsets;
        if (!BuildTextureMipmapChain(Width, Height, Pixels, Semantic, PackedMips, MipOffsets))
        {
            return ETextureUploadResult::CacheAllocationFailed;
        }
        const uint32 MipLevels = static_cast<uint32>(MipOffsets.Size());

        FTextureSubmission Candidate;
        Candidate.Staging = CreateUploadBuffer(Device, "AssetTextureStaging", PackedMips.Size(), EBufferUsageFlags::TransferSrc);
        if (!Candidate.Staging)
        {
            return ETextureUploadResult::StagingCreationFailed;
        }
        void* const Mapping = Candidate.Staging->Map(0, PackedMips.Size());
        if (Mapping == nullptr)
        {
            return ETextureUploadResult::StagingMappingFailed;
        }
        std::memcpy(Mapping, PackedMips.Data(), PackedMips.Size());
        Candidate.Staging->Unmap();

        FRHITextureDesc Desc;
        if (!Desc.Name.TryAssign("AssetPBRTexture"))
        {
            return ETextureUploadResult::TextureCreationFailed;
        }
        Desc.Width = Width;
        Desc.Height = Height;
        Desc.MipLevels = MipLevels;
        Desc.Format = FormatForSemantic(Semantic);
        Desc.bIsTransferDestination = true;
        Desc.bIsShaderResource = true;
        Candidate.Image = OwnRHI(Device.CreateTexture(Desc));
        if (!Candidate.Image)
        {
            return ETextureUploadResult::TextureCreationFailed;
        }
        FRHIQueue* const Queue = Device.GetGraphicsQueue();
        if (Queue == nullptr)
        {
            return ETextureUploadResult::CommandCreationFailed;
        }
        Candidate.Allocator = OwnRHI(Device.CreateCommandAllocator(EQueueType::Graphics));
        if (!Candidate.Allocator)
        {
            return ETextureUploadResult::CommandCreationFailed;
        }
        Candidate.List = OwnRHI(Device.CreateCommandList(Candidate.Allocator.Get()));
        Candidate.Fence = OwnRHI(Device.CreateFence(false));
        if (!Candidate.List || !Candidate.Fence)
        {
            return ETextureUploadResult::CommandCreationFailed;
        }
        FRHITexture* const Image = Candidate.Image.Get();
        bool bRecorded = Candidate.List->BeginChecked() && Candidate.List->TextureUploadBarrier(Image, ERHIResourceState::Undefined, ERHIResourceState::CopyDestination);
        for (uint32 Level = 0; bRecorded && Level < MipLevels; ++Level)
        {
            bRecorded = Candidate.List->CopyBufferToTexture2D(Candidate.Staging.Get(), Image, MipOffsets[Level], Level);
        }
        bRecorded = bRecorded && Candidate.List->TextureUploadBarrier(Image, ERHIResourceState::CopyDestination, ERHIResourceState::ShaderResource) && Candidate.List->EndChecked();
        if (!bRecorded)
        {
            return ETextureUploadResult::RecordingFailed;
        }

        FRHISubmitInfo Submit;
        Submit.CmdList = Candidate.List.Get();
        Submit.FenceToSignal = Candidate.Fence.Get();
        const auto SubmissionResult = Queue->Submit(Submit);
        if (SubmissionResult == ERHIQueueSubmitResult::DeviceLost)
        {
            bDeviceLost = true;
            return ETextureUploadResult::DeviceLost;
        }
        if (SubmissionResult != ERHIQueueSubmitResult::Success)
        {
            return ETextureUploadResult::SubmissionFailed;
        }
        const auto Completion = Candidate.Fence->WaitChecked();
        if (Completion == ERHIFenceWaitResult::DeviceLost)
        {
            bDeviceLost = true;
            return ETextureUploadResult::DeviceLost;
        }
        if (Completion != ERHIFenceWaitResult::Success)
        {
            Pending = std::move(Candidate);
            return ETextureUploadResult::CompletionFailed;
        }

        FRHITextureViewDesc ViewDesc;
        ViewDesc.Texture = Image;
        ViewDesc.Format = Desc.Format;
        ViewDesc.MipSlice = 0;
        ViewDesc.MipLevels = MipLevels;
        auto View = OwnRHI(Device.CreateTextureView(ViewDesc));
        if (!View)
        {
            return ETextureUploadResult::ViewCreationFailed;
        }
        Out.Image = std::move(Candidate.Image);
        Out.View = std::move(View);
        return ETextureUploadResult::Success;
    }

    ETextureUploadResult AcquireFallback(const ETextureUploadSemantic Semantic, FTextureResources*& Out) noexcept
    {
        FTextureResources* Slot = nullptr;
        uint8 Pixel[4] = {255, 255, 255, 255};
        switch (Semantic)
        {
        case ETextureUploadSemantic::SRGBColor:
            Slot = &DefaultWhiteSRGB;
            break;
        case ETextureUploadSemantic::LinearData:
            Slot = &DefaultWhiteLinear;
            break;
        case ETextureUploadSemantic::LinearNormal:
            Slot = &DefaultFlatNormalLinear;
            Pixel[0] = 128;
            Pixel[1] = 128;
            Pixel[2] = 255;
            Pixel[3] = 255;
            break;
        }
        if (!Slot->Image)
        {
            const auto Result = Upload(1, 1, {Pixel, sizeof(Pixel)}, Semantic, *Slot);
            if (Result != ETextureUploadResult::Success)
            {
                return Result;
            }
        }
        Out = Slot;
        return ETextureUploadResult::Success;
    }

    ETextureUploadResult AcquireAuthored(const FAssetId Id, const FCpuTextureAsset& Texture, const ETextureUploadSemantic Semantic, std::size_t& UploadCounter, FTextureResources*& Out) noexcept
    {
        auto& Cache = Textures[static_cast<std::size_t>(Semantic)];
        FTextureResources* Resources = Cache.Find(Id);
        if (Resources == nullptr)
        {
            FTextureResources Candidate;
            const auto Result = Upload(Texture.Width, Texture.Height, Texture.Pixels.AsSpan(), Semantic, Candidate);
            if (Result != ETextureUploadResult::Success)
            {
                return Result;
            }
            ++UploadCounter;
            if (Cache.TryInsert(Id, std::move(Candidate)) != EHashInsertResult::Inserted)
            {
                return ETextureUploadResult::CacheAllocationFailed;
            }
            Resources = Cache.Find(Id);
        }
        ++Resources->References;
        Out = Resources;
        return ETextureUploadResult::Success;
    }

    void FinishPending() noexcept
    {
        if (Pending.Fence && !bDeviceLost)
        {
            const auto Wait = Pending.Fence->WaitChecked();
            if (Wait != ERHIFenceWaitResult::Success && Wait != ERHIFenceWaitResult::DeviceLost)
            {
                const auto Drain = Device.GetGraphicsQueue()->WaitIdleChecked();
                if (Drain != ERHIFenceWaitResult::Success && Drain != ERHIFenceWaitResult::DeviceLost)
                {
                    HandleContractViolation("could not safely retire a submitted texture upload", __FILE__, __LINE__);
                }
            }
        }
        RetirePending();
    }

    void RetirePending() noexcept { FTextureSubmission Completed = std::move(Pending); }

    void Release(const FAssetId Id, const ETextureUploadSemantic Semantic) noexcept
    {
        auto& Cache = Textures[static_cast<std::size_t>(Semantic)];
        FTextureResources* const Resources = Cache.Find(Id);
        if (Resources == nullptr || Resources->References == 0)
        {
            HandleContractViolation("texture cache reference underflow", __FILE__, __LINE__);
        }
        if (--Resources->References == 0)
        {
            Cache.Erase(Id);
        }
    }

    FRHIDevice& Device;
    FRHIBindGroupLayout& Layout;
    UniquePtr<FRHISampler> Sampler;
    FTextureResources DefaultWhiteSRGB;
    FTextureResources DefaultWhiteLinear;
    FTextureResources DefaultFlatNormalLinear;
    HashMap<FAssetId, FTextureResources> Textures[TextureSemanticCount];
    FTextureSubmission Pending;
    std::size_t Materials = 0;
    bool bDeviceLost = false;
};

const char* DescribeTextureUploadResult(ETextureUploadResult Result) noexcept
{
    switch (Result)
    {
    case ETextureUploadResult::Success:
        return "success";
    case ETextureUploadResult::InvalidInput:
        return "invalid texture or material input";
    case ETextureUploadResult::StagingCreationFailed:
        return "create staging buffer";
    case ETextureUploadResult::StagingMappingFailed:
        return "map staging buffer";
    case ETextureUploadResult::TextureCreationFailed:
        return "create texture image";
    case ETextureUploadResult::CommandCreationFailed:
        return "create upload commands or fence";
    case ETextureUploadResult::RecordingFailed:
        return "record upload";
    case ETextureUploadResult::SubmissionFailed:
        return "submit upload";
    case ETextureUploadResult::CompletionFailed:
        return "confirm upload fence";
    case ETextureUploadResult::DeviceLost:
        return "graphics device lost";
    case ETextureUploadResult::ViewCreationFailed:
        return "create uploaded texture view";
    case ETextureUploadResult::CacheAllocationFailed:
        return "allocate material or texture cache";
    case ETextureUploadResult::BindingCreationFailed:
        return "create sampler or material binding";
    }
    return "unknown texture upload result";
}

FRHIBindGroupLayout* CreateBasePassMaterialLayout(FRHIDevice& Device) noexcept
{
    FRHIBindGroupLayoutDesc Desc;
    Desc.SetIndex = ShaderBindings::BasePassMaterialSet;
    if (!Desc.Name.TryAssign("BasePassMaterialLayout") ||
        !Desc.Bindings.TryPushBack({ShaderBindings::MaterialUniformsBinding, 1, ERHIBindGroupItemType::UniformBuffer, EShaderStage::Pixel}) ||
        !Desc.Bindings.TryPushBack({ShaderBindings::BaseColorTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel}) ||
        !Desc.Bindings.TryPushBack({ShaderBindings::MetallicRoughnessTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel}) ||
        !Desc.Bindings.TryPushBack({ShaderBindings::NormalTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel}) ||
        !Desc.Bindings.TryPushBack({ShaderBindings::OcclusionTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel}) ||
        !Desc.Bindings.TryPushBack({ShaderBindings::EmissiveTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel}) ||
        !Desc.Bindings.TryPushBack({ShaderBindings::MaterialSamplerBinding, 1, ERHIBindGroupItemType::Sampler, EShaderStage::Pixel}))
    {
        return nullptr;
    }
    return Device.CreateBindGroupLayout(Desc);
}

FRenderAssetProvider::~FRenderAssetProvider() noexcept
{
    Shutdown();
}

bool FRenderAssetProvider::Initialize(FRHIDevice* Device, FRHIBindGroupLayout* Layout) noexcept
{
    if (Session != nullptr || Device == nullptr || Layout == nullptr || !HasMaterialLayout(*Layout))
    {
        LastResult = ETextureUploadResult::InvalidInput;
        return false;
    }
    FRHISamplerDesc SamplerDesc;
    SamplerDesc.MinFilter = ESamplerFilter::Linear;
    SamplerDesc.MagFilter = ESamplerFilter::Linear;
    SamplerDesc.MipmapMode = ESamplerMipmapMode::Linear;
    SamplerDesc.AddressU = ESamplerAddressMode::ClampToEdge;
    SamplerDesc.AddressV = ESamplerAddressMode::ClampToEdge;
    SamplerDesc.AddressW = ESamplerAddressMode::ClampToEdge;
    SamplerDesc.MinLOD = 0.0f;
    SamplerDesc.MaxLOD = 32.0f;
    SamplerDesc.bEnableAnisotropic = true;
    SamplerDesc.MaxAnisotropy = DefaultMaxMaterialAnisotropy;
    SamplerDesc = ResolveSamplerAnisotropy(SamplerDesc, Device->GetMaxSamplerAnisotropy());
    if (!SamplerDesc.Name.TryAssign("BasePassMaterialSampler"))
    {
        LastResult = ETextureUploadResult::BindingCreationFailed;
        return false;
    }
    auto Sampler = OwnRHI(Device->CreateSampler(SamplerDesc));
    if (!Sampler)
    {
        LastResult = ETextureUploadResult::BindingCreationFailed;
        return false;
    }
    Session = new (std::nothrow) FSession(*Device, *Layout);
    if (Session == nullptr)
    {
        LastResult = ETextureUploadResult::CacheAllocationFailed;
        return false;
    }
    Session->Sampler = std::move(Sampler);
    LastResult = ETextureUploadResult::Success;
    TextureUploads = 0;
    return true;
}

void FRenderAssetProvider::Shutdown() noexcept
{
    if (Session != nullptr)
    {
        if (Session->Materials != 0)
        {
            HandleContractViolation("destroy material assets before their render provider", __FILE__, __LINE__);
        }
        Session->FinishPending();
        delete Session;
        Session = nullptr;
    }
}

FMeshAsset* FRenderAssetProvider::CreateMesh(void* Context, const FMeshAssetData& Data) noexcept
{
    const auto* const Provider = static_cast<const FRenderAssetProvider*>(Context);
    const FRenderBounds Bounds(Data.BoundsMin, Data.BoundsMax);
    if (Provider == nullptr || Provider->Session == nullptr || !ValidateMesh(Data, Bounds))
    {
        return nullptr;
    }

    FRHIDevice& Device = Provider->Session->Device;
    const uint64 VertexBytes = Data.Positions.Size() * sizeof(FBasePassVertex);
    UniquePtr<FRHIBuffer> Vertices = CreateUploadBuffer(Device, "AssetMeshVertices", VertexBytes, EBufferUsageFlags::VertexBuffer);
    if (!Vertices)
    {
        return nullptr;
    }
    void* const VertexMapping = Vertices->Map(0, VertexBytes);
    if (VertexMapping == nullptr)
    {
        return nullptr;
    }
    auto* VertexDestination = static_cast<uint8*>(VertexMapping);
    const bool bHasUV = !Data.UVs.IsEmpty();
    const bool bHasNormals = !Data.Normals.IsEmpty();
    const bool bHasTangents = !Data.Tangents.IsEmpty();
    for (std::size_t Index = 0; Index < Data.Positions.Size(); ++Index)
    {
        const FBasePassVertex Vertex{
            Data.Positions[Index],
            Math::Vector3f(1.0f),
            bHasUV ? Data.UVs[Index] : Math::Vector2f{},
            bHasNormals ? Data.Normals[Index] : Math::Vector3f{},
            bHasTangents ? Data.Tangents[Index] : Math::Vector4f(1.0f, 0.0f, 0.0f, 1.0f),
        };
        std::memcpy(VertexDestination, &Vertex, sizeof(Vertex));
        VertexDestination += sizeof(Vertex);
    }
    Vertices->Unmap();

    const uint64 IndexBytes = Data.Indices.Size() * sizeof(uint32);
    UniquePtr<FRHIBuffer> Indices = CreateUploadBuffer(Device, "AssetMeshIndices", IndexBytes, EBufferUsageFlags::IndexBuffer);
    if (!Indices)
    {
        return nullptr;
    }
    void* const IndexMapping = Indices->Map(0, IndexBytes);
    if (IndexMapping == nullptr)
    {
        return nullptr;
    }
    std::memcpy(IndexMapping, Data.Indices.Data(), static_cast<std::size_t>(IndexBytes));
    Indices->Unmap();

    auto* const Mesh = new (std::nothrow) FOwnedRenderMesh;
    if (Mesh == nullptr)
    {
        return nullptr;
    }
    Mesh->VertexBuffer = Vertices.Get();
    Mesh->VertexCount = static_cast<uint32>(Data.Positions.Size());
    Mesh->IndexBuffer = Indices.Get();
    Mesh->IndexCount = static_cast<uint32>(Data.Indices.Size());
    Mesh->IndexFormat = EPixelFormat::R32_UINT;
    Mesh->LocalBounds = Bounds;
    Mesh->bHasUV = bHasUV;
    Mesh->bHasNormals = bHasNormals;
    Mesh->bHasTangents = bHasTangents;
    Mesh->OwnedVertices = std::move(Vertices);
    Mesh->OwnedIndices = std::move(Indices);
    return Mesh;
}

void FRenderAssetProvider::DestroyMesh(void*, void* Object) noexcept
{
    delete static_cast<FOwnedRenderMesh*>(static_cast<FMeshAsset*>(Object));
}

FMaterialAsset* FRenderAssetProvider::CreateMaterial(void* Context, const FMaterialAssetData& Data, const FMaterialTextureSet& Textures) noexcept
{
    auto* const Provider = static_cast<FRenderAssetProvider*>(Context);
    if (Provider == nullptr)
    {
        return nullptr;
    }
    Provider->LastResult = ETextureUploadResult::InvalidInput;
    if (Provider->Session == nullptr || !ValidateMaterialData(Data, Textures))
    {
        return nullptr;
    }
    FSession& Session = *Provider->Session;
    if (Session.bDeviceLost)
    {
        Provider->LastResult = ETextureUploadResult::DeviceLost;
        return nullptr;
    }

    struct FSlotSpec
    {
        uint32 Binding;
        FAssetId Id;
        const FCpuTextureAsset* Pixels;
        ETextureUploadSemantic Semantic;
    };
    const FSlotSpec Specs[ShaderBindings::MaterialTextureSlotCount] = {
        {ShaderBindings::BaseColorTextureBinding, Data.BaseColorTexture, Textures.BaseColor, ETextureUploadSemantic::SRGBColor},
        {ShaderBindings::MetallicRoughnessTextureBinding, Data.MetallicRoughnessTexture, Textures.MetallicRoughness, ETextureUploadSemantic::LinearData},
        {ShaderBindings::NormalTextureBinding, Data.NormalTexture, Textures.Normal, ETextureUploadSemantic::LinearNormal},
        {ShaderBindings::OcclusionTextureBinding, Data.OcclusionTexture, Textures.Occlusion, ETextureUploadSemantic::LinearData},
        {ShaderBindings::EmissiveTextureBinding, Data.EmissiveTexture, Textures.Emissive, ETextureUploadSemantic::SRGBColor},
    };

    FTextureResources* SlotResources[ShaderBindings::MaterialTextureSlotCount]{};
    FAcquiredTextureRef Acquired[ShaderBindings::MaterialTextureSlotCount]{};
    std::size_t AcquiredCount = 0;
    const auto RollbackAcquired = [&]() noexcept {
        for (std::size_t Index = AcquiredCount; Index != 0; --Index)
        {
            const FAcquiredTextureRef& Ref = Acquired[Index - 1];
            Session.Release(Ref.Id, Ref.Semantic);
        }
        AcquiredCount = 0;
    };

    for (std::size_t Slot = 0; Slot < ShaderBindings::MaterialTextureSlotCount; ++Slot)
    {
        const FSlotSpec& Spec = Specs[Slot];
        ETextureUploadResult Result = ETextureUploadResult::Success;
        if (Spec.Id.IsValid())
        {
            Result = Session.AcquireAuthored(Spec.Id, *Spec.Pixels, Spec.Semantic, Provider->TextureUploads, SlotResources[Slot]);
            if (Result == ETextureUploadResult::Success)
            {
                Acquired[AcquiredCount++] = {Spec.Id, Spec.Semantic};
            }
        }
        else
        {
            Result = Session.AcquireFallback(Spec.Semantic, SlotResources[Slot]);
        }
        if (Result != ETextureUploadResult::Success)
        {
            RollbackAcquired();
            Provider->LastResult = Result;
            return nullptr;
        }
    }

    UniquePtr<FRHIBuffer> UniformBuffer = CreateUploadBuffer(Session.Device, "BasePassMaterialUniforms", sizeof(FMaterialUniforms), EBufferUsageFlags::UniformBuffer);
    if (!UniformBuffer)
    {
        RollbackAcquired();
        Provider->LastResult = ETextureUploadResult::BindingCreationFailed;
        return nullptr;
    }
    void* const UniformMapping = UniformBuffer->Map(0, sizeof(FMaterialUniforms));
    if (UniformMapping == nullptr)
    {
        RollbackAcquired();
        Provider->LastResult = ETextureUploadResult::BindingCreationFailed;
        return nullptr;
    }
    FMaterialUniforms Uniforms;
    Uniforms.BaseColorFactor = Math::Vector4f(Data.BaseColor.Values[0], Data.BaseColor.Values[1], Data.BaseColor.Values[2], Data.NormalTexture.IsValid() ? 1.0f : 0.0f);
    Uniforms.PBRFactors = Math::Vector4f(Data.MetallicFactor, Data.RoughnessFactor, Data.NormalScale, Data.OcclusionStrength);
    Uniforms.EmissiveFactor = Math::Vector4f(Data.EmissiveFactor.Values[0], Data.EmissiveFactor.Values[1], Data.EmissiveFactor.Values[2], 0.0f);
    std::memcpy(UniformMapping, &Uniforms, sizeof(Uniforms));
    UniformBuffer->Unmap();

    FRHIBindGroupDesc BindDesc;
    BindDesc.Layout = &Session.Layout;
    FRHIBindGroupItem UniformItem;
    UniformItem.Binding = ShaderBindings::MaterialUniformsBinding;
    UniformItem.Buffer = UniformBuffer.Get();
    UniformItem.Range = sizeof(FMaterialUniforms);
    FRHIBindGroupItem SamplerItem;
    SamplerItem.Binding = ShaderBindings::MaterialSamplerBinding;
    SamplerItem.Sampler = Session.Sampler.Get();
    UniquePtr<FRHIBindGroup> Binding;
    bool bBuiltItems = BindDesc.Name.TryAssign("BasePassMaterial") && BindDesc.Items.TryPushBack(UniformItem);
    for (std::size_t Slot = 0; bBuiltItems && Slot < ShaderBindings::MaterialTextureSlotCount; ++Slot)
    {
        FRHIBindGroupItem ImageItem;
        ImageItem.Binding = Specs[Slot].Binding;
        ImageItem.TextureView = SlotResources[Slot]->View.Get();
        bBuiltItems = BindDesc.Items.TryPushBack(ImageItem);
    }
    if (bBuiltItems && BindDesc.Items.TryPushBack(SamplerItem))
    {
        Binding = OwnRHI(Session.Device.CreateBindGroup(BindDesc));
    }
    if (!Binding)
    {
        RollbackAcquired();
        Provider->LastResult = ETextureUploadResult::BindingCreationFailed;
        return nullptr;
    }
    auto* const Material = new (std::nothrow) FOwnedRenderMaterial;
    if (Material == nullptr)
    {
        Binding.Reset();
        RollbackAcquired();
        Provider->LastResult = ETextureUploadResult::CacheAllocationFailed;
        return nullptr;
    }

    Material->OwnedUniformBuffer = std::move(UniformBuffer);
    Material->Binding = std::move(Binding);
    Material->PassMask = ERenderMeshPassMask::SceneColor;
    Material->BaseColor = Math::Vector4f(Data.BaseColor.Values[0], Data.BaseColor.Values[1], Data.BaseColor.Values[2], 1.0f);
    Material->PBRFactors.BaseColor = Data.BaseColor;
    Material->PBRFactors.MetallicFactor = Data.MetallicFactor;
    Material->PBRFactors.RoughnessFactor = Data.RoughnessFactor;
    Material->PBRFactors.NormalScale = Data.NormalScale;
    Material->PBRFactors.OcclusionStrength = Data.OcclusionStrength;
    Material->PBRFactors.EmissiveFactor = Data.EmissiveFactor;
    Material->DefaultPBRFactors = Material->PBRFactors;
    Material->bHasNormalTexture = Data.NormalTexture.IsValid();
    Material->MaterialUniformBuffer = Material->OwnedUniformBuffer.Get();
    Material->BaseColorTexture = SlotResources[0]->Image.Get();
    Material->MetallicRoughnessTexture = SlotResources[1]->Image.Get();
    Material->NormalTexture = SlotResources[2]->Image.Get();
    Material->OcclusionTexture = SlotResources[3]->Image.Get();
    Material->EmissiveTexture = SlotResources[4]->Image.Get();
    Material->MaterialBindGroup = Material->Binding.Get();
    Material->bRequiresUV = Data.HasAnyTexture();
    Material->AcquiredTextureCount = AcquiredCount;
    for (std::size_t Index = 0; Index < AcquiredCount; ++Index)
    {
        Material->AcquiredTextures[Index] = Acquired[Index];
    }
    ++Session.Materials;
    Provider->LastResult = ETextureUploadResult::Success;
    return Material;
}

void FRenderAssetProvider::DestroyMaterial(void* Context, void* Object) noexcept
{
    auto* Material = static_cast<FOwnedRenderMaterial*>(static_cast<FMaterialAsset*>(Object));
    if (Material == nullptr)
    {
        return;
    }
    auto& Session = *static_cast<FRenderAssetProvider*>(Context)->Session;
    FAcquiredTextureRef Acquired[ShaderBindings::MaterialTextureSlotCount]{};
    const std::size_t Count = Material->AcquiredTextureCount;
    for (std::size_t Index = 0; Index < Count; ++Index)
    {
        Acquired[Index] = Material->AcquiredTextures[Index];
    }
    delete Material;
    for (std::size_t Index = 0; Index < Count; ++Index)
    {
        Session.Release(Acquired[Index].Id, Acquired[Index].Semantic);
    }
    --Session.Materials;
}

bool FRenderAssetProvider::UpdateMaterialPBRFactors(FMaterialAsset& Material, const FMaterialPBRFactors& Factors) noexcept
{
    if (Material.MaterialUniformBuffer == nullptr)
    {
        return false;
    }
    for (std::size_t Index = 0; Index < 3; ++Index)
    {
        if (!Math::IsFinite(Factors.BaseColor.Values[Index]) || Factors.BaseColor.Values[Index] < 0.0f ||
            !Math::IsFinite(Factors.EmissiveFactor.Values[Index]) || Factors.EmissiveFactor.Values[Index] < 0.0f)
        {
            return false;
        }
    }
    if (!Math::IsFinite(Factors.MetallicFactor) || Factors.MetallicFactor < 0.0f || Factors.MetallicFactor > 1.0f ||
        !Math::IsFinite(Factors.RoughnessFactor) || Factors.RoughnessFactor < 0.0f || Factors.RoughnessFactor > 1.0f ||
        !Math::IsFinite(Factors.NormalScale) || Factors.NormalScale < 0.0f ||
        !Math::IsFinite(Factors.OcclusionStrength) || Factors.OcclusionStrength < 0.0f || Factors.OcclusionStrength > 1.0f)
    {
        return false;
    }
    void* const Mapping = Material.MaterialUniformBuffer->Map(0, sizeof(FMaterialUniforms));
    if (Mapping == nullptr)
    {
        return false;
    }
    FMaterialUniforms Uniforms;
    Uniforms.BaseColorFactor = Math::Vector4f(Factors.BaseColor.Values[0], Factors.BaseColor.Values[1], Factors.BaseColor.Values[2], Material.bHasNormalTexture ? 1.0f : 0.0f);
    Uniforms.PBRFactors = Math::Vector4f(Factors.MetallicFactor, Factors.RoughnessFactor, Factors.NormalScale, Factors.OcclusionStrength);
    Uniforms.EmissiveFactor = Math::Vector4f(Factors.EmissiveFactor.Values[0], Factors.EmissiveFactor.Values[1], Factors.EmissiveFactor.Values[2], 0.0f);
    std::memcpy(Mapping, &Uniforms, sizeof(Uniforms));
    Material.MaterialUniformBuffer->Unmap();
    Material.PBRFactors = Factors;
    Material.BaseColor = Math::Vector4f(Factors.BaseColor.Values[0], Factors.BaseColor.Values[1], Factors.BaseColor.Values[2], 1.0f);
    return true;
}

} // namespace LE
