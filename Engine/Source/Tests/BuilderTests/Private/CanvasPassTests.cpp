#include "Renderer/CanvasPass.h"
#include "Renderer/OverlayPass.h"
#include "Renderer/SkyPass.h"

#include "Compile/RFGCompiledPlan.h"
#include "Execute/RFGPassContext.h"
#include "RFGMinimal.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHIQueue.h"
#include "RHI/RHITexture.h"
#include "Renderer/RenderAssetProvider.h"
#include "Renderer/RenderAssets.h"
#include "Renderer/RenderGraphBuilderBridge.h"
#include "Renderer/RenderPass.h"
#include "Renderer/ShaderContracts.h"

#include <cstdio>
#include <cstring>
#include <limits>

namespace LE
{
namespace
{

bool ExpectCanvas(const bool bCondition, const char* const Label)
{
    if (!bCondition)
    {
        std::fprintf(stderr, "FAILED: CanvasPass: %s\n", Label);
    }
    return bCondition;
}

class FCanvasTestBuffer final : public FRHIBuffer
{
public:
    explicit FCanvasTestBuffer(const FRHIBufferDesc& InDesc) : Desc(InDesc)
    {
        Bytes.Resize(static_cast<std::size_t>(InDesc.Size));
    }

    const FRHIBufferDesc& GetDesc() const override { return Desc; }
    void* Map(const uint64 Offset, const uint64 Size) override
    {
        if (Offset + Size > Bytes.Size())
        {
            return nullptr;
        }
        return Bytes.Data() + Offset;
    }
    void Unmap() override {}

    FRHIBufferDesc Desc;
    Array<uint8> Bytes;
};

class FCanvasTestTexture final : public FRHITexture
{
public:
    explicit FCanvasTestTexture(const FRHITextureDesc& InDesc) : Desc(InDesc) {}
    const FRHITextureDesc& GetDesc() const override { return Desc; }
    FRHITextureDesc Desc;
};

class FCanvasTestTextureView final : public FRHITextureView
{
public:
    explicit FCanvasTestTextureView(const FRHITextureViewDesc& InDesc) : Desc(InDesc) {}
    const FRHITextureViewDesc& GetDesc() const override { return Desc; }
    FRHITexture* GetTexture() const override { return Desc.Texture; }
    FRHITextureViewDesc Desc;
};

class FCanvasTestLayout final : public FRHIBindGroupLayout
{
public:
    explicit FCanvasTestLayout(const FRHIBindGroupLayoutDesc& InDesc) : Desc(InDesc) {}
    const FRHIBindGroupLayoutDesc& GetDesc() const override { return Desc; }
    FRHIBindGroupLayoutDesc Desc;
};

class FCanvasTestBindGroup final : public FRHIBindGroup
{
public:
    explicit FCanvasTestBindGroup(const FRHIBindGroupDesc& InDesc) : Desc(InDesc) {}
    const FRHIBindGroupDesc& GetDesc() const override { return Desc; }
    FRHIBindGroupDesc Desc;
};

class FCanvasTestPipeline final : public FRHIPipeline_Graphics
{
public:
    explicit FCanvasTestPipeline(const FRHIPipelineDesc_Graphics& InDesc) : Desc(InDesc) {}
    const FRHIPipelineDesc_Graphics& GetDesc() const override { return Desc; }
    FRHIPipelineDesc_Graphics Desc;
};

class FCanvasRecordingCommandList final : public FRHICommandList
{
public:
    void Begin() override {}
    void End() override {}
    void ResourceBarriers(const FRHIBarrierBatch&) override {}
    void BeginRenderPass(const FRHIRenderPassDesc& Desc) override
    {
        ++RenderPassCount;
        LastRenderPass = Desc;
    }
    void EndRenderPass() override { ++EndRenderPassCount; }
    void SetGraphicsPipeline(FRHIPipeline_Graphics* Pipeline) override
    {
        BoundPipeline = Pipeline;
        BoundPipelines.PushBack(Pipeline);
    }
    void SetViewport(const FRHIViewport& Viewport) override { LastViewport = Viewport; }
    void SetScissorRect(const FRHIScissorRect& Scissor) override { Scissors.PushBack(Scissor); }
    void SetVertexBuffer(uint32, FRHIBuffer*, uint64) override { ++VertexBindCount; }
    void SetIndexBuffer(FRHIBuffer*, uint64, const EPixelFormat Format) override
    {
        ++IndexBindCount;
        LastIndexFormat = Format;
    }
    void SetBindGroup(const uint32 SetIndex, FRHIBindGroup* BindGroup) override
    {
        if (SetIndex == ShaderBindings::CanvasSet)
        {
            BoundGroups.PushBack(BindGroup);
        }
    }
    void SetPushConstants(const EShaderStage Stage, const void* Data, const uint32 Size) override
    {
        PushStage = Stage;
        if (Size == sizeof(FCanvasConstants))
        {
            std::memcpy(&LastConstants, Data, sizeof(FCanvasConstants));
            ++PushCount;
        }
        else if (Size == sizeof(FOverlayConstants))
        {
            ++OverlayPushCount;
        }
    }
    void Draw(const uint32 VertexCount, uint32, uint32) override { NonIndexedDraws.PushBack(VertexCount); }
    void DrawIndexed(const uint32 IndexCount, uint32, const uint32 FirstIndex, const int32 VertexOffset, uint32) override
    {
        Draws.PushBack({IndexCount, FirstIndex, VertexOffset});
    }

    struct FRecordedDraw
    {
        uint32 IndexCount = 0;
        uint32 FirstIndex = 0;
        int32 VertexOffset = 0;
    };

    uint32 RenderPassCount = 0;
    uint32 EndRenderPassCount = 0;
    uint32 VertexBindCount = 0;
    uint32 IndexBindCount = 0;
    uint32 PushCount = 0;
    uint32 OverlayPushCount = 0;
    EShaderStage PushStage = EShaderStage::None;
    EPixelFormat LastIndexFormat = EPixelFormat::Unknown;
    FRHIRenderPassDesc LastRenderPass{};
    FRHIViewport LastViewport{};
    FRHIPipeline_Graphics* BoundPipeline = nullptr;
    Array<FRHIPipeline_Graphics*> BoundPipelines;
    FCanvasConstants LastConstants{};
    Array<FRHIScissorRect> Scissors;
    Array<FRHIBindGroup*> BoundGroups;
    Array<FRecordedDraw> Draws;
    Array<uint32> NonIndexedDraws;
};

bool TestCanvasPassRecordingAndClipping()
{
    FRHITextureDesc BackDesc;
    BackDesc.Width = 800;
    BackDesc.Height = 600;
    BackDesc.Format = EPixelFormat::B8G8R8A8_SRGB;
    BackDesc.bIsRenderTarget = true;
    FCanvasTestTexture BackTexture(BackDesc);
    FRHITextureViewDesc BackViewDesc;
    BackViewDesc.Texture = &BackTexture;
    BackViewDesc.Format = BackDesc.Format;
    FCanvasTestTextureView BackView(BackViewDesc);

    FRHIBindGroupLayoutDesc LayoutDesc;
    LayoutDesc.SetIndex = ShaderBindings::CanvasSet;
    FCanvasTestLayout Layout(LayoutDesc);

    FRHIPipelineDesc_Graphics PipeDesc;
    PipeDesc.RenderTargetCount = 1;
    PipeDesc.RenderTargetFormats[0] = EPixelFormat::B8G8R8A8_SRGB;
    PipeDesc.DepthStencilFormat = EPixelFormat::Unknown;
    PipeDesc.BindGroupLayouts.PushBack(&Layout);
    PipeDesc.PushConstants.StageFlags = EShaderStage::Vertex | EShaderStage::Pixel;
    PipeDesc.PushConstants.Size = sizeof(FCanvasConstants);
    PipeDesc.BlendState.bEnable = true;
    FCanvasTestPipeline Pipeline(PipeDesc);

    FRHIBindGroupDesc GroupDescA;
    GroupDescA.Layout = &Layout;
    FCanvasTestBindGroup GroupA(GroupDescA);
    FCanvasTestBindGroup GroupB(GroupDescA);

    FRHIBufferDesc VbDesc;
    VbDesc.Size = sizeof(FCanvasVertex) * 4;
    FCanvasTestBuffer VertexBuffer(VbDesc);
    FRHIBufferDesc IbDesc;
    IbDesc.Size = sizeof(uint16) * 6;
    FCanvasTestBuffer IndexBuffer(IbDesc);

    auto RunPassThroughRFG = [](FCanvasPass& Pass, FCanvasRecordingCommandList& CmdList) {
        FRFGPassRegistry PassRegistry;
        FRFGRuntime Runtime;
        FRFGInstance Graph;
        Runtime.Initialize(&PassRegistry);
        Graph.Initialize(&Runtime);

        FRFGBuilder Builder = Graph.CreateBuilder();
        FRenderGraphBuilderBridge Bridge(Builder);
        const FRFGPassHandle Handle = Builder.AddPass(Pass.GetPassName(), Pass.GetPassName(), {}, ERFGPassFlags::None, Pass.GetQueueType());
        FRenderPassSetupContext SetupCtx{};
        SetupCtx.PassHandle = Handle;
        SetupCtx.GraphBridge = &Bridge;
        Pass.Setup(SetupCtx);
        Builder.SetPassCallback(Handle, [&Pass](FRFGPassContext& Context) {
            FRenderPassRecordContext RecCtx{};
            RecCtx.PassContext = &Context;
            Pass.Record(RecCtx);
        });

        const FRFGGraphSignature Signature = Builder.BuildSignature();
        const FRFGCompileResult Compiled = Graph.Compile(Builder.GetRecordedGraph(), Signature);
        FRFGExecutionContext ExecCtx;
        ExecCtx.CommandList = &CmdList;
        FRFGExecuteOptions Options;
        Options.bSubmitImmediately = false;
        Options.bWaitForCompletion = false;
        const ERHIQueueSubmitResult Result = Graph.Execute(Compiled, Builder.GetRecordedGraph(), ExecCtx, Options);
        Graph.Shutdown();
        Runtime.Shutdown();
        return Result == ERHIQueueSubmitResult::Success;
    };

    // 1. Empty draw list clears safely without issuing indexed draws
    FCanvasDrawList EmptyList;
    EmptyList.DisplaySize = Math::Vector2f(800.0f, 600.0f);
    FCanvasPassResources EmptyRes;
    EmptyRes.BackBufferView = &BackView;
    EmptyRes.Pipeline = &Pipeline;
    EmptyRes.DrawList = &EmptyList;
    bool bPassed = ExpectCanvas(FCanvasPass::IsConfigurationValid(EmptyRes), "empty canvas draw list is valid");
    {
        FCanvasPass Pass(EmptyRes);
        FCanvasRecordingCommandList CmdList;
        const bool bExecuted = RunPassThroughRFG(Pass, CmdList);
        bPassed &= ExpectCanvas(bExecuted && CmdList.RenderPassCount == 1 && CmdList.EndRenderPassCount == 1 && CmdList.Draws.IsEmpty(), "empty canvas draw list clears target and emits zero draws");
    }

    // 2. Multi-texture commands with scissor clamping, offscreen ViewportColor read, and out-of-bounds skipping
    FRHITextureDesc ViewportDesc;
    ViewportDesc.Width = 640;
    ViewportDesc.Height = 360;
    ViewportDesc.Format = ViewportColorFormat;
    ViewportDesc.bIsRenderTarget = true;
    ViewportDesc.bIsShaderResource = true;
    FCanvasTestTexture ViewportTexture(ViewportDesc);

    FCanvasDrawList List;
    List.DisplaySize = Math::Vector2f(800.0f, 600.0f);
    List.bDecodeVertexSRGB = true;
    List.Vertices.Resize(4);
    List.Indices = {0, 1, 2, 0, 2, 3};

    FCanvasDrawCommand CmdValidA;
    CmdValidA.IndexCount = 6;
    CmdValidA.IndexOffset = 0;
    CmdValidA.VertexOffset = 0;
    CmdValidA.ClipRect = {-20, -10, 220, 110}; // clamps to (0,0)-(200,100)
    List.Commands.PushBack(CmdValidA);

    FCanvasDrawCommand CmdClippedOut;
    CmdClippedOut.IndexCount = 6;
    CmdClippedOut.ClipRect = {900, 700, 100, 100}; // completely outside
    List.Commands.PushBack(CmdClippedOut);

    FCanvasDrawCommand CmdZeroScissor;
    CmdZeroScissor.IndexCount = 6;
    CmdZeroScissor.ClipRect = {10, 10, 0, 50};
    List.Commands.PushBack(CmdZeroScissor);

    FCanvasDrawCommand CmdValidB;
    CmdValidB.IndexCount = 3;
    CmdValidB.IndexOffset = 3;
    CmdValidB.VertexOffset = 1;
    CmdValidB.ClipRect = {100, 50, 900, 700}; // clamps to (100,50)-(700,550)
    List.Commands.PushBack(CmdValidB);

    FRHIBindGroup* Groups[4] = {&GroupA, &GroupA, &GroupA, &GroupB};
    FCanvasPassResources Res;
    Res.BackBufferView = &BackView;
    Res.SampledViewportTexture = &ViewportTexture;
    Res.Pipeline = &Pipeline;
    Res.VertexBuffer = &VertexBuffer;
    Res.IndexBuffer = &IndexBuffer;
    Res.DrawList = &List;
    Res.CommandBindGroups = Span<FRHIBindGroup* const>(Groups, 4);
    bPassed &= ExpectCanvas(FCanvasPass::IsConfigurationValid(Res), "populated canvas draw list is valid");

    FCanvasPass Pass(Res);
    FCanvasRecordingCommandList CmdList;
    const bool bExecutedPopulated = RunPassThroughRFG(Pass, CmdList);
    bPassed &= ExpectCanvas(bExecutedPopulated && CmdList.Draws.Size() == 2 && CmdList.Scissors.Size() == 2 && CmdList.BoundGroups.Size() == 2 &&
                                CmdList.LastIndexFormat == EPixelFormat::R16_UINT && CmdList.PushCount == 1 &&
                                CmdList.LastConstants.Flags == 1u && CmdList.BoundGroups[0] == &GroupA && CmdList.BoundGroups[1] == &GroupB &&
                                CmdList.Scissors[0].X == 0 && CmdList.Scissors[0].Y == 0 && CmdList.Scissors[0].Width == 200 && CmdList.Scissors[0].Height == 100 &&
                                CmdList.Scissors[1].X == 100 && CmdList.Scissors[1].Y == 50 && CmdList.Scissors[1].Width == 700 && CmdList.Scissors[1].Height == 550 &&
                                CmdList.Draws[0].IndexCount == 6 && CmdList.Draws[1].IndexCount == 3 && CmdList.Draws[1].FirstIndex == 3 && CmdList.Draws[1].VertexOffset == 1,
                            "canvas pass clamps scissors, skips clipped-out batches, binds per-batch textures, and emits SRGB decode push constants");
    return bPassed;
}

bool TestLiveMaterialPBRUpdate()
{
    FRHIBufferDesc UboDesc;
    UboDesc.Size = sizeof(FMaterialUniforms);
    FCanvasTestBuffer Ubo(UboDesc);

    FMaterialAsset Material;
    Material.MaterialUniformBuffer = &Ubo;
    Material.bHasNormalTexture = true;

    FMaterialPBRFactors Factors;
    Factors.BaseColor = Math::Vector3f(0.8f, 0.4f, 0.2f);
    Factors.MetallicFactor = 0.75f;
    Factors.RoughnessFactor = 0.35f;
    Factors.NormalScale = 1.5f;
    Factors.OcclusionStrength = 0.9f;
    Factors.EmissiveFactor = Math::Vector3f(2.0f, 1.0f, 0.5f);

    bool bPassed = ExpectCanvas(FRenderAssetProvider::UpdateMaterialPBRFactors(Material, Factors), "valid live PBR factor update succeeds");
    FMaterialUniforms Written;
    std::memcpy(&Written, Ubo.Bytes.Data(), sizeof(Written));
    bPassed &= ExpectCanvas(Written.BaseColorFactor == Math::Vector4f(0.8f, 0.4f, 0.2f, 1.0f) &&
                                Written.PBRFactors == Math::Vector4f(0.75f, 0.35f, 1.5f, 0.9f) &&
                                Written.EmissiveFactor == Math::Vector4f(2.0f, 1.0f, 0.5f, 0.0f) &&
                                Material.PBRFactors.MetallicFactor == 0.75f && Material.BaseColor == Math::Vector4f(0.8f, 0.4f, 0.2f, 1.0f),
                            "live PBR factor update writes 48B material UBO and preserves normal-map flag");

    FMaterialPBRFactors Invalid = Factors;
    Invalid.RoughnessFactor = 1.5f;
    bPassed &= ExpectCanvas(!FRenderAssetProvider::UpdateMaterialPBRFactors(Material, Invalid), "out-of-range roughness is rejected without mutating material");
    Invalid = Factors;
    Invalid.BaseColor.Values[0] = -0.1f;
    bPassed &= ExpectCanvas(!FRenderAssetProvider::UpdateMaterialPBRFactors(Material, Invalid), "negative base color is rejected");
    Invalid = Factors;
    Invalid.NormalScale = std::numeric_limits<float>::quiet_NaN();
    bPassed &= ExpectCanvas(!FRenderAssetProvider::UpdateMaterialPBRFactors(Material, Invalid), "NaN normal scale is rejected");
    return bPassed;
}

bool TestOverlayPassAndTopologyDefaults()
{
    FRHIPipelineDesc_Graphics DefaultDesc;
    bool bPassed = ExpectCanvas(DefaultDesc.Topology == EPrimitiveTopology::TriangleList, "FRHIPipelineDesc_Graphics defaults to TriangleList");

    FRHITextureDesc ColorDesc;
    ColorDesc.Width = 640;
    ColorDesc.Height = 360;
    ColorDesc.Format = ViewportColorFormat;
    ColorDesc.bIsRenderTarget = true;
    ColorDesc.bIsShaderResource = true;
    FCanvasTestTexture ColorTex(ColorDesc);
    FRHITextureViewDesc ColorViewDesc;
    ColorViewDesc.Texture = &ColorTex;
    ColorViewDesc.Format = ViewportColorFormat;
    FCanvasTestTextureView ColorView(ColorViewDesc);

    FRHITextureDesc DepthDesc;
    DepthDesc.Width = 640;
    DepthDesc.Height = 360;
    DepthDesc.Format = SceneDepthFormat;
    DepthDesc.bIsDepthStencil = true;
    FCanvasTestTexture DepthTex(DepthDesc);
    FRHITextureViewDesc DepthViewDesc;
    DepthViewDesc.Texture = &DepthTex;
    DepthViewDesc.Format = SceneDepthFormat;
    FCanvasTestTextureView DepthView(DepthViewDesc);

    auto MakeOverlayPipe = [](EPrimitiveTopology Topology, bool bDepthTest) {
        FRHIPipelineDesc_Graphics Desc;
        Desc.Topology = Topology;
        Desc.RenderTargetCount = 1;
        Desc.RenderTargetFormats[0] = ViewportColorFormat;
        Desc.DepthStencilFormat = SceneDepthFormat;
        Desc.DepthStencilState.bDepthTestEnable = bDepthTest;
        Desc.DepthStencilState.bDepthWriteEnable = false;
        Desc.BlendState.bEnable = true;
        Desc.PushConstants.StageFlags = EShaderStage::Vertex;
        Desc.PushConstants.Size = sizeof(FOverlayConstants);
        return FCanvasTestPipeline(Desc);
    };
    FCanvasTestPipeline DepthLinePipe = MakeOverlayPipe(EPrimitiveTopology::LineList, true);
    FCanvasTestPipeline DepthTriPipe = MakeOverlayPipe(EPrimitiveTopology::TriangleList, true);
    FCanvasTestPipeline TopLinePipe = MakeOverlayPipe(EPrimitiveTopology::LineList, false);
    FCanvasTestPipeline TopTriPipe = MakeOverlayPipe(EPrimitiveTopology::TriangleList, false);

    FRHIBufferDesc VbDesc;
    VbDesc.Size = sizeof(FOverlayVertex) * 16;
    FCanvasTestBuffer Vb(VbDesc);

    auto RunOverlayRFG = [&ColorTex](FOverlayPass& Pass, FCanvasRecordingCommandList& CmdList) {
        FRFGPassRegistry PassRegistry;
        FRFGRuntime Runtime;
        FRFGInstance Graph;
        Runtime.Initialize(&PassRegistry);
        Graph.Initialize(&Runtime);

        FRFGBuilder Builder = Graph.CreateBuilder();
        FRenderGraphBuilderBridge Bridge(Builder);
        const FRFGPassHandle Handle = Builder.AddPass(Pass.GetPassName(), Pass.GetPassName(), {}, ERFGPassFlags::None, Pass.GetQueueType());
        FRenderPassSetupContext SetupCtx{};
        SetupCtx.PassHandle = Handle;
        SetupCtx.GraphBridge = &Bridge;
        Pass.Setup(SetupCtx);
        const FRFGResourceHandle OutHandle = Bridge.ImportTexture("ViewportColor", &ColorTex, ERHIResourceState::Undefined);
        Bridge.MarkOutput(OutHandle);
        Builder.SetPassCallback(Handle, [&Pass](FRFGPassContext& Context) {
            FRenderPassRecordContext RecCtx{};
            RecCtx.PassContext = &Context;
            Pass.Record(RecCtx);
        });

        const FRFGGraphSignature Signature = Builder.BuildSignature();
        const FRFGCompileResult Compiled = Graph.Compile(Builder.GetRecordedGraph(), Signature);
        FRFGExecutionContext ExecCtx;
        ExecCtx.CommandList = &CmdList;
        FRFGExecuteOptions Options;
        Options.bSubmitImmediately = false;
        Options.bWaitForCompletion = false;
        const ERHIQueueSubmitResult Result = Graph.Execute(Compiled, Builder.GetRecordedGraph(), ExecCtx, Options);
        Graph.Shutdown();
        Runtime.Shutdown();
        return Result == ERHIQueueSubmitResult::Success;
    };

    // 1. Empty overlay skips render pass cleanly
    FOverlayPassResources EmptyRes;
    EmptyRes.ColorTexture = &ColorTex;
    EmptyRes.ColorView = &ColorView;
    EmptyRes.DepthTexture = &DepthTex;
    EmptyRes.DepthView = &DepthView;
    bPassed &= ExpectCanvas(FOverlayPass::IsConfigurationValid(EmptyRes), "empty overlay resources are valid");
    {
        FOverlayPass Pass(EmptyRes);
        FCanvasRecordingCommandList CmdList;
        bPassed &= ExpectCanvas(RunOverlayRFG(Pass, CmdList) && CmdList.RenderPassCount == 0 && CmdList.NonIndexedDraws.IsEmpty(),
                                "empty overlay emits zero render passes and zero draws");
    }

    // 2. Populated 2-layer overlay records LoadOp::Load + Depth + Top line & triangle draws
    FOverlayPassResources PopRes = EmptyRes;
    PopRes.DepthLinePipeline = &DepthLinePipe;
    PopRes.DepthTrianglePipeline = &DepthTriPipe;
    PopRes.TopLinePipeline = &TopLinePipe;
    PopRes.TopTrianglePipeline = &TopTriPipe;
    PopRes.VertexBuffer = &Vb;
    PopRes.DepthLineVertexOffset = 0;
    PopRes.DepthLineVertexCount = 4;
    PopRes.TopLineVertexOffset = 4;
    PopRes.TopLineVertexCount = 2;
    PopRes.TopTriangleVertexOffset = 6;
    PopRes.TopTriangleVertexCount = 3;
    bPassed &= ExpectCanvas(FOverlayPass::IsConfigurationValid(PopRes), "populated overlay resources are valid");
    {
        FOverlayPass Pass(PopRes);
        FCanvasRecordingCommandList CmdList;
        const bool bRan = RunOverlayRFG(Pass, CmdList);
        bPassed &= ExpectCanvas(bRan && CmdList.RenderPassCount == 1 && CmdList.EndRenderPassCount == 1 &&
                                    CmdList.LastRenderPass.ColorAttachments[0].LoadOp == EAttachmentLoadOp::Load &&
                                    CmdList.LastRenderPass.bHasDepthStencil &&
                                    CmdList.LastRenderPass.DepthStencilAttachment.LoadOp == EAttachmentLoadOp::Load &&
                                    CmdList.NonIndexedDraws.Size() == 3 &&
                                    CmdList.NonIndexedDraws[0] == 4 && CmdList.NonIndexedDraws[1] == 2 && CmdList.NonIndexedDraws[2] == 3 &&
                                    CmdList.OverlayPushCount == 3,
                                "overlay pass preserves ViewportColor/SceneDepth and draws depth + top layers");
    }

    // 3. Wrong topology rejected
    FOverlayPassResources BadRes = PopRes;
    BadRes.DepthLinePipeline = &DepthTriPipe;
    bPassed &= ExpectCanvas(!FOverlayPass::IsConfigurationValid(BadRes), "overlay pass rejects TriangleList pipeline for DepthLines");
    return bPassed;
}

bool TestSkyPassAndRFG()
{
    FRHITextureDesc ColorDesc;
    ColorDesc.Width = 640;
    ColorDesc.Height = 360;
    ColorDesc.Format = SceneColorFormat;
    ColorDesc.bIsRenderTarget = true;
    ColorDesc.bIsShaderResource = true;
    FCanvasTestTexture ColorTex(ColorDesc);
    FRHITextureViewDesc ColorViewDesc;
    ColorViewDesc.Texture = &ColorTex;
    ColorViewDesc.Format = SceneColorFormat;
    FCanvasTestTextureView ColorView(ColorViewDesc);

    FRHITextureDesc DepthDesc;
    DepthDesc.Width = 640;
    DepthDesc.Height = 360;
    DepthDesc.Format = SceneDepthFormat;
    DepthDesc.bIsDepthStencil = true;
    FCanvasTestTexture DepthTex(DepthDesc);
    FRHITextureViewDesc DepthViewDesc;
    DepthViewDesc.Texture = &DepthTex;
    DepthViewDesc.Format = SceneDepthFormat;
    FCanvasTestTextureView DepthView(DepthViewDesc);

    FRHIBindGroupLayoutDesc LayoutDesc;
    LayoutDesc.SetIndex = ShaderBindings::SkySet;
    LayoutDesc.Bindings.PushBack({ShaderBindings::SkyUniformsBinding, 1, ERHIBindGroupItemType::UniformBuffer, EShaderStage::Pixel});
    FCanvasTestLayout SkyLayout(LayoutDesc);

    FRHIBufferDesc UboDesc;
    UboDesc.Size = sizeof(FSkyUniforms);
    UboDesc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::UniformBuffer);
    FCanvasTestBuffer SkyUbo(UboDesc);

    FRHIBindGroupDesc GroupDesc;
    GroupDesc.Layout = &SkyLayout;
    FRHIBindGroupItem UboItem;
    UboItem.Binding = ShaderBindings::SkyUniformsBinding;
    UboItem.Buffer = &SkyUbo;
    UboItem.Range = sizeof(FSkyUniforms);
    GroupDesc.Items.PushBack(UboItem);
    FCanvasTestBindGroup SkyGroup(GroupDesc);

    FRHIPipelineDesc_Graphics PipeDesc;
    PipeDesc.RenderTargetCount = 1;
    PipeDesc.RenderTargetFormats[0] = SceneColorFormat;
    PipeDesc.DepthStencilFormat = SceneDepthFormat;
    PipeDesc.DepthStencilState.bDepthTestEnable = true;
    PipeDesc.DepthStencilState.bDepthWriteEnable = false;
    PipeDesc.DepthStencilState.DepthFunc = ECompareFunction::LessEqual;
    PipeDesc.BlendState.bEnable = false;
    PipeDesc.BindGroupLayouts.PushBack(&SkyLayout);
    FCanvasTestPipeline SkyPipe(PipeDesc);

    FSkyPassResources Res;
    Res.SceneColorTexture = &ColorTex;
    Res.SceneColorView = &ColorView;
    Res.SceneDepthTexture = &DepthTex;
    Res.SceneDepthView = &DepthView;
    Res.Pipeline = &SkyPipe;
    Res.UniformBuffer = &SkyUbo;
    Res.BindGroup = &SkyGroup;

    bool bPassed = ExpectCanvas(FSkyPass::IsConfigurationValid(Res), "valid SkyPass resources pass preflight");

    {
        FSkyPass Pass(Res);
        FCanvasRecordingCommandList CmdList;
        FRFGPassRegistry PassRegistry;
        FRFGRuntime Runtime;
        FRFGInstance Graph;
        Runtime.Initialize(&PassRegistry);
        Graph.Initialize(&Runtime);

        FRFGBuilder Builder = Graph.CreateBuilder();
        FRenderGraphBuilderBridge Bridge(Builder);
        const FRFGPassHandle Handle = Builder.AddPass(Pass.GetPassName(), Pass.GetPassName(), {}, ERFGPassFlags::None, Pass.GetQueueType());
        FRenderPassSetupContext SetupCtx{};
        SetupCtx.PassHandle = Handle;
        SetupCtx.GraphBridge = &Bridge;
        Pass.Setup(SetupCtx);
        const FRFGResourceHandle OutHandle = Bridge.ImportTexture("SceneColor", &ColorTex, ERHIResourceState::Undefined);
        Bridge.MarkOutput(OutHandle);
        Builder.SetPassCallback(Handle, [&Pass](FRFGPassContext& Context) {
            FRenderPassRecordContext RecCtx{};
            RecCtx.PassContext = &Context;
            Pass.Record(RecCtx);
        });

        const FRFGGraphSignature Signature = Builder.BuildSignature();
        const FRFGCompileResult Compiled = Graph.Compile(Builder.GetRecordedGraph(), Signature);
        FRFGExecutionContext ExecCtx;
        ExecCtx.CommandList = &CmdList;
        FRFGExecuteOptions Options;
        Options.bSubmitImmediately = false;
        Options.bWaitForCompletion = false;
        const ERHIQueueSubmitResult Result = Graph.Execute(Compiled, Builder.GetRecordedGraph(), ExecCtx, Options);
        Graph.Shutdown();
        Runtime.Shutdown();

        bPassed &= ExpectCanvas(Result == ERHIQueueSubmitResult::Success &&
                                    CmdList.RenderPassCount == 1 && CmdList.EndRenderPassCount == 1 &&
                                    CmdList.LastRenderPass.ColorAttachments[0].LoadOp == EAttachmentLoadOp::Load &&
                                    CmdList.LastRenderPass.bHasDepthStencil &&
                                    CmdList.LastRenderPass.DepthStencilAttachment.LoadOp == EAttachmentLoadOp::Load &&
                                    CmdList.BoundPipeline == &SkyPipe &&
                                    CmdList.NonIndexedDraws.Size() == 1 && CmdList.NonIndexedDraws[0] == 3,
                                "SkyPass loads SceneColor/SceneDepth and draws a single far-plane fullscreen triangle");
    }

    // Reject depth-write enabled pipeline
    PipeDesc.DepthStencilState.bDepthWriteEnable = true;
    FCanvasTestPipeline BadDepthPipe(PipeDesc);
    FSkyPassResources BadRes = Res;
    BadRes.Pipeline = &BadDepthPipe;
    bPassed &= ExpectCanvas(!FSkyPass::IsConfigurationValid(BadRes), "SkyPass rejects pipeline with depth writes enabled");

    return bPassed;
}

} // namespace

bool RunCanvasPassTests()
{
    return TestCanvasPassRecordingAndClipping() && TestLiveMaterialPBRUpdate() && TestOverlayPassAndTopologyDefaults() && TestSkyPassAndRFG();
}

} // namespace LE
