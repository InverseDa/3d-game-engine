#include "CoreMinimal.h"
#include "RHI/RHITexture.h"
#include "Vulkan/VulkanRHI.h"

namespace LE
{

namespace
{
uint32 FindMemoryTypeIndex(VkPhysicalDevice PhysDev, uint32 TypeBits, VkMemoryPropertyFlags Props)
{
    VkPhysicalDeviceMemoryProperties MemProps;
    vkGetPhysicalDeviceMemoryProperties(PhysDev, &MemProps);

    for (uint32 i = 0; i < MemProps.memoryTypeCount; ++i)
    {
        if ((TypeBits & (1u << i)) && (MemProps.memoryTypes[i].propertyFlags & Props) == Props)
        {
            return i;
        }
    }
    return VK_MAX_MEMORY_TYPES;
}

VkFormat ToVkFormat(EPixelFormat Format)
{
    switch (Format)
    {
    case EPixelFormat::R8_UNORM:
        return VK_FORMAT_R8_UNORM;
    case EPixelFormat::R8_SNORM:
        return VK_FORMAT_R8_SNORM;
    case EPixelFormat::R8_UINT:
        return VK_FORMAT_R8_UINT;
    case EPixelFormat::R8_SINT:
        return VK_FORMAT_R8_SINT;
    case EPixelFormat::R16_UINT:
        return VK_FORMAT_R16_UINT;
    case EPixelFormat::R32_UINT:
        return VK_FORMAT_R32_UINT;
    case EPixelFormat::R8G8B8A8_UNORM:
        return VK_FORMAT_R8G8B8A8_UNORM;
    case EPixelFormat::R8G8B8A8_SNORM:
        return VK_FORMAT_R8G8B8A8_SNORM;
    case EPixelFormat::R8G8B8A8_UINT:
        return VK_FORMAT_R8G8B8A8_UINT;
    case EPixelFormat::R8G8B8A8_SINT:
        return VK_FORMAT_R8G8B8A8_SINT;
    case EPixelFormat::R8G8B8A8_SRGB:
        return VK_FORMAT_R8G8B8A8_SRGB;
    case EPixelFormat::B8G8R8A8_SRGB:
        return VK_FORMAT_B8G8R8A8_SRGB;
    case EPixelFormat::R16G16_FLOAT:
        return VK_FORMAT_R16G16_SFLOAT;
    case EPixelFormat::R16G16B16A16_FLOAT:
        return VK_FORMAT_R16G16B16A16_SFLOAT;
    case EPixelFormat::R32_FLOAT:
        return VK_FORMAT_R32_SFLOAT;
    case EPixelFormat::R32G32_FLOAT:
        return VK_FORMAT_R32G32_SFLOAT;
    case EPixelFormat::R32G32B32_FLOAT:
        return VK_FORMAT_R32G32B32_SFLOAT;
    case EPixelFormat::R32G32B32A32_FLOAT:
        return VK_FORMAT_R32G32B32A32_SFLOAT;
    case EPixelFormat::D32_FLOAT:
        return VK_FORMAT_D32_SFLOAT;
    case EPixelFormat::D24_UNORM_S8_UINT:
        return VK_FORMAT_D24_UNORM_S8_UINT;
    default:
        return VK_FORMAT_UNDEFINED;
    }
}

VkImageUsageFlags ToVkImageUsage(const FRHITextureDesc& Desc)
{
    VkImageUsageFlags Flags = 0;
    if (Desc.bIsRenderTarget)
    {
        Flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    if (Desc.bIsDepthStencil)
    {
        Flags |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    }
    if (Desc.bIsShaderResource)
    {
        Flags |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    if (Desc.bIsUAV)
    {
        Flags |= VK_IMAGE_USAGE_STORAGE_BIT;
    }
    if (Desc.bIsTransferDestination)
    {
        Flags |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }
    return Flags;
}

VkImageAspectFlags ToVkImageAspect(const FRHITextureDesc& Desc)
{
    if (Desc.bIsDepthStencil)
    {
        if (Desc.Format == EPixelFormat::D24_UNORM_S8_UINT)
        {
            return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        }
        return VK_IMAGE_ASPECT_DEPTH_BIT;
    }
    return VK_IMAGE_ASPECT_COLOR_BIT;
}

VkImageViewType ToVkImageViewType(const FRHITextureDesc& Desc, const FRHITextureViewDesc& ViewDesc)
{
    if (ViewDesc.bIsCubeMap)
    {
        return VK_IMAGE_VIEW_TYPE_CUBE;
    }
    if (Desc.Depth > 1)
    {
        return VK_IMAGE_VIEW_TYPE_3D;
    }
    if (ViewDesc.ArrayLayers > 1)
    {
        return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    }
    return VK_IMAGE_VIEW_TYPE_2D;
}
}

FVulkanRHITexture::FVulkanRHITexture(FVulkanRHIDevice* InDevice, const FRHITextureDesc& InDesc) : FVulkanRHITexture(InDevice, InDesc, VK_NULL_HANDLE, true) {}

FVulkanRHITexture::FVulkanRHITexture(FVulkanRHIDevice* InDevice, const FRHITextureDesc& InDesc, VkImage InImage, bool bInOwnsImage) : TVulkanResourceBase<FRHITextureDesc>(InDevice, InDesc), Image(InImage), bOwnsImage(bInOwnsImage)
{
    if (this->Device == nullptr || this->Device->VkContext.LogicalDevice == VK_NULL_HANDLE || this->Device->VkContext.PhysicalDevice == VK_NULL_HANDLE)
    {
        LE_LOG(LogRHI, Error, "Texture creation failed: invalid Vulkan device context.");
        this->Image = VK_NULL_HANDLE;
        this->Memory = VK_NULL_HANDLE;
        return;
    }

    if (this->Image != VK_NULL_HANDLE)
    {
        LE_LOG(LogRHI, Info, "Texture created from external image handle.");
        return;
    }

    if (Desc.bIsCubeMap && (Desc.ArrayLayers != 6 || Desc.Depth != 1 || Desc.Width != Desc.Height))
    {
        LE_LOG(LogRHI, Error, "Texture creation rejected invalid cubemap desc ({}x{}x{}, layers={}).", Desc.Width, Desc.Height, Desc.Depth, Desc.ArrayLayers);
        return;
    }
    VkImageCreateInfo Info{};
    {
        Info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        if (Desc.bIsCubeMap)
        {
            Info.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        }
        Info.imageType = (Desc.Depth > 1) ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        Info.format = ToVkFormat(InDesc.Format);
        if (Info.format == VK_FORMAT_UNDEFINED)
        {
            LE_LOG(LogRHI, Error, "Texture creation failed: unsupported format={}.", static_cast<uint32>(InDesc.Format));
            return;
        }
        Info.extent = {Desc.Width, Desc.Height, Desc.Depth};
        Info.mipLevels = Desc.MipLevels;
        Info.arrayLayers = Desc.ArrayLayers;
        Info.samples = VK_SAMPLE_COUNT_1_BIT;
        Info.tiling = VK_IMAGE_TILING_OPTIMAL;
        Info.usage = ToVkImageUsage(Desc);
        Info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        Info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }
    if (Info.usage == 0 || Desc.Width == 0 || Desc.Height == 0 || Desc.Depth == 0 || Desc.MipLevels == 0 || Desc.ArrayLayers == 0)
    {
        LE_LOG(LogRHI, Error, "Texture creation rejected an empty extent, mip/layer count or usage.");
        return;
    }
    const bool bSampledDepth = Desc.Format == EPixelFormat::D32_FLOAT && Desc.bIsDepthStencil && Desc.bIsShaderResource;
    if (Desc.bIsTransferDestination || bSampledDepth)
    {
        VkFormatProperties FormatProperties{};
        vkGetPhysicalDeviceFormatProperties(Device->VkContext.PhysicalDevice, Info.format, &FormatProperties);
        VkFormatFeatureFlags Required = Desc.bIsTransferDestination ? VK_FORMAT_FEATURE_TRANSFER_DST_BIT : 0;
        if (bSampledDepth)
        {
            Required |= VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
        }
        if (Desc.bIsShaderResource)
        {
            Required |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        }
        VkImageFormatProperties ImageProperties{};
        if ((FormatProperties.optimalTilingFeatures & Required) != Required || vkGetPhysicalDeviceImageFormatProperties(Device->VkContext.PhysicalDevice, Info.format, Info.imageType, Info.tiling, Info.usage, Info.flags, &ImageProperties) != VK_SUCCESS || Desc.Width > ImageProperties.maxExtent.width || Desc.Height > ImageProperties.maxExtent.height || Desc.Depth > ImageProperties.maxExtent.depth || Desc.MipLevels > ImageProperties.maxMipLevels || Desc.ArrayLayers > ImageProperties.maxArrayLayers)
        {
            LE_LOG(LogRHI, Error, "Texture creation rejected an unsupported {}.", bSampledDepth ? "sampled depth attachment" : "transfer destination");
            return;
        }
    }
    VkResult Result = vkCreateImage(Device->VkContext.LogicalDevice, &Info, nullptr, &this->Image);
    if (Result != VK_SUCCESS)
    {
        LE_LOG(LogRHI, Error, "vkCreateImage failed. Size={}x{}x{}, VkResult={}", Desc.Width, Desc.Height, Desc.Depth, static_cast<int32>(Result));
        this->Image = VK_NULL_HANDLE;
        return;
    }

    VkMemoryRequirements Req{};
    vkGetImageMemoryRequirements(Device->VkContext.LogicalDevice, this->Image, &Req);

    VkMemoryAllocateInfo AllocInfo{};
    {
        AllocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        AllocInfo.allocationSize = Req.size;
        AllocInfo.memoryTypeIndex = FindMemoryTypeIndex(Device->VkContext.PhysicalDevice, Req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    }
    if (AllocInfo.memoryTypeIndex == VK_MAX_MEMORY_TYPES)
    {
        LE_LOG(LogRHI, Error, "Texture creation failed: no compatible device-local memory type.");
        vkDestroyImage(Device->VkContext.LogicalDevice, this->Image, nullptr);
        this->Image = VK_NULL_HANDLE;
        return;
    }
    Result = vkAllocateMemory(Device->VkContext.LogicalDevice, &AllocInfo, nullptr, &this->Memory);
    if (Result != VK_SUCCESS)
    {
        LE_LOG(LogRHI, Error, "vkAllocateMemory(texture) failed. AllocationSize={}, VkResult={}", AllocInfo.allocationSize, static_cast<int32>(Result));
        vkDestroyImage(Device->VkContext.LogicalDevice, this->Image, nullptr);
        this->Image = VK_NULL_HANDLE;
        this->Memory = VK_NULL_HANDLE;
        return;
    }

    Result = vkBindImageMemory(Device->VkContext.LogicalDevice, this->Image, this->Memory, 0);
    if (Result != VK_SUCCESS)
    {
        LE_LOG(LogRHI, Error, "vkBindImageMemory failed. VkResult={}", static_cast<int32>(Result));
        vkFreeMemory(Device->VkContext.LogicalDevice, this->Memory, nullptr);
        vkDestroyImage(Device->VkContext.LogicalDevice, this->Image, nullptr);
        this->Image = VK_NULL_HANDLE;
        this->Memory = VK_NULL_HANDLE;
        return;
    }

    LE_LOG(LogRHI, Info, "Texture created. Size={}x{}x{}, Format={}", Desc.Width, Desc.Height, Desc.Depth, static_cast<uint32>(InDesc.Format));
}

FVulkanRHITexture::~FVulkanRHITexture()
{
    if (this->Device == nullptr || this->Device->VkContext.LogicalDevice == VK_NULL_HANDLE)
    {
        this->Image = VK_NULL_HANDLE;
        this->Memory = VK_NULL_HANDLE;
        return;
    }

    if (this->Image != VK_NULL_HANDLE && this->bOwnsImage)
    {
        vkDestroyImage(Device->VkContext.LogicalDevice, this->Image, nullptr);
        this->Image = VK_NULL_HANDLE;
    }
    if (this->Memory != VK_NULL_HANDLE)
    {
        vkFreeMemory(Device->VkContext.LogicalDevice, this->Memory, nullptr);
        this->Memory = VK_NULL_HANDLE;
    }
}

FVulkanRHITextureView::FVulkanRHITextureView(FVulkanRHIDevice* InDevice, const FRHITextureViewDesc& InDesc) : TVulkanResourceBase<FRHITextureViewDesc>(InDevice, InDesc)
{
    this->InitTextureView(static_cast<FVulkanRHITexture*>(Desc.Texture), VK_NULL_HANDLE);
}

FVulkanRHITextureView::FVulkanRHITextureView(FVulkanRHIDevice* InDevice, FVulkanRHITexture* InOwner, VkImageView InView, const FRHITextureViewDesc& InDesc) : TVulkanResourceBase<FRHITextureViewDesc>(InDevice, InDesc)
{
    this->Desc.Texture = InOwner != nullptr ? InOwner : Desc.Texture;
    this->InitTextureView(static_cast<FVulkanRHITexture*>(Desc.Texture), InView);
}

void FVulkanRHITextureView::InitTextureView(FVulkanRHITexture* InOwner, VkImageView InViewHandle)
{
    this->Owner = InOwner;
    if (this->Owner == nullptr)
    {
        LE_LOG(LogRHI, Error, "TextureView creation failed: owner texture is null.");
        return;
    }

    if (InViewHandle != VK_NULL_HANDLE)
    {
        this->View = InViewHandle;
        LE_LOG(LogRHI, Info, "TextureView created from external image view handle.");
        return;
    }

    if (this->Owner->Image == VK_NULL_HANDLE)
    {
        LE_LOG(LogRHI, Error, "TextureView creation failed: owner image is null.");
        this->View = VK_NULL_HANDLE;
        return;
    }

    if (Desc.bIsCubeMap && (!this->Owner->GetDesc().bIsCubeMap || Desc.ArrayLayers != 6 || Desc.ArraySlice != 0))
    {
        LE_LOG(LogRHI, Error, "TextureView creation rejected invalid cubemap view desc (ownerCube={}, slice={}, layers={}).",
               this->Owner->GetDesc().bIsCubeMap, Desc.ArraySlice, Desc.ArrayLayers);
        this->View = VK_NULL_HANDLE;
        return;
    }
    VkImageViewCreateInfo Info{};
    {
        Info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        Info.image = this->Owner->Image;
        Info.viewType = ToVkImageViewType(this->Owner->GetDesc(), Desc);
        Info.format = ToVkFormat(Desc.Format == EPixelFormat::Unknown ? this->Owner->GetDesc().Format : Desc.Format);
        if (Info.format == VK_FORMAT_UNDEFINED)
        {
            LE_LOG(LogRHI, Error, "TextureView creation failed: unsupported format.");
            this->View = VK_NULL_HANDLE;
            return;
        }

        Info.subresourceRange.aspectMask = ToVkImageAspect(this->Owner->GetDesc());
        Info.subresourceRange.baseMipLevel = Desc.MipSlice;
        Info.subresourceRange.levelCount = Desc.MipLevels ? Desc.MipLevels : 1;
        Info.subresourceRange.baseArrayLayer = Desc.ArraySlice;
        Info.subresourceRange.layerCount = Desc.ArrayLayers ? Desc.ArrayLayers : 1;
    }
    const VkResult Result = vkCreateImageView(Device->VkContext.LogicalDevice, &Info, nullptr, &this->View);
    if (Result != VK_SUCCESS)
    {
        LE_LOG(LogRHI, Error, "vkCreateImageView(texture) failed. VkResult={}", static_cast<int32>(Result));
        this->View = VK_NULL_HANDLE;
    }
}

FVulkanRHITextureView::~FVulkanRHITextureView()
{
    if (this->View != VK_NULL_HANDLE)
    {
        vkDestroyImageView(Device->VkContext.LogicalDevice, this->View, nullptr);
        this->View = VK_NULL_HANDLE;
    }
}

} // namespace LE
