#pragma once

#include "CoreMinimal.h"
#include "Renderer/BasePass.h"
#include "Renderer/RenderFrameScheduler.h"
#include "Renderer/RenderPass.h"
#include "Renderer/RenderScene.h"

namespace LE
{

class FRHIBindGroup;
class FRHIBindGroupLayout;
class FRHIBuffer;
class FRHICommandAllocator;
class FRHICommandList;
class FRHIDevice;
class FRHIFence;
class FRHIPipeline_Graphics;
class FRHISampler;
class FRHIShader;
class FRHITexture;
class FRHITextureView;

struct FSkyPassResources
{
    FRHITexture* SceneColorTexture = nullptr;
    FRHITextureView* SceneColorView = nullptr;
    FRHITexture* SceneDepthTexture = nullptr;
    FRHITextureView* SceneDepthView = nullptr;
    FRHIPipeline_Graphics* Pipeline = nullptr;
    FRHIBuffer* UniformBuffer = nullptr;
    FRHIBindGroup* BindGroup = nullptr;
};

class RENDERER_API FSkyPass final : public IRenderPass
{
public:
    explicit FSkyPass(const FSkyPassResources& InResources) noexcept;

    static bool IsConfigurationValid(const FSkyPassResources& Resources) noexcept;

    const char* GetPassName() const override;
    ERFGQueueType GetQueueType() const override;
    void Setup(FRenderPassSetupContext& Context) override;
    void Record(FRenderPassRecordContext& Context) override;

private:
    FSkyPassResources Resources;
};

struct FSkyEnvironmentShaders
{
    FRHIShader* FullscreenVertex = nullptr; // PostProcessVS (outputs float2 UV)
    FRHIShader* SkyPassVertex = nullptr;    // SkyPassVS (far-plane fullscreen triangle)
    FRHIShader* SkyPassPixel = nullptr;
    FRHIShader* SkyEnvBakePixel = nullptr;
    FRHIShader* IBLConvolvePixel = nullptr;
    FRHIShader* BRDFLUTPixel = nullptr;
};

// Owns physical sky background uniforms/pipeline and on-demand Split-Sum IBL
// environment cubemaps (EnvCube 128x128x6, Irradiance 32x32x6, GGX Prefilter
// 128x128x6 x 5 mips, and static 256x256 R16G16_FLOAT BRDF LUT).
class RENDERER_API FSkyEnvironmentBaker final : public FNonCopyable
{
public:
    static constexpr uint32 EnvCubeResolution = 128;
    static constexpr uint32 IrradianceResolution = 32;
    static constexpr uint32 PrefilterResolution = 128;
    static constexpr uint32 PrefilterMipCount = 5;
    static constexpr uint32 BRDFLUTResolution = 256;
    static constexpr uint32 CubeFaceCount = 6;

    ~FSkyEnvironmentBaker() noexcept;

    bool Initialize(FRHIDevice& Device, const FSkyEnvironmentShaders& Shaders) noexcept;
    void Shutdown() noexcept;

    bool IsInitialized() const noexcept { return SkyLayout != nullptr; }
    void GetBasePassIBLSlotViews(FBasePassIBLSlotViews (&OutViews)[FRenderFrameScheduler::FrameSlotCount]) const noexcept;

    // Updates the slot's FSkyUniforms UBO and, when Scene.bHasSkyLight is true
    // and lighting parameters changed since the slot's last bake, synchronously
    // bakes EnvCube -> IrradianceCube + PrefilterCube on the graphics queue.
    bool PrepareAndBakeSlot(uint32 SlotIndex, const FRenderScene& Scene) noexcept;

    bool BuildSkyPassResources(uint32 SlotIndex, FRHITexture* SceneColorTexture, FRHITextureView* SceneColorView,
                               FRHITexture* SceneDepthTexture, FRHITextureView* SceneDepthView,
                               FSkyPassResources& OutResources) const noexcept;

private:
    struct FEnvironmentBakeKey
    {
        bool bHasSkyAtmosphere = false;
        bool bHasSun = false;
        Math::Vector3f SunDirection{};
        Math::Vector3f SunRadiance{};
        Math::Vector3f RayleighScattering{};
        Math::Vector3f MieScattering{};
        Math::Vector3f GroundAlbedo{};
        float MieAnisotropy = 0.0f;
        float AtmosphereHeightKm = 0.0f;
        float SunDiscIntensity = 0.0f;
        float SkyLuminanceFactor = 0.0f;
        ERenderSkyLightSourceMode SourceMode = ERenderSkyLightSourceMode::CaptureAtmosphere;
        Math::Vector3f TintColor{};
        float LowerHemisphereLuminance = 0.0f;

        bool operator==(const FEnvironmentBakeKey& Other) const noexcept;
    };

    struct FSlot
    {
        FRHIBuffer* SkyUniformBuffer = nullptr;
        FRHIBindGroup* SkyBindGroup = nullptr;

        FRHITexture* EnvCube = nullptr;
        FRHITextureView* EnvCubeView = nullptr;
        FRHITextureView* EnvFaceViews[CubeFaceCount]{};
        FRHIBindGroup* ConvolveSourceBindGroup = nullptr;

        FRHITexture* IrradianceCube = nullptr;
        FRHITextureView* IrradianceCubeView = nullptr;
        FRHITextureView* IrradianceFaceViews[CubeFaceCount]{};

        FRHITexture* PrefilterCube = nullptr;
        FRHITextureView* PrefilterCubeView = nullptr;
        FRHITextureView* PrefilterFaceMipViews[PrefilterMipCount][CubeFaceCount]{};

        FEnvironmentBakeKey LastBakedKey;
        bool bHasBaked = false;
    };

    static FEnvironmentBakeKey BuildBakeKey(const FRenderScene& Scene) noexcept;
    bool BakeStaticResourcesAndClearSlots() noexcept;
    bool ExecuteBakeCommandList(uint32 SlotIndex, const FRenderScene& Scene) noexcept;

    FRHIDevice* Device = nullptr;
    FRHIBindGroupLayout* SkyLayout = nullptr;
    FRHIBindGroupLayout* ConvolveLayout = nullptr;
    FRHISampler* IBLSampler = nullptr;

    FRHIPipeline_Graphics* SkyPassPipeline = nullptr;
    FRHIPipeline_Graphics* SkyEnvBakePipeline = nullptr;
    FRHIPipeline_Graphics* IBLConvolvePipeline = nullptr;
    FRHIPipeline_Graphics* BRDFLUTPipeline = nullptr;

    FRHITexture* BRDFLUTTexture = nullptr;
    FRHITextureView* BRDFLUTView = nullptr;

    FRHICommandAllocator* BakeAllocator = nullptr;
    FRHICommandList* BakeCommandList = nullptr;
    FRHIFence* BakeFence = nullptr;

    FSlot Slots[FRenderFrameScheduler::FrameSlotCount];
};

} // namespace LE
