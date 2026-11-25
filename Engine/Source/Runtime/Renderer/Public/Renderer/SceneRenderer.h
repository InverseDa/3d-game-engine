#pragma once

#include "CoreMinimal.h"
#include "RHI/RHITypes.h"
#include "Renderer/RenderFrameScheduler.h"

namespace LE
{

class FRenderAssetProvider;
class FRenderScene;
struct FCanvasDrawList;
struct FOverlayDrawList;
class FRHITextureView;

struct FSceneShaderBytecode
{
    Span<const char> Code;
    StringView EntryPoint;
};

struct FSceneRenderShaders
{
    FSceneShaderBytecode BasePassVertex;
    FSceneShaderBytecode BasePassPixel;
    FSceneShaderBytecode PostProcessVertex;
    FSceneShaderBytecode PostProcessPixel;
    FSceneShaderBytecode ShadowDepthVertex;
    FSceneShaderBytecode CanvasVertex;
    FSceneShaderBytecode CanvasPixel;
    FSceneShaderBytecode OverlayVertex;
    FSceneShaderBytecode OverlayPixel;
    FSceneShaderBytecode SkyPassVertex;
    FSceneShaderBytecode SkyPassPixel;
    FSceneShaderBytecode SkyEnvBakePixel;
    FSceneShaderBytecode IBLConvolvePixel;
    FSceneShaderBytecode BRDFLUTPixel;
};

struct FSceneRenderTargetDesc
{
    uint32 Width = 0;
    uint32 Height = 0;
    EPixelFormat Format = EPixelFormat::Unknown;
};

enum class EBasePassPixelShaderInstallResult : uint8
{
    Success,
    InvalidArguments,
    ShaderCreationFailed,
    PipelineCreationFailed,
    FrameRetirementFailed,
};

// Owns the default scene pipeline and attachments. The application owns the
// device, swapchain, frame scheduler and scene asset sessions.
class RENDERER_API FSceneRenderer final : public FNonCopyable
{
public:
    FSceneRenderer();
    ~FSceneRenderer();

    bool Initialize(FRHIDevice& Device, const FSceneRenderShaders& Shaders, const FSceneRenderTargetDesc& Target);
    bool InitializeAssetProvider(FRenderAssetProvider& Provider) const noexcept;
    FSceneRenderTargetDesc GetTargetDesc() const noexcept;
    FSceneRenderTargetDesc GetViewportDesc() const noexcept;
    FRHITextureView* GetViewportTextureView() const noexcept;

    // A failed resize preserves the previous offscreen resources. A successful
    // resize retires them only after all submitted frame slots have drained.
    bool Resize(FRenderFrameScheduler& Scheduler, const FSceneRenderTargetDesc& Target);

    // Resizes the offscreen scene + ViewportColor attachments independently of the
    // swapchain when Canvas composition is enabled.
    bool ResizeViewport(FRenderFrameScheduler& Scheduler, uint32 Width, uint32 Height);
    void InvalidateCanvasTextureCache(FRenderFrameScheduler& Scheduler) noexcept;

    // Call between frames with this scene renderer's scheduler. The caller
    // validates bytecode compatibility with the current BasePass interface.
    // The renderer copies the bytecode and preserves the pipeline on failure.
    EBasePassPixelShaderInstallResult InstallBasePassPixelShader(FRenderFrameScheduler& Scheduler, const FSceneShaderBytecode& Bytecode);
    ERenderFrameRecordResult RecordFrame(FRenderFrameScope& Frame, FRHISwapchain& Swapchain, const FRenderScene& Scene);
    ERenderFrameRecordResult RecordFrameWithCanvas(FRenderFrameScope& Frame, FRHISwapchain& Swapchain, const FRenderScene& Scene,
                                                   const FCanvasDrawList& Canvas, const FOverlayDrawList* Overlay = nullptr);

    // Drain submitted frames and release all asset providers before shutdown.
    void Shutdown() noexcept;

private:
    struct FState;
    UniquePtr<FState> State;
};

} // namespace LE
