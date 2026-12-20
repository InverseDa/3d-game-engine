#pragma once

#include "CoreMinimal.h"
#include "RHI/RHIDescription.h"
#include "Renderer/RenderFrameScheduler.h"
#include "Renderer/RenderPass.h"
#include "Renderer/RenderPipeline.h"
#include "Renderer/RenderScene.h"
#include "Renderer/ShaderContracts.h"

namespace LE
{

class FRHITexture;
class FRHITextureView;
class FRHIBuffer;
class FRHIBindGroup;
class FRHIBindGroupLayout;
class FRHIDevice;
class FRHISampler;
class FRHIShader;
class FRHIPipeline_Graphics;

struct FBasePassViewBinding
{
    FRHIBuffer* UniformBuffer = nullptr;
    FRHITexture* ShadowDepthTexture = nullptr;
    FRHIBindGroup* BindGroup = nullptr;
};

struct FBasePassResources
{
    FRHITexture* SceneColorTexture = nullptr;
    FRHITextureView* SceneColorView = nullptr;
    FRHITexture* SceneDepthTexture = nullptr;
    FRHITextureView* SceneDepthView = nullptr;
    FRHIPipeline_Graphics* Pipeline = nullptr;
    FBasePassViewBinding View;
    // Empty for unmodified scenes, otherwise indexed exactly like FRenderScene::Meshes.
    Span<const FMaterialAsset* const> Materials;

    const FMaterialAsset* ResolveMaterial(const FRenderMeshProxy& Primitive, Array<FRenderMeshProxy>::SizeType Index) const noexcept
    {
        if (Materials.IsEmpty()) return Primitive.MaterialOverrides.IsEmpty() ? Primitive.Material : nullptr;
        return Materials[Index];
    }
};

struct FDirectionalShadowFrame
{
    FBasePassViewBinding View;
    FRHITextureView* DepthView = nullptr;
    FRHIPipeline_Graphics* DepthPipeline = nullptr;
    Math::Matrix4f WorldToLight = Math::Matrix4f::Identity();
    bool bDrawCasters = false;
};

struct FBasePassIBLSlotViews
{
    FRHITextureView* IrradianceView = nullptr;
    FRHITextureView* PrefilteredView = nullptr;
    FRHITextureView* BRDFLUTView = nullptr;
    FRHISampler* IBLSampler = nullptr;
};

// Owns Set 0 per-view/frame uniforms (ViewProjection, CameraWorldPosition,
// directional light, shadow receiver and IBL constants) plus per-slot shadow
// depth maps and comparison sampler. Release after draining all submitted frame slots.
class RENDERER_API FDirectionalShadowMaps final : public FNonCopyable
{
public:
    static constexpr uint32 Resolution = 1024;

    ~FDirectionalShadowMaps() noexcept;
    bool Initialize(FRHIDevice& Device, FRHIShader* ShadowDepthVertex = nullptr,
                    const FBasePassIBLSlotViews* SlotIBLViews = nullptr) noexcept;
    void Shutdown() noexcept;
    FRHIBindGroupLayout* GetLayout() const noexcept { return Layout; }
    bool PrepareFrame(uint32 SlotIndex, const FRenderScene& Scene, FDirectionalShadowFrame& Out, bool bIBLAvailable = true) const noexcept;

private:
    struct FSlot
    {
        FBasePassViewBinding View;
        FRHITextureView* DepthView = nullptr;
    };

    FRHIBindGroupLayout* Layout = nullptr;
    FRHISampler* Sampler = nullptr;
    FRHISampler* FallbackIBLSampler = nullptr;
    FRHITexture* FallbackIBLCube = nullptr;
    FRHITextureView* FallbackIBLCubeView = nullptr;
    FRHITexture* FallbackBRDFLUT = nullptr;
    FRHITextureView* FallbackBRDFLUTView = nullptr;
    FRHIPipeline_Graphics* DepthPipeline = nullptr;
    FSlot Slots[FRenderFrameScheduler::FrameSlotCount];
};

class RENDERER_API FDirectionalShadowPass final : public IRenderPass
{
public:
    explicit FDirectionalShadowPass(const FDirectionalShadowFrame& InFrame) noexcept : Frame(InFrame) {}
    const char* GetPassName() const override { return "ShadowDepth"; }
    ERFGQueueType GetQueueType() const override { return ERFGQueueType::Graphics; }
    void Setup(FRenderPassSetupContext& Context) override;
    void Record(FRenderPassRecordContext& Context) override;

private:
    FDirectionalShadowFrame Frame;
};

class RENDERER_API FBasePass final : public IRenderPass
{
public:
    explicit FBasePass(const FBasePassResources& InResources) noexcept;

    static bool IsConfigurationValid(const FBasePassResources& Resources, const FRenderScene& RenderScene) noexcept;

    const char* GetPassName() const override;
    ERFGQueueType GetQueueType() const override;
    void Setup(FRenderPassSetupContext& Context) override;
    void Record(FRenderPassRecordContext& Context) override;

private:
    FBasePassResources Resources;
};

class RENDERER_API FBasePassPipeline final : public IRenderPipeline
{
public:
    explicit FBasePassPipeline(const FBasePassResources& InResources) noexcept;

    const char* GetName() const override;
    EShadingPath GetShadingPath() const override;
    void BuildPasses(const FRendererFrameContext& FrameContext, const FRenderScene& RenderScene, const FRenderView& RenderView, FRenderPipelinePlan& OutPlan) override;

private:
    FBasePassResources Resources;
    FBasePass Pass;
};

} // namespace LE
