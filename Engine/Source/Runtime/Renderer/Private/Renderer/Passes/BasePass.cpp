#include "Renderer/BasePass.h"
#include "Containers/HashSet.h"

#include "Execute/RFGPassContext.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITexture.h"
#include "Renderer/RenderAssetProvider.h"
#include "Renderer/RenderGraphBuilderBridge.h"
#include "Renderer/ShaderContracts.h"

namespace LE
{
namespace
{

constexpr EShaderStage BasePassPushStages = EShaderStage::Vertex | EShaderStage::Pixel;
constexpr EShaderStage ViewUniformStages = EShaderStage::Vertex | EShaderStage::Pixel;

template <std::size_t Size> bool IsFiniteMatrix(const Math::Matrix<float, Size, Size>& Matrix) noexcept
{
    for (const float Value : Matrix.Values)
    {
        if (!Math::IsFinite(Value))
        {
            return false;
        }
    }
    return true;
}

bool IsFiniteNonNegativeRgb(const Math::Vector4f& Color) noexcept
{
    for (std::size_t Component = 0; Component < 3; ++Component)
    {
        if (!Math::IsFinite(Color.Values[Component]) || Color.Values[Component] < 0.0f)
        {
            return false;
        }
    }
    return true;
}

bool IsPipelineValid(const FRHIPipeline_Graphics& Pipeline) noexcept
{
    const FRHIPipelineDesc_Graphics& Desc = Pipeline.GetDesc();
    return Desc.RenderTargetCount == 1 && Desc.RenderTargetFormats[0] == SceneColorFormat && Desc.DepthStencilFormat == SceneDepthFormat && !Desc.BlendState.bEnable && Desc.DepthStencilState.bDepthTestEnable && Desc.DepthStencilState.bDepthWriteEnable && Desc.DepthStencilState.DepthFunc == ECompareFunction::Less && Desc.VertexBindings.Size() == 1 && Desc.VertexBindings[0].Binding == 0 && Desc.VertexBindings[0].Stride == sizeof(FBasePassVertex) && !Desc.VertexBindings[0].bPerInstance && Desc.PushConstants.StageFlags == BasePassPushStages && Desc.PushConstants.Size == sizeof(FObjectConstants) && Desc.PushConstants.IsValid() && Desc.BindGroupLayouts.Size() == 2 && Desc.BindGroupLayouts[ShaderBindings::BasePassViewSet] != nullptr && Desc.BindGroupLayouts[ShaderBindings::BasePassMaterialSet] != nullptr;
}

bool IsViewBindingValid(const FBasePassResources& Pass) noexcept
{
    const FBasePassViewBinding& View = Pass.View;
    if (View.UniformBuffer == nullptr || View.ShadowDepthTexture == nullptr || View.ShadowDepthTexture == Pass.SceneDepthTexture || View.BindGroup == nullptr || View.UniformBuffer->GetDesc().Size != sizeof(FViewUniforms) || (View.UniformBuffer->GetDesc().UsageFlag & static_cast<uint32>(EBufferUsageFlags::UniformBuffer)) == 0)
    {
        return false;
    }
    const auto& Depth = View.ShadowDepthTexture->GetDesc();
    const auto& Layouts = Pass.Pipeline->GetDesc().BindGroupLayouts;
    const auto& Group = View.BindGroup->GetDesc();
    if (Group.Layout == nullptr || Group.Layout != Layouts[ShaderBindings::BasePassViewSet] || Group.Items.Size() != 7 || Depth.Format != SceneDepthFormat || !Depth.bIsDepthStencil || !Depth.bIsShaderResource)
    {
        return false;
    }
    const auto& Layout = Group.Layout->GetDesc();
    if (Layout.SetIndex != ShaderBindings::BasePassViewSet || Layout.Bindings.Size() != 7)
    {
        return false;
    }
    const auto& UniformLayout = Layout.Bindings[0];
    const auto& DepthLayout = Layout.Bindings[1];
    const auto& SamplerLayout = Layout.Bindings[2];
    const auto& IrradianceLayout = Layout.Bindings[3];
    const auto& PrefilterLayout = Layout.Bindings[4];
    const auto& BrdfLutLayout = Layout.Bindings[5];
    const auto& IblSamplerLayout = Layout.Bindings[6];
    if (UniformLayout.Binding != ShaderBindings::ViewUniformsBinding || UniformLayout.Count != 1 || UniformLayout.Type != ERHIBindGroupItemType::UniformBuffer || UniformLayout.StageFlags != ViewUniformStages ||
        DepthLayout.Binding != ShaderBindings::ShadowDepthBinding || DepthLayout.Count != 1 || DepthLayout.Type != ERHIBindGroupItemType::SampledImage || DepthLayout.StageFlags != EShaderStage::Pixel ||
        SamplerLayout.Binding != ShaderBindings::ShadowSamplerBinding || SamplerLayout.Count != 1 || SamplerLayout.Type != ERHIBindGroupItemType::Sampler || SamplerLayout.StageFlags != EShaderStage::Pixel ||
        IrradianceLayout.Binding != ShaderBindings::IBLIrradianceBinding || IrradianceLayout.Count != 1 || IrradianceLayout.Type != ERHIBindGroupItemType::SampledImage || IrradianceLayout.StageFlags != EShaderStage::Pixel ||
        PrefilterLayout.Binding != ShaderBindings::IBLPrefilteredBinding || PrefilterLayout.Count != 1 || PrefilterLayout.Type != ERHIBindGroupItemType::SampledImage || PrefilterLayout.StageFlags != EShaderStage::Pixel ||
        BrdfLutLayout.Binding != ShaderBindings::IBLBRDFLUTBinding || BrdfLutLayout.Count != 1 || BrdfLutLayout.Type != ERHIBindGroupItemType::SampledImage || BrdfLutLayout.StageFlags != EShaderStage::Pixel ||
        IblSamplerLayout.Binding != ShaderBindings::IBLSamplerBinding || IblSamplerLayout.Count != 1 || IblSamplerLayout.Type != ERHIBindGroupItemType::Sampler || IblSamplerLayout.StageFlags != EShaderStage::Pixel)
    {
        return false;
    }
    const auto& UniformItem = Group.Items[0];
    const auto& DepthItem = Group.Items[1];
    const auto& SamplerItem = Group.Items[2];
    const auto& IrradianceItem = Group.Items[3];
    const auto& PrefilterItem = Group.Items[4];
    const auto& BrdfLutItem = Group.Items[5];
    const auto& IblSamplerItem = Group.Items[6];
    return UniformItem.Binding == ShaderBindings::ViewUniformsBinding && UniformItem.Buffer == View.UniformBuffer && UniformItem.Offset == 0 && UniformItem.Range == sizeof(FViewUniforms) &&
        DepthItem.Binding == ShaderBindings::ShadowDepthBinding && DepthItem.TextureView != nullptr && DepthItem.TextureView->GetTexture() == View.ShadowDepthTexture &&
        SamplerItem.Binding == ShaderBindings::ShadowSamplerBinding && SamplerItem.Sampler != nullptr &&
        IrradianceItem.Binding == ShaderBindings::IBLIrradianceBinding && IrradianceItem.TextureView != nullptr &&
        PrefilterItem.Binding == ShaderBindings::IBLPrefilteredBinding && PrefilterItem.TextureView != nullptr &&
        BrdfLutItem.Binding == ShaderBindings::IBLBRDFLUTBinding && BrdfLutItem.TextureView != nullptr &&
        IblSamplerItem.Binding == ShaderBindings::IBLSamplerBinding && IblSamplerItem.Sampler != nullptr;
}

bool IsSampledMaterialTextureValid(const FRHITexture* Texture, const EPixelFormat ExpectedFormat, const FBasePassResources& Pass) noexcept
{
    if (Texture == nullptr || Texture == Pass.SceneColorTexture || Texture == Pass.SceneDepthTexture)
    {
        return false;
    }
    const auto& Desc = Texture->GetDesc();
    const uint32 MaxMips = CalculateTextureMipLevelCount(Desc.Width, Desc.Height);
    return Desc.bIsShaderResource && Desc.Format == ExpectedFormat && Desc.Depth == 1 && Desc.MipLevels != 0 &&
           Desc.MipLevels <= MaxMips && Desc.ArrayLayers == 1 && Desc.Width != 0 && Desc.Height != 0;
}

bool IsMaterialBindingValid(const FMaterialAsset& Material, const FBasePassResources& Pass) noexcept
{
    if (Material.MaterialBindGroup == nullptr || Material.MaterialUniformBuffer == nullptr || !Material.HasAllTextures())
    {
        return false;
    }
    const auto& UniformBuffer = Material.MaterialUniformBuffer->GetDesc();
    if (UniformBuffer.Size != sizeof(FMaterialUniforms) || (UniformBuffer.UsageFlag & static_cast<uint32>(EBufferUsageFlags::UniformBuffer)) == 0)
    {
        return false;
    }
    struct FExpectedTexture
    {
        uint32 Binding;
        FRHITexture* Texture;
        EPixelFormat Format;
    };
    const FExpectedTexture Expected[ShaderBindings::MaterialTextureSlotCount] = {
        {ShaderBindings::BaseColorTextureBinding, Material.BaseColorTexture, EPixelFormat::R8G8B8A8_SRGB},
        {ShaderBindings::MetallicRoughnessTextureBinding, Material.MetallicRoughnessTexture, EPixelFormat::R8G8B8A8_UNORM},
        {ShaderBindings::NormalTextureBinding, Material.NormalTexture, EPixelFormat::R8G8B8A8_UNORM},
        {ShaderBindings::OcclusionTextureBinding, Material.OcclusionTexture, EPixelFormat::R8G8B8A8_UNORM},
        {ShaderBindings::EmissiveTextureBinding, Material.EmissiveTexture, EPixelFormat::R8G8B8A8_SRGB},
    };
    for (const FExpectedTexture& Slot : Expected)
    {
        if (!IsSampledMaterialTextureValid(Slot.Texture, Slot.Format, Pass))
        {
            return false;
        }
    }
    const auto& Layouts = Pass.Pipeline->GetDesc().BindGroupLayouts;
    const auto& BindGroup = Material.MaterialBindGroup->GetDesc();
    if (BindGroup.Layout == nullptr || BindGroup.Layout != Layouts[ShaderBindings::BasePassMaterialSet] ||
        BindGroup.Layout->GetDesc().SetIndex != ShaderBindings::BasePassMaterialSet || BindGroup.Items.Size() != 7)
    {
        return false;
    }
    const auto& UniformItem = BindGroup.Items[0];
    if (UniformItem.Binding != ShaderBindings::MaterialUniformsBinding || UniformItem.Buffer != Material.MaterialUniformBuffer ||
        UniformItem.Offset != 0 || UniformItem.Range != sizeof(FMaterialUniforms))
    {
        return false;
    }
    for (std::size_t Slot = 0; Slot < ShaderBindings::MaterialTextureSlotCount; ++Slot)
    {
        const auto& Item = BindGroup.Items[1 + Slot];
        if (Item.Binding != Expected[Slot].Binding || Item.TextureView == nullptr ||
            Item.TextureView->GetTexture() != Expected[Slot].Texture || Item.TextureView->GetDesc().Format != Expected[Slot].Format)
        {
            return false;
        }
    }
    const auto& SamplerItem = BindGroup.Items[6];
    return SamplerItem.Binding == ShaderBindings::MaterialSamplerBinding && SamplerItem.Sampler != nullptr;
}

bool HasBufferUsage(const FRHIBuffer& Buffer, const EBufferUsageFlags Usage) noexcept
{
    return (Buffer.GetDesc().UsageFlag & static_cast<uint32>(Usage)) != 0;
}

bool FitsBuffer(const uint32 ElementCount, const uint32 ElementSize, const uint64 BufferSize) noexcept
{
    return ElementCount > 0 && ElementSize > 0 && BufferSize > 0 && static_cast<uint64>(ElementCount) <= BufferSize / ElementSize;
}

bool IsTextureContractValid(const FBasePassResources& Resources, uint32& OutWidth, uint32& OutHeight) noexcept
{
    if (Resources.SceneColorTexture == nullptr || Resources.SceneColorView == nullptr || Resources.SceneDepthTexture == nullptr || Resources.SceneDepthView == nullptr || Resources.SceneColorView->GetTexture() != Resources.SceneColorTexture || Resources.SceneDepthView->GetTexture() != Resources.SceneDepthTexture)
    {
        return false;
    }

    const FRHITextureDesc& Color = Resources.SceneColorTexture->GetDesc();
    const FRHITextureDesc& Depth = Resources.SceneDepthTexture->GetDesc();
    const FRHITextureViewDesc& ColorView = Resources.SceneColorView->GetDesc();
    const FRHITextureViewDesc& DepthView = Resources.SceneDepthView->GetDesc();
    if (Color.Width == 0 || Color.Height == 0 || Color.Width != Depth.Width || Color.Height != Depth.Height || Color.Format != SceneColorFormat || Depth.Format != SceneDepthFormat || ColorView.Format != SceneColorFormat || DepthView.Format != SceneDepthFormat || !Color.bIsRenderTarget || !Depth.bIsDepthStencil)
    {
        return false;
    }
    OutWidth = Color.Width;
    OutHeight = Color.Height;
    return true;
}

} // namespace

FBasePass::FBasePass(const FBasePassResources& InResources) noexcept : Resources(InResources) {}

bool FBasePass::IsConfigurationValid(const FBasePassResources& InResources, const FRenderScene& RenderScene) noexcept
{
    uint32 Width = 0;
    uint32 Height = 0;
    if (!IsTextureContractValid(InResources, Width, Height) || RenderScene.Cameras.Size() != 1 || RenderScene.Lights.Size() > 1 ||
        InResources.Pipeline == nullptr || !IsPipelineValid(*InResources.Pipeline) || !IsViewBindingValid(InResources))
    {
        return false;
    }

    const FRenderCameraProxy& Camera = RenderScene.Cameras[0];
    if (!Camera.PrimitiveId.IsValid() || Camera.ViewportWidth != Width || Camera.ViewportHeight != Height || !IsFiniteMatrix(Camera.View) || !IsFiniteMatrix(Camera.Projection) || !IsFiniteMatrix(Camera.ViewProjection))
    {
        return false;
    }

    if (!InResources.Materials.IsEmpty() && InResources.Materials.Size() != RenderScene.Meshes.Size()) return false;
    const uint32 VertexStride = InResources.Pipeline->GetDesc().VertexBindings[0].Stride;
    for (Array<FRenderMeshProxy>::SizeType Index = 0; Index < RenderScene.Meshes.Size(); ++Index)
    {
        const auto& Primitive = RenderScene.Meshes[Index];
        if (!Primitive.PrimitiveId.IsValid() || !Primitive.MaterialAssetId.IsValid() || Primitive.Mesh == nullptr || Primitive.Material == nullptr || !IsFiniteMatrix(Primitive.LocalToWorld))
        {
            return false;
        }
        const FMeshAsset& Mesh = *Primitive.Mesh;
        const FMaterialAsset* Resolved = InResources.ResolveMaterial(Primitive, Index);
        if (!Resolved) return false;
        const FMaterialAsset& Material = *Resolved;
        if (!Mesh.HasValidGeometry() || !HasRenderMeshPass(Material.PassMask, ERenderMeshPassMask::SceneColor) ||
            !IsFiniteNonNegativeRgb(Material.BaseColor) || (Mesh.bHasNormals && !IsFiniteMatrix(Primitive.NormalToWorld)) ||
            !IsMaterialBindingValid(Material, InResources))
        {
            return false;
        }
        const uint32 IndexStride = Mesh.IndexFormat == EPixelFormat::R16_UINT ? 2u : 4u;
        if (!HasBufferUsage(*Mesh.VertexBuffer, EBufferUsageFlags::VertexBuffer) || !HasBufferUsage(*Mesh.IndexBuffer, EBufferUsageFlags::IndexBuffer) || !FitsBuffer(Mesh.VertexCount, VertexStride, Mesh.VertexBuffer->GetDesc().Size) || !FitsBuffer(Mesh.IndexCount, IndexStride, Mesh.IndexBuffer->GetDesc().Size))
        {
            return false;
        }
        const Math::Matrix4f LocalToClip = Camera.ViewProjection * Primitive.LocalToWorld;
        if (!IsFiniteMatrix(LocalToClip))
        {
            return false;
        }
    }
    return true;
}

const char* FBasePass::GetPassName() const
{
    return "BasePass";
}

ERFGQueueType FBasePass::GetQueueType() const
{
    return ERFGQueueType::Graphics;
}

void FBasePass::Setup(FRenderPassSetupContext& Context)
{
    if (Context.GraphBridge == nullptr || Context.RenderScene == nullptr || !IsConfigurationValid(Resources, *Context.RenderScene))
    {
        return;
    }

    FRFGAccessDesc ColorWrite;
    ColorWrite.Access = ERFGAccessType::Write;
    ColorWrite.State = ERHIResourceState::RenderTarget;
    ColorWrite.PipelineStage = ERFGPipelineStage::Graphics;
    FRFGAccessDesc DepthAccess = ColorWrite;
    DepthAccess.State = ERHIResourceState::DepthStencilWrite;

    const FRFGResourceHandle SceneColor = Context.GraphBridge->ImportTexture("SceneColor", Resources.SceneColorTexture, ERHIResourceState::Undefined);
    const FRFGResourceHandle SceneDepth = Context.GraphBridge->ImportTexture("Depth", Resources.SceneDepthTexture, ERHIResourceState::Undefined);
    Context.GraphBridge->Write(Context.PassHandle, SceneColor, ColorWrite);
    Context.GraphBridge->Write(Context.PassHandle, SceneDepth, DepthAccess);
    Context.GraphBridge->MarkOutput(SceneColor);
    Context.GraphBridge->MarkOutput(SceneDepth);

    FRFGAccessDesc VertexRead;
    VertexRead.Access = ERFGAccessType::Read;
    VertexRead.State = ERHIResourceState::VertexBuffer;
    VertexRead.ShaderStage = EShaderStage::Vertex;
    VertexRead.PipelineStage = ERFGPipelineStage::Graphics;
    FRFGAccessDesc IndexRead = VertexRead;
    IndexRead.State = ERHIResourceState::IndexBuffer;
    FRFGAccessDesc TextureRead = VertexRead;
    TextureRead.State = ERHIResourceState::ShaderResource;
    TextureRead.ShaderStage = EShaderStage::Pixel;
    FRFGAccessDesc ViewUniformRead = TextureRead;
    ViewUniformRead.State = ERHIResourceState::ConstantBuffer;
    ViewUniformRead.ShaderStage = ViewUniformStages;
    FRFGAccessDesc MaterialUniformRead = TextureRead;
    MaterialUniformRead.State = ERHIResourceState::ConstantBuffer;

    const FRFGResourceHandle ViewUniforms = Context.GraphBridge->ImportBuffer("BasePassViewUniforms", Resources.View.UniformBuffer, ERHIResourceState::ConstantBuffer);
    Context.GraphBridge->Read(Context.PassHandle, ViewUniforms, ViewUniformRead);
    const FRFGResourceHandle ShadowDepth = Context.GraphBridge->ImportTexture("DirectionalShadowDepth", Resources.View.ShadowDepthTexture, ERHIResourceState::Undefined);
    Context.GraphBridge->Read(Context.PassHandle, ShadowDepth, TextureRead);

    HashSet<FRHIBuffer*> VertexBuffers;
    HashSet<FRHIBuffer*> IndexBuffers;
    HashSet<FRHIBuffer*> MaterialBuffers;
    HashSet<FRHITexture*> SampledTextures;
    for (Array<FRenderMeshProxy>::SizeType Index = 0; Index < Context.RenderScene->Meshes.Size(); ++Index)
    {
        const auto& Primitive = Context.RenderScene->Meshes[Index];
        const FMeshAsset& Mesh = *Primitive.Mesh;
        const FMaterialAsset& Material = *Resources.ResolveMaterial(Primitive, Index);
        if (VertexBuffers.Insert(Mesh.VertexBuffer))
        {
            const FRFGResourceHandle VertexBuffer = Context.GraphBridge->ImportBuffer("BasePassVertexBuffer", Mesh.VertexBuffer, ERHIResourceState::VertexBuffer);
            Context.GraphBridge->Read(Context.PassHandle, VertexBuffer, VertexRead);
        }
        if (IndexBuffers.Insert(Mesh.IndexBuffer))
        {
            const FRFGResourceHandle IndexBuffer = Context.GraphBridge->ImportBuffer("BasePassIndexBuffer", Mesh.IndexBuffer, ERHIResourceState::IndexBuffer);
            Context.GraphBridge->Read(Context.PassHandle, IndexBuffer, IndexRead);
        }
        if (MaterialBuffers.Insert(Material.MaterialUniformBuffer))
        {
            const FRFGResourceHandle MaterialBuffer = Context.GraphBridge->ImportBuffer("BasePassMaterialUniforms", Material.MaterialUniformBuffer, ERHIResourceState::ConstantBuffer);
            Context.GraphBridge->Read(Context.PassHandle, MaterialBuffer, MaterialUniformRead);
        }
        FRHITexture* const MaterialTextures[ShaderBindings::MaterialTextureSlotCount] = {
            Material.BaseColorTexture,
            Material.MetallicRoughnessTexture,
            Material.NormalTexture,
            Material.OcclusionTexture,
            Material.EmissiveTexture,
        };
        for (FRHITexture* const SampledTexture : MaterialTextures)
        {
            if (SampledTextures.Insert(SampledTexture))
            {
                const FRFGResourceHandle Texture = Context.GraphBridge->ImportTexture("BasePassMaterialTexture", SampledTexture, ERHIResourceState::ShaderResource);
                FRFGAccessDesc MaterialTextureRead = TextureRead;
                MaterialTextureRead.MipCount = SampledTexture->GetDesc().MipLevels;
                Context.GraphBridge->Read(Context.PassHandle, Texture, MaterialTextureRead);
            }
        }
    }
}

void FBasePass::Record(FRenderPassRecordContext& Context)
{
    if (Context.PassContext == nullptr || Context.RenderScene == nullptr || !IsConfigurationValid(Resources, *Context.RenderScene))
    {
        return;
    }
    FRHICommandList* const CommandList = Context.PassContext->GetCommandList();
    if (CommandList == nullptr)
    {
        return;
    }

    const FRenderScene& RenderScene = *Context.RenderScene;
    CommandList->SetGraphicsPipeline(Resources.Pipeline);

    const FRHITextureDesc& ColorDesc = Resources.SceneColorTexture->GetDesc();
    FRHIRenderPassDesc RenderPass;
    RenderPass.RenderArea.Width = ColorDesc.Width;
    RenderPass.RenderArea.Height = ColorDesc.Height;
    RenderPass.ColorAttachmentCount = 1;
    RenderPass.ColorAttachments[0].RenderTarget = Resources.SceneColorView;
    RenderPass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Clear;
    RenderPass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
    // Linear HDR background clear color (mapped through ACESFit in PostProcess).
    RenderPass.ColorAttachments[0].ClearColor[0] = 0.003f;
    RenderPass.ColorAttachments[0].ClearColor[1] = 0.007f;
    RenderPass.ColorAttachments[0].ClearColor[2] = 0.013f;
    RenderPass.ColorAttachments[0].ClearColor[3] = 1.0f;
    RenderPass.bHasDepthStencil = true;
    RenderPass.DepthStencilAttachment.DepthStencilTarget = Resources.SceneDepthView;
    RenderPass.DepthStencilAttachment.LoadOp = EAttachmentLoadOp::Clear;
    RenderPass.DepthStencilAttachment.StoreOp = EAttachmentStoreOp::Store;
    RenderPass.DepthStencilAttachment.ClearDepth = 1.0f;
    RenderPass.DepthStencilAttachment.ClearStencil = 0;
    CommandList->BeginRenderPass(RenderPass);

    FRHIViewport Viewport;
    Viewport.Width = static_cast<float>(ColorDesc.Width);
    Viewport.Height = static_cast<float>(ColorDesc.Height);
    CommandList->SetViewport(Viewport);
    FRHIScissorRect Scissor;
    Scissor.Width = static_cast<int32>(ColorDesc.Width);
    Scissor.Height = static_cast<int32>(ColorDesc.Height);
    CommandList->SetScissorRect(Scissor);

    CommandList->SetBindGroup(ShaderBindings::BasePassViewSet, Resources.View.BindGroup);
    for (Array<FRenderMeshProxy>::SizeType Index = 0; Index < RenderScene.Meshes.Size(); ++Index)
    {
        const auto& Primitive = RenderScene.Meshes[Index];
        const FMeshAsset& Mesh = *Primitive.Mesh;
        const FMaterialAsset& Material = *Resources.ResolveMaterial(Primitive, Index);
        FObjectConstants Constants;
        Constants.LocalToWorld = Primitive.LocalToWorld;
        if (Mesh.bHasNormals)
        {
            for (std::size_t Row = 0; Row < 3; ++Row)
            {
                const float RowFlag = Row == 0 ? 1.0f : (Row == 1 && Mesh.bHasTangents ? 1.0f : 0.0f);
                Constants.NormalToWorldRows[Row] = Math::Vector4f(Primitive.NormalToWorld(Row, 0), Primitive.NormalToWorld(Row, 1), Primitive.NormalToWorld(Row, 2), RowFlag);
            }
        }
        CommandList->SetBindGroup(ShaderBindings::BasePassMaterialSet, Material.MaterialBindGroup);
        CommandList->SetVertexBuffer(0, Mesh.VertexBuffer, 0);
        CommandList->SetIndexBuffer(Mesh.IndexBuffer, 0, Mesh.IndexFormat);
        CommandList->SetPushConstants(BasePassPushStages, &Constants, sizeof(FObjectConstants));
        CommandList->DrawIndexed(Mesh.IndexCount, 1, 0, 0, 0);
    }
    CommandList->EndRenderPass();
}

FBasePassPipeline::FBasePassPipeline(const FBasePassResources& InResources) noexcept : Resources(InResources), Pass(InResources) {}

const char* FBasePassPipeline::GetName() const
{
    return "BasePassPipeline";
}

EShadingPath FBasePassPipeline::GetShadingPath() const
{
    return EShadingPath::Deferred;
}

void FBasePassPipeline::BuildPasses(const FRendererFrameContext& FrameContext, const FRenderScene& RenderScene, const FRenderView& RenderView, FRenderPipelinePlan& OutPlan)
{
    static_cast<void>(FrameContext);
    static_cast<void>(RenderView);
    OutPlan.Reset();
    if (FBasePass::IsConfigurationValid(Resources, RenderScene))
    {
        static_cast<void>(OutPlan.Passes.TryPushBack(&Pass));
    }
}

} // namespace LE
