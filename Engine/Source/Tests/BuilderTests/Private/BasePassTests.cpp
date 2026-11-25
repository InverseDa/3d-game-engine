#include "Renderer/BasePass.h"
#include "Renderer/SceneRenderPipeline.h"
#include "Renderer/ShaderContracts.h"

#include "Compile/RFGCompiledPlan.h"
#include "Compile/RFGCompiler.h"
#include "Execute/RFGPassContext.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHIBuffer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHISampler.h"
#include "RHI/RHITexture.h"
#include "Record/RFGBuilder.h"
#include "Record/RFGRecordedGraph.h"
#include "Renderer/RenderAssetProvider.h"
#include "Renderer/RenderGraphBuilderBridge.h"
#include "Renderer/RenderView.h"
#include "Renderer/RendererFrameContext.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace LE
{
namespace
{

int Expect(const bool bCondition, const char* const Name)
{
    if (bCondition)
    {
        return 0;
    }
    std::fprintf(stderr, "FAILED: %s\n", Name);
    return 1;
}

constexpr EShaderStage BasePassStages = EShaderStage::Vertex | EShaderStage::Pixel;

class FBasePassTestBuffer final : public FRHIBuffer
{
public:
    void* Map(const uint64 Offset, const uint64 Size) override { return bMapFails || Offset != 0 || Size > sizeof(Bytes) ? nullptr : Bytes; }
    void Unmap() override {}
    const FRHIBufferDesc& GetDesc() const override { return Desc; }

    FRHIBufferDesc Desc;
    uint8 Bytes[sizeof(FViewUniforms)]{};
    bool bMapFails = false;
};

class FBasePassTestTexture final : public FRHITexture
{
public:
    const FRHITextureDesc& GetDesc() const override { return Desc; }

    FRHITextureDesc Desc;
};

class FBasePassTestTextureView final : public FRHITextureView
{
public:
    FRHITexture* GetTexture() const override { return Desc.Texture; }
    const FRHITextureViewDesc& GetDesc() const override { return Desc; }

    FRHITextureViewDesc Desc;
};

class FBasePassTestPipeline final : public FRHIPipeline_Graphics
{
public:
    const FRHIPipelineDesc_Graphics& GetDesc() const override { return Desc; }

    FRHIPipelineDesc_Graphics Desc;
};

class FBasePassTestBindGroupLayout final : public FRHIBindGroupLayout
{
public:
    const FRHIBindGroupLayoutDesc& GetDesc() const override { return Desc; }

    FRHIBindGroupLayoutDesc Desc;
};

class FBasePassTestBindGroup final : public FRHIBindGroup
{
public:
    const FRHIBindGroupDesc& GetDesc() const override { return Desc; }

    FRHIBindGroupDesc Desc;
};

class FBasePassTestSampler final : public FRHISampler
{
public:
    explicit FBasePassTestSampler(const FRHISamplerDesc& InDesc = {}) : Desc(InDesc) {}
    const FRHISamplerDesc& GetDesc() const override { return Desc; }

private:
    FRHISamplerDesc Desc;
};

class FBasePassTestDevice final : public FRHIDevice
{
public:
    FRHIQueue* GetGraphicsQueue() const override { return nullptr; }
    FRHIBuffer* CreateBuffer(const FRHIBufferDesc& Desc) override
    {
        auto* Buffer = new FBasePassTestBuffer;
        Buffer->Desc = Desc;
        return Buffer;
    }
    FRHIBindGroup* CreateBindGroup(const FRHIBindGroupDesc& Desc) override
    {
        if (++GroupAttempts == FailGroupAttempt)
        {
            return nullptr;
        }
        auto* Group = new FBasePassTestBindGroup;
        Group->Desc = Desc;
        return Group;
    }
    FRHIBindGroupLayout* CreateBindGroupLayout(const FRHIBindGroupLayoutDesc& Desc) override
    {
        auto* Layout = new FBasePassTestBindGroupLayout;
        Layout->Desc = Desc;
        return Layout;
    }
    FRHITexture* CreateTexture(const FRHITextureDesc& Desc) override
    {
        auto* Texture = new FBasePassTestTexture;
        Texture->Desc = Desc;
        return Texture;
    }
    FRHITextureView* CreateTextureView(const FRHITextureViewDesc& Desc) override
    {
        auto* View = new FBasePassTestTextureView;
        View->Desc = Desc;
        return View;
    }
    FRHIShader* CreateShaderFromFile(EShaderStage, const void*, uint64, const String&) override { return nullptr; }
    FRHIPipeline_Graphics* CreateGraphicsPipeline(const FRHIPipelineDesc_Graphics& Desc) override
    {
        auto* Pipeline = new FBasePassTestPipeline;
        Pipeline->Desc = Desc;
        return Pipeline;
    }
    FRHICommandAllocator* CreateCommandAllocator(EQueueType) override { return nullptr; }
    FRHICommandList* CreateCommandList(FRHICommandAllocator*) override { return nullptr; }
    FRHISemaphore* CreateBinarySemaphore() override { return nullptr; }
    FRHIFence* CreateFence(bool) override { return nullptr; }
    FRHISwapchain* CreateSwapchain(const FRHISwapchainDesc&) override { return nullptr; }
    FRHISampler* CreateSampler(const FRHISamplerDesc& Desc) override
    {
        LastSamplerDesc = Desc;
        return new FBasePassTestSampler(Desc);
    }

    uint32 GroupAttempts = 0;
    uint32 FailGroupAttempt = 2;
    FRHISamplerDesc LastSamplerDesc;
};

int RunViewFrameSlotTests()
{
    FBasePassTestDevice Device;
    FDirectionalShadowMaps ViewSlots;
    FRenderScene Scene;
    auto& Camera = Scene.Cameras.EmplaceBack();
    Camera.PrimitiveId = {1, 1};
    Camera.WorldPosition = Math::Vector3f(1.0f, 2.0f, 3.0f);
    Camera.ViewProjection = Math::Matrix4f::Identity();
    Camera.ViewProjection(0, 0) = 2.0f;

    FDirectionalShadowFrame Slot0;
    FDirectionalShadowFrame Slot1;
    int Failures = Expect(!ViewSlots.Initialize(Device) && ViewSlots.GetLayout() == nullptr && !ViewSlots.PrepareFrame(0, Scene, Slot0), "failed Set 0 view slot initialization cleans up and can be retried");
    if (!ViewSlots.Initialize(Device))
    {
        return Failures + Expect(false, "initialize Set 0 view slots");
    }
    Failures += Expect(Device.LastSamplerDesc.bEnableCompare && Device.LastSamplerDesc.CompareFunc == ECompareFunction::LessEqual && Device.LastSamplerDesc.MinFilter == ESamplerFilter::Linear && Device.LastSamplerDesc.MagFilter == ESamplerFilter::Linear, "shadow sampler uses linear hardware depth comparison for PCF");

    auto& Light = Scene.Lights.EmplaceBack();
    Light.PrimitiveId = {1, 2};
    Light.DirectionToLight = Math::Vector3f(0.0f, 0.0f, 1.0f);
    Light.Radiance = Math::Vector3f(2.5f, 1.25f, 0.5f);
    if (!ViewSlots.PrepareFrame(0, Scene, Slot0))
    {
        return Failures + Expect(false, "prepare frame slot 0");
    }
    Camera.WorldPosition = Math::Vector3f(-4.0f, 5.0f, 6.0f);
    Light.DirectionToLight[2] = -1.0f;
    if (!ViewSlots.PrepareFrame(1, Scene, Slot1))
    {
        return Failures + Expect(false, "prepare frame slot 1");
    }
    const auto ReadSlot = [](FRHIBuffer* Buffer) {
        FViewUniforms Uniforms;
        std::memcpy(&Uniforms, static_cast<FBasePassTestBuffer*>(Buffer)->Bytes, sizeof(Uniforms));
        return Uniforms;
    };
    const FViewUniforms U0 = ReadSlot(Slot0.View.UniformBuffer);
    const FViewUniforms U1 = ReadSlot(Slot1.View.UniformBuffer);
    Failures += Expect(Slot0.View.UniformBuffer != Slot1.View.UniformBuffer && Slot0.View.BindGroup != Slot1.View.BindGroup &&
                       U0.CameraWorldPosition == Math::Vector4f(1.0f, 2.0f, 3.0f, 1.0f) &&
                       U1.CameraWorldPosition == Math::Vector4f(-4.0f, 5.0f, 6.0f, 1.0f) &&
                       U0.LightDirectionAndEnabled == Math::Vector4f(0.0f, 0.0f, 1.0f, 1.0f) &&
                       U1.LightDirectionAndEnabled == Math::Vector4f(0.0f, 0.0f, -1.0f, 1.0f) &&
                       U0.LightRadiance == Math::Vector4f(2.5f, 1.25f, 0.5f, 0.0f) &&
                       U0.ViewProjection(0, 0) == 2.0f,
                       "alternating view and directional light data reach distinct frame slots");

    Scene.Lights.Clear();
    Failures += Expect(ViewSlots.PrepareFrame(0, Scene, Slot0) &&
                       ReadSlot(Slot0.View.UniformBuffer).LightDirectionAndEnabled == Math::Vector4f() &&
                       ReadSlot(Slot0.View.UniformBuffer).LightRadiance == Math::Vector4f() &&
                       ReadSlot(Slot1.View.UniformBuffer).LightDirectionAndEnabled[3] == 1.0f,
                       "disabling directional light clears slot 0 light bytes without affecting slot 1");

    static_cast<FBasePassTestBuffer*>(Slot1.View.UniformBuffer)->bMapFails = true;
    FDirectionalShadowFrame Candidate = Slot0;
    Failures += Expect(!ViewSlots.PrepareFrame(1, Scene, Candidate) && Candidate.View.UniformBuffer == Slot0.View.UniformBuffer &&
                       ReadSlot(Slot1.View.UniformBuffer).LightDirectionAndEnabled[3] == 1.0f &&
                       !ViewSlots.PrepareFrame(2, Scene, Candidate),
                       "mapping or slot index errors preserve previous binding and slot bytes");
    return Failures;
}

enum class EBasePassCommandEvent : uint8
{
    BindPipeline,
    BeginRenderPass,
    SetViewport,
    SetScissor,
    BindView,
    BindMaterial,
    SetVertex,
    SetIndex,
    PushConstants,
    DrawIndexed,
    EndRenderPass,
};

struct FRecordedIndexBinding
{
    FRHIBuffer* Buffer = nullptr;
    EPixelFormat Format = EPixelFormat::Unknown;
};

struct FRecordedPushConstants
{
    EShaderStage Stage = EShaderStage::None;
    uint32 Size = 0;
    uint8 Bytes[sizeof(FObjectConstants)]{};
};

class FBasePassTestCommandList final : public FRHICommandList
{
public:
    void Begin() override {}
    void End() override {}
    void ResourceBarriers(const FRHIBarrierBatch&) override {}

    void BeginRenderPass(const FRHIRenderPassDesc& Desc) override
    {
        Events.PushBack(EBasePassCommandEvent::BeginRenderPass);
        RenderPass = Desc;
        ++BeginRenderPassCount;
    }
    void EndRenderPass() override
    {
        Events.PushBack(EBasePassCommandEvent::EndRenderPass);
        ++EndRenderPassCount;
    }
    void SetGraphicsPipeline(FRHIPipeline_Graphics* Pipeline) override
    {
        Events.PushBack(EBasePassCommandEvent::BindPipeline);
        Pipelines.PushBack(Pipeline);
    }
    void SetViewport(const FRHIViewport& InViewport) override
    {
        Events.PushBack(EBasePassCommandEvent::SetViewport);
        Viewport = InViewport;
    }
    void SetScissorRect(const FRHIScissorRect& InScissor) override
    {
        Events.PushBack(EBasePassCommandEvent::SetScissor);
        Scissor = InScissor;
    }
    void SetVertexBuffer(uint32, FRHIBuffer* Buffer, uint64) override
    {
        Events.PushBack(EBasePassCommandEvent::SetVertex);
        VertexBuffers.PushBack(Buffer);
    }
    void SetIndexBuffer(FRHIBuffer* Buffer, uint64, EPixelFormat Format) override
    {
        Events.PushBack(EBasePassCommandEvent::SetIndex);
        IndexBuffers.PushBack(FRecordedIndexBinding{Buffer, Format});
    }
    void SetBindGroup(uint32 SetIndex, FRHIBindGroup* BindGroup) override
    {
        if (SetIndex == ShaderBindings::BasePassViewSet)
        {
            Events.PushBack(EBasePassCommandEvent::BindView);
            Views.PushBack(BindGroup);
            return;
        }
        Events.PushBack(EBasePassCommandEvent::BindMaterial);
        MaterialSets.PushBack(SetIndex);
        Materials.PushBack(BindGroup);
    }
    void SetPushConstants(EShaderStage Stage, const void* Data, uint32 Size) override
    {
        Events.PushBack(EBasePassCommandEvent::PushConstants);
        FRecordedPushConstants Captured;
        Captured.Stage = Stage;
        Captured.Size = Size;
        if (Data != nullptr && Size == sizeof(Captured.Bytes))
        {
            std::memcpy(Captured.Bytes, Data, Size);
        }
        Pushes.PushBack(Captured);
    }
    void Draw(uint32, uint32, uint32) override {}
    void DrawIndexed(uint32 IndexCount, uint32, uint32, int32, uint32) override
    {
        Events.PushBack(EBasePassCommandEvent::DrawIndexed);
        DrawIndexCounts.PushBack(IndexCount);
    }

    Array<EBasePassCommandEvent> Events;
    Array<FRHIPipeline_Graphics*> Pipelines;
    Array<FRHIBindGroup*> Views;
    Array<FRHIBindGroup*> Materials;
    Array<uint32> MaterialSets;
    Array<FRHIBuffer*> VertexBuffers;
    Array<FRecordedIndexBinding> IndexBuffers;
    Array<FRecordedPushConstants> Pushes;
    Array<uint32> DrawIndexCounts;
    FRHIRenderPassDesc RenderPass;
    FRHIViewport Viewport;
    FRHIScissorRect Scissor;
    uint32 BeginRenderPassCount = 0;
    uint32 EndRenderPassCount = 0;
};

struct FBasePassFixture
{
    FBasePassFixture()
    {
        Color.Desc.Width = 640;
        Color.Desc.Height = 480;
        Color.Desc.Format = SceneColorFormat;
        Color.Desc.bIsRenderTarget = true;
        Color.Desc.bIsShaderResource = true;
        ColorView.Desc.Texture = &Color;
        ColorView.Desc.Format = SceneColorFormat;

        Depth.Desc.Width = 640;
        Depth.Desc.Height = 480;
        Depth.Desc.Format = SceneDepthFormat;
        Depth.Desc.bIsDepthStencil = true;
        DepthView.Desc.Texture = &Depth;
        DepthView.Desc.Format = SceneDepthFormat;

        Resources.SceneColorTexture = &Color;
        Resources.SceneColorView = &ColorView;
        Resources.SceneDepthTexture = &Depth;
        Resources.SceneDepthView = &DepthView;

        ViewLayout.Desc.SetIndex = ShaderBindings::BasePassViewSet;
        ViewLayout.Desc.Bindings.PushBack({ShaderBindings::ViewUniformsBinding, 1, ERHIBindGroupItemType::UniformBuffer, BasePassStages});
        ViewLayout.Desc.Bindings.PushBack({ShaderBindings::ShadowDepthBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
        ViewLayout.Desc.Bindings.PushBack({ShaderBindings::ShadowSamplerBinding, 1, ERHIBindGroupItemType::Sampler, EShaderStage::Pixel});
        ViewLayout.Desc.Bindings.PushBack({ShaderBindings::IBLIrradianceBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
        ViewLayout.Desc.Bindings.PushBack({ShaderBindings::IBLPrefilteredBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
        ViewLayout.Desc.Bindings.PushBack({ShaderBindings::IBLBRDFLUTBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
        ViewLayout.Desc.Bindings.PushBack({ShaderBindings::IBLSamplerBinding, 1, ERHIBindGroupItemType::Sampler, EShaderStage::Pixel});

        ViewUniformBuffer.Desc.Size = sizeof(FViewUniforms);
        ViewUniformBuffer.Desc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::UniformBuffer);
        ShadowDepth.Desc.Width = 1024;
        ShadowDepth.Desc.Height = 1024;
        ShadowDepth.Desc.Format = SceneDepthFormat;
        ShadowDepth.Desc.bIsDepthStencil = true;
        ShadowDepth.Desc.bIsShaderResource = true;
        ShadowDepthView.Desc.Texture = &ShadowDepth;
        ShadowDepthView.Desc.Format = SceneDepthFormat;

        IBLCube.Desc.Width = 1;
        IBLCube.Desc.Height = 1;
        IBLCube.Desc.ArrayLayers = 6;
        IBLCube.Desc.Format = SceneColorFormat;
        IBLCube.Desc.bIsShaderResource = true;
        IBLCube.Desc.bIsCubeMap = true;
        IBLCubeView.Desc.Texture = &IBLCube;
        IBLCubeView.Desc.Format = SceneColorFormat;
        IBLCubeView.Desc.ArrayLayers = 6;
        IBLCubeView.Desc.bIsCubeMap = true;

        BRDFLUT.Desc.Width = 1;
        BRDFLUT.Desc.Height = 1;
        BRDFLUT.Desc.Format = EPixelFormat::R16G16_FLOAT;
        BRDFLUT.Desc.bIsShaderResource = true;
        BRDFLUTView.Desc.Texture = &BRDFLUT;
        BRDFLUTView.Desc.Format = EPixelFormat::R16G16_FLOAT;

        ViewGroup.Desc.Layout = &ViewLayout;
        auto& ViewUboItem = ViewGroup.Desc.Items.EmplaceBack();
        ViewUboItem.Binding = ShaderBindings::ViewUniformsBinding;
        ViewUboItem.Buffer = &ViewUniformBuffer;
        ViewUboItem.Range = sizeof(FViewUniforms);
        auto& ShadowTexItem = ViewGroup.Desc.Items.EmplaceBack();
        ShadowTexItem.Binding = ShaderBindings::ShadowDepthBinding;
        ShadowTexItem.TextureView = &ShadowDepthView;
        auto& ShadowSamplerItem = ViewGroup.Desc.Items.EmplaceBack();
        ShadowSamplerItem.Binding = ShaderBindings::ShadowSamplerBinding;
        ShadowSamplerItem.Sampler = &ShadowSampler;
        auto& IrradianceItem = ViewGroup.Desc.Items.EmplaceBack();
        IrradianceItem.Binding = ShaderBindings::IBLIrradianceBinding;
        IrradianceItem.TextureView = &IBLCubeView;
        auto& PrefilterItem = ViewGroup.Desc.Items.EmplaceBack();
        PrefilterItem.Binding = ShaderBindings::IBLPrefilteredBinding;
        PrefilterItem.TextureView = &IBLCubeView;
        auto& LutItem = ViewGroup.Desc.Items.EmplaceBack();
        LutItem.Binding = ShaderBindings::IBLBRDFLUTBinding;
        LutItem.TextureView = &BRDFLUTView;
        auto& IblSamplerItem = ViewGroup.Desc.Items.EmplaceBack();
        IblSamplerItem.Binding = ShaderBindings::IBLSamplerBinding;
        IblSamplerItem.Sampler = &IBLSampler;
        Resources.View = {&ViewUniformBuffer, &ShadowDepth, &ViewGroup};

        MaterialLayout.Desc.SetIndex = ShaderBindings::BasePassMaterialSet;
        MaterialLayout.Desc.Bindings.PushBack({ShaderBindings::MaterialUniformsBinding, 1, ERHIBindGroupItemType::UniformBuffer, EShaderStage::Pixel});
        MaterialLayout.Desc.Bindings.PushBack({ShaderBindings::BaseColorTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
        MaterialLayout.Desc.Bindings.PushBack({ShaderBindings::MetallicRoughnessTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
        MaterialLayout.Desc.Bindings.PushBack({ShaderBindings::NormalTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
        MaterialLayout.Desc.Bindings.PushBack({ShaderBindings::OcclusionTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
        MaterialLayout.Desc.Bindings.PushBack({ShaderBindings::EmissiveTextureBinding, 1, ERHIBindGroupItemType::SampledImage, EShaderStage::Pixel});
        MaterialLayout.Desc.Bindings.PushBack({ShaderBindings::MaterialSamplerBinding, 1, ERHIBindGroupItemType::Sampler, EShaderStage::Pixel});

        ConfigurePipeline(Pipeline);
        Resources.Pipeline = &Pipeline;
        Pipeline.Desc.BindGroupLayouts.PushBack(&ViewLayout);
        Pipeline.Desc.BindGroupLayouts.PushBack(&MaterialLayout);

        for (std::size_t Index = 0; Index < 3; ++Index)
        {
            MaterialBuffers[Index].Desc.Size = sizeof(FMaterialUniforms);
            MaterialBuffers[Index].Desc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::UniformBuffer);
            Samples[Index].Desc.Width = 4;
            Samples[Index].Desc.Height = 4;
            Samples[Index].Desc.MipLevels = 3;
            Samples[Index].Desc.Format = EPixelFormat::R8G8B8A8_SRGB;
            Samples[Index].Desc.bIsShaderResource = true;
            SampleViews[Index].Desc.Texture = &Samples[Index];
            SampleViews[Index].Desc.Format = EPixelFormat::R8G8B8A8_SRGB;
            SampleViews[Index].Desc.MipLevels = 3;

            LinearSamples[Index].Desc.Width = 4;
            LinearSamples[Index].Desc.Height = 4;
            LinearSamples[Index].Desc.MipLevels = 3;
            LinearSamples[Index].Desc.Format = EPixelFormat::R8G8B8A8_UNORM;
            LinearSamples[Index].Desc.bIsShaderResource = true;
            LinearSampleViews[Index].Desc.Texture = &LinearSamples[Index];
            LinearSampleViews[Index].Desc.Format = EPixelFormat::R8G8B8A8_UNORM;
            LinearSampleViews[Index].Desc.MipLevels = 3;

            Groups[Index].Desc.Layout = &MaterialLayout;
            FRHIBindGroupItem UboItem;
            UboItem.Binding = ShaderBindings::MaterialUniformsBinding;
            UboItem.Buffer = &MaterialBuffers[Index];
            UboItem.Range = sizeof(FMaterialUniforms);
            Groups[Index].Desc.Items.PushBack(UboItem);
            auto PushTex = [&](uint32 Binding, FRHITextureView* View) {
                FRHIBindGroupItem Item;
                Item.Binding = Binding;
                Item.TextureView = View;
                Groups[Index].Desc.Items.PushBack(Item);
            };
            PushTex(ShaderBindings::BaseColorTextureBinding, &SampleViews[Index]);
            PushTex(ShaderBindings::MetallicRoughnessTextureBinding, &LinearSampleViews[Index]);
            PushTex(ShaderBindings::NormalTextureBinding, &LinearSampleViews[Index]);
            PushTex(ShaderBindings::OcclusionTextureBinding, &LinearSampleViews[Index]);
            PushTex(ShaderBindings::EmissiveTextureBinding, &SampleViews[Index]);
            FRHIBindGroupItem SamplerItem;
            SamplerItem.Binding = ShaderBindings::MaterialSamplerBinding;
            SamplerItem.Sampler = &Sampler;
            Groups[Index].Desc.Items.PushBack(SamplerItem);
            Materials[Index].PassMask = ERenderMeshPassMask::SceneColor;
            Materials[Index].MaterialUniformBuffer = &MaterialBuffers[Index];
            Materials[Index].BaseColorTexture = &Samples[Index];
            Materials[Index].MetallicRoughnessTexture = &LinearSamples[Index];
            Materials[Index].NormalTexture = &LinearSamples[Index];
            Materials[Index].OcclusionTexture = &LinearSamples[Index];
            Materials[Index].EmissiveTexture = &Samples[Index];
            Materials[Index].MaterialBindGroup = &Groups[Index];
        }
        MaterialBuffers[3].Desc = MaterialBuffers[0].Desc;
        Groups[3].Desc = Groups[0].Desc;
        Groups[3].Desc.Items[0].Buffer = &MaterialBuffers[3];
        Materials[3] = Materials[0];
        Materials[3].MaterialUniformBuffer = &MaterialBuffers[3];
        Materials[3].MaterialBindGroup = &Groups[3];

        VertexBuffers[0].Desc.Size = 256;
        VertexBuffers[1].Desc.Size = 512;
        VertexBuffers[0].Desc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::VertexBuffer);
        VertexBuffers[1].Desc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::VertexBuffer);
        IndexBuffers[0].Desc.Size = 6;
        IndexBuffers[1].Desc.Size = 24;
        IndexBuffers[0].Desc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::IndexBuffer);
        IndexBuffers[1].Desc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::IndexBuffer);
        FAssetId::TryParse("ba5e0000-0000-4000-8000-000000000001", MaterialIds[0]);
        FAssetId::TryParse("ba5e0000-0000-4000-8000-000000000002", MaterialIds[1]);

        Scene.Cameras.TryEmplaceBack();
        FRenderCameraProxy& Camera = Scene.Cameras.Back();
        Camera.PrimitiveId = {7, 1};
        Camera.ViewportWidth = 640;
        Camera.ViewportHeight = 480;
        Camera.View = Math::Matrix4f::Identity();
        Camera.Projection = Math::Matrix4f::Identity();
        Camera.ViewProjection = Math::Matrix4f::Identity();

        Scene.Meshes.TryEmplaceBack();
        Scene.Meshes.TryEmplaceBack();
        ConfigureMesh(Scene.Meshes[0], 2, 0, EPixelFormat::R16_UINT, 3);
        ConfigureMesh(Scene.Meshes[1], 3, 1, EPixelFormat::R32_UINT, 6);
        Scene.Meshes[0].LocalToWorld(0, 3) = 2.0f;
        Materials[0].BaseColor = Math::Vector4f(1.0f, 0.25f, 0.5f, 1.0f);
        Scene.Meshes[1].LocalToWorld(1, 3) = -3.0f;
        Materials[1].BaseColor = Math::Vector4f(4.0f, 2.0f, 1.0f, 1.0f);
    }

    static void ConfigurePipeline(FBasePassTestPipeline& Pipeline)
    {
        Pipeline.Desc.RenderTargetCount = 1;
        Pipeline.Desc.RenderTargetFormats[0] = SceneColorFormat;
        Pipeline.Desc.DepthStencilFormat = SceneDepthFormat;
        Pipeline.Desc.DepthStencilState.bDepthTestEnable = true;
        Pipeline.Desc.DepthStencilState.bDepthWriteEnable = true;
        Pipeline.Desc.DepthStencilState.DepthFunc = ECompareFunction::Less;
        Pipeline.Desc.VertexBindings.TryEmplaceBack();
        Pipeline.Desc.VertexBindings.Back().Binding = 0;
        Pipeline.Desc.VertexBindings.Back().Stride = sizeof(FBasePassVertex);
        Pipeline.Desc.VertexBindings.Back().bPerInstance = false;
        Pipeline.Desc.PushConstants.StageFlags = BasePassStages;
        Pipeline.Desc.PushConstants.Size = sizeof(FObjectConstants);
    }

    void ConfigureMesh(FRenderMeshProxy& Primitive, const uint64 PrimitiveValue, const uint32 ResourceIndex, const EPixelFormat IndexFormat, const uint32 IndexCount)
    {
        FMeshAsset& Mesh = Geometry[ResourceIndex];
        Mesh.VertexBuffer = &VertexBuffers[ResourceIndex];
        Mesh.VertexCount = 3;
        Mesh.IndexBuffer = &IndexBuffers[ResourceIndex];
        Mesh.IndexCount = IndexCount;
        Mesh.IndexFormat = IndexFormat;
        Primitive.PrimitiveId = {7, PrimitiveValue};
        Primitive.Mesh = &Mesh;
        Primitive.Material = &Materials[ResourceIndex];
        Primitive.MaterialAssetId = MaterialIds[ResourceIndex];
    }

    FBasePassTestTexture Color;
    FBasePassTestTexture Depth;
    FBasePassTestTextureView ColorView;
    FBasePassTestTextureView DepthView;
    FBasePassResources Resources;
    FBasePassTestBindGroupLayout ViewLayout;
    FBasePassTestBuffer ViewUniformBuffer;
    FBasePassTestTexture ShadowDepth;
    FBasePassTestTextureView ShadowDepthView;
    FBasePassTestSampler ShadowSampler;
    FBasePassTestTexture IBLCube;
    FBasePassTestTextureView IBLCubeView;
    FBasePassTestTexture BRDFLUT;
    FBasePassTestTextureView BRDFLUTView;
    FBasePassTestSampler IBLSampler;
    FBasePassTestBindGroup ViewGroup;
    FBasePassTestBindGroupLayout MaterialLayout;
    FBasePassTestSampler Sampler;
    FBasePassTestBuffer MaterialBuffers[4];
    FBasePassTestTexture Samples[3];
    FBasePassTestTextureView SampleViews[3];
    FBasePassTestTexture LinearSamples[3];
    FBasePassTestTextureView LinearSampleViews[3];
    FBasePassTestBindGroup Groups[4];
    FBasePassTestPipeline Pipeline;
    FMeshAsset Geometry[2];
    FMaterialAsset Materials[4];
    FBasePassTestBuffer VertexBuffers[2];
    FBasePassTestBuffer IndexBuffers[2];
    FAssetId MaterialIds[2];
    FRenderScene Scene;
};

bool ProducesBasePassPlan(FBasePassFixture& Fixture)
{
    FRendererFrameContext Frame;
    FRenderView View;
    FBasePassPipeline Pipeline(Fixture.Resources);
    FRenderPipelinePlan Plan;
    Pipeline.BuildPasses(Frame, Fixture.Scene, View, Plan);
    return Plan.Passes.Size() == 1;
}

void RecordBasePass(FBasePass& Pass, const FRenderScene& Scene, FBasePassTestCommandList& CommandList)
{
    FRFGCompiledPlan Plan;
    Plan.GetMutablePasses().TryEmplaceBack();
    Plan.GetMutablePasses().Back().Queue = ERFGQueueType::Graphics;
    FRFGExecutionContext Execution;
    Execution.CommandList = &CommandList;
    FRFGPassContext PassContext;
    PassContext.SetExecutionContext(&Execution);
    PassContext.SetCompiledPlan(&Plan);
    PassContext.SetPassIndex(0);
    FRenderPassRecordContext RecordContext;
    RecordContext.PassContext = &PassContext;
    RecordContext.RenderScene = &Scene;
    Pass.Record(RecordContext);
}

bool MatrixEquals(const Math::Matrix4f& Left, const Math::Matrix4f& Right) noexcept
{
    for (std::size_t Index = 0; Index < 16; ++Index)
    {
        if (Left.Values[Index] != Right.Values[Index])
        {
            return false;
        }
    }
    return true;
}

int RunBasePassRecordTests()
{
    int Failures = 0;
    FBasePassFixture Fixture;
    Fixture.Geometry[1].bHasNormals = true;
    Fixture.Geometry[1].bHasTangents = true;
    Fixture.Scene.Meshes[1].NormalToWorld(0, 0) = 0.5f;
    FBasePass Pass(Fixture.Resources);
    FBasePassTestCommandList Commands;
    RecordBasePass(Pass, Fixture.Scene, Commands);

    const bool bAttachments = Commands.BeginRenderPassCount == 1 && Commands.EndRenderPassCount == 1 && Commands.RenderPass.RenderArea.Width == 640 && Commands.RenderPass.RenderArea.Height == 480 && Commands.RenderPass.ColorAttachmentCount == 1 && Commands.RenderPass.ColorAttachments[0].RenderTarget == &Fixture.ColorView && Commands.RenderPass.ColorAttachments[0].LoadOp == EAttachmentLoadOp::Clear && Commands.RenderPass.ColorAttachments[0].StoreOp == EAttachmentStoreOp::Store && Commands.RenderPass.bHasDepthStencil && Commands.RenderPass.DepthStencilAttachment.DepthStencilTarget == &Fixture.DepthView && Commands.RenderPass.DepthStencilAttachment.LoadOp == EAttachmentLoadOp::Clear && Commands.RenderPass.DepthStencilAttachment.StoreOp == EAttachmentStoreOp::Store && Commands.RenderPass.DepthStencilAttachment.ClearDepth == 1.0f && Commands.Viewport.Width == 640.0f && Commands.Viewport.Height == 480.0f && Commands.Scissor.Width == 640 && Commands.Scissor.Height == 480;
    Failures += Expect(bAttachments, "BasePass clears and stores matching HDR SceneColor and depth attachments");

    Failures += Expect(Commands.VertexBuffers.Size() == 2 && Commands.VertexBuffers[0] == &Fixture.VertexBuffers[0] && Commands.VertexBuffers[1] == &Fixture.VertexBuffers[1] && Commands.IndexBuffers.Size() == 2 && Commands.IndexBuffers[0].Buffer == &Fixture.IndexBuffers[0] && Commands.IndexBuffers[0].Format == EPixelFormat::R16_UINT && Commands.IndexBuffers[1].Buffer == &Fixture.IndexBuffers[1] && Commands.IndexBuffers[1].Format == EPixelFormat::R32_UINT && Commands.DrawIndexCounts.Size() == 2 && Commands.DrawIndexCounts[0] == 3 && Commands.DrawIndexCounts[1] == 6, "BasePass preserves immutable snapshot order for indexed R16 and R32 draws");

    bool bPushConstantsValid = Commands.Pushes.Size() == 2;
    if (bPushConstantsValid)
    {
        FObjectConstants First;
        FObjectConstants Second;
        std::memcpy(&First, Commands.Pushes[0].Bytes, sizeof(First));
        std::memcpy(&Second, Commands.Pushes[1].Bytes, sizeof(Second));
        bPushConstantsValid = Commands.Pushes[0].Stage == BasePassStages && Commands.Pushes[0].Size == sizeof(First) &&
            Commands.Pushes[1].Stage == BasePassStages && Commands.Pushes[1].Size == sizeof(Second) &&
            MatrixEquals(First.LocalToWorld, Fixture.Scene.Meshes[0].LocalToWorld) &&
            MatrixEquals(Second.LocalToWorld, Fixture.Scene.Meshes[1].LocalToWorld) &&
            First.NormalToWorldRows[0] == Math::Vector4f() &&
            Second.NormalToWorldRows[0] == Math::Vector4f(0.5f, 0.0f, 0.0f, 1.0f) &&
            Second.NormalToWorldRows[1].Values[3] == 1.0f;
    }
    Failures += Expect(bPushConstantsValid, "BasePass records 112-byte LocalToWorld and authored normal/tangent flags");

    const EBasePassCommandEvent ExpectedEvents[] = {
        EBasePassCommandEvent::BindPipeline,
        EBasePassCommandEvent::BeginRenderPass,
        EBasePassCommandEvent::SetViewport,
        EBasePassCommandEvent::SetScissor,
        EBasePassCommandEvent::BindView,
        EBasePassCommandEvent::BindMaterial,
        EBasePassCommandEvent::SetVertex,
        EBasePassCommandEvent::SetIndex,
        EBasePassCommandEvent::PushConstants,
        EBasePassCommandEvent::DrawIndexed,
        EBasePassCommandEvent::BindMaterial,
        EBasePassCommandEvent::SetVertex,
        EBasePassCommandEvent::SetIndex,
        EBasePassCommandEvent::PushConstants,
        EBasePassCommandEvent::DrawIndexed,
        EBasePassCommandEvent::EndRenderPass,
    };
    bool bEventOrder = Commands.Events.Size() == sizeof(ExpectedEvents) / sizeof(ExpectedEvents[0]);
    for (std::size_t Index = 0; bEventOrder && Index < Commands.Events.Size(); ++Index)
    {
        bEventOrder = Commands.Events[Index] == ExpectedEvents[Index];
    }
    Failures += Expect(bEventOrder && Commands.Pipelines.Size() == 1 && Commands.Pipelines[0] == &Fixture.Pipeline && Commands.Views.Size() == 1 && Commands.Views[0] == &Fixture.ViewGroup,
                       "BasePass binds Set 0 view once per pass and binds Set 1 material per draw");

    Fixture.Scene.Meshes.PushBack(Fixture.Scene.Meshes[0]);
    Fixture.Scene.Meshes.Back().PrimitiveId = {7, 4};
    Fixture.Scene.Meshes.Back().Material = &Fixture.Materials[2];
    Fixture.Scene.Meshes.PushBack(Fixture.Scene.Meshes[0]);
    Fixture.Scene.Meshes.Back().PrimitiveId = {7, 5};
    Fixture.Scene.Meshes.Back().Material = &Fixture.Materials[3];
    FBasePassTestCommandList MixedMaterialCommands;
    RecordBasePass(Pass, Fixture.Scene, MixedMaterialCommands);
    bool bMixBound = MixedMaterialCommands.Views.Size() == 1 && MixedMaterialCommands.Materials.Size() == 4 && MixedMaterialCommands.DrawIndexCounts.Size() == 4;
    for (std::size_t Index = 0; bMixBound && Index < 4; ++Index)
    {
        bMixBound = MixedMaterialCommands.Materials[Index] == &Fixture.Groups[Index] && MixedMaterialCommands.MaterialSets[Index] == ShaderBindings::BasePassMaterialSet;
    }
    Failures += Expect(bMixBound, "BasePass rebinds each Set 1 material across texture A, white, texture B and shared texture A");

    Fixture.Scene.Meshes.Clear();
    FBasePassTestCommandList EmptyCommands;
    RecordBasePass(Pass, Fixture.Scene, EmptyCommands);
    Failures += Expect(EmptyCommands.BeginRenderPassCount == 1 && EmptyCommands.EndRenderPassCount == 1 &&
                       EmptyCommands.DrawIndexCounts.IsEmpty() && EmptyCommands.Pipelines.Size() == 1 &&
                       EmptyCommands.Pipelines[0] == &Fixture.Pipeline,
                       "zero-visible BasePass binds its own attachment contract and still clears without draws");
    return Failures;
}

int RunBasePassPlanValidationTests()
{
    int Failures = 0;

    {
        FBasePassFixture Fixture;
        Failures += Expect(ProducesBasePassPlan(Fixture), "valid BasePass configuration produces exactly one render pass");
        Fixture.Scene.Meshes.Clear();
        Failures += Expect(ProducesBasePassPlan(Fixture), "zero-visible BasePass still produces a clear pass");
    }
    {
        FBasePassFixture Fixture;
        Fixture.Color.Desc.Format = EPixelFormat::B8G8R8A8_SRGB;
        Fixture.ColorView.Desc.Format = EPixelFormat::B8G8R8A8_SRGB;
        Fixture.Pipeline.Desc.RenderTargetFormats[0] = EPixelFormat::B8G8R8A8_SRGB;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "BasePass rejects non-HDR SceneColor attachment format");
    }
    {
        FBasePassFixture Fixture;
        Fixture.Resources.SceneDepthView = nullptr;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "invalid BasePass attachment produces an empty renderer plan");
    }
    {
        FBasePassFixture Fixture;
        Fixture.Scene.Cameras.Clear();
        Failures += Expect(!ProducesBasePassPlan(Fixture), "missing primary camera produces an empty renderer plan");
    }
    {
        FBasePassFixture Fixture;
        Fixture.Geometry[0].IndexFormat = EPixelFormat::R8_UINT;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "invalid indexed proxy produces an empty renderer plan");
    }
    {
        FBasePassFixture Fixture;
        Fixture.Pipeline.Desc.BlendState.bEnable = true;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "blending is rejected by the opaque BasePass contract");
    }
    {
        FBasePassFixture Fixture;
        Fixture.Pipeline.Desc.DepthStencilState.DepthFunc = ECompareFunction::LessEqual;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "BasePass rejects a pipeline outside the exact Less depth contract");
    }
    {
        FBasePassFixture Fixture;
        Fixture.Scene.Meshes[0].MaterialAssetId = FAssetId{};
        Failures += Expect(!ProducesBasePassPlan(Fixture), "BasePass requires persistent material identity on every proxy");
    }
    {
        FBasePassFixture Fixture;
        Fixture.Materials[0].MaterialUniformBuffer = nullptr;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "BasePass rejects a material missing its Set 1 uniform buffer");
    }
    {
        FBasePassFixture Fixture;
        Fixture.LinearSamples[0].Desc.Format = EPixelFormat::R8G8B8A8_SRGB;
        Fixture.LinearSampleViews[0].Desc.Format = EPixelFormat::R8G8B8A8_SRGB;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "BasePass rejects SRGB format on linear PBR texture slots");
    }
    {
        FBasePassFixture Fixture;
        Fixture.VertexBuffers[0].Desc.UsageFlag = 0;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "BasePass rejects a vertex buffer without VertexBuffer usage");
    }
    {
        FBasePassFixture Fixture;
        Fixture.IndexBuffers[0].Desc.UsageFlag = 0;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "BasePass rejects an index buffer without IndexBuffer usage");
    }
    {
        FBasePassFixture Fixture;
        Fixture.VertexBuffers[0].Desc.Size = 71;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "BasePass rejects vertex count times stride beyond buffer capacity");
    }
    {
        FBasePassFixture Fixture;
        Fixture.IndexBuffers[0].Desc.Size = 5;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "BasePass rejects index bytes beyond buffer capacity");
    }
    {
        FBasePassFixture Fixture;
        Fixture.Pipeline.Desc.VertexBindings[0].Stride = 0;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "BasePass requires a positive binding-zero vertex stride");
    }
    {
        FBasePassFixture Fixture;
        Fixture.Pipeline.Desc.VertexBindings.TryEmplaceBack();
        Fixture.Pipeline.Desc.VertexBindings.Back().Binding = 1;
        Fixture.Pipeline.Desc.VertexBindings.Back().Stride = 16;
        Failures += Expect(!ProducesBasePassPlan(Fixture), "single-slot BasePass rejects pipelines requiring unbound vertex slots");
    }
    return Failures;
}

int RunSceneRenderPipelineTests()
{
    int Failures = 0;
    FBasePassFixture Fixture;
    FBasePassTestTexture BackBuffer;
    BackBuffer.Desc.Width = 640;
    BackBuffer.Desc.Height = 480;
    BackBuffer.Desc.Format = EPixelFormat::B8G8R8A8_SRGB;
    BackBuffer.Desc.bIsRenderTarget = true;
    FBasePassTestTextureView BackBufferView;
    BackBufferView.Desc.Texture = &BackBuffer;
    BackBufferView.Desc.Format = EPixelFormat::B8G8R8A8_SRGB;
    FBasePassTestPipeline PostProcessPipeline;
    PostProcessPipeline.Desc.RenderTargetCount = 1;
    PostProcessPipeline.Desc.RenderTargetFormats[0] = EPixelFormat::B8G8R8A8_SRGB;
    PostProcessPipeline.Desc.DepthStencilFormat = EPixelFormat::Unknown;
    FBasePassTestBindGroupLayout PostProcessBindGroupLayout;
    PostProcessBindGroupLayout.Desc.SetIndex = ShaderBindings::PostProcessSet;
    PostProcessPipeline.Desc.BindGroupLayouts.PushBack(&PostProcessBindGroupLayout);
    FBasePassTestBindGroup PostProcessBindGroup;
    PostProcessBindGroup.Desc.Layout = &PostProcessBindGroupLayout;

    FPostProcessPassResources PostProcessResources;
    PostProcessResources.SceneColorTexture = Fixture.Resources.SceneColorTexture;
    PostProcessResources.SceneColorView = Fixture.Resources.SceneColorView;
    PostProcessResources.BackBufferView = &BackBufferView;
    PostProcessResources.Pipeline = &PostProcessPipeline;
    PostProcessResources.BindGroup = &PostProcessBindGroup;
    Failures += Expect(FPostProcessPass::IsConfigurationValid(PostProcessResources), "standalone PostProcessPass validates its own resources independently");

    FSceneRenderPipelineDesc Desc;
    Desc.BasePassResources = Fixture.Resources;
    Desc.PostProcessResources = PostProcessResources;
    FRendererFrameContext Frame;
    FRenderView View;
    FRenderPipelinePlan Plan;
    FSceneRenderPipeline Pipeline(Desc);
    Pipeline.BuildPasses(Frame, Fixture.Scene, View, Plan);
    Failures += Expect(Plan.Passes.Size() == 2 && StringView(Plan.Passes[0]->GetPassName()) == StringView("BasePass") && StringView(Plan.Passes[1]->GetPassName()) == StringView("PostProcessPass"), "scene render pipeline emits BasePass then standalone PostProcessPass");

    Fixture.Scene.Meshes.Clear();
    Pipeline.BuildPasses(Frame, Fixture.Scene, View, Plan);
    Failures += Expect(Plan.Passes.Size() == 2, "zero-visible scene render pipeline still clears BasePass and runs PostProcessPass");

    Desc.PostProcessResources.BindGroup = nullptr;
    FSceneRenderPipeline MissingBindGroup(Desc);
    MissingBindGroup.BuildPasses(Frame, Fixture.Scene, View, Plan);
    Failures += Expect(Plan.Passes.IsEmpty(), "scene render pipeline rejects a missing PostProcess bind group");

    Desc.PostProcessResources.BindGroup = &PostProcessBindGroup;
    PostProcessPipeline.Desc.RenderTargetFormats[0] = EPixelFormat::R8G8B8A8_SRGB;
    FSceneRenderPipeline MismatchedBackBuffer(Desc);
    MismatchedBackBuffer.BuildPasses(Frame, Fixture.Scene, View, Plan);
    Failures += Expect(Plan.Passes.IsEmpty(), "scene render pipeline rejects PostProcess/backbuffer format mismatch");

    PostProcessPipeline.Desc.RenderTargetFormats[0] = EPixelFormat::B8G8R8A8_SRGB;
    BackBuffer.Desc.bIsRenderTarget = false;
    FSceneRenderPipeline NonRenderTargetBackBuffer(Desc);
    NonRenderTargetBackBuffer.BuildPasses(Frame, Fixture.Scene, View, Plan);
    Failures += Expect(Plan.Passes.IsEmpty(), "scene render pipeline rejects a backbuffer without render-target usage");

    BackBuffer.Desc.bIsRenderTarget = true;
    BackBuffer.Desc.Format = EPixelFormat::Unknown;
    BackBufferView.Desc.Format = EPixelFormat::Unknown;
    FSceneRenderPipeline InvalidBackBufferFormat(Desc);
    InvalidBackBufferFormat.BuildPasses(Frame, Fixture.Scene, View, Plan);
    Failures += Expect(Plan.Passes.IsEmpty(), "scene render pipeline rejects an invalid effective backbuffer format");

    BackBuffer.Desc.Format = EPixelFormat::B8G8R8A8_SRGB;
    BackBufferView.Desc.Format = EPixelFormat::R8G8B8A8_SRGB;
    FSceneRenderPipeline MismatchedBackBufferView(Desc);
    MismatchedBackBufferView.BuildPasses(Frame, Fixture.Scene, View, Plan);
    Failures += Expect(Plan.Passes.IsEmpty(), "scene render pipeline validates the effective backbuffer view format");

    BackBufferView.Desc.Format = EPixelFormat::B8G8R8A8_SRGB;
    PostProcessBindGroup.Desc.Layout = nullptr;
    FSceneRenderPipeline NullBindGroupLayout(Desc);
    NullBindGroupLayout.BuildPasses(Frame, Fixture.Scene, View, Plan);
    Failures += Expect(Plan.Passes.IsEmpty(), "scene render pipeline rejects a bind group without its declared layout");

    FBasePassTestBindGroupLayout OtherLayout;
    OtherLayout.Desc.SetIndex = ShaderBindings::PostProcessSet;
    PostProcessBindGroup.Desc.Layout = &OtherLayout;
    FSceneRenderPipeline MismatchedBindGroupLayout(Desc);
    MismatchedBindGroupLayout.BuildPasses(Frame, Fixture.Scene, View, Plan);
    Failures += Expect(Plan.Passes.IsEmpty(), "scene render pipeline rejects a bind group from a different layout");

    PostProcessBindGroup.Desc.Layout = &PostProcessBindGroupLayout;
    PostProcessBindGroupLayout.Desc.SetIndex = 1;
    FSceneRenderPipeline WrongSetIndex(Desc);
    WrongSetIndex.BuildPasses(Frame, Fixture.Scene, View, Plan);
    Failures += Expect(Plan.Passes.IsEmpty(), "scene render pipeline requires the PostProcess layout at set zero");
    return Failures;
}

bool HasAccess(const FRFGPassNode& Pass, const FRFGResourceHandle Resource, const ERFGAccessType Access, const ERHIResourceState State, const EShaderStage ExpectedStage = EShaderStage::None) noexcept
{
    for (const FRFGPassResourceAccess& Candidate : Pass.ResourceAccesses)
    {
        if (Candidate.Resource == Resource && Candidate.Access.Access == Access && Candidate.Access.State == State && (ExpectedStage == EShaderStage::None || Candidate.Access.ShaderStage == ExpectedStage))
        {
            return true;
        }
    }
    return false;
}

bool HasTransition(const FRFGCompiledPass& Pass, const FRFGResourceHandle Resource, const ERHIResourceState Before, const ERHIResourceState After) noexcept
{
    for (const FRFGBarrierTransition& Barrier : Pass.PreBarriers)
    {
        if (Barrier.Resource == Resource && Barrier.BeforeState == Before && Barrier.AfterState == After)
        {
            return true;
        }
    }
    return false;
}

int RunBasePassGraphContractTests()
{
    int Failures = 0;
    FBasePassFixture Fixture;
    Fixture.Scene.Meshes[1].Mesh = Fixture.Scene.Meshes[0].Mesh;
    Fixture.Scene.Meshes[1].Material = &Fixture.Materials[3];
    FBasePass Pass(Fixture.Resources);
    FRFGBuilder Builder;
    FRenderGraphBuilderBridge Bridge(Builder);
    const FRFGPassHandle BaseHandle = Builder.AddPass("BasePass", "BasePass", {}, ERFGPassFlags::None, ERFGQueueType::Graphics);
    FRenderPassSetupContext Setup;
    Setup.GraphBridge = &Bridge;
    Setup.PassHandle = BaseHandle;
    Setup.RenderScene = &Fixture.Scene;
    Pass.Setup(Setup);

    const FRFGResourceHandle SceneColor = Bridge.ImportTexture("SceneColor", &Fixture.Color, ERHIResourceState::Undefined);
    const FRFGResourceHandle SceneDepth = Bridge.ImportTexture("Depth", &Fixture.Depth, ERHIResourceState::Undefined);
    const FRFGResourceHandle Vertex0 = Bridge.ImportBuffer("BasePassVertexBuffer", &Fixture.VertexBuffers[0], ERHIResourceState::VertexBuffer);
    const FRFGResourceHandle Index0 = Bridge.ImportBuffer("BasePassIndexBuffer", &Fixture.IndexBuffers[0], ERHIResourceState::IndexBuffer);
    const FRFGResourceHandle Sample = Bridge.ImportTexture("BasePassMaterialTexture", &Fixture.Samples[0], ERHIResourceState::ShaderResource);
    const FRFGResourceHandle LinearSample = Bridge.ImportTexture("BasePassMaterialTexture", &Fixture.LinearSamples[0], ERHIResourceState::ShaderResource);
    const FRFGResourceHandle ViewUbo = Bridge.ImportBuffer("BasePassViewUniforms", &Fixture.ViewUniformBuffer, ERHIResourceState::ConstantBuffer);
    const FRFGResourceHandle ShadowDepth = Bridge.ImportTexture("DirectionalShadowDepth", &Fixture.ShadowDepth, ERHIResourceState::Undefined);
    const FRFGResourceHandle MatUbo0 = Bridge.ImportBuffer("BasePassMaterialUniforms", &Fixture.MaterialBuffers[0], ERHIResourceState::ConstantBuffer);
    const FRFGResourceHandle MatUbo3 = Bridge.ImportBuffer("BasePassMaterialUniforms", &Fixture.MaterialBuffers[3], ERHIResourceState::ConstantBuffer);

    const FRFGPassHandle PostProcessHandle = Builder.AddPass("PostProcessPass", "PostProcessPass", {}, ERFGPassFlags::None, ERFGQueueType::Graphics);
    FBasePassTestTexture BackBuffer;
    BackBuffer.Desc.Width = 640;
    BackBuffer.Desc.Height = 480;
    BackBuffer.Desc.Format = EPixelFormat::B8G8R8A8_SRGB;
    BackBuffer.Desc.bIsRenderTarget = true;
    const FRFGResourceHandle BackBufferHandle = Bridge.ImportTexture("BackBuffer", &BackBuffer, ERHIResourceState::Undefined);
    FRFGAccessDesc ColorRead;
    ColorRead.Access = ERFGAccessType::Read;
    ColorRead.State = ERHIResourceState::ShaderResource;
    ColorRead.ShaderStage = EShaderStage::Pixel;
    ColorRead.PipelineStage = ERFGPipelineStage::Graphics;
    Bridge.Read(PostProcessHandle, SceneColor, ColorRead);
    FRFGAccessDesc BackBufferWrite = ColorRead;
    BackBufferWrite.Access = ERFGAccessType::Write;
    BackBufferWrite.State = ERHIResourceState::RenderTarget;
    Bridge.Write(PostProcessHandle, BackBufferHandle, BackBufferWrite);
    Bridge.MarkOutput(BackBufferHandle);

    const FRFGRecordedGraph& Graph = Builder.GetRecordedGraph();
    const FRFGPassNode& BaseNode = Graph.GetPassNode(BaseHandle);
    Failures += Expect(Graph.GetResourceNode(SceneColor).InitialState == ERHIResourceState::Undefined &&
                       Graph.GetResourceNode(SceneDepth).InitialState == ERHIResourceState::Undefined &&
                       Graph.GetResourceNode(Vertex0).InitialState == ERHIResourceState::VertexBuffer &&
                       Graph.GetResourceNode(Index0).InitialState == ERHIResourceState::IndexBuffer &&
                       Graph.GetResourceNode(Sample).InitialState == ERHIResourceState::ShaderResource &&
                       HasAccess(BaseNode, SceneColor, ERFGAccessType::Write, ERHIResourceState::RenderTarget) &&
                       HasAccess(BaseNode, SceneDepth, ERFGAccessType::Write, ERHIResourceState::DepthStencilWrite) &&
                       HasAccess(BaseNode, Vertex0, ERFGAccessType::Read, ERHIResourceState::VertexBuffer) &&
                       HasAccess(BaseNode, Index0, ERFGAccessType::Read, ERHIResourceState::IndexBuffer) &&
                       HasAccess(BaseNode, Sample, ERFGAccessType::Read, ERHIResourceState::ShaderResource, EShaderStage::Pixel) &&
                       HasAccess(BaseNode, LinearSample, ERFGAccessType::Read, ERHIResourceState::ShaderResource, EShaderStage::Pixel) &&
                       HasAccess(BaseNode, ViewUbo, ERFGAccessType::Read, ERHIResourceState::ConstantBuffer, BasePassStages) &&
                       HasAccess(BaseNode, ShadowDepth, ERFGAccessType::Read, ERHIResourceState::ShaderResource, EShaderStage::Pixel) &&
                       HasAccess(BaseNode, MatUbo0, ERFGAccessType::Read, ERHIResourceState::ConstantBuffer, EShaderStage::Pixel) &&
                       HasAccess(BaseNode, MatUbo3, ERFGAccessType::Read, ERHIResourceState::ConstantBuffer, EShaderStage::Pixel) &&
                       Graph.IsOutputResource(SceneDepth) && BaseNode.ResourceAccesses.Size() == 10,
                       "BasePass declares Set 0 view/shadow, deduplicated mesh/PBR textures, and material UBO accesses");

    FRFGCompiler Compiler;
    const FRFGCompileResult Compiled = Compiler.Compile(Graph, Builder.BuildSignature());
    bool bDependencyAndBarriers = Compiled.Plan && Compiled.Plan->GetPasses().Size() == 2;
    const FRFGCompiledPass* CompiledBase = nullptr;
    const FRFGCompiledPass* CompiledPostProcess = nullptr;
    if (bDependencyAndBarriers)
    {
        for (const FRFGCompiledPass& CompiledPass : Compiled.Plan->GetPasses())
        {
            if (CompiledPass.Handle == BaseHandle)
            {
                CompiledBase = &CompiledPass;
            }
            if (CompiledPass.Handle == PostProcessHandle)
            {
                CompiledPostProcess = &CompiledPass;
            }
        }
        bDependencyAndBarriers = CompiledBase != nullptr && CompiledPostProcess != nullptr;
    }
    bool bIncomingBase = false;
    if (bDependencyAndBarriers)
    {
        for (const FRFGDependencyEdge& Edge : CompiledPostProcess->IncomingEdges)
        {
            bIncomingBase |= Edge.SourcePass == BaseHandle;
        }
        bDependencyAndBarriers = bIncomingBase && HasTransition(*CompiledBase, SceneColor, ERHIResourceState::Undefined, ERHIResourceState::RenderTarget) && HasTransition(*CompiledBase, SceneDepth, ERHIResourceState::Undefined, ERHIResourceState::DepthStencilWrite) && HasTransition(*CompiledPostProcess, SceneColor, ERHIResourceState::RenderTarget, ERHIResourceState::ShaderResource);
    }
    Failures += Expect(bDependencyAndBarriers, "HDR SceneColor alone carries BasePass to PostProcess dependency while depth remains a stored output");
    return Failures;
}

int RunRHIIndexedAndPushConstantContractTests()
{
    int Failures = 0;
    FRHIBufferDesc DefaultBuffer;
    FRHIPipelineDesc_Graphics DefaultPipeline;
    bool bDefaultRenderTargetsUnknown = true;
    for (const EPixelFormat Format : DefaultPipeline.RenderTargetFormats)
    {
        bDefaultRenderTargetsUnknown &= Format == EPixelFormat::Unknown;
    }
    Failures += Expect(DefaultBuffer.Usage == 0 && DefaultBuffer.UsageFlag == 0 && DefaultPipeline.RenderTargetCount == 0 && bDefaultRenderTargetsUnknown, "default RHI descriptors expose deterministic zero usage and attachment formats");

    FRHIPushConstantRangeDesc Disabled;
    FRHIPushConstantRangeDesc Valid;
    Valid.StageFlags = BasePassStages;
    Valid.Size = sizeof(FObjectConstants);
    FRHIPushConstantRangeDesc Misaligned = Valid;
    Misaligned.Size = 78;
    FRHIPushConstantRangeDesc Oversized = Valid;
    Oversized.Size = 132;
    FRHIPushConstantRangeDesc MissingStage = Valid;
    MissingStage.StageFlags = EShaderStage::None;
    Failures += Expect(Disabled.IsDisabled() && !Disabled.IsValid() && Valid.IsValid() && Valid.AcceptsWrite(BasePassStages, sizeof(FObjectConstants)) && !Valid.AcceptsWrite(EShaderStage::Vertex, sizeof(FObjectConstants)) && !Valid.AcceptsWrite(BasePassStages, 64) && !Misaligned.IsValid() && !Oversized.IsValid() && !MissingStage.IsValid(), "RHI push constant contract accepts only staged aligned ranges up to 128 bytes");
    Failures += Expect(IsValidIndexFormat(EPixelFormat::R16_UINT) && IsValidIndexFormat(EPixelFormat::R32_UINT) && !IsValidIndexFormat(EPixelFormat::R8_UINT) && !IsValidIndexFormat(EPixelFormat::Unknown), "RHI index contract accepts only R16_UINT and R32_UINT");

    FRHIPipelineDesc_Graphics AttachmentPipeline;
    AttachmentPipeline.RenderTargetCount = 1;
    AttachmentPipeline.RenderTargetFormats[0] = SceneColorFormat;
    AttachmentPipeline.DepthStencilFormat = SceneDepthFormat;
    FRHIRenderingAttachmentSignature Signature;
    Signature.RenderTargetCount = 1;
    Signature.RenderTargetFormats[0] = SceneColorFormat;
    Signature.DepthStencilFormat = SceneDepthFormat;
    const bool bCompatible = IsRenderingSignatureCompatible(Signature, AttachmentPipeline);
    AttachmentPipeline.RenderTargetFormats[0] = EPixelFormat::B8G8R8A8_SRGB;
    const bool bRejectsColor = !IsRenderingSignatureCompatible(Signature, AttachmentPipeline);
    AttachmentPipeline.RenderTargetFormats[0] = SceneColorFormat;
    AttachmentPipeline.DepthStencilFormat = EPixelFormat::Unknown;
    const bool bRejectsDepth = !IsRenderingSignatureCompatible(Signature, AttachmentPipeline);
    AttachmentPipeline.DepthStencilFormat = SceneDepthFormat;
    AttachmentPipeline.RenderTargetCount = 0;
    const bool bRejectsCount = !IsRenderingSignatureCompatible(Signature, AttachmentPipeline);
    Signature.Reset();
    Failures += Expect(bCompatible && bRejectsColor && bRejectsDepth && bRejectsCount && Signature.RenderTargetCount == 0 && Signature.RenderTargetFormats[0] == EPixelFormat::Unknown && Signature.DepthStencilFormat == EPixelFormat::Unknown, "active rendering signature gates every pipeline bind and resets between command scopes");
    return Failures;
}

} // namespace

int RunBasePassTests()
{
    static_assert(sizeof(FViewUniforms) == 224);
    static_assert(sizeof(FMaterialUniforms) == 48);
    static_assert(sizeof(FObjectConstants) == 112);
    static_assert(sizeof(FSkyUniforms) == 160);
    int Failures = 0;
    Failures += RunRHIIndexedAndPushConstantContractTests();
    Failures += RunBasePassPlanValidationTests();
    Failures += RunSceneRenderPipelineTests();
    Failures += RunBasePassRecordTests();
    Failures += RunBasePassGraphContractTests();
    Failures += RunViewFrameSlotTests();
    return Failures;
}

} // namespace LE
