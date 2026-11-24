#include "Renderer/SceneRenderer.h"

#include "RHI/RHIBindGroup.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHISampler.h"
#include "RHI/RHIShader.h"
#include "RHI/RHITexture.h"
#include "Renderer/BasePass.h"
#include "Renderer/SceneRenderPipeline.h"
#include "Renderer/RenderAssetProvider.h"
#include "Renderer/RenderResourceOwnership.h"
#include "Renderer/Renderer.h"
#include "Renderer/ShaderContracts.h"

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

struct FSceneTargets
{
    UniquePtr<FRHITexture> Color;
    UniquePtr<FRHITexture> Depth;
    UniquePtr<FRHITextureView> ColorView;
    UniquePtr<FRHITextureView> DepthView;
    UniquePtr<FRHIBindGroup> PostProcessBinding;
    UniquePtr<FRHIPipeline_Graphics> PostProcessPipeline;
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
        Candidate->Target = Target;
        return Candidate;
    }

    FRHIDevice& Device;
    FRenderFrameScheduler* FrameScheduler = nullptr;
    UniquePtr<FRHIShader> BasePassVertex;
    UniquePtr<FRHIShader> PostProcessVertex;
    UniquePtr<FRHIShader> PostProcessPixel;
    UniquePtr<FRHIShader> ShadowDepthVertex;
    UniquePtr<FRHIBindGroupLayout> MaterialLayout;
    UniquePtr<FRHIBindGroupLayout> PostProcessLayout;
    UniquePtr<FRHISampler> PostProcessSampler;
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
    if (!Candidate->ShadowMaps.Initialize(Device, Candidate->ShadowDepthVertex.Get()))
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

bool FSceneRenderer::Resize(FRenderFrameScheduler& Scheduler, const FSceneRenderTargetDesc& Target)
{
    if (!State)
    {
        return false;
    }
    const FSceneRenderTargetDesc& Current = State->Targets->Target;
    if (Current.Width == Target.Width && Current.Height == Target.Height && Current.Format == Target.Format)
    {
        return true;
    }
    auto Candidate = State->CreateTargets(Target);
    if (!Candidate)
    {
        return false;
    }
    Scheduler.WaitForAllFrames();
    State->Targets = std::move(Candidate);
    return true;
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
    FDirectionalShadowFrame ShadowFrame;
    if (!State->ShadowMaps.PrepareFrame(Frame.GetSlotIndex(), Scene, ShadowFrame))
    {
        return ERenderFrameRecordResult::Error;
    }
    FDirectionalShadowPass ShadowPass(ShadowFrame);
    FSceneRenderPipelineDesc Desc;
    Desc.ShadowPass = &ShadowPass;
    Desc.BasePassResources.SceneColorTexture = Targets.Color.Get();
    Desc.BasePassResources.SceneColorView = Targets.ColorView.Get();
    Desc.BasePassResources.SceneDepthTexture = Targets.Depth.Get();
    Desc.BasePassResources.SceneDepthView = Targets.DepthView.Get();
    Desc.BasePassResources.Pipeline = State->BasePass->Pipeline.Get();
    Desc.BasePassResources.View = ShadowFrame.View;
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

void FSceneRenderer::Shutdown() noexcept
{
    State.Reset();
}

} // namespace LE
