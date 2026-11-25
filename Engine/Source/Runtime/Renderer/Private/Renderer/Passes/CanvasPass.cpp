#include "Renderer/CanvasPass.h"

#include "Execute/RFGPassContext.h"
#include "Math/MathUtility.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITexture.h"
#include "Renderer/RenderGraphBuilderBridge.h"
#include "Renderer/ShaderContracts.h"

namespace LE
{

FCanvasPass::FCanvasPass(const FCanvasPassResources& InResources) noexcept : Resources(InResources) {}

bool FCanvasPass::IsConfigurationValid(const FCanvasPassResources& Resources) noexcept
{
    if (Resources.BackBufferView == nullptr || Resources.BackBufferView->GetTexture() == nullptr ||
        Resources.Pipeline == nullptr || Resources.DrawList == nullptr)
    {
        return false;
    }
    const FRHITextureDesc& BackBuffer = Resources.BackBufferView->GetTexture()->GetDesc();
    const FRHITextureViewDesc& BackBufferView = Resources.BackBufferView->GetDesc();
    const FRHIPipelineDesc_Graphics& Pipeline = Resources.Pipeline->GetDesc();
    const EPixelFormat BackBufferViewFormat = BackBufferView.Format == EPixelFormat::Unknown ? BackBuffer.Format : BackBufferView.Format;
    if (BackBuffer.Width == 0 || BackBuffer.Height == 0 || !BackBuffer.bIsRenderTarget ||
        Pipeline.RenderTargetCount != 1 || Pipeline.RenderTargetFormats[0] != BackBufferViewFormat ||
        Pipeline.DepthStencilFormat != EPixelFormat::Unknown || Pipeline.BindGroupLayouts.Size() != 1 ||
        Pipeline.BindGroupLayouts[0] == nullptr ||
        Pipeline.BindGroupLayouts[0]->GetDesc().SetIndex != ShaderBindings::CanvasSet ||
        !Pipeline.PushConstants.AcceptsWrite(EShaderStage::Vertex | EShaderStage::Pixel, sizeof(FCanvasConstants)))
    {
        return false;
    }
    if (Resources.SampledViewportTexture != nullptr)
    {
        const FRHITextureDesc& ViewportDesc = Resources.SampledViewportTexture->GetDesc();
        if (ViewportDesc.Width == 0 || ViewportDesc.Height == 0 || !ViewportDesc.bIsShaderResource)
        {
            return false;
        }
    }
    if (!Resources.DrawList->Commands.IsEmpty())
    {
        if (Resources.CommandBindGroups.Size() != Resources.DrawList->Commands.Size())
        {
            return false;
        }
        if (Resources.DrawList->Vertices.IsEmpty() || Resources.DrawList->Indices.IsEmpty() ||
            Resources.VertexBuffer == nullptr || Resources.IndexBuffer == nullptr)
        {
            return false;
        }
    }
    return true;
}

const char* FCanvasPass::GetPassName() const
{
    return "CanvasPass";
}

ERFGQueueType FCanvasPass::GetQueueType() const
{
    return ERFGQueueType::Graphics;
}

void FCanvasPass::Setup(FRenderPassSetupContext& Context)
{
    if (Context.GraphBridge == nullptr || !IsConfigurationValid(Resources))
    {
        return;
    }

    if (Resources.SampledViewportTexture != nullptr)
    {
        FRFGAccessDesc GraphicsRead;
        GraphicsRead.Access = ERFGAccessType::Read;
        GraphicsRead.State = ERHIResourceState::ShaderResource;
        GraphicsRead.ShaderStage = EShaderStage::Pixel;
        GraphicsRead.PipelineStage = ERFGPipelineStage::Graphics;
        const FRFGResourceHandle ViewportColor = Context.GraphBridge->ImportTexture("ViewportColor", Resources.SampledViewportTexture, ERHIResourceState::Undefined);
        Context.GraphBridge->Read(Context.PassHandle, ViewportColor, GraphicsRead);
    }

    FRFGAccessDesc GraphicsWrite;
    GraphicsWrite.Access = ERFGAccessType::Write;
    GraphicsWrite.State = ERHIResourceState::RenderTarget;
    GraphicsWrite.PipelineStage = ERFGPipelineStage::Graphics;
    const FRFGResourceHandle BackBuffer = Context.GraphBridge->ImportTexture("BackBuffer", Resources.BackBufferView->GetTexture(), ERHIResourceState::Undefined);
    Context.GraphBridge->Write(Context.PassHandle, BackBuffer, GraphicsWrite);
    Context.GraphBridge->MarkOutput(BackBuffer);
}

void FCanvasPass::Record(FRenderPassRecordContext& Context)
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

    const FCanvasDrawList& DrawList = *Resources.DrawList;
    const FRHITextureDesc& BackBuffer = Resources.BackBufferView->GetTexture()->GetDesc();
    FRHIRenderPassDesc RenderPass;
    RenderPass.RenderArea.Width = BackBuffer.Width;
    RenderPass.RenderArea.Height = BackBuffer.Height;
    RenderPass.ColorAttachmentCount = 1;
    RenderPass.ColorAttachments[0].RenderTarget = Resources.BackBufferView;
    RenderPass.ColorAttachments[0].LoadOp = EAttachmentLoadOp::Clear;
    RenderPass.ColorAttachments[0].StoreOp = EAttachmentStoreOp::Store;
    for (std::size_t Component = 0; Component < 4; ++Component)
    {
        RenderPass.ColorAttachments[0].ClearColor[Component] = DrawList.ClearColor[Component];
    }
    CommandList->BeginRenderPass(RenderPass);

    const float DisplayWidth = DrawList.DisplaySize.Values[0] > 0.0f ? DrawList.DisplaySize.Values[0] : static_cast<float>(BackBuffer.Width);
    const float DisplayHeight = DrawList.DisplaySize.Values[1] > 0.0f ? DrawList.DisplaySize.Values[1] : static_cast<float>(BackBuffer.Height);

    FRHIViewport Viewport;
    Viewport.Width = static_cast<float>(BackBuffer.Width);
    Viewport.Height = static_cast<float>(BackBuffer.Height);
    CommandList->SetViewport(Viewport);

    if (!DrawList.Commands.IsEmpty() && DisplayWidth > 0.0f && DisplayHeight > 0.0f)
    {
        CommandList->SetVertexBuffer(0, Resources.VertexBuffer, 0);
        CommandList->SetIndexBuffer(Resources.IndexBuffer, 0, EPixelFormat::R16_UINT);

        FCanvasConstants Constants;
        Constants.Scale = Math::Vector2f(2.0f / DisplayWidth, 2.0f / DisplayHeight);
        Constants.Translate = Math::Vector2f(-1.0f, -1.0f);
        Constants.Flags = DrawList.bDecodeVertexSRGB ? 1u : 0u;
        CommandList->SetPushConstants(EShaderStage::Vertex | EShaderStage::Pixel, &Constants, sizeof(Constants));

        const int32 TargetWidth = static_cast<int32>(BackBuffer.Width);
        const int32 TargetHeight = static_cast<int32>(BackBuffer.Height);
        for (std::size_t Index = 0; Index < DrawList.Commands.Size(); ++Index)
        {
            const FCanvasDrawCommand& Command = DrawList.Commands[Index];
            FRHIBindGroup* const BindGroup = Resources.CommandBindGroups[Index];
            if (Command.IndexCount == 0 || BindGroup == nullptr)
            {
                continue;
            }
            const int32 ClampedMinX = Math::Clamp(Command.ClipRect.X, 0, TargetWidth);
            const int32 ClampedMinY = Math::Clamp(Command.ClipRect.Y, 0, TargetHeight);
            const int32 ClampedMaxX = Math::Clamp(Command.ClipRect.X + Command.ClipRect.Width, 0, TargetWidth);
            const int32 ClampedMaxY = Math::Clamp(Command.ClipRect.Y + Command.ClipRect.Height, 0, TargetHeight);
            const int32 ScissorWidth = ClampedMaxX - ClampedMinX;
            const int32 ScissorHeight = ClampedMaxY - ClampedMinY;
            if (ScissorWidth <= 0 || ScissorHeight <= 0)
            {
                continue;
            }
            FRHIScissorRect Scissor;
            Scissor.X = ClampedMinX;
            Scissor.Y = ClampedMinY;
            Scissor.Width = ScissorWidth;
            Scissor.Height = ScissorHeight;
            CommandList->SetScissorRect(Scissor);
            CommandList->SetBindGroup(ShaderBindings::CanvasSet, BindGroup);
            CommandList->DrawIndexed(Command.IndexCount, 1, Command.IndexOffset, Command.VertexOffset, 0);
        }
    }

    CommandList->EndRenderPass();
}

} // namespace LE
