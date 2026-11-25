#include "Renderer/SkyPass.h"

#include "Execute/RFGPassContext.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandAllocator.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHIQueue.h"
#include "RHI/RHISampler.h"
#include "RHI/RHIShader.h"
#include "RHI/RHISyncPrimitives.h"
#include "RHI/RHITexture.h"
#include "Renderer/RenderGraphBuilderBridge.h"
#include "Renderer/ShaderContracts.h"

#include <cmath>
#include <cstring>

namespace LE
{
namespace
{

constexpr float FloatEpsilon = 1.0e-5f;

bool NearlyEqualFloat(const float Left, const float Right) noexcept
{
    return std::fabs(Left - Right) <= FloatEpsilon;
}

bool NearlyEqualVec3(const Math::Vector3f& Left, const Math::Vector3f& Right) noexcept
{
    return NearlyEqualFloat(Left[0], Right[0]) && NearlyEqualFloat(Left[1], Right[1]) && NearlyEqualFloat(Left[2], Right[2]);
}

Math::Matrix4f BuildSkyRayInvViewProj(const FRenderCameraProxy& Camera) noexcept
{
    const float P00 = Camera.Projection(0, 0);
    const float P11 = Camera.Projection(1, 1);
    const float InvP00 = (Math::IsFinite(P00) && std::fabs(P00) > 1.0e-6f) ? (1.0f / P00) : 1.0f;
    const float InvP11 = (Math::IsFinite(P11) && std::fabs(P11) > 1.0e-6f) ? (1.0f / P11) : -1.0f;

    // Camera.View has orthonormal 3x3 rotation R in its upper-left block.
    // Its transpose R^T maps view-space rays (ClipX/P00, ClipY/P11, -1) to world space.
    Math::Matrix4f Result = Math::Matrix4f::Identity();
    for (std::size_t Row = 0; Row < 3; ++Row)
    {
        Result(Row, 0) = Camera.View(0, Row) * InvP00;
        Result(Row, 1) = Camera.View(1, Row) * InvP11;
        Result(Row, 2) = 0.0f;
        Result(Row, 3) = -Camera.View(2, Row);
    }
    Result(3, 0) = 0.0f;
    Result(3, 1) = 0.0f;
    Result(3, 2) = 0.0f;
    Result(3, 3) = 1.0f;
    return Result;
}

void EmitFullTextureBarrier(FRHICommandList& CommandList, FRHITexture* const Texture,
                            const ERHIResourceState Before, const ERHIResourceState After,
                            const EShaderStage AfterStage = EShaderStage::None) noexcept
{
    if (Texture == nullptr)
    {
        return;
    }
    const FRHITextureDesc& Desc = Texture->GetDesc();
    FRHIBarrierBatch Batch;
    FRHITextureBarrierDesc Barrier;
    Barrier.Texture = Texture;
    Barrier.BeforeState = Before;
    Barrier.AfterState = After;
    Barrier.AfterShaderStage = AfterStage;
    Barrier.BaseMipLevel = 0;
    Barrier.MipCount = Desc.MipLevels;
    Barrier.BaseArrayLayer = 0;
    Barrier.LayerCount = Desc.ArrayLayers;
    Batch.TextureBarriers.PushBack(Barrier);
    CommandList.ResourceBarriers(Batch);
}

bool IsSkyPipelineValid(const FRHIPipeline_Graphics& Pipeline) noexcept
{
    const FRHIPipelineDesc_Graphics& Desc = Pipeline.GetDesc();
    return Desc.RenderTargetCount == 1 && Desc.RenderTargetFormats[0] == SceneColorFormat &&
           Desc.DepthStencilFormat == SceneDepthFormat && !Desc.BlendState.bEnable &&
           Desc.DepthStencilState.bDepthTestEnable && !Desc.DepthStencilState.bDepthWriteEnable &&
           Desc.DepthStencilState.DepthFunc == ECompareFunction::LessEqual &&
           Desc.BindGroupLayouts.Size() == 1 && Desc.BindGroupLayouts[ShaderBindings::SkySet] != nullptr;
}

bool IsSkyBindingValid(const FSkyPassResources& Resources) noexcept
{
    if (Resources.UniformBuffer == nullptr || Resources.BindGroup == nullptr ||
        Resources.UniformBuffer->GetDesc().Size != sizeof(FSkyUniforms) ||
        (Resources.UniformBuffer->GetDesc().UsageFlag & static_cast<uint32>(EBufferUsageFlags::UniformBuffer)) == 0)
    {
        return false;
    }
    const auto& Group = Resources.BindGroup->GetDesc();
    if (Group.Layout == nullptr || Group.Layout != Resources.Pipeline->GetDesc().BindGroupLayouts[ShaderBindings::SkySet] ||
        Group.Items.Size() != 1)
    {
        return false;
    }
    const auto& Layout = Group.Layout->GetDesc();
    if (Layout.SetIndex != ShaderBindings::SkySet || Layout.Bindings.Size() != 1)
    {
        return false;
    }
    const auto& Binding = Layout.Bindings[0];
    const auto& Item = Group.Items[0];
    return Binding.Binding == ShaderBindings::SkyUniformsBinding && Binding.Count == 1 &&
           Binding.Type == ERHIBindGroupItemType::UniformBuffer && Binding.StageFlags == EShaderStage::Pixel &&
           Item.Binding == ShaderBindings::SkyUniformsBinding && Item.Buffer == Resources.UniformBuffer &&
           Item.Offset == 0 && Item.Range == sizeof(FSkyUniforms);
}

} // namespace

FSkyPass::FSkyPass(const FSkyPassResources& InResources) noexcept : Resources(InResources) {}

bool FSkyPass::IsConfigurationValid(const FSkyPassResources& Resources) noexcept
{
    if (Resources.SceneColorTexture == nullptr || Resources.SceneColorView == nullptr ||
        Resources.SceneDepthTexture == nullptr || Resources.SceneDepthView == nullptr ||
        Resources.SceneColorView->GetTexture() != Resources.SceneColorTexture ||
        Resources.SceneDepthView->GetTexture() != Resources.SceneDepthTexture ||
        Resources.Pipeline == nullptr)
    {
        return false;
    }
    const FRHITextureDesc& Color = Resources.SceneColorTexture->GetDesc();
    const FRHITextureDesc& Depth = Resources.SceneDepthTexture->GetDesc();
    const FRHITextureViewDesc& ColorView = Resources.SceneColorView->GetDesc();
    const FRHITextureViewDesc& DepthView = Resources.SceneDepthView->GetDesc();
    if (Color.Width == 0 || Color.Height == 0 || Color.Width != Depth.Width || Color.Height != Depth.Height ||
        Color.Format != SceneColorFormat || Depth.Format != SceneDepthFormat ||
        ColorView.Format != SceneColorFormat || DepthView.Format != SceneDepthFormat ||
        !Color.bIsRenderTarget || !Depth.bIsDepthStencil)
    {
        return false;
    }
    return IsSkyPipelineValid(*Resources.Pipeline) && IsSkyBindingValid(Resources);
}

const char* FSkyPass::GetPassName() const
{
    return "SkyPass";
}

ERFGQueueType FSkyPass::GetQueueType() const
{
    return ERFGQueueType::Graphics;
}

void FSkyPass::Setup(FRenderPassSetupContext& Context)
{
    if (Context.GraphBridge == nullptr || !IsConfigurationValid(Resources))
    {
        return;
    }

    const FRFGResourceHandle SceneColor = Context.GraphBridge->ImportTexture("SceneColor", Resources.SceneColorTexture, ERHIResourceState::Undefined);
    const FRFGResourceHandle SceneDepth = Context.GraphBridge->ImportTexture("Depth", Resources.SceneDepthTexture, ERHIResourceState::Undefined);
    const FRFGResourceHandle SkyUniforms = Context.GraphBridge->ImportBuffer("SkyUniforms", Resources.UniformBuffer, ERHIResourceState::ConstantBuffer);

    FRFGAccessDesc ColorWrite;
    ColorWrite.Access = ERFGAccessType::Write;
    ColorWrite.State = ERHIResourceState::RenderTarget;
    ColorWrite.PipelineStage = ERFGPipelineStage::Graphics;
    Context.GraphBridge->Write(Context.PassHandle, SceneColor, ColorWrite);

    // Keep Depth in DepthStencilAttachment layout to match BasePass and dynamic rendering.
    FRFGAccessDesc DepthRead;
    DepthRead.Access = ERFGAccessType::Read;
    DepthRead.State = ERHIResourceState::DepthStencilWrite;
    DepthRead.PipelineStage = ERFGPipelineStage::Graphics;
    Context.GraphBridge->Read(Context.PassHandle, SceneDepth, DepthRead);

    FRFGAccessDesc UniformRead;
    UniformRead.Access = ERFGAccessType::Read;
    UniformRead.State = ERHIResourceState::ConstantBuffer;
    UniformRead.ShaderStage = EShaderStage::Pixel;
    UniformRead.PipelineStage = ERFGPipelineStage::Graphics;
    Context.GraphBridge->Read(Context.PassHandle, SkyUniforms, UniformRead);
}

void FSkyPass::Record(FRenderPassRecordContext& Context)
{
    if (Context.PassContext == nullptr || !IsConfigurationValid(Resources))
    {
        return;
    }
    FRHICommandList* const CommandList = Context.PassContext->GetCommandList();
    if (CommandList == nullptr)
    {
        return;
    }

    CommandList->SetGraphicsPipeline(Resources.Pipeline);

    const FRHITextureDesc& ColorDesc = Resources.SceneColorTexture->GetDesc();
    FRHIRenderPassDesc RenderPass;
    RenderPass.RenderArea.Width = ColorDesc.Width;
    RenderPass.RenderArea.Height = ColorDesc.Height;
    RenderPass.ColorAttachmentCount = 1;
    RenderPass.ColorAttachments[0].RenderTarget = Resources.SceneColorView;
    RenderPass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Load;
    RenderPass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
    RenderPass.bHasDepthStencil = true;
    RenderPass.DepthStencilAttachment.DepthStencilTarget = Resources.SceneDepthView;
    RenderPass.DepthStencilAttachment.LoadOp = EAttachmentLoadOp::Load;
    RenderPass.DepthStencilAttachment.StoreOp = EAttachmentStoreOp::Store;
    CommandList->BeginRenderPass(RenderPass);

    FRHIViewport Viewport;
    Viewport.Width = static_cast<float>(ColorDesc.Width);
    Viewport.Height = static_cast<float>(ColorDesc.Height);
    CommandList->SetViewport(Viewport);
    FRHIScissorRect Scissor;
    Scissor.Width = static_cast<int32>(ColorDesc.Width);
    Scissor.Height = static_cast<int32>(ColorDesc.Height);
    CommandList->SetScissorRect(Scissor);

    CommandList->SetBindGroup(ShaderBindings::SkySet, Resources.BindGroup);
    CommandList->Draw(3, 1, 0);
    CommandList->EndRenderPass();
}

bool FSkyEnvironmentBaker::FEnvironmentBakeKey::operator==(const FEnvironmentBakeKey& Other) const noexcept
{
    return bHasSkyAtmosphere == Other.bHasSkyAtmosphere &&
           bHasSun == Other.bHasSun &&
           NearlyEqualVec3(SunDirection, Other.SunDirection) &&
           NearlyEqualVec3(SunRadiance, Other.SunRadiance) &&
           NearlyEqualVec3(RayleighScattering, Other.RayleighScattering) &&
           NearlyEqualVec3(MieScattering, Other.MieScattering) &&
           NearlyEqualVec3(GroundAlbedo, Other.GroundAlbedo) &&
           NearlyEqualFloat(MieAnisotropy, Other.MieAnisotropy) &&
           NearlyEqualFloat(AtmosphereHeightKm, Other.AtmosphereHeightKm) &&
           NearlyEqualFloat(SunDiscIntensity, Other.SunDiscIntensity) &&
           NearlyEqualFloat(SkyLuminanceFactor, Other.SkyLuminanceFactor) &&
           SourceMode == Other.SourceMode &&
           NearlyEqualVec3(TintColor, Other.TintColor) &&
           NearlyEqualFloat(LowerHemisphereLuminance, Other.LowerHemisphereLuminance);
}

FSkyEnvironmentBaker::~FSkyEnvironmentBaker() noexcept
{
    Shutdown();
}

FSkyEnvironmentBaker::FEnvironmentBakeKey FSkyEnvironmentBaker::BuildBakeKey(const FRenderScene& Scene) noexcept
{
    FEnvironmentBakeKey Key;
    Key.bHasSkyAtmosphere = Scene.bHasSkyAtmosphere;
    if (!Scene.Lights.IsEmpty())
    {
        Key.bHasSun = true;
        Key.SunDirection = Scene.Lights.Front().DirectionToLight;
        Key.SunRadiance = Scene.Lights.Front().Radiance;
    }
    if (Scene.bHasSkyAtmosphere)
    {
        Key.RayleighScattering = Scene.SkyAtmosphere.RayleighScattering;
        Key.MieScattering = Scene.SkyAtmosphere.MieScattering;
        Key.GroundAlbedo = Scene.SkyAtmosphere.GroundAlbedo;
        Key.MieAnisotropy = Scene.SkyAtmosphere.MieAnisotropy;
        Key.AtmosphereHeightKm = Scene.SkyAtmosphere.AtmosphereHeightKm;
        Key.SunDiscIntensity = Scene.SkyAtmosphere.SunDiscIntensity;
        Key.SkyLuminanceFactor = Scene.SkyAtmosphere.SkyLuminanceFactor;
    }
    if (Scene.bHasSkyLight)
    {
        Key.SourceMode = Scene.SkyLight.SourceMode;
        Key.TintColor = Scene.SkyLight.TintColor;
        Key.LowerHemisphereLuminance = Scene.SkyLight.LowerHemisphereLuminance;
    }
    return Key;
}

bool FSkyEnvironmentBaker::Initialize(FRHIDevice& InDevice, const FSkyEnvironmentShaders& Shaders) noexcept
{
    if (SkyLayout != nullptr || Shaders.FullscreenVertex == nullptr || Shaders.SkyPassVertex == nullptr ||
        Shaders.SkyPassPixel == nullptr || Shaders.SkyEnvBakePixel == nullptr ||
        Shaders.IBLConvolvePixel == nullptr || Shaders.BRDFLUTPixel == nullptr)
    {
        return false;
    }

    Device = &InDevice;

    FRHIBindGroupLayoutDesc SkyLayoutDesc;
    SkyLayoutDesc.Name = "SkyUniformLayout";
    SkyLayoutDesc.SetIndex = ShaderBindings::SkySet;
    SkyLayoutDesc.Bindings.PushBack({ShaderBindings::SkyUniformsBinding, 1, ERHIBindGroupItemType::UniformBuffer, EShaderStage::Pixel});
    SkyLayout = Device->CreateBindGroupLayout(SkyLayoutDesc);

    FRHIBindGroupLayoutDesc ConvolveLayoutDesc;
    ConvolveLayoutDesc.Name = "IBLConvolveSourceLayout";
    ConvolveLayoutDesc.SetIndex = ShaderBindings::IBLConvolveSet;
    ConvolveLayoutDesc.Bindings.PushBack({ShaderBindings::IBLSourceEnvBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
    ConvolveLayoutDesc.Bindings.PushBack({ShaderBindings::IBLSourceSamplerBinding, 1, ERHIBindGroupItemType::Sampler, EShaderStage::Pixel});
    ConvolveLayout = Device->CreateBindGroupLayout(ConvolveLayoutDesc);

    FRHISamplerDesc SamplerDesc;
    SamplerDesc.Name = "IBLTrilinearClampSampler";
    SamplerDesc.MinFilter = ESamplerFilter::Linear;
    SamplerDesc.MagFilter = ESamplerFilter::Linear;
    SamplerDesc.MipmapMode = ESamplerMipmapMode::Linear;
    SamplerDesc.AddressU = ESamplerAddressMode::ClampToEdge;
    SamplerDesc.AddressV = ESamplerAddressMode::ClampToEdge;
    SamplerDesc.AddressW = ESamplerAddressMode::ClampToEdge;
    SamplerDesc.MinLOD = 0.0f;
    SamplerDesc.MaxLOD = static_cast<float>(PrefilterMipCount);
    IBLSampler = Device->CreateSampler(SamplerDesc);

    if (SkyLayout == nullptr || ConvolveLayout == nullptr || IBLSampler == nullptr)
    {
        Shutdown();
        return false;
    }

    // SkyPass pipeline (far-plane depth test LessEqual, depth write off)
    {
        FRHIPipelineDesc_Graphics Desc;
        Desc.Name = "SkyPassPipeline";
        Desc.VertexShader = Shaders.SkyPassVertex;
        Desc.PixelShader = Shaders.SkyPassPixel;
        Desc.BindGroupLayouts.PushBack(SkyLayout);
        Desc.RenderTargetCount = 1;
        Desc.RenderTargetFormats[0] = SceneColorFormat;
        Desc.DepthStencilFormat = SceneDepthFormat;
        Desc.DepthStencilState.bDepthTestEnable = true;
        Desc.DepthStencilState.bDepthWriteEnable = false;
        Desc.DepthStencilState.DepthFunc = ECompareFunction::LessEqual;
        Desc.RasterizerState.CullMode = ECullMode::None;
        Desc.RasterizerState.FillMode = EFillMode::Solid;
        Desc.BlendState.bEnable = false;
        SkyPassPipeline = Device->CreateGraphicsPipeline(Desc);
    }

    // SkyEnvBake pipeline (6 cubemap faces -> EnvCube)
    {
        FRHIPipelineDesc_Graphics Desc;
        Desc.Name = "SkyEnvBakePipeline";
        Desc.VertexShader = Shaders.FullscreenVertex;
        Desc.PixelShader = Shaders.SkyEnvBakePixel;
        Desc.BindGroupLayouts.PushBack(SkyLayout);
        Desc.RenderTargetCount = 1;
        Desc.RenderTargetFormats[0] = SceneColorFormat;
        Desc.DepthStencilFormat = EPixelFormat::Unknown;
        Desc.DepthStencilState.bDepthTestEnable = false;
        Desc.DepthStencilState.bDepthWriteEnable = false;
        Desc.RasterizerState.CullMode = ECullMode::None;
        Desc.RasterizerState.FillMode = EFillMode::Solid;
        Desc.BlendState.bEnable = false;
        Desc.PushConstants.StageFlags = EShaderStage::Pixel;
        Desc.PushConstants.Size = sizeof(FSkyEnvBakeConstants);
        SkyEnvBakePipeline = Device->CreateGraphicsPipeline(Desc);
    }

    // IBLConvolve pipeline (Irradiance + GGX Prefilter)
    {
        FRHIPipelineDesc_Graphics Desc;
        Desc.Name = "IBLConvolvePipeline";
        Desc.VertexShader = Shaders.FullscreenVertex;
        Desc.PixelShader = Shaders.IBLConvolvePixel;
        Desc.BindGroupLayouts.PushBack(ConvolveLayout);
        Desc.RenderTargetCount = 1;
        Desc.RenderTargetFormats[0] = SceneColorFormat;
        Desc.DepthStencilFormat = EPixelFormat::Unknown;
        Desc.DepthStencilState.bDepthTestEnable = false;
        Desc.DepthStencilState.bDepthWriteEnable = false;
        Desc.RasterizerState.CullMode = ECullMode::None;
        Desc.RasterizerState.FillMode = EFillMode::Solid;
        Desc.BlendState.bEnable = false;
        Desc.PushConstants.StageFlags = EShaderStage::Pixel;
        Desc.PushConstants.Size = sizeof(FIBLConvolveConstants);
        IBLConvolvePipeline = Device->CreateGraphicsPipeline(Desc);
    }

    // BRDF LUT pipeline (256x256 R16G16_FLOAT)
    {
        FRHIPipelineDesc_Graphics Desc;
        Desc.Name = "BRDFLUTPipeline";
        Desc.VertexShader = Shaders.FullscreenVertex;
        Desc.PixelShader = Shaders.BRDFLUTPixel;
        Desc.RenderTargetCount = 1;
        Desc.RenderTargetFormats[0] = EPixelFormat::R16G16_FLOAT;
        Desc.DepthStencilFormat = EPixelFormat::Unknown;
        Desc.DepthStencilState.bDepthTestEnable = false;
        Desc.DepthStencilState.bDepthWriteEnable = false;
        Desc.RasterizerState.CullMode = ECullMode::None;
        Desc.RasterizerState.FillMode = EFillMode::Solid;
        Desc.BlendState.bEnable = false;
        BRDFLUTPipeline = Device->CreateGraphicsPipeline(Desc);
    }

    if (SkyPassPipeline == nullptr || SkyEnvBakePipeline == nullptr ||
        IBLConvolvePipeline == nullptr || BRDFLUTPipeline == nullptr)
    {
        Shutdown();
        return false;
    }

    // Static BRDF LUT texture + view
    {
        FRHITextureDesc LutDesc;
        LutDesc.Name = "IBLBRDFLUT";
        LutDesc.Width = BRDFLUTResolution;
        LutDesc.Height = BRDFLUTResolution;
        LutDesc.Format = EPixelFormat::R16G16_FLOAT;
        LutDesc.bIsRenderTarget = true;
        LutDesc.bIsShaderResource = true;
        BRDFLUTTexture = Device->CreateTexture(LutDesc);
        if (BRDFLUTTexture == nullptr)
        {
            Shutdown();
            return false;
        }
        FRHITextureViewDesc ViewDesc;
        ViewDesc.Texture = BRDFLUTTexture;
        ViewDesc.Format = EPixelFormat::R16G16_FLOAT;
        BRDFLUTView = Device->CreateTextureView(ViewDesc);
        if (BRDFLUTView == nullptr)
        {
            Shutdown();
            return false;
        }
    }

    // Per-frame-slot Sky UBO and Cubemaps
    for (FSlot& Slot : Slots)
    {
        FRHIBufferDesc UboDesc;
        UboDesc.Name = "SkyUniforms";
        UboDesc.Size = sizeof(FSkyUniforms);
        UboDesc.Usage = static_cast<uint32>(EResourceUsage::Upload);
        UboDesc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::UniformBuffer);
        Slot.SkyUniformBuffer = Device->CreateBuffer(UboDesc);
        if (Slot.SkyUniformBuffer == nullptr)
        {
            Shutdown();
            return false;
        }

        FRHIBindGroupDesc SkyGroupDesc;
        SkyGroupDesc.Name = "SkyUniformBindGroup";
        SkyGroupDesc.Layout = SkyLayout;
        FRHIBindGroupItem SkyUboItem;
        SkyUboItem.Binding = ShaderBindings::SkyUniformsBinding;
        SkyUboItem.Buffer = Slot.SkyUniformBuffer;
        SkyUboItem.Range = sizeof(FSkyUniforms);
        SkyGroupDesc.Items.PushBack(SkyUboItem);
        Slot.SkyBindGroup = Device->CreateBindGroup(SkyGroupDesc);
        if (Slot.SkyBindGroup == nullptr)
        {
            Shutdown();
            return false;
        }

        // EnvCube (128x128x6)
        {
            FRHITextureDesc Desc;
            Desc.Name = "SkyEnvCube";
            Desc.Width = EnvCubeResolution;
            Desc.Height = EnvCubeResolution;
            Desc.MipLevels = 1;
            Desc.ArrayLayers = CubeFaceCount;
            Desc.Format = SceneColorFormat;
            Desc.bIsRenderTarget = true;
            Desc.bIsShaderResource = true;
            Desc.bIsCubeMap = true;
            Slot.EnvCube = Device->CreateTexture(Desc);
            if (Slot.EnvCube == nullptr)
            {
                Shutdown();
                return false;
            }
            FRHITextureViewDesc CubeViewDesc;
            CubeViewDesc.Texture = Slot.EnvCube;
            CubeViewDesc.Format = SceneColorFormat;
            CubeViewDesc.MipLevels = 1;
            CubeViewDesc.ArrayLayers = CubeFaceCount;
            CubeViewDesc.bIsCubeMap = true;
            Slot.EnvCubeView = Device->CreateTextureView(CubeViewDesc);
            if (Slot.EnvCubeView == nullptr)
            {
                Shutdown();
                return false;
            }
            for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
            {
                FRHITextureViewDesc FaceDesc;
                FaceDesc.Texture = Slot.EnvCube;
                FaceDesc.Format = SceneColorFormat;
                FaceDesc.MipSlice = 0;
                FaceDesc.MipLevels = 1;
                FaceDesc.ArraySlice = Face;
                FaceDesc.ArrayLayers = 1;
                FaceDesc.bIsCubeMap = false;
                Slot.EnvFaceViews[Face] = Device->CreateTextureView(FaceDesc);
                if (Slot.EnvFaceViews[Face] == nullptr)
                {
                    Shutdown();
                    return false;
                }
            }
            FRHIBindGroupDesc ConvDesc;
            ConvDesc.Name = "IBLConvolveSourceBindGroup";
            ConvDesc.Layout = ConvolveLayout;
            FRHIBindGroupItem EnvItem;
            EnvItem.Binding = ShaderBindings::IBLSourceEnvBinding;
            EnvItem.TextureView = Slot.EnvCubeView;
            FRHIBindGroupItem SampItem;
            SampItem.Binding = ShaderBindings::IBLSourceSamplerBinding;
            SampItem.Sampler = IBLSampler;
            ConvDesc.Items.PushBack(EnvItem);
            ConvDesc.Items.PushBack(SampItem);
            Slot.ConvolveSourceBindGroup = Device->CreateBindGroup(ConvDesc);
            if (Slot.ConvolveSourceBindGroup == nullptr)
            {
                Shutdown();
                return false;
            }
        }

        // IrradianceCube (32x32x6)
        {
            FRHITextureDesc Desc;
            Desc.Name = "IBLIrradianceCube";
            Desc.Width = IrradianceResolution;
            Desc.Height = IrradianceResolution;
            Desc.MipLevels = 1;
            Desc.ArrayLayers = CubeFaceCount;
            Desc.Format = SceneColorFormat;
            Desc.bIsRenderTarget = true;
            Desc.bIsShaderResource = true;
            Desc.bIsCubeMap = true;
            Slot.IrradianceCube = Device->CreateTexture(Desc);
            if (Slot.IrradianceCube == nullptr)
            {
                Shutdown();
                return false;
            }
            FRHITextureViewDesc CubeViewDesc;
            CubeViewDesc.Texture = Slot.IrradianceCube;
            CubeViewDesc.Format = SceneColorFormat;
            CubeViewDesc.MipLevels = 1;
            CubeViewDesc.ArrayLayers = CubeFaceCount;
            CubeViewDesc.bIsCubeMap = true;
            Slot.IrradianceCubeView = Device->CreateTextureView(CubeViewDesc);
            if (Slot.IrradianceCubeView == nullptr)
            {
                Shutdown();
                return false;
            }
            for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
            {
                FRHITextureViewDesc FaceDesc;
                FaceDesc.Texture = Slot.IrradianceCube;
                FaceDesc.Format = SceneColorFormat;
                FaceDesc.MipSlice = 0;
                FaceDesc.MipLevels = 1;
                FaceDesc.ArraySlice = Face;
                FaceDesc.ArrayLayers = 1;
                FaceDesc.bIsCubeMap = false;
                Slot.IrradianceFaceViews[Face] = Device->CreateTextureView(FaceDesc);
                if (Slot.IrradianceFaceViews[Face] == nullptr)
                {
                    Shutdown();
                    return false;
                }
            }
        }

        // PrefilterCube (128x128x6, 5 mips)
        {
            FRHITextureDesc Desc;
            Desc.Name = "IBLPrefilterCube";
            Desc.Width = PrefilterResolution;
            Desc.Height = PrefilterResolution;
            Desc.MipLevels = PrefilterMipCount;
            Desc.ArrayLayers = CubeFaceCount;
            Desc.Format = SceneColorFormat;
            Desc.bIsRenderTarget = true;
            Desc.bIsShaderResource = true;
            Desc.bIsCubeMap = true;
            Slot.PrefilterCube = Device->CreateTexture(Desc);
            if (Slot.PrefilterCube == nullptr)
            {
                Shutdown();
                return false;
            }
            FRHITextureViewDesc CubeViewDesc;
            CubeViewDesc.Texture = Slot.PrefilterCube;
            CubeViewDesc.Format = SceneColorFormat;
            CubeViewDesc.MipLevels = PrefilterMipCount;
            CubeViewDesc.ArrayLayers = CubeFaceCount;
            CubeViewDesc.bIsCubeMap = true;
            Slot.PrefilterCubeView = Device->CreateTextureView(CubeViewDesc);
            if (Slot.PrefilterCubeView == nullptr)
            {
                Shutdown();
                return false;
            }
            for (uint32 Mip = 0; Mip < PrefilterMipCount; ++Mip)
            {
                for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
                {
                    FRHITextureViewDesc FaceDesc;
                    FaceDesc.Texture = Slot.PrefilterCube;
                    FaceDesc.Format = SceneColorFormat;
                    FaceDesc.MipSlice = Mip;
                    FaceDesc.MipLevels = 1;
                    FaceDesc.ArraySlice = Face;
                    FaceDesc.ArrayLayers = 1;
                    FaceDesc.bIsCubeMap = false;
                    Slot.PrefilterFaceMipViews[Mip][Face] = Device->CreateTextureView(FaceDesc);
                    if (Slot.PrefilterFaceMipViews[Mip][Face] == nullptr)
                    {
                        Shutdown();
                        return false;
                    }
                }
            }
        }
    }

    if (Device->GetGraphicsQueue() != nullptr)
    {
        BakeAllocator = Device->CreateCommandAllocator(EQueueType::Graphics);
        if (BakeAllocator != nullptr)
        {
            BakeCommandList = Device->CreateCommandList(BakeAllocator);
        }
        BakeFence = Device->CreateFence(false);
        if (BakeAllocator == nullptr || BakeCommandList == nullptr || BakeFence == nullptr ||
            !BakeStaticResourcesAndClearSlots())
        {
            Shutdown();
            return false;
        }
    }

    return true;
}

void FSkyEnvironmentBaker::Shutdown() noexcept
{
    for (FSlot& Slot : Slots)
    {
        for (uint32 Mip = 0; Mip < PrefilterMipCount; ++Mip)
        {
            for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
            {
                RHI::DestroyResource(Slot.PrefilterFaceMipViews[Mip][Face]);
                Slot.PrefilterFaceMipViews[Mip][Face] = nullptr;
            }
        }
        RHI::DestroyResource(Slot.PrefilterCubeView);
        RHI::DestroyResource(Slot.PrefilterCube);
        for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
        {
            RHI::DestroyResource(Slot.IrradianceFaceViews[Face]);
            Slot.IrradianceFaceViews[Face] = nullptr;
        }
        RHI::DestroyResource(Slot.IrradianceCubeView);
        RHI::DestroyResource(Slot.IrradianceCube);
        RHI::DestroyResource(Slot.ConvolveSourceBindGroup);
        for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
        {
            RHI::DestroyResource(Slot.EnvFaceViews[Face]);
            Slot.EnvFaceViews[Face] = nullptr;
        }
        RHI::DestroyResource(Slot.EnvCubeView);
        RHI::DestroyResource(Slot.EnvCube);
        RHI::DestroyResource(Slot.SkyBindGroup);
        RHI::DestroyResource(Slot.SkyUniformBuffer);
        Slot = {};
    }

    RHI::DestroyResource(BakeFence);
    RHI::DestroyResource(BakeCommandList);
    RHI::DestroyResource(BakeAllocator);
    RHI::DestroyResource(BRDFLUTView);
    RHI::DestroyResource(BRDFLUTTexture);
    RHI::DestroyResource(BRDFLUTPipeline);
    RHI::DestroyResource(IBLConvolvePipeline);
    RHI::DestroyResource(SkyEnvBakePipeline);
    RHI::DestroyResource(SkyPassPipeline);
    RHI::DestroyResource(IBLSampler);
    RHI::DestroyResource(ConvolveLayout);
    RHI::DestroyResource(SkyLayout);

    BakeFence = nullptr;
    BakeCommandList = nullptr;
    BakeAllocator = nullptr;
    BRDFLUTView = nullptr;
    BRDFLUTTexture = nullptr;
    BRDFLUTPipeline = nullptr;
    IBLConvolvePipeline = nullptr;
    SkyEnvBakePipeline = nullptr;
    SkyPassPipeline = nullptr;
    IBLSampler = nullptr;
    ConvolveLayout = nullptr;
    SkyLayout = nullptr;
    Device = nullptr;
}

void FSkyEnvironmentBaker::GetBasePassIBLSlotViews(FBasePassIBLSlotViews (&OutViews)[FRenderFrameScheduler::FrameSlotCount]) const noexcept
{
    for (uint32 Index = 0; Index < FRenderFrameScheduler::FrameSlotCount; ++Index)
    {
        OutViews[Index].IrradianceView = Slots[Index].IrradianceCubeView;
        OutViews[Index].PrefilteredView = Slots[Index].PrefilterCubeView;
        OutViews[Index].BRDFLUTView = BRDFLUTView;
        OutViews[Index].IBLSampler = IBLSampler;
    }
}

bool FSkyEnvironmentBaker::BakeStaticResourcesAndClearSlots() noexcept
{
    FRHIQueue* const GraphicsQueue = Device != nullptr ? Device->GetGraphicsQueue() : nullptr;
    if (GraphicsQueue == nullptr || BakeAllocator == nullptr || BakeCommandList == nullptr || BakeFence == nullptr)
    {
        return false;
    }

    if (!BakeAllocator->Reset())
    {
        return false;
    }
    BakeFence->Reset();
    BakeCommandList->Begin();

    // 1. Bake static 256x256 R16G16_FLOAT BRDF LUT
    EmitFullTextureBarrier(*BakeCommandList, BRDFLUTTexture, ERHIResourceState::Undefined, ERHIResourceState::RenderTarget);
    BakeCommandList->SetGraphicsPipeline(BRDFLUTPipeline);
    {
        FRHIRenderPassDesc Pass;
        Pass.RenderArea.Width = BRDFLUTResolution;
        Pass.RenderArea.Height = BRDFLUTResolution;
        Pass.ColorAttachmentCount = 1;
        Pass.ColorAttachments[0].RenderTarget = BRDFLUTView;
        Pass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Clear;
        Pass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
        BakeCommandList->BeginRenderPass(Pass);

        FRHIViewport Viewport;
        Viewport.Width = static_cast<float>(BRDFLUTResolution);
        Viewport.Height = static_cast<float>(BRDFLUTResolution);
        BakeCommandList->SetViewport(Viewport);
        FRHIScissorRect Scissor;
        Scissor.Width = static_cast<int32>(BRDFLUTResolution);
        Scissor.Height = static_cast<int32>(BRDFLUTResolution);
        BakeCommandList->SetScissorRect(Scissor);
        BakeCommandList->Draw(3, 1, 0);
        BakeCommandList->EndRenderPass();
    }
    EmitFullTextureBarrier(*BakeCommandList, BRDFLUTTexture, ERHIResourceState::RenderTarget, ERHIResourceState::ShaderResource, EShaderStage::Pixel);

    // 2. Clear and transition all per-slot IBL cubemaps into ShaderResource so
    // BasePass Set 0 bindings always reference valid SHADER_READ_ONLY_OPTIMAL images
    // even on scenes without a SkyLight (e.g. DemoContent).
    BakeCommandList->SetGraphicsPipeline(SkyEnvBakePipeline);
    for (FSlot& Slot : Slots)
    {
        EmitFullTextureBarrier(*BakeCommandList, Slot.EnvCube, ERHIResourceState::Undefined, ERHIResourceState::ShaderResource, EShaderStage::Pixel);

        EmitFullTextureBarrier(*BakeCommandList, Slot.IrradianceCube, ERHIResourceState::Undefined, ERHIResourceState::RenderTarget);
        for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
        {
            FRHIRenderPassDesc Pass;
            Pass.RenderArea.Width = IrradianceResolution;
            Pass.RenderArea.Height = IrradianceResolution;
            Pass.ColorAttachmentCount = 1;
            Pass.ColorAttachments[0].RenderTarget = Slot.IrradianceFaceViews[Face];
            Pass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Clear;
            Pass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
            BakeCommandList->BeginRenderPass(Pass);
            BakeCommandList->EndRenderPass();
        }
        EmitFullTextureBarrier(*BakeCommandList, Slot.IrradianceCube, ERHIResourceState::RenderTarget, ERHIResourceState::ShaderResource, EShaderStage::Pixel);

        EmitFullTextureBarrier(*BakeCommandList, Slot.PrefilterCube, ERHIResourceState::Undefined, ERHIResourceState::RenderTarget);
        for (uint32 Mip = 0; Mip < PrefilterMipCount; ++Mip)
        {
            const uint32 MipSize = CalculateMipDimension(PrefilterResolution, Mip);
            for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
            {
                FRHIRenderPassDesc Pass;
                Pass.RenderArea.Width = MipSize;
                Pass.RenderArea.Height = MipSize;
                Pass.ColorAttachmentCount = 1;
                Pass.ColorAttachments[0].RenderTarget = Slot.PrefilterFaceMipViews[Mip][Face];
                Pass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Clear;
                Pass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
                BakeCommandList->BeginRenderPass(Pass);
                BakeCommandList->EndRenderPass();
            }
        }
        EmitFullTextureBarrier(*BakeCommandList, Slot.PrefilterCube, ERHIResourceState::RenderTarget, ERHIResourceState::ShaderResource, EShaderStage::Pixel);
    }

    BakeCommandList->End();

    FRHISubmitInfo Submit;
    Submit.CmdList = BakeCommandList;
    Submit.FenceToSignal = BakeFence;
    if (GraphicsQueue->Submit(Submit) != ERHIQueueSubmitResult::Success)
    {
        return false;
    }
    BakeFence->Wait();
    return true;
}

bool FSkyEnvironmentBaker::ExecuteBakeCommandList(const uint32 SlotIndex, const FRenderScene& Scene) noexcept
{
    FRHIQueue* const GraphicsQueue = Device != nullptr ? Device->GetGraphicsQueue() : nullptr;
    if (GraphicsQueue == nullptr)
    {
        return true; // Headless fake-device unit tests
    }
    if (BakeAllocator == nullptr || BakeCommandList == nullptr || BakeFence == nullptr)
    {
        return false;
    }

    FSlot& Slot = Slots[SlotIndex];
    if (!BakeAllocator->Reset())
    {
        return false;
    }
    BakeFence->Reset();
    BakeCommandList->Begin();

    // Pass A: Render 6 faces of EnvCube (128x128x6)
    EmitFullTextureBarrier(*BakeCommandList, Slot.EnvCube, ERHIResourceState::Undefined, ERHIResourceState::RenderTarget);
    BakeCommandList->SetGraphicsPipeline(SkyEnvBakePipeline);
    for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
    {
        FRHIRenderPassDesc Pass;
        Pass.RenderArea.Width = EnvCubeResolution;
        Pass.RenderArea.Height = EnvCubeResolution;
        Pass.ColorAttachmentCount = 1;
        Pass.ColorAttachments[0].RenderTarget = Slot.EnvFaceViews[Face];
        Pass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Clear;
        Pass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
        BakeCommandList->BeginRenderPass(Pass);

        FRHIViewport Viewport;
        Viewport.Width = static_cast<float>(EnvCubeResolution);
        Viewport.Height = static_cast<float>(EnvCubeResolution);
        BakeCommandList->SetViewport(Viewport);
        FRHIScissorRect Scissor;
        Scissor.Width = static_cast<int32>(EnvCubeResolution);
        Scissor.Height = static_cast<int32>(EnvCubeResolution);
        BakeCommandList->SetScissorRect(Scissor);

        BakeCommandList->SetBindGroup(ShaderBindings::SkySet, Slot.SkyBindGroup);
        FSkyEnvBakeConstants Constants;
        Constants.FaceIndex = Face;
        Constants.SourceMode = (Scene.SkyLight.SourceMode == ERenderSkyLightSourceMode::SpecifiedColor || !Scene.bHasSkyAtmosphere) ? 1u : 0u;
        Constants.LowerHemisphereLuminance = Scene.SkyLight.LowerHemisphereLuminance;
        BakeCommandList->SetPushConstants(EShaderStage::Pixel, &Constants, sizeof(Constants));
        BakeCommandList->Draw(3, 1, 0);
        BakeCommandList->EndRenderPass();
    }
    EmitFullTextureBarrier(*BakeCommandList, Slot.EnvCube, ERHIResourceState::RenderTarget, ERHIResourceState::ShaderResource, EShaderStage::Pixel);

    // Pass B: Convolve 6 faces of IrradianceCube (32x32x6)
    EmitFullTextureBarrier(*BakeCommandList, Slot.IrradianceCube, ERHIResourceState::Undefined, ERHIResourceState::RenderTarget);
    BakeCommandList->SetGraphicsPipeline(IBLConvolvePipeline);
    for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
    {
        FRHIRenderPassDesc Pass;
        Pass.RenderArea.Width = IrradianceResolution;
        Pass.RenderArea.Height = IrradianceResolution;
        Pass.ColorAttachmentCount = 1;
        Pass.ColorAttachments[0].RenderTarget = Slot.IrradianceFaceViews[Face];
        Pass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Clear;
        Pass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
        BakeCommandList->BeginRenderPass(Pass);

        FRHIViewport Viewport;
        Viewport.Width = static_cast<float>(IrradianceResolution);
        Viewport.Height = static_cast<float>(IrradianceResolution);
        BakeCommandList->SetViewport(Viewport);
        FRHIScissorRect Scissor;
        Scissor.Width = static_cast<int32>(IrradianceResolution);
        Scissor.Height = static_cast<int32>(IrradianceResolution);
        BakeCommandList->SetScissorRect(Scissor);

        BakeCommandList->SetBindGroup(ShaderBindings::IBLConvolveSet, Slot.ConvolveSourceBindGroup);
        FIBLConvolveConstants Constants;
        Constants.FaceIndex = Face;
        Constants.Mode = 0;
        Constants.Roughness = 0.0f;
        Constants.SampleCount = 0;
        BakeCommandList->SetPushConstants(EShaderStage::Pixel, &Constants, sizeof(Constants));
        BakeCommandList->Draw(3, 1, 0);
        BakeCommandList->EndRenderPass();
    }
    EmitFullTextureBarrier(*BakeCommandList, Slot.IrradianceCube, ERHIResourceState::RenderTarget, ERHIResourceState::ShaderResource, EShaderStage::Pixel);

    // Pass C: Convolve 5 mips x 6 faces of GGX PrefilterCube (128x128x6)
    EmitFullTextureBarrier(*BakeCommandList, Slot.PrefilterCube, ERHIResourceState::Undefined, ERHIResourceState::RenderTarget);
    BakeCommandList->SetGraphicsPipeline(IBLConvolvePipeline);
    for (uint32 Mip = 0; Mip < PrefilterMipCount; ++Mip)
    {
        const uint32 MipSize = CalculateMipDimension(PrefilterResolution, Mip);
        const float Roughness = static_cast<float>(Mip) / static_cast<float>(PrefilterMipCount - 1u);
        for (uint32 Face = 0; Face < CubeFaceCount; ++Face)
        {
            FRHIRenderPassDesc Pass;
            Pass.RenderArea.Width = MipSize;
            Pass.RenderArea.Height = MipSize;
            Pass.ColorAttachmentCount = 1;
            Pass.ColorAttachments[0].RenderTarget = Slot.PrefilterFaceMipViews[Mip][Face];
            Pass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Clear;
            Pass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
            BakeCommandList->BeginRenderPass(Pass);

            FRHIViewport Viewport;
            Viewport.Width = static_cast<float>(MipSize);
            Viewport.Height = static_cast<float>(MipSize);
            BakeCommandList->SetViewport(Viewport);
            FRHIScissorRect Scissor;
            Scissor.Width = static_cast<int32>(MipSize);
            Scissor.Height = static_cast<int32>(MipSize);
            BakeCommandList->SetScissorRect(Scissor);

            BakeCommandList->SetBindGroup(ShaderBindings::IBLConvolveSet, Slot.ConvolveSourceBindGroup);
            FIBLConvolveConstants Constants;
            Constants.FaceIndex = Face;
            Constants.Mode = 1;
            Constants.Roughness = Roughness;
            Constants.SampleCount = Mip == 0 ? 1u : 64u;
            BakeCommandList->SetPushConstants(EShaderStage::Pixel, &Constants, sizeof(Constants));
            BakeCommandList->Draw(3, 1, 0);
            BakeCommandList->EndRenderPass();
        }
    }
    EmitFullTextureBarrier(*BakeCommandList, Slot.PrefilterCube, ERHIResourceState::RenderTarget, ERHIResourceState::ShaderResource, EShaderStage::Pixel);

    BakeCommandList->End();

    FRHISubmitInfo Submit;
    Submit.CmdList = BakeCommandList;
    Submit.FenceToSignal = BakeFence;
    if (GraphicsQueue->Submit(Submit) != ERHIQueueSubmitResult::Success)
    {
        return false;
    }
    BakeFence->Wait();
    return true;
}

bool FSkyEnvironmentBaker::PrepareAndBakeSlot(const uint32 SlotIndex, const FRenderScene& Scene) noexcept
{
    if (!IsInitialized() || SlotIndex >= FRenderFrameScheduler::FrameSlotCount || Scene.Cameras.Size() != 1)
    {
        return false;
    }

    FSlot& Slot = Slots[SlotIndex];
    if (!Scene.bHasSkyAtmosphere && !Scene.bHasSkyLight)
    {
        return true;
    }

    FSkyUniforms Uniforms{};
    Uniforms.InvViewProj = BuildSkyRayInvViewProj(Scene.Cameras.Front());

    if (!Scene.Lights.IsEmpty())
    {
        const FRenderLightProxy& Sun = Scene.Lights.Front();
        Uniforms.SunDirectionAndEnabled = Math::Vector4f(Sun.DirectionToLight[0], Sun.DirectionToLight[1], Sun.DirectionToLight[2], 1.0f);
        Uniforms.SunRadianceAndDiscIntensity = Math::Vector4f(Sun.Radiance[0], Sun.Radiance[1], Sun.Radiance[2],
                                                              Scene.bHasSkyAtmosphere ? Scene.SkyAtmosphere.SunDiscIntensity : 0.0f);
    }
    else
    {
        Uniforms.SunDirectionAndEnabled = Math::Vector4f(0.35f, 0.65f, 0.65f, 0.0f);
        Uniforms.SunRadianceAndDiscIntensity = Math::Vector4f(1.0f, 0.96f, 0.90f,
                                                              Scene.bHasSkyAtmosphere ? Scene.SkyAtmosphere.SunDiscIntensity : 0.0f);
    }

    if (Scene.bHasSkyAtmosphere)
    {
        const FRenderSkyAtmosphereProxy& Atmo = Scene.SkyAtmosphere;
        Uniforms.RayleighScatteringAndHeight = Math::Vector4f(Atmo.RayleighScattering[0], Atmo.RayleighScattering[1], Atmo.RayleighScattering[2], Atmo.AtmosphereHeightKm);
        Uniforms.MieScatteringAndAnisotropy = Math::Vector4f(Atmo.MieScattering[0], Atmo.MieScattering[1], Atmo.MieScattering[2], Atmo.MieAnisotropy);
        Uniforms.GroundAlbedoAndLuminance = Math::Vector4f(Atmo.GroundAlbedo[0], Atmo.GroundAlbedo[1], Atmo.GroundAlbedo[2], Atmo.SkyLuminanceFactor);
    }
    else
    {
        Uniforms.RayleighScatteringAndHeight = Math::Vector4f(0.005802f, 0.013558f, 0.033100f, 60.0f);
        Uniforms.MieScatteringAndAnisotropy = Math::Vector4f(0.003996f, 0.003996f, 0.003996f, 0.80f);
        Uniforms.GroundAlbedoAndLuminance = Math::Vector4f(0.18f, 0.17f, 0.16f, 1.0f);
    }

    if (Scene.bHasSkyLight)
    {
        const FRenderSkyLightProxy& SkyLight = Scene.SkyLight;
        Uniforms.SkyLightColorAndLowerHemi = Math::Vector4f(SkyLight.TintColor[0], SkyLight.TintColor[1], SkyLight.TintColor[2], SkyLight.LowerHemisphereLuminance);
    }
    else
    {
        Uniforms.SkyLightColorAndLowerHemi = Math::Vector4f(1.0f, 1.0f, 1.0f, 0.15f);
    }

    void* const Mapping = Slot.SkyUniformBuffer->Map(0, sizeof(Uniforms));
    if (Mapping == nullptr)
    {
        return false;
    }
    std::memcpy(Mapping, &Uniforms, sizeof(Uniforms));
    Slot.SkyUniformBuffer->Unmap();

    if (Scene.bHasSkyLight)
    {
        const FEnvironmentBakeKey Key = BuildBakeKey(Scene);
        if (!Slot.bHasBaked || !(Slot.LastBakedKey == Key))
        {
            if (!ExecuteBakeCommandList(SlotIndex, Scene))
            {
                return false;
            }
            Slot.LastBakedKey = Key;
            Slot.bHasBaked = true;
        }
    }

    return true;
}

bool FSkyEnvironmentBaker::BuildSkyPassResources(const uint32 SlotIndex, FRHITexture* const SceneColorTexture,
                                                 FRHITextureView* const SceneColorView, FRHITexture* const SceneDepthTexture,
                                                 FRHITextureView* const SceneDepthView, FSkyPassResources& OutResources) const noexcept
{
    if (!IsInitialized() || SlotIndex >= FRenderFrameScheduler::FrameSlotCount)
    {
        return false;
    }
    OutResources.SceneColorTexture = SceneColorTexture;
    OutResources.SceneColorView = SceneColorView;
    OutResources.SceneDepthTexture = SceneDepthTexture;
    OutResources.SceneDepthView = SceneDepthView;
    OutResources.Pipeline = SkyPassPipeline;
    OutResources.UniformBuffer = Slots[SlotIndex].SkyUniformBuffer;
    OutResources.BindGroup = Slots[SlotIndex].SkyBindGroup;
    return FSkyPass::IsConfigurationValid(OutResources);
}

} // namespace LE
