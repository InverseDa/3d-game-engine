#pragma once

#include "CoreMinimal.h"
#include "RHI/RHIResource.h"
#include "Renderer/CanvasPass.h"

struct ImDrawData;

namespace LE
{

class FRHIDevice;
class FRHITexture;
class FRHITextureView;

// Uploads the Dear ImGui font atlas via RHI checked copy commands and translates
// ImDrawData into Renderer's backend-neutral FCanvasDrawList.
class FImGuiCanvasTranslator final : public FNonCopyable
{
public:
    FImGuiCanvasTranslator() noexcept = default;
    ~FImGuiCanvasTranslator() noexcept { Shutdown(); }

    bool UploadFontAtlas(FRHIDevice& Device) noexcept;
    void Translate(const ImDrawData* DrawData, FCanvasDrawList& OutDrawList) const noexcept;
    void Shutdown() noexcept;

    FRHITextureView* GetFontTextureView() const noexcept { return FontTextureView.Get(); }

private:
    UniquePtr<FRHITexture> FontTexture;
    UniquePtr<FRHITextureView> FontTextureView;
};

} // namespace LE
