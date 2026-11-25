#pragma once

#include "CoreMinimal.h"
#include "Renderer/BasePass.h"
#include "Renderer/PostProcessPass.h"
#include "Renderer/RenderPipeline.h"

namespace LE
{

struct FSceneRenderPipelineDesc
{
    IRenderPass* ShadowPass = nullptr;
    FBasePassResources BasePassResources;
    IRenderPass* SkyPass = nullptr;
    FPostProcessPassResources PostProcessResources;
    IRenderPass* OverlayPass = nullptr;
    IRenderPass* CanvasPass = nullptr;
};

class FSceneRenderPipelineImpl;

class RENDERER_API FSceneRenderPipeline final : public IRenderPipeline
{
public:
    explicit FSceneRenderPipeline(const FSceneRenderPipelineDesc& InDesc);
    ~FSceneRenderPipeline() override;

    const char* GetName() const override;
    EShadingPath GetShadingPath() const override;
    void BuildPasses(const FRendererFrameContext& FrameContext, const FRenderScene& RenderScene, const FRenderView& RenderView, FRenderPipelinePlan& OutPlan) override;

private:
    UniquePtr<FSceneRenderPipelineImpl> Impl;
};

} // namespace LE
