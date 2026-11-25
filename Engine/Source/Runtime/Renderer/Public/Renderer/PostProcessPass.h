#pragma once

#include "CoreMinimal.h"
#include "Renderer/RenderPass.h"

namespace LE
{

class FRHIBindGroup;
class FRHIPipeline_Graphics;
class FRHITexture;
class FRHITextureView;

struct FPostProcessPassResources
{
    FRHITexture* SceneColorTexture = nullptr;
    FRHITextureView* SceneColorView = nullptr;
    FRHITextureView* BackBufferView = nullptr;
    FRHIPipeline_Graphics* Pipeline = nullptr;
    FRHIBindGroup* BindGroup = nullptr;
    const char* OutputResourceName = "BackBuffer";
    bool bMarkOutput = true;
};

class RENDERER_API FPostProcessPass final : public IRenderPass
{
public:
    explicit FPostProcessPass(const FPostProcessPassResources& InResources) noexcept;

    static bool IsConfigurationValid(const FPostProcessPassResources& Resources) noexcept;

    const char* GetPassName() const override;
    ERFGQueueType GetQueueType() const override;
    void Setup(FRenderPassSetupContext& Context) override;
    void Record(FRenderPassRecordContext& Context) override;

private:
    FPostProcessPassResources Resources;
};

} // namespace LE
