#include "Renderer/SceneRenderer.h"

#include "Containers/HashMap.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHISampler.h"
#include "RHI/RHIShader.h"
#include "RHI/RHITexture.h"
#include "Renderer/BasePass.h"
#include "Renderer/CanvasPass.h"
#include "Renderer/OverlayPass.h"
#include "Renderer/SceneRenderPipeline.h"
#include "Renderer/SkyPass.h"
#include "Renderer/RenderAssetProvider.h"
#include "Renderer/MaterialInstanceBindings.h"
#include "Renderer/RenderResourceOwnership.h"
#include "Renderer/Renderer.h"
#include "Renderer/ShaderContracts.h"

#include <cstring>

namespace LE
{
namespace
{

UniquePtr<FRHIShader> CreateShader(FRHIDevice& Device, const EShaderStage Stage, const FSceneShaderBytecode& Bytecode)
{
    String EntryPoint;
    if (Bytecode.Code.IsEmpty() || Bytecode.EntryPoint.IsEmpty() || !EntryPoint.TryAssign(Bytecode.EntryPoint))
    {
        return {};
    }
    return OwnRHI(Device.CreateShaderFromFile(Stage, Bytecode.Code.Data(), Bytecode.Code.Size(), EntryPoint));
}

UniquePtr<FRHIPipeline_Graphics> CreateBasePassPipeline(FRHIDevice& Device, FRHIShader& VertexShader, FRHIShader& PixelShader,
                                                       FRHIBindGroupLayout& ViewLayout, FRHIBindGroupLayout& MaterialLayout)
{
    FRHIPipelineDesc_Graphics Desc;
    if (!Desc.Name.TryAssign("BasePassPipeline") ||
        !Desc.VertexBindings.TryPushBack({0, sizeof(FBasePassVertex), false}) ||
        !Desc.VertexAttributes.TryPushBack({0, 0, EPixelFormat::R32G32B32_FLOAT, offsetof(FBasePassVertex, Position)}) ||
        !Desc.VertexAttributes.TryPushBack({1, 0, EPixelFormat::R32G32B32_FLOAT, offsetof(FBasePassVertex, Color)}) ||
        !Desc.VertexAttributes.TryPushBack({2, 0, EPixelFormat::R32G32_FLOAT, offsetof(FBasePassVertex, UV)}) ||
        !Desc.VertexAttributes.TryPushBack({3, 0, EPixelFormat::R32G32B32_FLOAT, offsetof(FBasePassVertex, Normal)}) ||
        !Desc.VertexAttributes.TryPushBack({4, 0, EPixelFormat::R32G32B32A32_FLOAT, offsetof(FBasePassVertex, Tangent)}) ||
        !Desc.BindGroupLayouts.TryPushBack(&ViewLayout) || !Desc.BindGroupLayouts.TryPushBack(&MaterialLayout))
    {
        return {};
    }
    Desc.VertexShader = &VertexShader;
    Desc.PixelShader = &PixelShader;
    Desc.RenderTargetCount = 1;
    Desc.RenderTargetFormats[0] = SceneColorFormat;
    Desc.DepthStencilFormat = SceneDepthFormat;
    Desc.DepthStencilState.bDepthTestEnable = true;
    Desc.DepthStencilState.bDepthWriteEnable = true;
    Desc.DepthStencilState.DepthFunc = ECompareFunction::Less;
    Desc.RasterizerState.CullMode = ECullMode::None;
    Desc.RasterizerState.FillMode = EFillMode::Solid;
    Desc.BlendState.bEnable = false;
    Desc.PushConstants.StageFlags = EShaderStage::Vertex | EShaderStage::Pixel;
    Desc.PushConstants.Size = sizeof(FObjectConstants);
    return OwnRHI(Device.CreateGraphicsPipeline(Desc));
}

UniquePtr<FRHIBindGroupLayout> CreatePostProcessLayout(FRHIDevice& Device)
{
    FRHIBindGroupLayoutDesc Desc;
    Desc.SetIndex = ShaderBindings::PostProcessSet;
    if (!Desc.Name.TryAssign("PostProcessSceneColorLayout") ||
        !Desc.Bindings.TryPushBack({ShaderBindings::PostProcessSceneColorBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel}) ||
        !Desc.Bindings.TryPushBack({ShaderBindings::PostProcessSamplerBinding, 1, ERHIBindGroupItemType::Sampler, EShaderStage::Pixel}))
    {
        return {};
    }
    return OwnRHI(Device.CreateBindGroupLayout(Desc));
}

UniquePtr<FRHISampler> CreatePostProcessSampler(FRHIDevice& Device)
{
    FRHISamplerDesc Desc;
    if (!Desc.Name.TryAssign("PostProcessSceneColorSampler"))
    {
        return {};
    }
    Desc.MinFilter = ESamplerFilter::Linear;
    Desc.MagFilter = ESamplerFilter::Linear;
    Desc.MipmapMode = ESamplerMipmapMode::Nearest;
    Desc.AddressU = ESamplerAddressMode::ClampToEdge;
    Desc.AddressV = ESamplerAddressMode::ClampToEdge;
    Desc.AddressW = ESamplerAddressMode::ClampToEdge;
    return OwnRHI(Device.CreateSampler(Desc));
}

UniquePtr<FRHIBindGroup> CreatePostProcessBinding(FRHIDevice& Device, FRHIBindGroupLayout& Layout, FRHISampler& Sampler,
                                                  FRHITextureView& ColorView)
{
    FRHIBindGroupDesc Desc;
    Desc.Layout = &Layout;
    FRHIBindGroupItem Image;
    Image.Binding = ShaderBindings::PostProcessSceneColorBinding;
    Image.TextureView = &ColorView;
    FRHIBindGroupItem Sampling;
    Sampling.Binding = ShaderBindings::PostProcessSamplerBinding;
    Sampling.Sampler = &Sampler;
    if (!Desc.Name.TryAssign("PostProcessSceneColorBindGroup") ||
        !Desc.Items.TryPushBack(Image) || !Desc.Items.TryPushBack(Sampling))
    {
        return {};
    }
    return OwnRHI(Device.CreateBindGroup(Desc));
}

UniquePtr<FRHIPipeline_Graphics> CreatePostProcessPipeline(FRHIDevice& Device, FRHIShader& VertexShader, FRHIShader& PixelShader,
                                                           FRHIBindGroupLayout& Layout, const EPixelFormat Format)
{
    FRHIPipelineDesc_Graphics Desc;
    if (!Desc.Name.TryAssign("PostProcessPipeline") || !Desc.BindGroupLayouts.TryPushBack(&Layout))
    {
        return {};
    }
    Desc.VertexShader = &VertexShader;
    Desc.PixelShader = &PixelShader;
    Desc.RenderTargetCount = 1;
    Desc.RenderTargetFormats[0] = Format;
    Desc.DepthStencilFormat = EPixelFormat::Unknown;
    Desc.DepthStencilState.bDepthTestEnable = false;
    Desc.DepthStencilState.bDepthWriteEnable = false;
    Desc.RasterizerState.CullMode = ECullMode::None;
    Desc.RasterizerState.FillMode = EFillMode::Solid;
    Desc.BlendState.bEnable = false;
    return OwnRHI(Device.CreateGraphicsPipeline(Desc));
}

UniquePtr<FRHIBindGroupLayout> CreateCanvasLayout(FRHIDevice& Device)
{
    FRHIBindGroupLayoutDesc Desc;
    Desc.SetIndex = ShaderBindings::CanvasSet;
    if (!Desc.Name.TryAssign("CanvasTextureLayout") ||
        !Desc.Bindings.TryPushBack({ShaderBindings::CanvasTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel}) ||
        !Desc.Bindings.TryPushBack({ShaderBindings::CanvasSamplerBinding, 1, ERHIBindGroupItemType::Sampler, EShaderStage::Pixel}))
    {
        return {};
    }
    return OwnRHI(Device.CreateBindGroupLayout(Desc));
}

UniquePtr<FRHISampler> CreateCanvasSampler(FRHIDevice& Device)
{
    FRHISamplerDesc Desc;
    if (!Desc.Name.TryAssign("CanvasSampler"))
    {
        return {};
    }
    Desc.MinFilter = ESamplerFilter::Linear;
    Desc.MagFilter = ESamplerFilter::Linear;
    Desc.MipmapMode = ESamplerMipmapMode::Nearest;
    Desc.AddressU = ESamplerAddressMode::ClampToEdge;
    Desc.AddressV = ESamplerAddressMode::ClampToEdge;
    Desc.AddressW = ESamplerAddressMode::ClampToEdge;
    return OwnRHI(Device.CreateSampler(Desc));
}

UniquePtr<FRHIBindGroup> CreateCanvasBinding(FRHIDevice& Device, FRHIBindGroupLayout& Layout, FRHISampler& Sampler,
                                             FRHITextureView& TextureView)
{
    FRHIBindGroupDesc Desc;
    Desc.Layout = &Layout;
    FRHIBindGroupItem Image;
    Image.Binding = ShaderBindings::CanvasTextureBinding;
    Image.TextureView = &TextureView;
    FRHIBindGroupItem Sampling;
    Sampling.Binding = ShaderBindings::CanvasSamplerBinding;
    Sampling.Sampler = &Sampler;
    if (!Desc.Name.TryAssign("CanvasTextureBindGroup") ||
        !Desc.Items.TryPushBack(Image) || !Desc.Items.TryPushBack(Sampling))
    {
        return {};
    }
    return OwnRHI(Device.CreateBindGroup(Desc));
}

UniquePtr<FRHIPipeline_Graphics> CreateCanvasPipeline(FRHIDevice& Device, FRHIShader& VertexShader, FRHIShader& PixelShader,
                                                      FRHIBindGroupLayout& Layout, const EPixelFormat Format)
{
    FRHIPipelineDesc_Graphics Desc;
    if (!Desc.Name.TryAssign("CanvasPipeline") ||
        !Desc.VertexBindings.TryPushBack({0, sizeof(FCanvasVertex), false}) ||
        !Desc.VertexAttributes.TryPushBack({0, 0, EPixelFormat::R32G32_FLOAT, offsetof(FCanvasVertex, Position)}) ||
        !Desc.VertexAttributes.TryPushBack({1, 0, EPixelFormat::R32G32_FLOAT, offsetof(FCanvasVertex, UV)}) ||
        !Desc.VertexAttributes.TryPushBack({2, 0, EPixelFormat::R8G8B8A8_UNORM, offsetof(FCanvasVertex, ColorRGBA8)}) ||
        !Desc.BindGroupLayouts.TryPushBack(&Layout))
    {
        return {};
    }
    Desc.VertexShader = &VertexShader;
    Desc.PixelShader = &PixelShader;
    Desc.RenderTargetCount = 1;
    Desc.RenderTargetFormats[0] = Format;
    Desc.DepthStencilFormat = EPixelFormat::Unknown;
    Desc.DepthStencilState.bDepthTestEnable = false;
    Desc.DepthStencilState.bDepthWriteEnable = false;
    Desc.RasterizerState.CullMode = ECullMode::None;
    Desc.RasterizerState.FillMode = EFillMode::Solid;
    Desc.BlendState.bEnable = true;
    Desc.PushConstants.StageFlags = EShaderStage::Vertex | EShaderStage::Pixel;
    Desc.PushConstants.Size = sizeof(FCanvasConstants);
    return OwnRHI(Device.CreateGraphicsPipeline(Desc));
}

UniquePtr<FRHIPipeline_Graphics> CreateOverlayPipeline(FRHIDevice& Device, FRHIShader& VertexShader, FRHIShader& PixelShader,
                                                       const char* Name, const EPrimitiveTopology Topology, const bool bDepthTest)
{
    FRHIPipelineDesc_Graphics Desc;
    if (!Desc.Name.TryAssign(Name) ||
        !Desc.VertexBindings.TryPushBack({0, sizeof(FOverlayVertex), false}) ||
        !Desc.VertexAttributes.TryPushBack({0, 0, EPixelFormat::R32G32B32_FLOAT, offsetof(FOverlayVertex, Position)}) ||
        !Desc.VertexAttributes.TryPushBack({1, 0, EPixelFormat::R8G8B8A8_UNORM, offsetof(FOverlayVertex, ColorRGBA8)}))
    {
        return {};
    }
    Desc.VertexShader = &VertexShader;
    Desc.PixelShader = &PixelShader;
    Desc.Topology = Topology;
    Desc.RenderTargetCount = 1;
    Desc.RenderTargetFormats[0] = ViewportColorFormat;
    Desc.DepthStencilFormat = SceneDepthFormat;
    Desc.DepthStencilState.bDepthTestEnable = bDepthTest;
    Desc.DepthStencilState.bDepthWriteEnable = false;
    Desc.DepthStencilState.DepthFunc = ECompareFunction::LessEqual;
    Desc.RasterizerState.CullMode = ECullMode::None;
    Desc.RasterizerState.FillMode = EFillMode::Solid;
    Desc.BlendState.bEnable = true;
    Desc.PushConstants.StageFlags = EShaderStage::Vertex;
    Desc.PushConstants.Size = sizeof(FOverlayConstants);
    return OwnRHI(Device.CreateGraphicsPipeline(Desc));
}

struct FCanvasFrameSlot
{
    UniquePtr<FRHIBuffer> VertexBuffer;
    uint64 VertexCapacity = 0;
    UniquePtr<FRHIBuffer> IndexBuffer;
    uint64 IndexCapacity = 0;
    UniquePtr<FRHIBuffer> OverlayVertexBuffer;
    uint64 OverlayVertexCapacity = 0;
    HashMap<FRHITextureView*, UniquePtr<FRHIBindGroup>> BindGroups;
    Array<FRHIBindGroup*> ResolvedBindGroups;

    void ClearBindGroups() noexcept { BindGroups.Clear(); }
};

struct FSceneTargets
{
    UniquePtr<FRHITexture> Color;
    UniquePtr<FRHITexture> Depth;
    UniquePtr<FRHITextureView> ColorView;
    UniquePtr<FRHITextureView> DepthView;
    UniquePtr<FRHITexture> ViewportColor;
    UniquePtr<FRHITextureView> ViewportColorView;
    UniquePtr<FRHIBindGroup> PostProcessBinding;
    UniquePtr<FRHIPipeline_Graphics> PostProcessPipeline;
    UniquePtr<FRHIPipeline_Graphics> ViewportPostProcessPipeline;
    FSceneRenderTargetDesc Target;
};

struct FBasePassShaderPipeline
{
    // Destruction releases the pipeline before the shader it references and
    // the shader before the aligned bytecode its RHI descriptor borrows.
    Array<uint32> Bytecode;
    UniquePtr<FRHIShader> Shader;
    UniquePtr<FRHIPipeline_Graphics> Pipeline;
};

UniquePtr<FRHITextureView> CreateTargetView(FRHIDevice& Device, FRHITexture& Texture)
{
    FRHITextureViewDesc Desc;
    Desc.Texture = &Texture;
    Desc.Format = Texture.GetDesc().Format;
    return OwnRHI(Device.CreateTextureView(Desc));
}

} // namespace

struct FSceneRenderer::FState
{
    explicit FState(FRHIDevice& InDevice) noexcept : Device(InDevice) {}

    EBasePassPixelShaderInstallResult CreateBasePass(const FSceneShaderBytecode& Bytecode, UniquePtr<FBasePassShaderPipeline>& OutPipeline)
    {
        using EResult = EBasePassPixelShaderInstallResult;
        if (Bytecode.Code.IsEmpty() || Bytecode.EntryPoint.IsEmpty())
        {
            return EResult::InvalidArguments;
        }
        auto Candidate = TryMakeUnique<FBasePassShaderPipeline>();
        const auto Size = Bytecode.Code.Size();
        const auto StorageSize = Size / sizeof(uint32) + (Size % sizeof(uint32) != 0);
        if (!Candidate || !Candidate->Bytecode.TryResize(StorageSize))
        {
            return EResult::ShaderCreationFailed;
        }
        auto* const OwnedBytes = reinterpret_cast<char*>(Candidate->Bytecode.Data());
        for (std::size_t Index = 0; Index < Size; ++Index)
        {
            OwnedBytes[Index] = Bytecode.Code.Data()[Index];
        }
        Candidate->Shader = CreateShader(Device, EShaderStage::Pixel, {{OwnedBytes, Size}, Bytecode.EntryPoint});
        if (!Candidate->Shader)
        {
            return EResult::ShaderCreationFailed;
        }
        Candidate->Pipeline = CreateBasePassPipeline(Device, *BasePassVertex, *Candidate->Shader, *ShadowMaps.GetLayout(), *MaterialLayout);
        if (!Candidate->Pipeline)
        {
            return EResult::PipelineCreationFailed;
        }
        OutPipeline = std::move(Candidate);
        return EResult::Success;
    }

    UniquePtr<FSceneTargets> CreateTargets(const FSceneRenderTargetDesc& Target)
    {
        if (Target.Width == 0 || Target.Height == 0 || Target.Format == EPixelFormat::Unknown)
        {
            return {};
        }
        auto Candidate = TryMakeUnique<FSceneTargets>();
        FRHITextureDesc Color;
        FRHITextureDesc Depth;
        if (!Candidate || !Color.Name.TryAssign("SceneColor") || !Depth.Name.TryAssign("SceneDepth"))
        {
            return {};
        }
        Color.Width = Target.Width;
        Color.Height = Target.Height;
        Color.Format = SceneColorFormat;
        Color.bIsRenderTarget = true;
        Color.bIsShaderResource = true;
        Depth.Width = Target.Width;
        Depth.Height = Target.Height;
        Depth.Format = SceneDepthFormat;
        Depth.bIsDepthStencil = true;
        Candidate->Color = OwnRHI(Device.CreateTexture(Color));
        Candidate->Depth = OwnRHI(Device.CreateTexture(Depth));
        if (!Candidate->Color || !Candidate->Depth)
        {
            return {};
        }
        Candidate->ColorView = CreateTargetView(Device, *Candidate->Color);
        Candidate->DepthView = CreateTargetView(Device, *Candidate->Depth);
        if (!Candidate->ColorView || !Candidate->DepthView)
        {
            return {};
        }
        Candidate->PostProcessBinding = CreatePostProcessBinding(Device, *PostProcessLayout, *PostProcessSampler, *Candidate->ColorView);
        Candidate->PostProcessPipeline = CreatePostProcessPipeline(Device, *PostProcessVertex, *PostProcessPixel, *PostProcessLayout, Target.Format);
        if (!Candidate->PostProcessBinding || !Candidate->PostProcessPipeline)
        {
            return {};
        }
        if (bCanvasEnabled)
        {
            FRHITextureDesc ViewportDesc;
            if (!ViewportDesc.Name.TryAssign("ViewportColor"))
            {
                return {};
            }
            ViewportDesc.Width = Target.Width;
            ViewportDesc.Height = Target.Height;
            ViewportDesc.Format = ViewportColorFormat;
            ViewportDesc.bIsRenderTarget = true;
            ViewportDesc.bIsShaderResource = true;
            Candidate->ViewportColor = OwnRHI(Device.CreateTexture(ViewportDesc));
            if (!Candidate->ViewportColor)
            {
                return {};
            }
            Candidate->ViewportColorView = CreateTargetView(Device, *Candidate->ViewportColor);
            Candidate->ViewportPostProcessPipeline = CreatePostProcessPipeline(Device, *PostProcessVertex, *PostProcessPixel, *PostProcessLayout, ViewportColorFormat);
            if (!Candidate->ViewportColorView || !Candidate->ViewportPostProcessPipeline)
            {
                return {};
            }
        }
        Candidate->Target = Target;
        return Candidate;
    }

    void ClearCanvasBindGroups() noexcept
    {
        for (FCanvasFrameSlot& Slot : CanvasSlots)
        {
            Slot.ClearBindGroups();
        }
    }

    bool EnsureCanvasSlotBuffers(FCanvasFrameSlot& Slot, const uint64 RequiredVertexBytes, const uint64 RequiredIndexBytes) noexcept
    {
        if (RequiredVertexBytes > 0 && (!Slot.VertexBuffer || Slot.VertexCapacity < RequiredVertexBytes))
        {
            const uint64 NewCapacity = Math::Max(RequiredVertexBytes, Slot.VertexCapacity * 2u);
            FRHIBufferDesc Desc;
            if (!Desc.Name.TryAssign("CanvasVertexBuffer"))
            {
                return false;
            }
            Desc.Size = NewCapacity;
            Desc.Usage = static_cast<uint32>(EResourceUsage::Upload);
            Desc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::VertexBuffer);
            UniquePtr<FRHIBuffer> NewBuffer = OwnRHI(Device.CreateBuffer(Desc));
            if (!NewBuffer)
            {
                return false;
            }
            Slot.VertexBuffer = std::move(NewBuffer);
            Slot.VertexCapacity = NewCapacity;
        }
        if (RequiredIndexBytes > 0 && (!Slot.IndexBuffer || Slot.IndexCapacity < RequiredIndexBytes))
        {
            const uint64 NewCapacity = Math::Max(RequiredIndexBytes, Slot.IndexCapacity * 2u);
            FRHIBufferDesc Desc;
            if (!Desc.Name.TryAssign("CanvasIndexBuffer"))
            {
                return false;
            }
            Desc.Size = NewCapacity;
            Desc.Usage = static_cast<uint32>(EResourceUsage::Upload);
            Desc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::IndexBuffer);
            UniquePtr<FRHIBuffer> NewBuffer = OwnRHI(Device.CreateBuffer(Desc));
            if (!NewBuffer)
            {
                return false;
            }
            Slot.IndexBuffer = std::move(NewBuffer);
            Slot.IndexCapacity = NewCapacity;
        }
        return true;
    }

    bool EnsureOverlaySlotBuffer(FCanvasFrameSlot& Slot, const uint64 RequiredVertexBytes) noexcept
    {
        if (RequiredVertexBytes > 0 && (!Slot.OverlayVertexBuffer || Slot.OverlayVertexCapacity < RequiredVertexBytes))
        {
            const uint64 NewCapacity = Math::Max(RequiredVertexBytes, Slot.OverlayVertexCapacity * 2u);
            FRHIBufferDesc Desc;
            if (!Desc.Name.TryAssign("OverlayVertexBuffer"))
            {
                return false;
            }
            Desc.Size = NewCapacity;
            Desc.Usage = static_cast<uint32>(EResourceUsage::Upload);
            Desc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::VertexBuffer);
            UniquePtr<FRHIBuffer> NewBuffer = OwnRHI(Device.CreateBuffer(Desc));
            if (!NewBuffer)
            {
                return false;
            }
            Slot.OverlayVertexBuffer = std::move(NewBuffer);
            Slot.OverlayVertexCapacity = NewCapacity;
        }
        return true;
    }

    FRHIBindGroup* ResolveCanvasBindGroup(FCanvasFrameSlot& Slot, FRHITextureView* const TextureView) noexcept
    {
        if (TextureView == nullptr || !CanvasLayout || !CanvasSampler)
        {
            return nullptr;
        }
        if (UniquePtr<FRHIBindGroup>* const Existing = Slot.BindGroups.Find(TextureView))
        {
            return Existing->Get();
        }
        UniquePtr<FRHIBindGroup> Created = CreateCanvasBinding(Device, *CanvasLayout, *CanvasSampler, *TextureView);
        if (!Created)
        {
            return nullptr;
        }
        FRHIBindGroup* const Raw = Created.Get();
        if (Slot.BindGroups.TryInsert(TextureView, std::move(Created)) != EHashInsertResult::Inserted)
        {
            return nullptr;
        }
        return Raw;
    }

    FRHIDevice& Device;
    FRenderFrameScheduler* FrameScheduler = nullptr;
    UniquePtr<FRHIShader> BasePassVertex;
    UniquePtr<FRHIShader> PostProcessVertex;
    UniquePtr<FRHIShader> PostProcessPixel;
    UniquePtr<FRHIShader> ShadowDepthVertex;
    UniquePtr<FRHIShader> CanvasVertex;
    UniquePtr<FRHIShader> CanvasPixel;
    UniquePtr<FRHIShader> OverlayVertex;
    UniquePtr<FRHIShader> OverlayPixel;
    UniquePtr<FRHIShader> SkyPassVertex;
    UniquePtr<FRHIShader> SkyPassPixel;
    UniquePtr<FRHIShader> SkyEnvBakePixel;
    UniquePtr<FRHIShader> IBLConvolvePixel;
    UniquePtr<FRHIShader> BRDFLUTPixel;
    UniquePtr<FRHIBindGroupLayout> MaterialLayout;
    UniquePtr<FRHIBindGroupLayout> PostProcessLayout;
    UniquePtr<FRHISampler> PostProcessSampler;
    UniquePtr<FRHIBindGroupLayout> CanvasLayout;
    UniquePtr<FRHISampler> CanvasSampler;
    UniquePtr<FRHIPipeline_Graphics> CanvasPipeline;
    UniquePtr<FRHIPipeline_Graphics> OverlayDepthLinePipeline;
    UniquePtr<FRHIPipeline_Graphics> OverlayDepthTrianglePipeline;
    UniquePtr<FRHIPipeline_Graphics> OverlayTopLinePipeline;
    UniquePtr<FRHIPipeline_Graphics> OverlayTopTrianglePipeline;
    static constexpr uint32 CanvasSlotCount = 2;
    EPixelFormat CanvasSwapchainFormat = EPixelFormat::Unknown;
    bool bCanvasEnabled = false;
    bool bOverlayEnabled = false;
    bool bSkyEnabled = false;
    FCanvasFrameSlot CanvasSlots[CanvasSlotCount];
    FMaterialInstanceBindings MaterialSlots[FRenderFrameScheduler::FrameSlotCount];
    FSkyEnvironmentBaker SkyEnvironment;
    FDirectionalShadowMaps ShadowMaps;
    UniquePtr<FBasePassShaderPipeline> BasePass;
    UniquePtr<FSceneTargets> Targets;
    FRenderer Graph;
};

FSceneRenderer::FSceneRenderer() = default;
FSceneRenderer::~FSceneRenderer() = default;

bool FSceneRenderer::Initialize(FRHIDevice& Device, const FSceneRenderShaders& Shaders, const FSceneRenderTargetDesc& Target)
{
    if (State)
    {
        return false;
    }
    auto Candidate = TryMakeUnique<FState>(Device);
    if (!Candidate)
    {
        return false;
    }
    Candidate->BasePassVertex = CreateShader(Device, EShaderStage::Vertex, Shaders.BasePassVertex);
    Candidate->PostProcessVertex = CreateShader(Device, EShaderStage::Vertex, Shaders.PostProcessVertex);
    Candidate->PostProcessPixel = CreateShader(Device, EShaderStage::Pixel, Shaders.PostProcessPixel);
    Candidate->MaterialLayout = OwnRHI(CreateBasePassMaterialLayout(Device));
    Candidate->PostProcessLayout = CreatePostProcessLayout(Device);
    Candidate->PostProcessSampler = CreatePostProcessSampler(Device);
    if (!Candidate->BasePassVertex || !Candidate->PostProcessVertex || !Candidate->PostProcessPixel ||
        !Candidate->MaterialLayout || !Candidate->PostProcessLayout || !Candidate->PostProcessSampler)
    {
        return false;
    }
    if (!Shaders.ShadowDepthVertex.Code.IsEmpty())
    {
        Candidate->ShadowDepthVertex = CreateShader(Device, EShaderStage::Vertex, Shaders.ShadowDepthVertex);
        if (!Candidate->ShadowDepthVertex)
        {
            return false;
        }
    }
    if (!Shaders.CanvasVertex.Code.IsEmpty() || !Shaders.CanvasPixel.Code.IsEmpty())
    {
        Candidate->CanvasVertex = CreateShader(Device, EShaderStage::Vertex, Shaders.CanvasVertex);
        Candidate->CanvasPixel = CreateShader(Device, EShaderStage::Pixel, Shaders.CanvasPixel);
        Candidate->CanvasLayout = CreateCanvasLayout(Device);
        Candidate->CanvasSampler = CreateCanvasSampler(Device);
        if (!Candidate->CanvasVertex || !Candidate->CanvasPixel || !Candidate->CanvasLayout || !Candidate->CanvasSampler)
        {
            return false;
        }
        Candidate->CanvasPipeline = CreateCanvasPipeline(Device, *Candidate->CanvasVertex, *Candidate->CanvasPixel, *Candidate->CanvasLayout, Target.Format);
        if (!Candidate->CanvasPipeline)
        {
            return false;
        }
        Candidate->CanvasSwapchainFormat = Target.Format;
        Candidate->bCanvasEnabled = true;
    }
    if (!Shaders.OverlayVertex.Code.IsEmpty() || !Shaders.OverlayPixel.Code.IsEmpty())
    {
        Candidate->OverlayVertex = CreateShader(Device, EShaderStage::Vertex, Shaders.OverlayVertex);
        Candidate->OverlayPixel = CreateShader(Device, EShaderStage::Pixel, Shaders.OverlayPixel);
        if (!Candidate->OverlayVertex || !Candidate->OverlayPixel)
        {
            return false;
        }
        Candidate->OverlayDepthLinePipeline = CreateOverlayPipeline(Device, *Candidate->OverlayVertex, *Candidate->OverlayPixel, "OverlayDepthLinePipeline", EPrimitiveTopology::LineList, true);
        Candidate->OverlayDepthTrianglePipeline = CreateOverlayPipeline(Device, *Candidate->OverlayVertex, *Candidate->OverlayPixel, "OverlayDepthTrianglePipeline", EPrimitiveTopology::TriangleList, true);
        Candidate->OverlayTopLinePipeline = CreateOverlayPipeline(Device, *Candidate->OverlayVertex, *Candidate->OverlayPixel, "OverlayTopLinePipeline", EPrimitiveTopology::LineList, false);
        Candidate->OverlayTopTrianglePipeline = CreateOverlayPipeline(Device, *Candidate->OverlayVertex, *Candidate->OverlayPixel, "OverlayTopTrianglePipeline", EPrimitiveTopology::TriangleList, false);
        if (!Candidate->OverlayDepthLinePipeline || !Candidate->OverlayDepthTrianglePipeline ||
            !Candidate->OverlayTopLinePipeline || !Candidate->OverlayTopTrianglePipeline)
        {
            return false;
        }
        Candidate->bOverlayEnabled = true;
    }
    const bool bAnySkyShaderProvided = !Shaders.SkyPassVertex.Code.IsEmpty() || !Shaders.SkyPassPixel.Code.IsEmpty() ||
                                       !Shaders.SkyEnvBakePixel.Code.IsEmpty() || !Shaders.IBLConvolvePixel.Code.IsEmpty() ||
                                       !Shaders.BRDFLUTPixel.Code.IsEmpty();
    FBasePassIBLSlotViews SlotIBLViews[FRenderFrameScheduler::FrameSlotCount];
    const FBasePassIBLSlotViews* SlotIBLViewsPtr = nullptr;
    if (bAnySkyShaderProvided)
    {
        Candidate->SkyPassVertex = CreateShader(Device, EShaderStage::Vertex, Shaders.SkyPassVertex);
        Candidate->SkyPassPixel = CreateShader(Device, EShaderStage::Pixel, Shaders.SkyPassPixel);
        Candidate->SkyEnvBakePixel = CreateShader(Device, EShaderStage::Pixel, Shaders.SkyEnvBakePixel);
        Candidate->IBLConvolvePixel = CreateShader(Device, EShaderStage::Pixel, Shaders.IBLConvolvePixel);
        Candidate->BRDFLUTPixel = CreateShader(Device, EShaderStage::Pixel, Shaders.BRDFLUTPixel);
        if (!Candidate->SkyPassVertex || !Candidate->SkyPassPixel || !Candidate->SkyEnvBakePixel ||
            !Candidate->IBLConvolvePixel || !Candidate->BRDFLUTPixel)
        {
            return false;
        }
        FSkyEnvironmentShaders SkyShaders;
        SkyShaders.FullscreenVertex = Candidate->PostProcessVertex.Get();
        SkyShaders.SkyPassVertex = Candidate->SkyPassVertex.Get();
        SkyShaders.SkyPassPixel = Candidate->SkyPassPixel.Get();
        SkyShaders.SkyEnvBakePixel = Candidate->SkyEnvBakePixel.Get();
        SkyShaders.IBLConvolvePixel = Candidate->IBLConvolvePixel.Get();
        SkyShaders.BRDFLUTPixel = Candidate->BRDFLUTPixel.Get();
        if (!Candidate->SkyEnvironment.Initialize(Device, SkyShaders))
        {
            return false;
        }
        Candidate->SkyEnvironment.GetBasePassIBLSlotViews(SlotIBLViews);
        SlotIBLViewsPtr = SlotIBLViews;
        Candidate->bSkyEnabled = true;
    }
    if (!Candidate->ShadowMaps.Initialize(Device, Candidate->ShadowDepthVertex.Get(), SlotIBLViewsPtr))
    {
        return false;
    }
    if (Candidate->CreateBasePass(Shaders.BasePassPixel, Candidate->BasePass) != EBasePassPixelShaderInstallResult::Success)
    {
        return false;
    }
    Candidate->Targets = Candidate->CreateTargets(Target);
    if (!Candidate->Targets)
    {
        return false;
    }
    Candidate->Graph.Initialize();
    State = std::move(Candidate);
    return true;
}

bool FSceneRenderer::InitializeAssetProvider(FRenderAssetProvider& Provider) const noexcept
{
    return State && Provider.Initialize(&State->Device, State->MaterialLayout.Get());
}

FSceneRenderTargetDesc FSceneRenderer::GetTargetDesc() const noexcept
{
    return State ? State->Targets->Target : FSceneRenderTargetDesc{};
}

FSceneRenderTargetDesc FSceneRenderer::GetViewportDesc() const noexcept
{
    if (!State || !State->Targets)
    {
        return {};
    }
    FSceneRenderTargetDesc Desc = State->Targets->Target;
    if (State->bCanvasEnabled)
    {
        Desc.Format = ViewportColorFormat;
    }
    return Desc;
}

FRHITextureView* FSceneRenderer::GetViewportTextureView() const noexcept
{
    return (State && State->Targets) ? State->Targets->ViewportColorView.Get() : nullptr;
}

bool FSceneRenderer::Resize(FRenderFrameScheduler& Scheduler, const FSceneRenderTargetDesc& InTarget)
{
    if (!State)
    {
        return false;
    }
    const FSceneRenderTargetDesc& Current = State->Targets->Target;
    if (!State->bCanvasEnabled && Current.Width == InTarget.Width && Current.Height == InTarget.Height && Current.Format == InTarget.Format)
    {
        return true;
    }
    if (State->bCanvasEnabled && State->CanvasSwapchainFormat == InTarget.Format && Current.Format == InTarget.Format)
    {
        return true;
    }
    UniquePtr<FRHIPipeline_Graphics> CandidateCanvasPipeline;
    if (State->bCanvasEnabled && State->CanvasSwapchainFormat != InTarget.Format)
    {
        CandidateCanvasPipeline = CreateCanvasPipeline(State->Device, *State->CanvasVertex, *State->CanvasPixel, *State->CanvasLayout, InTarget.Format);
        if (!CandidateCanvasPipeline)
        {
            return false;
        }
    }
    const FSceneRenderTargetDesc Target = State->bCanvasEnabled ? FSceneRenderTargetDesc{Current.Width, Current.Height, InTarget.Format} : InTarget;
    auto Candidate = State->CreateTargets(Target);
    if (!Candidate)
    {
        return false;
    }
    Scheduler.WaitForAllFrames();
    if (State->bCanvasEnabled)
    {
        State->ClearCanvasBindGroups();
        if (CandidateCanvasPipeline)
        {
            State->CanvasPipeline = std::move(CandidateCanvasPipeline);
            State->CanvasSwapchainFormat = Target.Format;
        }
    }
    State->Targets = std::move(Candidate);
    return true;
}

bool FSceneRenderer::ResizeViewport(FRenderFrameScheduler& Scheduler, const uint32 Width, const uint32 Height)
{
    if (!State || !State->bCanvasEnabled || Width == 0 || Height == 0)
    {
        return false;
    }
    const FSceneRenderTargetDesc& Current = State->Targets->Target;
    if (Current.Width == Width && Current.Height == Height)
    {
        return true;
    }
    const FSceneRenderTargetDesc Next{Width, Height, Current.Format};
    auto Candidate = State->CreateTargets(Next);
    if (!Candidate)
    {
        return false;
    }
    Scheduler.WaitForAllFrames();
    State->ClearCanvasBindGroups();
    State->Targets = std::move(Candidate);
    return true;
}

void FSceneRenderer::InvalidateCanvasTextureCache(FRenderFrameScheduler& Scheduler) noexcept
{
    if (!State || !State->bCanvasEnabled)
    {
        return;
    }
    Scheduler.WaitForAllFrames();
    State->ClearCanvasBindGroups();
}

EBasePassPixelShaderInstallResult FSceneRenderer::InstallBasePassPixelShader(FRenderFrameScheduler& Scheduler, const FSceneShaderBytecode& Bytecode)
{
    using EResult = EBasePassPixelShaderInstallResult;
    if (!State || (State->FrameScheduler != nullptr && State->FrameScheduler != &Scheduler) ||
        !Scheduler.IsAtFrameBoundaryFor(State->Device))
    {
        return EResult::InvalidArguments;
    }
    UniquePtr<FBasePassShaderPipeline> Candidate;
    const EResult Created = State->CreateBasePass(Bytecode, Candidate);
    if (Created != EResult::Success)
    {
        return Created;
    }
    Scheduler.WaitForAllFrames();
    if (!Scheduler.IsAtFrameBoundaryFor(State->Device))
    {
        return EResult::FrameRetirementFailed;
    }
    State->BasePass = std::move(Candidate);
    return EResult::Success;
}

ERenderFrameRecordResult FSceneRenderer::RecordFrame(FRenderFrameScope& Frame, FRHISwapchain& Swapchain, const FRenderScene& Scene)
{
    if (!State || Frame.Scheduler == nullptr || Frame.Scheduler->Device != &State->Device ||
        (State->FrameScheduler != nullptr && State->FrameScheduler != Frame.Scheduler))
    {
        return ERenderFrameRecordResult::InvalidArguments;
    }
    State->FrameScheduler = Frame.Scheduler;
    const FSceneTargets& Targets = *State->Targets;
    if (State->bSkyEnabled && !State->SkyEnvironment.PrepareAndBakeSlot(Frame.GetSlotIndex(), Scene))
    {
        return ERenderFrameRecordResult::Error;
    }
    FDirectionalShadowFrame ShadowFrame;
    if (!State->ShadowMaps.PrepareFrame(Frame.GetSlotIndex(), Scene, ShadowFrame, State->bSkyEnabled))
    {
        return ERenderFrameRecordResult::Error;
    }
    FSkyPassResources SkyResources;
    bool bUseSkyPass = false;
    if (State->bSkyEnabled && Scene.bHasSkyAtmosphere)
    {
        bUseSkyPass = State->SkyEnvironment.BuildSkyPassResources(
            Frame.GetSlotIndex(), Targets.Color.Get(), Targets.ColorView.Get(),
            Targets.Depth.Get(), Targets.DepthView.Get(), SkyResources);
    }
    FDirectionalShadowPass ShadowPass(ShadowFrame);
    FSkyPass SkyPass(SkyResources);
    FSceneRenderPipelineDesc Desc;
    Desc.ShadowPass = &ShadowPass;
    Desc.BasePassResources.SceneColorTexture = Targets.Color.Get();
    Desc.BasePassResources.SceneColorView = Targets.ColorView.Get();
    Desc.BasePassResources.SceneDepthTexture = Targets.Depth.Get();
    Desc.BasePassResources.SceneDepthView = Targets.DepthView.Get();
    Desc.BasePassResources.Pipeline = State->BasePass->Pipeline.Get();
    Desc.BasePassResources.View = ShadowFrame.View;
    if (!State->MaterialSlots[Frame.GetSlotIndex()].Prepare(State->Device, Scene, Desc.BasePassResources))
    {
        return ERenderFrameRecordResult::Error;
    }
    Desc.SkyPass = bUseSkyPass ? &SkyPass : nullptr;
    Desc.PostProcessResources.SceneColorTexture = Targets.Color.Get();
    Desc.PostProcessResources.SceneColorView = Targets.ColorView.Get();
    Desc.PostProcessResources.BackBufferView = Frame.GetBackBufferView();
    Desc.PostProcessResources.Pipeline = Targets.PostProcessPipeline.Get();
    Desc.PostProcessResources.BindGroup = Targets.PostProcessBinding.Get();
    FSceneRenderPipeline Pipeline(Desc);

    FRendererFrameContext Context;
    Context.FrameIndex = Frame.GetFrameIndex();
    Context.Device = &State->Device;
    Context.Swapchain = &Swapchain;
    Context.CommandList = Frame.GetCommandList();
    Context.FrameScope = &Frame;
    Context.ViewFamily.PrimarySwapchain = &Swapchain;
    Context.Pipeline = &Pipeline;
    return State->Graph.RenderFrame(Context, &Scene);
}

ERenderFrameRecordResult FSceneRenderer::RecordFrameWithCanvas(FRenderFrameScope& Frame, FRHISwapchain& Swapchain, const FRenderScene& Scene,
                                                                 const FCanvasDrawList& Canvas, const FOverlayDrawList* const Overlay)
{
    if (!State || !State->bCanvasEnabled || !State->CanvasPipeline || !State->Targets || !State->Targets->ViewportColor ||
        !State->Targets->ViewportColorView || !State->Targets->ViewportPostProcessPipeline || Frame.Scheduler == nullptr ||
        Frame.Scheduler->Device != &State->Device || (State->FrameScheduler != nullptr && State->FrameScheduler != Frame.Scheduler))
    {
        return ERenderFrameRecordResult::InvalidArguments;
    }
    State->FrameScheduler = Frame.Scheduler;
    const FSceneTargets& Targets = *State->Targets;
    if (State->bSkyEnabled && !State->SkyEnvironment.PrepareAndBakeSlot(Frame.GetSlotIndex(), Scene))
    {
        return ERenderFrameRecordResult::Error;
    }
    FDirectionalShadowFrame ShadowFrame;
    if (!State->ShadowMaps.PrepareFrame(Frame.GetSlotIndex(), Scene, ShadowFrame, State->bSkyEnabled))
    {
        return ERenderFrameRecordResult::Error;
    }

    FCanvasFrameSlot& CanvasSlot = State->CanvasSlots[Frame.GetSlotIndex() % FState::CanvasSlotCount];
    const uint64 VertexBytes = Canvas.Vertices.Size() * sizeof(FCanvasVertex);
    const uint64 IndexBytes = Canvas.Indices.Size() * sizeof(uint16);
    if (!Canvas.Commands.IsEmpty())
    {
        if (!State->EnsureCanvasSlotBuffers(CanvasSlot, VertexBytes, IndexBytes))
        {
            return ERenderFrameRecordResult::Error;
        }
        if (VertexBytes > 0)
        {
            void* const Mapped = CanvasSlot.VertexBuffer->Map(0, VertexBytes);
            if (Mapped == nullptr)
            {
                return ERenderFrameRecordResult::Error;
            }
            std::memcpy(Mapped, Canvas.Vertices.Data(), static_cast<std::size_t>(VertexBytes));
            CanvasSlot.VertexBuffer->Unmap();
        }
        if (IndexBytes > 0)
        {
            void* const Mapped = CanvasSlot.IndexBuffer->Map(0, IndexBytes);
            if (Mapped == nullptr)
            {
                return ERenderFrameRecordResult::Error;
            }
            std::memcpy(Mapped, Canvas.Indices.Data(), static_cast<std::size_t>(IndexBytes));
            CanvasSlot.IndexBuffer->Unmap();
        }
    }

    CanvasSlot.ResolvedBindGroups.Clear();
    if (!Canvas.Commands.IsEmpty())
    {
        if (!CanvasSlot.ResolvedBindGroups.TryReserve(Canvas.Commands.Size()))
        {
            return ERenderFrameRecordResult::Error;
        }
        for (const FCanvasDrawCommand& Command : Canvas.Commands)
        {
            FRHIBindGroup* const Group = State->ResolveCanvasBindGroup(CanvasSlot, Command.TextureView);
            if (!CanvasSlot.ResolvedBindGroups.TryPushBack(Group))
            {
                return ERenderFrameRecordResult::Error;
            }
        }
    }

    FOverlayPassResources OverlayResources;
    bool bUseOverlayPass = false;
    if (Overlay != nullptr && !Overlay->IsEmpty() && State->bOverlayEnabled && !Scene.Cameras.IsEmpty())
    {
        const std::size_t TotalOverlayVertices = Overlay->GetTotalVertexCount();
        const uint64 OverlayBytes = static_cast<uint64>(TotalOverlayVertices) * sizeof(FOverlayVertex);
        if (!State->EnsureOverlaySlotBuffer(CanvasSlot, OverlayBytes))
        {
            return ERenderFrameRecordResult::Error;
        }
        auto* const Mapped = static_cast<FOverlayVertex*>(CanvasSlot.OverlayVertexBuffer->Map(0, OverlayBytes));
        if (Mapped == nullptr)
        {
            return ERenderFrameRecordResult::Error;
        }
        uint32 WriteOffset = 0;
        auto PackVertices = [&](const Array<FOverlayVertex>& Source, uint32& OutOffset, uint32& OutCount) {
            OutOffset = WriteOffset;
            OutCount = static_cast<uint32>(Source.Size());
            if (OutCount > 0)
            {
                std::memcpy(Mapped + WriteOffset, Source.Data(), static_cast<std::size_t>(OutCount) * sizeof(FOverlayVertex));
                WriteOffset += OutCount;
            }
        };
        PackVertices(Overlay->DepthLines, OverlayResources.DepthLineVertexOffset, OverlayResources.DepthLineVertexCount);
        PackVertices(Overlay->DepthTriangles, OverlayResources.DepthTriangleVertexOffset, OverlayResources.DepthTriangleVertexCount);
        PackVertices(Overlay->TopLines, OverlayResources.TopLineVertexOffset, OverlayResources.TopLineVertexCount);
        PackVertices(Overlay->TopTriangles, OverlayResources.TopTriangleVertexOffset, OverlayResources.TopTriangleVertexCount);
        CanvasSlot.OverlayVertexBuffer->Unmap();

        OverlayResources.ColorTexture = Targets.ViewportColor.Get();
        OverlayResources.ColorView = Targets.ViewportColorView.Get();
        OverlayResources.DepthTexture = Targets.Depth.Get();
        OverlayResources.DepthView = Targets.DepthView.Get();
        OverlayResources.DepthLinePipeline = State->OverlayDepthLinePipeline.Get();
        OverlayResources.DepthTrianglePipeline = State->OverlayDepthTrianglePipeline.Get();
        OverlayResources.TopLinePipeline = State->OverlayTopLinePipeline.Get();
        OverlayResources.TopTrianglePipeline = State->OverlayTopTrianglePipeline.Get();
        OverlayResources.VertexBuffer = CanvasSlot.OverlayVertexBuffer.Get();
        OverlayResources.ViewProjection = Scene.Cameras[0].ViewProjection;
        OverlayResources.TargetResourceName = "ViewportColor";
        bUseOverlayPass = FOverlayPass::IsConfigurationValid(OverlayResources);
    }

    FSkyPassResources SkyResources;
    bool bUseSkyPass = false;
    if (State->bSkyEnabled && Scene.bHasSkyAtmosphere)
    {
        bUseSkyPass = State->SkyEnvironment.BuildSkyPassResources(
            Frame.GetSlotIndex(), Targets.Color.Get(), Targets.ColorView.Get(),
            Targets.Depth.Get(), Targets.DepthView.Get(), SkyResources);
    }

    FDirectionalShadowPass ShadowPass(ShadowFrame);
    FSkyPass SkyPass(SkyResources);
    FOverlayPass OverlayPass(OverlayResources);
    FCanvasPassResources CanvasResources;
    CanvasResources.BackBufferView = Frame.GetBackBufferView();
    CanvasResources.SampledViewportTexture = Targets.ViewportColor.Get();
    CanvasResources.Pipeline = State->CanvasPipeline.Get();
    CanvasResources.VertexBuffer = CanvasSlot.VertexBuffer.Get();
    CanvasResources.IndexBuffer = CanvasSlot.IndexBuffer.Get();
    CanvasResources.DrawList = &Canvas;
    CanvasResources.CommandBindGroups = CanvasSlot.ResolvedBindGroups.AsSpan();
    FCanvasPass CanvasPass(CanvasResources);

    FSceneRenderPipelineDesc Desc;
    Desc.ShadowPass = &ShadowPass;
    Desc.BasePassResources.SceneColorTexture = Targets.Color.Get();
    Desc.BasePassResources.SceneColorView = Targets.ColorView.Get();
    Desc.BasePassResources.SceneDepthTexture = Targets.Depth.Get();
    Desc.BasePassResources.SceneDepthView = Targets.DepthView.Get();
    Desc.BasePassResources.Pipeline = State->BasePass->Pipeline.Get();
    Desc.BasePassResources.View = ShadowFrame.View;
    if (!State->MaterialSlots[Frame.GetSlotIndex()].Prepare(State->Device, Scene, Desc.BasePassResources))
    {
        return ERenderFrameRecordResult::Error;
    }
    Desc.SkyPass = bUseSkyPass ? &SkyPass : nullptr;
    Desc.PostProcessResources.SceneColorTexture = Targets.Color.Get();
    Desc.PostProcessResources.SceneColorView = Targets.ColorView.Get();
    Desc.PostProcessResources.BackBufferView = Targets.ViewportColorView.Get();
    Desc.PostProcessResources.Pipeline = Targets.ViewportPostProcessPipeline.Get();
    Desc.PostProcessResources.BindGroup = Targets.PostProcessBinding.Get();
    Desc.PostProcessResources.OutputResourceName = "ViewportColor";
    Desc.PostProcessResources.bMarkOutput = false;
    Desc.OverlayPass = bUseOverlayPass ? &OverlayPass : nullptr;
    Desc.CanvasPass = &CanvasPass;
    FSceneRenderPipeline Pipeline(Desc);

    FRendererFrameContext Context;
    Context.FrameIndex = Frame.GetFrameIndex();
    Context.Device = &State->Device;
    Context.Swapchain = &Swapchain;
    Context.CommandList = Frame.GetCommandList();
    Context.FrameScope = &Frame;
    Context.ViewFamily.PrimarySwapchain = &Swapchain;
    Context.Pipeline = &Pipeline;
    return State->Graph.RenderFrame(Context, &Scene);
}

void FSceneRenderer::Shutdown() noexcept
{
    State.Reset();
}

} // namespace LE
