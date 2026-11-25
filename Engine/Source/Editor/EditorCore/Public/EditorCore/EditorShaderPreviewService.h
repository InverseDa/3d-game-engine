#pragma once

#include "Containers/Span.h"
#include "Containers/String.h"
#include "Memory/UniquePtr.h"
#include "Types/EngineTypes.h"

namespace LE
{

class FRenderFrameScheduler;
class FSceneRenderer;

struct FEditorShaderPreviewStatus
{
    uint64 RequestId = 0;
    bool bBusy = false;
    String Status;
    String Code;
    String DiagnosticPath;
    String DiagnosticSummary;
};

class EDITORCORE_API FEditorShaderPreviewService final : public FNonCopyable
{
public:
    FEditorShaderPreviewService() noexcept;
    ~FEditorShaderPreviewService();

    void Update(bool bRequested, Span<const char> Baseline, FRenderFrameScheduler& Scheduler, FSceneRenderer& Renderer) noexcept;
    uint64 GetPendingPresentation() const noexcept;
    void ConfirmPresentation(uint64 RecordedRequest) noexcept;
    FEditorShaderPreviewStatus GetStatus() const noexcept;
    void Shutdown() noexcept;

private:
    struct FState;
    UniquePtr<FState> State;
    uint64 LastRequest = 0;
};

} // namespace LE
