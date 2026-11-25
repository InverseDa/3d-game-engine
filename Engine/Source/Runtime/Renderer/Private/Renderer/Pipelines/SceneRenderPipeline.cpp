#include "Renderer/SceneRenderPipeline.h"

namespace LE
{

class FSceneRenderPipelineImpl
{
public:
    explicit FSceneRenderPipelineImpl(const FSceneRenderPipelineDesc& InDesc) noexcept
        : Desc(InDesc), BasePass(InDesc.BasePassResources), PostProcessPass(InDesc.PostProcessResources)
    {
    }

    FSceneRenderPipelineDesc Desc;
    FBasePass BasePass;
    FPostProcessPass PostProcessPass;
};

FSceneRenderPipeline::FSceneRenderPipeline(const FSceneRenderPipelineDesc& InDesc)
    : Impl(MakeUnique<FSceneRenderPipelineImpl>(InDesc))
{
}

FSceneRenderPipeline::~FSceneRenderPipeline() = default;

const char* FSceneRenderPipeline::GetName() const
{
    return "SceneRenderPipeline";
}

EShadingPath FSceneRenderPipeline::GetShadingPath() const
{
    return EShadingPath::Deferred;
}

void FSceneRenderPipeline::BuildPasses(const FRendererFrameContext& FrameContext, const FRenderScene& RenderScene, const FRenderView& RenderView, FRenderPipelinePlan& OutPlan)
{
    static_cast<void>(FrameContext);
    static_cast<void>(RenderView);
    OutPlan.Reset();
    if (!Impl || !FBasePass::IsConfigurationValid(Impl->Desc.BasePassResources, RenderScene) ||
        !FPostProcessPass::IsConfigurationValid(Impl->Desc.PostProcessResources) ||
        (Impl->Desc.ShadowPass != nullptr && !OutPlan.Passes.TryPushBack(Impl->Desc.ShadowPass)) ||
        !OutPlan.Passes.TryPushBack(&Impl->BasePass) ||
        (Impl->Desc.SkyPass != nullptr && !OutPlan.Passes.TryPushBack(Impl->Desc.SkyPass)) ||
        !OutPlan.Passes.TryPushBack(&Impl->PostProcessPass) ||
        (Impl->Desc.OverlayPass != nullptr && !OutPlan.Passes.TryPushBack(Impl->Desc.OverlayPass)) ||
        (Impl->Desc.CanvasPass != nullptr && !OutPlan.Passes.TryPushBack(Impl->Desc.CanvasPass)))
    {
        OutPlan.Reset();
    }
}

} // namespace LE
