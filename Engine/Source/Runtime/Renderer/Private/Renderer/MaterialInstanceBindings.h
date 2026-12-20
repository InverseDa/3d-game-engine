#pragma once

#include "Memory/UniquePtr.h"
#include "RHI/RHIBindGroup.h"
#include "RHI/RHIBuffer.h"
#include "Renderer/RenderAssets.h"

namespace LE
{
class FRHIDevice;
struct FBasePassResources;
struct FRenderScene;

// Reused only after the scheduler has retired this slot. Textures and layouts
// remain borrowed from the source material for the lifetime of a submitted frame.
class FMaterialInstanceBindings final
{
public:
    bool Prepare(FRHIDevice& Device, const FRenderScene& Scene, FBasePassResources& Out) noexcept;

private:
    struct FEntry
    {
        FMaterialAssetHandle Source;
        UniquePtr<FRHIBuffer> Buffer;
        UniquePtr<FRHIBindGroup> Binding;
        FMaterialAsset Material;
    };
    Array<FEntry> Entries;
    Array<const FMaterialAsset*> Resolved;
};
} // namespace LE
