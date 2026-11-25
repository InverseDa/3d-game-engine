#pragma once

#include "CoreMinimal.h"
#include "Renderer/RenderPass.h"

#include <type_traits>

namespace LE
{

class FRHIBuffer;
class FRHIPipeline_Graphics;
class FRHITexture;
class FRHITextureView;

struct FOverlayVertex
{
    Math::Vector3f Position{0.0f, 0.0f, 0.0f};
    uint32 ColorRGBA8 = 0xFFFFFFFFu;
};

static_assert(sizeof(FOverlayVertex) == 16, "FOverlayVertex must be tightly packed (16 bytes)");
static_assert(std::is_standard_layout<FOverlayVertex>::value && std::is_trivially_copyable<FOverlayVertex>::value);

inline constexpr uint32 PackOverlayColorRGBA8(uint8 R, uint8 G, uint8 B, uint8 A = 255) noexcept
{
    return static_cast<uint32>(R) |
           (static_cast<uint32>(G) << 8) |
           (static_cast<uint32>(B) << 16) |
           (static_cast<uint32>(A) << 24);
}

// Backend-neutral 3D world-space overlay geometry list (grid, selection bounds,
// gizmos, and future debug draw). Vertices use SRGB RGBA8 colors decoded in OverlayPS.
struct FOverlayDrawList
{
    Array<FOverlayVertex> DepthLines;
    Array<FOverlayVertex> DepthTriangles;
    Array<FOverlayVertex> TopLines;
    Array<FOverlayVertex> TopTriangles;

    void Clear() noexcept
    {
        DepthLines.Clear();
        DepthTriangles.Clear();
        TopLines.Clear();
        TopTriangles.Clear();
    }

    bool IsEmpty() const noexcept
    {
        return DepthLines.IsEmpty() && DepthTriangles.IsEmpty() && TopLines.IsEmpty() && TopTriangles.IsEmpty();
    }

    std::size_t GetTotalVertexCount() const noexcept
    {
        return DepthLines.Size() + DepthTriangles.Size() + TopLines.Size() + TopTriangles.Size();
    }

    void AddLine(const Math::Vector3f& Start, const Math::Vector3f& End, uint32 ColorRGBA8, bool bDepthTested = true) noexcept
    {
        Array<FOverlayVertex>& Target = bDepthTested ? DepthLines : TopLines;
        static_cast<void>(Target.TryPushBack({Start, ColorRGBA8}));
        static_cast<void>(Target.TryPushBack({End, ColorRGBA8}));
    }

    void AddTriangle(const Math::Vector3f& A, const Math::Vector3f& B, const Math::Vector3f& C, uint32 ColorRGBA8, bool bDepthTested = false) noexcept
    {
        Array<FOverlayVertex>& Target = bDepthTested ? DepthTriangles : TopTriangles;
        static_cast<void>(Target.TryPushBack({A, ColorRGBA8}));
        static_cast<void>(Target.TryPushBack({B, ColorRGBA8}));
        static_cast<void>(Target.TryPushBack({C, ColorRGBA8}));
    }
};

struct FOverlayPassResources
{
    FRHITexture* ColorTexture = nullptr;
    FRHITextureView* ColorView = nullptr;
    FRHITexture* DepthTexture = nullptr;
    FRHITextureView* DepthView = nullptr;
    FRHIPipeline_Graphics* DepthLinePipeline = nullptr;
    FRHIPipeline_Graphics* DepthTrianglePipeline = nullptr;
    FRHIPipeline_Graphics* TopLinePipeline = nullptr;
    FRHIPipeline_Graphics* TopTrianglePipeline = nullptr;
    FRHIBuffer* VertexBuffer = nullptr;
    uint32 DepthLineVertexOffset = 0;
    uint32 DepthLineVertexCount = 0;
    uint32 DepthTriangleVertexOffset = 0;
    uint32 DepthTriangleVertexCount = 0;
    uint32 TopLineVertexOffset = 0;
    uint32 TopLineVertexCount = 0;
    uint32 TopTriangleVertexOffset = 0;
    uint32 TopTriangleVertexCount = 0;
    Math::Matrix4f ViewProjection = Math::Matrix4f::Identity();
    const char* TargetResourceName = "ViewportColor";
};

// Backend-neutral 3D world-space overlay pass executed inside RFG after PostProcessPass.
class RENDERER_API FOverlayPass final : public IRenderPass
{
public:
    explicit FOverlayPass(const FOverlayPassResources& InResources) noexcept;

    static bool IsConfigurationValid(const FOverlayPassResources& Resources) noexcept;

    const char* GetPassName() const override;
    ERFGQueueType GetQueueType() const override;
    void Setup(FRenderPassSetupContext& Context) override;
    void Record(FRenderPassRecordContext& Context) override;

private:
    FOverlayPassResources Resources;
};

} // namespace LE
