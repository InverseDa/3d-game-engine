#include "Renderer/PostProcessPass.h"

#include "Execute/RFGPassContext.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITexture.h"
#include "Renderer/RenderGraphBuilderBridge.h"
#include "Renderer/ShaderContracts.h"

namespace LE
{

FPostProcessPass::FPostProcessPass(const FPostProcessPassResources& InResources) noexcept : Resources(InResources) {}

bool FPostProcessPass::IsConfigurationValid(const FPostProcessPassResources& Resources) noexcept
{
    if (Resources.SceneColorTexture == nullptr || Resources.SceneColorView == nullptr ||
        Resources.SceneColorView->GetTexture() != Resources.SceneColorTexture || Resources.BackBufferView == nullptr ||
        Resources.BackBufferView->GetTexture() == nullptr || Resources.Pipeline == nullptr || Resources.BindGroup == nullptr)
    {
        return false;
    }
    const FRHITextureDesc& BackBuffer = Resources.BackBufferView->GetTexture()->GetDesc();
    const FRHITextureDesc& SceneColor = Resources.SceneColorTexture->GetDesc();
    const FRHITextureViewDesc& BackBufferView = Resources.BackBufferView->GetDesc();
    const FRHIPipelineDesc_Graphics& Pipeline = Resources.Pipeline->GetDesc();
    const FRHIBindGroupDesc& BindGroup = Resources.BindGroup->GetDesc();
    const EPixelFormat BackBufferViewFormat = BackBufferView.Format == EPixelFormat::Unknown ? BackBuffer.Format : BackBufferView.Format;
    return BackBuffer.Width > 0 && BackBuffer.Height > 0 && BackBuffer.bIsRenderTarget && SceneColor.Width > 0 && SceneColor.Height > 0 &&
           SceneColor.Format == SceneColorFormat && SceneColor.bIsShaderResource && Pipeline.RenderTargetCount == 1 &&
           Pipeline.RenderTargetFormats[0] == BackBufferViewFormat && Pipeline.DepthStencilFormat == EPixelFormat::Unknown &&
           Pipeline.BindGroupLayouts.Size() == 1 && Pipeline.BindGroupLayouts[0] != nullptr &&
           BindGroup.Layout == Pipeline.BindGroupLayouts[0] &&
           Pipeline.BindGroupLayouts[0]->GetDesc().SetIndex == ShaderBindings::PostProcessSet;
}

const char* FPostProcessPass::GetPassName() const
{
    return "PostProcessPass";
}

ERFGQueueType FPostProcessPass::GetQueueType() const
{
    return ERFGQueueType::Graphics;
}

void FPostProcessPass::Setup(FRenderPassSetupContext& Context)
{
    if (Context.GraphBridge == nullptr || !IsConfigurationValid(Resources))
    {
        return;
    }
    FRFGAccessDesc GraphicsRead;
    GraphicsRead.Access = ERFGAccessType::Read;
    GraphicsRead.State = ERHIResourceState::ShaderResource;
    GraphicsRead.ShaderStage = EShaderStage::Pixel;
    GraphicsRead.PipelineStage = ERFGPipelineStage::Graphics;
    FRFGAccessDesc GraphicsWrite;
    GraphicsWrite.Access = ERFGAccessType::Write;
    GraphicsWrite.State = ERHIResourceState::RenderTarget;
    GraphicsWrite.PipelineStage = ERFGPipelineStage::Graphics;

    const FRFGResourceHandle SceneColor = Context.GraphBridge->ImportTexture("SceneColor", Resources.SceneColorTexture, ERHIResourceState::Undefined);
    const char* const OutputName = (Resources.OutputResourceName != nullptr && Resources.OutputResourceName[0] != '\0') ? Resources.OutputResourceName : "BackBuffer";
    const FRFGResourceHandle OutputTarget = Context.GraphBridge->ImportTexture(OutputName, Resources.BackBufferView->GetTexture(), ERHIResourceState::Undefined);
    Context.GraphBridge->Read(Context.PassHandle, SceneColor, GraphicsRead);
    Context.GraphBridge->Write(Context.PassHandle, OutputTarget, GraphicsWrite);
    if (Resources.bMarkOutput)
    {
        Context.GraphBridge->MarkOutput(OutputTarget);
    }
}

void FPostProcessPass::Record(FRenderPassRecordContext& Context)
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
    CommandList->SetBindGroup(ShaderBindings::PostProcessSet, Resources.BindGroup);

    const FRHITextureDesc& BackBuffer = Resources.BackBufferView->GetTexture()->GetDesc();
    FRHIRenderPassDesc RenderPass;
    RenderPass.RenderArea.Width = BackBuffer.Width;
    RenderPass.RenderArea.Height = BackBuffer.Height;
    RenderPass.ColorAttachmentCount = 1;
    RenderPass.ColorAttachments[0].RenderTarget = Resources.BackBufferView;
    RenderPass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Clear;
    RenderPass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
    RenderPass.ColorAttachments[0].ClearColor[3] = 1.0f;
    CommandList->BeginRenderPass(RenderPass);

    FRHIViewport Viewport;
    Viewport.Width = static_cast<float>(BackBuffer.Width);
    Viewport.Height = static_cast<float>(BackBuffer.Height);
    CommandList->SetViewport(Viewport);
    FRHIScissorRect Scissor;
    Scissor.Width = static_cast<int32>(BackBuffer.Width);
    Scissor.Height = static_cast<int32>(BackBuffer.Height);
    CommandList->SetScissorRect(Scissor);
    CommandList->Draw(3, 1, 0);
    CommandList->EndRenderPass();
}

} // namespace LE
