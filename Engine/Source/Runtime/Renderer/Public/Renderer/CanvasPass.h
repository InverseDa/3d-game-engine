#pragma once

#include "CoreMinimal.h"
#include "RHI/RHICommandList.h"
#include "Renderer/RenderPass.h"

#include <type_traits>

namespace LE
{

class FRHIBindGroup;
class FRHIBuffer;
class FRHIPipeline_Graphics;
class FRHITexture;
class FRHITextureView;

struct FCanvasVertex
{
    Math::Vector2f Position{0.0f, 0.0f};
    Math::Vector2f UV{0.0f, 0.0f};
    uint32 ColorRGBA8 = 0xFFFFFFFFu;
};

static_assert(sizeof(FCanvasVertex) == 20, "FCanvasVertex must be tightly packed (20 bytes)");
static_assert(std::is_standard_layout<FCanvasVertex>::value && std::is_trivially_copyable<FCanvasVertex>::value);

struct FCanvasDrawCommand
{
    uint32 IndexCount = 0;
    uint32 IndexOffset = 0;
    int32 VertexOffset = 0;
    FRHIScissorRect ClipRect{};
    FRHITextureView* TextureView = nullptr;
};

struct FCanvasDrawList
{
    Array<FCanvasVertex> Vertices;
    Array<uint16> Indices;
    Array<FCanvasDrawCommand> Commands;
    Math::Vector2f DisplaySize{0.0f, 0.0f};
    bool bDecodeVertexSRGB = true;
    float ClearColor[4] = {0.06f, 0.06f, 0.07f, 1.0f};

    void Clear() noexcept
    {
        Vertices.Clear();
        Indices.Clear();
        Commands.Clear();
    }
};

struct FCanvasPassResources
{
    FRHITextureView* BackBufferView = nullptr;
    FRHITexture* SampledViewportTexture = nullptr;
    FRHIPipeline_Graphics* Pipeline = nullptr;
    FRHIBuffer* VertexBuffer = nullptr;
    FRHIBuffer* IndexBuffer = nullptr;
    const FCanvasDrawList* DrawList = nullptr;
    Span<FRHIBindGroup* const> CommandBindGroups;
};

// Backend-neutral 2D clipped-quad canvas pass executed inside RFG.
class RENDERER_API FCanvasPass final : public IRenderPass
{
public:
    explicit FCanvasPass(const FCanvasPassResources& InResources) noexcept;

    static bool IsConfigurationValid(const FCanvasPassResources& Resources) noexcept;

    const char* GetPassName() const override;
    ERFGQueueType GetQueueType() const override;
    void Setup(FRenderPassSetupContext& Context) override;
    void Record(FRenderPassRecordContext& Context) override;

private:
    FCanvasPassResources Resources;
};

} // namespace LE
