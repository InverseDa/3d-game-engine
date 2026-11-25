#include "Renderer/BasePass.h"

#include "Containers/HashSet.h"
#include "Execute/RFGPassContext.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandAllocator.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIQueue.h"
#include "RHI/RHISampler.h"
#include "RHI/RHISyncPrimitives.h"
#include "RHI/RHITexture.h"
#include "Renderer/RenderAssetProvider.h"
#include "Renderer/RenderGraphBuilderBridge.h"
#include "Renderer/ShaderContracts.h"
#include "Renderer/SkyPass.h"

#include <cmath>
#include <cstring>

namespace LE
{
namespace
{

constexpr float ShadowDepthBias = 0.0025f;

Math::Matrix4f BuildLightProjection(const FRenderScene& Scene) noexcept
{
    const auto& ToLight = Scene.Lights.Front().DirectionToLight;
    const Math::Vector3d Ray(-ToLight[0], -ToLight[1], -ToLight[2]);
    const Math::Vector3d UpReference = Ray[1] * Ray[1] > 0.9 ? Math::Vector3d(1.0, 0.0, 0.0) : Math::Vector3d(0.0, 1.0, 0.0);
    const Math::Vector3d Right = Math::Vector3d::Cross(UpReference, Ray).Normalized();
    const Math::Vector3d Axes[] = {Right, Math::Vector3d::Cross(Ray, Right), Ray};
    Math::Matrix4f Projection = Math::Matrix4f::Identity();

    for (std::size_t Row = 0; Row < 3; ++Row)
    {
        double Min = 0.0;
        double Max = 0.0;
        bool bFirst = true;
        for (const FRenderShadowCaster& Caster : Scene.ShadowCasters)
        {
            double Low = 0.0;
            double High = 0.0;
            for (std::size_t Axis = 0; Axis < 3; ++Axis)
            {
                const double LowSide = Axes[Row][Axis] * Caster.WorldBounds.Min[Axis];
                const double HighSide = Axes[Row][Axis] * Caster.WorldBounds.Max[Axis];
                Low += Math::Min(LowSide, HighSide);
                High += Math::Max(LowSide, HighSide);
            }
            if (bFirst || Low < Min)
            {
                Min = Low;
            }
            if (bFirst || High > Max)
            {
                Max = High;
            }
            bFirst = false;
        }

        const double Length = Max - Min;
        const double Padding = 0.1 + Length * 0.01;
        const double Span = Length + 2.0 * Padding;
        const double Scale = (Row == 0 ? 2.0 : Row == 1 ? -2.0 : 1.0) / Span;
        const double Start = Row == 0 ? -1.0 : Row == 1 ? 1.0 : 0.0;
        for (std::size_t Axis = 0; Axis < 3; ++Axis)
        {
            Projection(Row, Axis) = static_cast<float>(Axes[Row][Axis] * Scale);
        }
        Projection(Row, 3) = static_cast<float>(Start - (Min - Padding) * Scale);
    }
    return Projection;
}

bool ValidateDirectionalLight(const FRenderLightProxy& Light) noexcept
{
    const float LengthSquared = Light.DirectionToLight.LengthSquared();
    if (!Light.PrimitiveId.IsValid() || !Math::IsFinite(LengthSquared) || std::fabs(LengthSquared - 1.0f) > 1e-4f)
    {
        return false;
    }
    for (const float Component : Light.Radiance.Values)
    {
        if (!Math::IsFinite(Component) || Component < 0.0f || Component > 16.0f)
        {
            return false;
        }
    }
    return true;
}

bool TransitionFallbackIBLTextures(FRHIDevice& Device, FRHITexture* const FallbackCube, FRHITexture* const FallbackLUT) noexcept
{
    FRHIQueue* const Queue = Device.GetGraphicsQueue();
    if (Queue == nullptr)
    {
        return true;
    }
    FRHICommandAllocator* const Allocator = Device.CreateCommandAllocator(EQueueType::Graphics);
    FRHICommandList* const CmdList = Allocator != nullptr ? Device.CreateCommandList(Allocator) : nullptr;
    FRHIFence* const Fence = Device.CreateFence(false);
    if (Allocator == nullptr || CmdList == nullptr || Fence == nullptr)
    {
        RHI::DestroyResource(Fence);
        RHI::DestroyResource(CmdList);
        RHI::DestroyResource(Allocator);
        return false;
    }

    CmdList->Begin();
    FRHIBarrierBatch Batch;
    if (FallbackCube != nullptr)
    {
        FRHITextureBarrierDesc CubeBarrier;
        CubeBarrier.Texture = FallbackCube;
        CubeBarrier.BeforeState = ERHIResourceState::Undefined;
        CubeBarrier.AfterState = ERHIResourceState::ShaderResource;
        CubeBarrier.AfterShaderStage = EShaderStage::Pixel;
        CubeBarrier.BaseMipLevel = 0;
        CubeBarrier.MipCount = FallbackCube->GetDesc().MipLevels;
        CubeBarrier.BaseArrayLayer = 0;
        CubeBarrier.LayerCount = FallbackCube->GetDesc().ArrayLayers;
        Batch.TextureBarriers.PushBack(CubeBarrier);
    }
    if (FallbackLUT != nullptr)
    {
        FRHITextureBarrierDesc LutBarrier;
        LutBarrier.Texture = FallbackLUT;
        LutBarrier.BeforeState = ERHIResourceState::Undefined;
        LutBarrier.AfterState = ERHIResourceState::ShaderResource;
        LutBarrier.AfterShaderStage = EShaderStage::Pixel;
        LutBarrier.BaseMipLevel = 0;
        LutBarrier.MipCount = FallbackLUT->GetDesc().MipLevels;
        LutBarrier.BaseArrayLayer = 0;
        LutBarrier.LayerCount = FallbackLUT->GetDesc().ArrayLayers;
        Batch.TextureBarriers.PushBack(LutBarrier);
    }
    CmdList->ResourceBarriers(Batch);
    CmdList->End();

    FRHISubmitInfo Submit;
    Submit.CmdList = CmdList;
    Submit.FenceToSignal = Fence;
    const bool bSubmitted = Queue->Submit(Submit) == ERHIQueueSubmitResult::Success;
    if (bSubmitted)
    {
        Fence->Wait();
    }
    RHI::DestroyResource(Fence);
    RHI::DestroyResource(CmdList);
    RHI::DestroyResource(Allocator);
    return bSubmitted;
}

} // namespace

FDirectionalShadowMaps::~FDirectionalShadowMaps() noexcept
{
    Shutdown();
}

bool FDirectionalShadowMaps::Initialize(FRHIDevice& Device, FRHIShader* ShadowDepthVertex,
                                        const FBasePassIBLSlotViews* const SlotIBLViews) noexcept
{
    if (Layout != nullptr)
    {
        return false;
    }
    FRHIBindGroupLayoutDesc LayoutDesc;
    LayoutDesc.Name = "BasePassViewLayout";
    LayoutDesc.SetIndex = ShaderBindings::BasePassViewSet;
    LayoutDesc.Bindings.PushBack({ShaderBindings::ViewUniformsBinding, 1, ERHIBindGroupItemType::UniformBuffer, EShaderStage::Vertex | EShaderStage::Pixel});
    LayoutDesc.Bindings.PushBack({ShaderBindings::ShadowDepthBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
    LayoutDesc.Bindings.PushBack({ShaderBindings::ShadowSamplerBinding, 1, ERHIBindGroupItemType::Sampler, EShaderStage::Pixel});
    LayoutDesc.Bindings.PushBack({ShaderBindings::IBLIrradianceBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
    LayoutDesc.Bindings.PushBack({ShaderBindings::IBLPrefilteredBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
    LayoutDesc.Bindings.PushBack({ShaderBindings::IBLBRDFLUTBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
    LayoutDesc.Bindings.PushBack({ShaderBindings::IBLSamplerBinding, 1, ERHIBindGroupItemType::Sampler, EShaderStage::Pixel});
    Layout = Device.CreateBindGroupLayout(LayoutDesc);

    if (SlotIBLViews == nullptr)
    {
        // Create fallback IBL sampler BEFORE ShadowSampler so Device.LastSamplerDesc remains the shadow PCF sampler.
        FRHISamplerDesc IblSamplerDesc;
        IblSamplerDesc.Name = "FallbackIBLSampler";
        IblSamplerDesc.MinFilter = ESamplerFilter::Linear;
        IblSamplerDesc.MagFilter = ESamplerFilter::Linear;
        IblSamplerDesc.MipmapMode = ESamplerMipmapMode::Linear;
        IblSamplerDesc.AddressU = ESamplerAddressMode::ClampToEdge;
        IblSamplerDesc.AddressV = ESamplerAddressMode::ClampToEdge;
        IblSamplerDesc.AddressW = ESamplerAddressMode::ClampToEdge;
        FallbackIBLSampler = Device.CreateSampler(IblSamplerDesc);

        FRHITextureDesc CubeDesc;
        CubeDesc.Name = "FallbackIBLCube";
        CubeDesc.Width = 1;
        CubeDesc.Height = 1;
        CubeDesc.MipLevels = 1;
        CubeDesc.ArrayLayers = 6;
        CubeDesc.Format = SceneColorFormat;
        CubeDesc.bIsShaderResource = true;
        CubeDesc.bIsCubeMap = true;
        FallbackIBLCube = Device.CreateTexture(CubeDesc);
        if (FallbackIBLCube != nullptr)
        {
            FRHITextureViewDesc CubeViewDesc;
            CubeViewDesc.Texture = FallbackIBLCube;
            CubeViewDesc.Format = SceneColorFormat;
            CubeViewDesc.MipLevels = 1;
            CubeViewDesc.ArrayLayers = 6;
            CubeViewDesc.bIsCubeMap = true;
            FallbackIBLCubeView = Device.CreateTextureView(CubeViewDesc);
        }

        FRHITextureDesc LutDesc;
        LutDesc.Name = "FallbackBRDFLUT";
        LutDesc.Width = 1;
        LutDesc.Height = 1;
        LutDesc.Format = EPixelFormat::R16G16_FLOAT;
        LutDesc.bIsShaderResource = true;
        FallbackBRDFLUT = Device.CreateTexture(LutDesc);
        if (FallbackBRDFLUT != nullptr)
        {
            FRHITextureViewDesc LutViewDesc;
            LutViewDesc.Texture = FallbackBRDFLUT;
            LutViewDesc.Format = EPixelFormat::R16G16_FLOAT;
            FallbackBRDFLUTView = Device.CreateTextureView(LutViewDesc);
        }

        if (FallbackIBLSampler == nullptr || FallbackIBLCubeView == nullptr || FallbackBRDFLUTView == nullptr ||
            !TransitionFallbackIBLTextures(Device, FallbackIBLCube, FallbackBRDFLUT))
        {
            Shutdown();
            return false;
        }
    }

    FRHISamplerDesc SamplerDesc;
    SamplerDesc.Name = "ShadowDepthComparePCF";
    SamplerDesc.MinFilter = ESamplerFilter::Linear;
    SamplerDesc.MagFilter = ESamplerFilter::Linear;
    SamplerDesc.MipmapMode = ESamplerMipmapMode::Nearest;
    SamplerDesc.AddressU = ESamplerAddressMode::ClampToEdge;
    SamplerDesc.AddressV = ESamplerAddressMode::ClampToEdge;
    SamplerDesc.AddressW = ESamplerAddressMode::ClampToEdge;
    SamplerDesc.bEnableCompare = true;
    SamplerDesc.CompareFunc = ECompareFunction::LessEqual;
    Sampler = Device.CreateSampler(SamplerDesc);
    if (Layout == nullptr || Sampler == nullptr)
    {
        Shutdown();
        return false;
    }

    if (ShadowDepthVertex != nullptr)
    {
        FRHIPipelineDesc_Graphics PipelineDesc;
        PipelineDesc.Name = "ShadowDepthPipeline";
        PipelineDesc.VertexShader = ShadowDepthVertex;
        PipelineDesc.VertexBindings.PushBack({0, sizeof(FBasePassVertex), false});
        PipelineDesc.VertexAttributes.PushBack({0, 0, EPixelFormat::R32G32B32_FLOAT, offsetof(FBasePassVertex, Position)});
        PipelineDesc.RenderTargetCount = 0;
        PipelineDesc.DepthStencilFormat = SceneDepthFormat;
        PipelineDesc.DepthStencilState.bDepthTestEnable = true;
        PipelineDesc.DepthStencilState.bDepthWriteEnable = true;
        PipelineDesc.DepthStencilState.DepthFunc = ECompareFunction::Less;
        PipelineDesc.RasterizerState.CullMode = ECullMode::None;
        PipelineDesc.PushConstants.StageFlags = EShaderStage::Vertex;
        PipelineDesc.PushConstants.Size = sizeof(Math::Matrix4f);
        DepthPipeline = Device.CreateGraphicsPipeline(PipelineDesc);
        if (DepthPipeline == nullptr)
        {
            Shutdown();
            return false;
        }
    }

    for (uint32 SlotIndex = 0; SlotIndex < FRenderFrameScheduler::FrameSlotCount; ++SlotIndex)
    {
        FSlot& Slot = Slots[SlotIndex];
        FRHITextureDesc TextureDesc;
        TextureDesc.Name = "DirectionalShadowDepth";
        TextureDesc.Width = Resolution;
        TextureDesc.Height = Resolution;
        TextureDesc.Format = SceneDepthFormat;
        TextureDesc.bIsDepthStencil = true;
        TextureDesc.bIsShaderResource = true;
        Slot.View.ShadowDepthTexture = Device.CreateTexture(TextureDesc);

        FRHIBufferDesc BufferDesc;
        BufferDesc.Name = "BasePassViewUniforms";
        BufferDesc.Size = sizeof(FViewUniforms);
        BufferDesc.Usage = static_cast<uint32>(EResourceUsage::Upload);
        BufferDesc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::UniformBuffer);
        Slot.View.UniformBuffer = Device.CreateBuffer(BufferDesc);
        if (Slot.View.ShadowDepthTexture == nullptr || Slot.View.UniformBuffer == nullptr)
        {
            Shutdown();
            return false;
        }

        FRHITextureViewDesc ViewDesc;
        ViewDesc.Format = SceneDepthFormat;
        ViewDesc.Texture = Slot.View.ShadowDepthTexture;
        Slot.DepthView = Device.CreateTextureView(ViewDesc);
        if (Slot.DepthView == nullptr)
        {
            Shutdown();
            return false;
        }

        const FBasePassIBLSlotViews SlotIBL =
            SlotIBLViews != nullptr
                ? SlotIBLViews[SlotIndex]
                : FBasePassIBLSlotViews{FallbackIBLCubeView, FallbackIBLCubeView, FallbackBRDFLUTView, FallbackIBLSampler};
        if (SlotIBL.IrradianceView == nullptr || SlotIBL.PrefilteredView == nullptr ||
            SlotIBL.BRDFLUTView == nullptr || SlotIBL.IBLSampler == nullptr)
        {
            Shutdown();
            return false;
        }

        FRHIBindGroupDesc GroupDesc;
        GroupDesc.Name = "BasePassSlotView";
        GroupDesc.Layout = Layout;
        auto& ConstantItem = GroupDesc.Items.EmplaceBack();
        ConstantItem.Binding = ShaderBindings::ViewUniformsBinding;
        ConstantItem.Buffer = Slot.View.UniformBuffer;
        ConstantItem.Range = sizeof(FViewUniforms);
        auto& DepthItem = GroupDesc.Items.EmplaceBack();
        DepthItem.Binding = ShaderBindings::ShadowDepthBinding;
        DepthItem.TextureView = Slot.DepthView;
        auto& SamplerItem = GroupDesc.Items.EmplaceBack();
        SamplerItem.Binding = ShaderBindings::ShadowSamplerBinding;
        SamplerItem.Sampler = Sampler;
        auto& IrradianceItem = GroupDesc.Items.EmplaceBack();
        IrradianceItem.Binding = ShaderBindings::IBLIrradianceBinding;
        IrradianceItem.TextureView = SlotIBL.IrradianceView;
        auto& PrefilterItem = GroupDesc.Items.EmplaceBack();
        PrefilterItem.Binding = ShaderBindings::IBLPrefilteredBinding;
        PrefilterItem.TextureView = SlotIBL.PrefilteredView;
        auto& LutItem = GroupDesc.Items.EmplaceBack();
        LutItem.Binding = ShaderBindings::IBLBRDFLUTBinding;
        LutItem.TextureView = SlotIBL.BRDFLUTView;
        auto& IblSamplerItem = GroupDesc.Items.EmplaceBack();
        IblSamplerItem.Binding = ShaderBindings::IBLSamplerBinding;
        IblSamplerItem.Sampler = SlotIBL.IBLSampler;
        Slot.View.BindGroup = Device.CreateBindGroup(GroupDesc);
        if (Slot.View.BindGroup == nullptr)
        {
            Shutdown();
            return false;
        }
    }
    return true;
}

void FDirectionalShadowMaps::Shutdown() noexcept
{
    for (FSlot& Slot : Slots)
    {
        RHI::DestroyResource(Slot.View.BindGroup);
        RHI::DestroyResource(Slot.View.UniformBuffer);
        RHI::DestroyResource(Slot.DepthView);
        RHI::DestroyResource(Slot.View.ShadowDepthTexture);
        Slot = {};
    }
    RHI::DestroyResource(DepthPipeline);
    RHI::DestroyResource(FallbackBRDFLUTView);
    RHI::DestroyResource(FallbackBRDFLUT);
    RHI::DestroyResource(FallbackIBLCubeView);
    RHI::DestroyResource(FallbackIBLCube);
    RHI::DestroyResource(FallbackIBLSampler);
    RHI::DestroyResource(Sampler);
    RHI::DestroyResource(Layout);
    DepthPipeline = nullptr;
    FallbackBRDFLUTView = nullptr;
    FallbackBRDFLUT = nullptr;
    FallbackIBLCubeView = nullptr;
    FallbackIBLCube = nullptr;
    FallbackIBLSampler = nullptr;
    Sampler = nullptr;
    Layout = nullptr;
}

bool FDirectionalShadowMaps::PrepareFrame(const uint32 SlotIndex, const FRenderScene& Scene, FDirectionalShadowFrame& Out,
                                          const bool bIBLAvailable) const noexcept
{
    if (Layout == nullptr || SlotIndex >= FRenderFrameScheduler::FrameSlotCount || Scene.Cameras.Size() != 1 || Scene.Lights.Size() > 1)
    {
        return false;
    }

    const FRenderCameraProxy& Camera = Scene.Cameras.Front();
    FViewUniforms Uniforms{};
    Uniforms.ViewProjection = Camera.ViewProjection;
    Uniforms.CameraWorldPosition = Math::Vector4f(Camera.WorldPosition[0], Camera.WorldPosition[1], Camera.WorldPosition[2], 1.0f);

    const FSlot& Slot = Slots[SlotIndex];
    FDirectionalShadowFrame Candidate{Slot.View, Slot.DepthView, DepthPipeline};
    if (!Scene.Lights.IsEmpty())
    {
        const FRenderLightProxy& Light = Scene.Lights.Front();
        if (!ValidateDirectionalLight(Light))
        {
            return false;
        }
        Uniforms.LightDirectionAndEnabled = Math::Vector4f(Light.DirectionToLight[0], Light.DirectionToLight[1], Light.DirectionToLight[2], 1.0f);
        Uniforms.LightRadiance = Math::Vector4f(Light.Radiance[0], Light.Radiance[1], Light.Radiance[2], 0.0f);
        if (DepthPipeline != nullptr && !Scene.ShadowCasters.IsEmpty())
        {
            Candidate.WorldToLight = BuildLightProjection(Scene);
            Uniforms.ShadowWorldToLight = Candidate.WorldToLight;
            const float InvResolution = 1.0f / static_cast<float>(Resolution);
            Uniforms.ShadowParams = Math::Vector4f(ShadowDepthBias, InvResolution, InvResolution, 1.0f);
            Candidate.bDrawCasters = true;
        }
    }

    if (Scene.bHasSkyLight && bIBLAvailable)
    {
        const FRenderSkyLightProxy& SkyLight = Scene.SkyLight;
        const float Intensity = SkyLight.Intensity;
        if (Math::IsFinite(Intensity) && Intensity >= 0.0f &&
            Math::IsFinite(SkyLight.TintColor[0]) && SkyLight.TintColor[0] >= 0.0f &&
            Math::IsFinite(SkyLight.TintColor[1]) && SkyLight.TintColor[1] >= 0.0f &&
            Math::IsFinite(SkyLight.TintColor[2]) && SkyLight.TintColor[2] >= 0.0f)
        {
            Uniforms.SkyLightTintAndIntensity = Math::Vector4f(
                SkyLight.TintColor[0] * Intensity,
                SkyLight.TintColor[1] * Intensity,
                SkyLight.TintColor[2] * Intensity,
                1.0f);
            Uniforms.IBLParams = Math::Vector4f(
                static_cast<float>(FSkyEnvironmentBaker::PrefilterMipCount - 1u),
                0.0f, 0.0f, 0.0f);
        }
    }

    void* const Mapping = Slot.View.UniformBuffer->Map(0, sizeof(Uniforms));
    if (Mapping == nullptr)
    {
        return false;
    }
    std::memcpy(Mapping, &Uniforms, sizeof(Uniforms));
    Slot.View.UniformBuffer->Unmap();
    Out = Candidate;
    return true;
}

void FDirectionalShadowPass::Setup(FRenderPassSetupContext& Context)
{
    FRFGAccessDesc DepthWrite;
    DepthWrite.Access = ERFGAccessType::Write;
    DepthWrite.State = ERHIResourceState::DepthStencilWrite;
    DepthWrite.PipelineStage = ERFGPipelineStage::Graphics;
    const auto Shadow = Context.GraphBridge->ImportTexture("DirectionalShadowDepth", Frame.View.ShadowDepthTexture, ERHIResourceState::Undefined);
    Context.GraphBridge->Write(Context.PassHandle, Shadow, DepthWrite);
    if (!Frame.bDrawCasters || Frame.DepthPipeline == nullptr)
    {
        return;
    }

    FRFGAccessDesc VertexRead;
    VertexRead.Access = ERFGAccessType::Read;
    VertexRead.State = ERHIResourceState::VertexBuffer;
    VertexRead.ShaderStage = EShaderStage::Vertex;
    VertexRead.PipelineStage = ERFGPipelineStage::Graphics;
    FRFGAccessDesc IndexRead = VertexRead;
    IndexRead.State = ERHIResourceState::IndexBuffer;
    HashSet<const FMeshAsset*> SeenMeshes;
    for (const FRenderShadowCaster& Caster : Context.RenderScene->ShadowCasters)
    {
        if (SeenMeshes.Insert(Caster.Mesh))
        {
            const auto Vertex = Context.GraphBridge->ImportBuffer("ShadowVertex", Caster.Mesh->VertexBuffer, VertexRead.State);
            const auto Index = Context.GraphBridge->ImportBuffer("ShadowIndex", Caster.Mesh->IndexBuffer, IndexRead.State);
            Context.GraphBridge->Read(Context.PassHandle, Vertex, VertexRead);
            Context.GraphBridge->Read(Context.PassHandle, Index, IndexRead);
        }
    }
}

void FDirectionalShadowPass::Record(FRenderPassRecordContext& Context)
{
    FRHICommandList* const Commands = Context.PassContext->GetCommandList();
    if (Commands == nullptr)
    {
        return;
    }
    constexpr uint32 Size = FDirectionalShadowMaps::Resolution;
    FRHIRenderPassDesc Pass;
    Pass.RenderArea.Width = Size;
    Pass.RenderArea.Height = Size;
    Pass.bHasDepthStencil = true;
    Pass.DepthStencilAttachment.DepthStencilTarget = Frame.DepthView;
    Pass.DepthStencilAttachment.LoadOp = EAttachmentLoadOp::Clear;
    Pass.DepthStencilAttachment.StoreOp = EAttachmentStoreOp::Store;
    Pass.DepthStencilAttachment.ClearDepth = 1.0f;
    Commands->BeginRenderPass(Pass);

    FRHIViewport Viewport;
    Viewport.Width = static_cast<float>(Size);
    Viewport.Height = static_cast<float>(Size);
    Commands->SetViewport(Viewport);
    FRHIScissorRect Scissor;
    Scissor.Width = static_cast<int32>(Size);
    Scissor.Height = static_cast<int32>(Size);
    Commands->SetScissorRect(Scissor);
    if (Frame.bDrawCasters && Frame.DepthPipeline != nullptr)
    {
        Commands->SetGraphicsPipeline(Frame.DepthPipeline);
        for (const FRenderShadowCaster& Caster : Context.RenderScene->ShadowCasters)
        {
            const FMeshAsset& Mesh = *Caster.Mesh;
            const Math::Matrix4f LocalToLight = Frame.WorldToLight * Caster.LocalToWorld;
            Commands->SetVertexBuffer(0, Mesh.VertexBuffer, 0);
            Commands->SetIndexBuffer(Mesh.IndexBuffer, 0, Mesh.IndexFormat);
            Commands->SetPushConstants(EShaderStage::Vertex, &LocalToLight, sizeof(LocalToLight));
            Commands->DrawIndexed(Mesh.IndexCount, 1, 0, 0, 0);
        }
    }
    Commands->EndRenderPass();
}

} // namespace LE
