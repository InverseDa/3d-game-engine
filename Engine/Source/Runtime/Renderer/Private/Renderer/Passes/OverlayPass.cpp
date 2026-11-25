#include "Renderer/OverlayPass.h"

#include "Execute/RFGPassContext.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITexture.h"
#include "Renderer/RenderGraphBuilderBridge.h"
#include "Renderer/ShaderContracts.h"

namespace LE
{

namespace
{

bool IsPipelineValidForOverlay(const FRHIPipeline_Graphics* const Pipeline, const EPixelFormat ColorFormat,
                               const EPixelFormat DepthFormat, const EPrimitiveTopology ExpectedTopology) noexcept
{
    if (Pipeline == nullptr)
    {
        return false;
    }
    const FRHIPipelineDesc_Graphics& Desc = Pipeline->GetDesc();
    return Desc.RenderTargetCount == 1 && Desc.RenderTargetFormats[0] == ColorFormat &&
           Desc.DepthStencilFormat == DepthFormat && Desc.Topology == ExpectedTopology &&
           Desc.BindGroupLayouts.IsEmpty() &&
           Desc.PushConstants.AcceptsWrite(EShaderStage::Vertex, sizeof(FOverlayConstants));
}

} // namespace

FOverlayPass::FOverlayPass(const FOverlayPassResources& InResources) noexcept : Resources(InResources) {}

bool FOverlayPass::IsConfigurationValid(const FOverlayPassResources& Resources) noexcept
{
    if (Resources.ColorTexture == nullptr || Resources.ColorView == nullptr ||
        Resources.ColorView->GetTexture() != Resources.ColorTexture ||
        Resources.DepthTexture == nullptr || Resources.DepthView == nullptr ||
        Resources.DepthView->GetTexture() != Resources.DepthTexture)
    {
        return false;
    }
    const FRHITextureDesc& ColorDesc = Resources.ColorTexture->GetDesc();
    const FRHITextureDesc& DepthDesc = Resources.DepthTexture->GetDesc();
    const FRHITextureViewDesc& ColorViewDesc = Resources.ColorView->GetDesc();
    const FRHITextureViewDesc& DepthViewDesc = Resources.DepthView->GetDesc();
    const EPixelFormat ColorFormat = ColorViewDesc.Format == EPixelFormat::Unknown ? ColorDesc.Format : ColorViewDesc.Format;
    const EPixelFormat DepthFormat = DepthViewDesc.Format == EPixelFormat::Unknown ? DepthDesc.Format : DepthViewDesc.Format;
    if (ColorDesc.Width == 0 || ColorDesc.Height == 0 || !ColorDesc.bIsRenderTarget ||
        DepthDesc.Width != ColorDesc.Width || DepthDesc.Height != ColorDesc.Height || !DepthDesc.bIsDepthStencil)
    {
        return false;
    }

    const bool bHasAnyGeometry = Resources.DepthLineVertexCount > 0 || Resources.DepthTriangleVertexCount > 0 ||
                                 Resources.TopLineVertexCount > 0 || Resources.TopTriangleVertexCount > 0;
    if (bHasAnyGeometry && Resources.VertexBuffer == nullptr)
    {
        return false;
    }
    if (Resources.DepthLineVertexCount > 0 &&
        !IsPipelineValidForOverlay(Resources.DepthLinePipeline, ColorFormat, DepthFormat, EPrimitiveTopology::LineList))
    {
        return false;
    }
    if (Resources.DepthTriangleVertexCount > 0 &&
        !IsPipelineValidForOverlay(Resources.DepthTrianglePipeline, ColorFormat, DepthFormat, EPrimitiveTopology::TriangleList))
    {
        return false;
    }
    if (Resources.TopLineVertexCount > 0 &&
        !IsPipelineValidForOverlay(Resources.TopLinePipeline, ColorFormat, DepthFormat, EPrimitiveTopology::LineList))
    {
        return false;
    }
    if (Resources.TopTriangleVertexCount > 0 &&
        !IsPipelineValidForOverlay(Resources.TopTrianglePipeline, ColorFormat, DepthFormat, EPrimitiveTopology::TriangleList))
    {
        return false;
    }
    return true;
}

const char* FOverlayPass::GetPassName() const
{
    return "OverlayPass";
}

ERFGQueueType FOverlayPass::GetQueueType() const
{
    return ERFGQueueType::Graphics;
}

void FOverlayPass::Setup(FRenderPassSetupContext& Context)
{
    if (Context.GraphBridge == nullptr || !IsConfigurationValid(Resources))
    {
        return;
    }

    const char* const ColorName = (Resources.TargetResourceName != nullptr && Resources.TargetResourceName[0] != '\0')
                                      ? Resources.TargetResourceName
                                      : "ViewportColor";
    const FRFGResourceHandle ColorTarget = Context.GraphBridge->ImportTexture(ColorName, Resources.ColorTexture, ERHIResourceState::Undefined);
    const FRFGResourceHandle SceneDepth = Context.GraphBridge->ImportTexture("SceneDepth", Resources.DepthTexture, ERHIResourceState::Undefined);

    // Keep SceneDepth in DepthStencilAttachment layout to match dynamic rendering
    // without redundant transitions; overlay pipelines disable depth writes.
    FRFGAccessDesc DepthAccess;
    DepthAccess.Access = ERFGAccessType::Read;
    DepthAccess.State = ERHIResourceState::DepthStencilWrite;
    DepthAccess.PipelineStage = ERFGPipelineStage::Graphics;
    Context.GraphBridge->Read(Context.PassHandle, SceneDepth, DepthAccess);

    FRFGAccessDesc ColorWrite;
    ColorWrite.Access = ERFGAccessType::Write;
    ColorWrite.State = ERHIResourceState::RenderTarget;
    ColorWrite.PipelineStage = ERFGPipelineStage::Graphics;
    Context.GraphBridge->Write(Context.PassHandle, ColorTarget, ColorWrite);
}

void FOverlayPass::Record(FRenderPassRecordContext& Context)
{
    if (Context.PassContext == nullptr || !IsConfigurationValid(Resources))
    {
        return;
    }
    const bool bHasAnyGeometry = Resources.DepthLineVertexCount > 0 || Resources.DepthTriangleVertexCount > 0 ||
                                 Resources.TopLineVertexCount > 0 || Resources.TopTriangleVertexCount > 0;
    if (!bHasAnyGeometry)
    {
        return;
    }

    FRHICommandList* const CommandList = Context.PassContext->GetCommandList();
    if (CommandList == nullptr)
    {
        return;
    }

    FRHIPipeline_Graphics* InitialPipeline = nullptr;
    if (Resources.DepthLineVertexCount > 0) InitialPipeline = Resources.DepthLinePipeline;
    else if (Resources.DepthTriangleVertexCount > 0) InitialPipeline = Resources.DepthTrianglePipeline;
    else if (Resources.TopLineVertexCount > 0) InitialPipeline = Resources.TopLinePipeline;
    else if (Resources.TopTriangleVertexCount > 0) InitialPipeline = Resources.TopTrianglePipeline;
    if (InitialPipeline == nullptr)
    {
        return;
    }

    CommandList->SetGraphicsPipeline(InitialPipeline);

    const FRHITextureDesc& ColorDesc = Resources.ColorTexture->GetDesc();
    FRHIRenderPassDesc RenderPass;
    RenderPass.RenderArea.Width = ColorDesc.Width;
    RenderPass.RenderArea.Height = ColorDesc.Height;
    RenderPass.ColorAttachmentCount = 1;
    RenderPass.ColorAttachments[0].RenderTarget = Resources.ColorView;
    RenderPass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Load;
    RenderPass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
    RenderPass.bHasDepthStencil = true;
    RenderPass.DepthStencilAttachment.DepthStencilTarget = Resources.DepthView;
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

    FOverlayConstants Constants;
    Constants.ViewProjection = Resources.ViewProjection;

    auto DrawRange = [&](FRHIPipeline_Graphics* Pipeline, uint32 VertexOffset, uint32 VertexCount) {
        if (Pipeline == nullptr || VertexCount == 0)
        {
            return;
        }
        CommandList->SetGraphicsPipeline(Pipeline);
        CommandList->SetPushConstants(EShaderStage::Vertex, &Constants, sizeof(Constants));
        CommandList->SetVertexBuffer(0, Resources.VertexBuffer, static_cast<uint64>(VertexOffset) * sizeof(FOverlayVertex));
        CommandList->Draw(VertexCount, 1, 0);
    };

    DrawRange(Resources.DepthLinePipeline, Resources.DepthLineVertexOffset, Resources.DepthLineVertexCount);
    DrawRange(Resources.DepthTrianglePipeline, Resources.DepthTriangleVertexOffset, Resources.DepthTriangleVertexCount);
    DrawRange(Resources.TopLinePipeline, Resources.TopLineVertexOffset, Resources.TopLineVertexCount);
    DrawRange(Resources.TopTrianglePipeline, Resources.TopTriangleVertexOffset, Resources.TopTriangleVertexCount);

    CommandList->EndRenderPass();
}

} // namespace LE
