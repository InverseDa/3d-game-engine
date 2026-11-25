#include "CoreMinimal.h"
#include "Vulkan/VulkanRHI.h"

namespace LE
{

static VkFormat ToVkFormat(EPixelFormat Format)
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

static VkCompareOp ToVkCompareOp(ECompareFunction Func)
{
    switch (Func)
    {
    case ECompareFunction::Never:
        return VK_COMPARE_OP_NEVER;
    case ECompareFunction::Less:
        return VK_COMPARE_OP_LESS;
    case ECompareFunction::Equal:
        return VK_COMPARE_OP_EQUAL;
    case ECompareFunction::LessEqual:
        return VK_COMPARE_OP_LESS_OR_EQUAL;
    case ECompareFunction::Greater:
        return VK_COMPARE_OP_GREATER;
    case ECompareFunction::NotEqual:
        return VK_COMPARE_OP_NOT_EQUAL;
    case ECompareFunction::GreaterEqual:
        return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case ECompareFunction::Always:
        return VK_COMPARE_OP_ALWAYS;
    default:
        return VK_COMPARE_OP_LESS_OR_EQUAL;
    }
}

static VkShaderStageFlags ToVkShaderStageFlags(const EShaderStage Stage)
{
    VkShaderStageFlags Result = 0;
    if (EnumHasAnyFlags(Stage, EShaderStage::Vertex))
    {
        Result |= VK_SHADER_STAGE_VERTEX_BIT;
    }
    if (EnumHasAnyFlags(Stage, EShaderStage::Pixel))
    {
        Result |= VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    if (EnumHasAnyFlags(Stage, EShaderStage::Compute))
    {
        Result |= VK_SHADER_STAGE_COMPUTE_BIT;
    }
    if (EnumHasAnyFlags(Stage, EShaderStage::Geometry))
    {
        Result |= VK_SHADER_STAGE_GEOMETRY_BIT;
    }
    if (EnumHasAnyFlags(Stage, EShaderStage::Hull))
    {
        Result |= VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT;
    }
    if (EnumHasAnyFlags(Stage, EShaderStage::Domain))
    {
        Result |= VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
    }
    return Result;
}

static VkCullModeFlags ToVkCullMode(ECullMode Mode)
{
    switch (Mode)
    {
    case ECullMode::None:
        return VK_CULL_MODE_NONE;
    case ECullMode::Front:
        return VK_CULL_MODE_FRONT_BIT;
    case ECullMode::Back:
        return VK_CULL_MODE_BACK_BIT;
    default:
        return VK_CULL_MODE_BACK_BIT;
    }
}

static VkPolygonMode ToVkPolygonMode(EFillMode Mode)
{
    return Mode == EFillMode::Wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
}

static VkPrimitiveTopology ToVkPrimitiveTopology(EPrimitiveTopology Topology)
{
    switch (Topology)
    {
    case EPrimitiveTopology::LineList:
        return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case EPrimitiveTopology::TriangleList:
    default:
        return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    }
}

static VkBlendFactor ToVkBlendFactor(EBlendFactor Factor)
{
    switch (Factor)
    {
    case EBlendFactor::Zero:
        return VK_BLEND_FACTOR_ZERO;
    case EBlendFactor::One:
        return VK_BLEND_FACTOR_ONE;
    case EBlendFactor::SrcColor:
        return VK_BLEND_FACTOR_SRC_COLOR;
    case EBlendFactor::OneMinusSrcColor:
        return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case EBlendFactor::DstColor:
        return VK_BLEND_FACTOR_DST_COLOR;
    case EBlendFactor::OneMinusDstColor:
        return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case EBlendFactor::SrcAlpha:
        return VK_BLEND_FACTOR_SRC_ALPHA;
    case EBlendFactor::OneMinusSrcAlpha:
        return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case EBlendFactor::DstAlpha:
        return VK_BLEND_FACTOR_DST_ALPHA;
    case EBlendFactor::OneMinusDstAlpha:
        return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    default:
        return VK_BLEND_FACTOR_ONE;
    }
}

static VkBlendOp ToVkBlendOp(EBlendOp Op)
{
    switch (Op)
    {
    case EBlendOp::Add:
        return VK_BLEND_OP_ADD;
    case EBlendOp::Subtract:
        return VK_BLEND_OP_SUBTRACT;
    case EBlendOp::ReverseSubtract:
        return VK_BLEND_OP_REVERSE_SUBTRACT;
    case EBlendOp::Min:
        return VK_BLEND_OP_MIN;
    case EBlendOp::Max:
        return VK_BLEND_OP_MAX;
    default:
        return VK_BLEND_OP_ADD;
    }
}

static VkColorComponentFlags ToVkColorWriteMask(const uint8 Mask)
{
    VkColorComponentFlags Flags = 0;
    if ((Mask & 0x01u) != 0)
    {
        Flags |= VK_COLOR_COMPONENT_R_BIT;
    }
    if ((Mask & 0x02u) != 0)
    {
        Flags |= VK_COLOR_COMPONENT_G_BIT;
    }
    if ((Mask & 0x04u) != 0)
    {
        Flags |= VK_COLOR_COMPONENT_B_BIT;
    }
    if ((Mask & 0x08u) != 0)
    {
        Flags |= VK_COLOR_COMPONENT_A_BIT;
    }
    return Flags;
}

FVulkanRHIPipeline_Graphics::FVulkanRHIPipeline_Graphics(FVulkanRHIDevice* InDevice, const FRHIPipelineDesc_Graphics& InDesc) : TVulkanResourceBase<FRHIPipelineDesc_Graphics>(InDevice, InDesc)
{
    if (this->Device == nullptr || this->Device->VkContext.LogicalDevice == VK_NULL_HANDLE)
    {
        LE_LOG(LogRHI, Error, "Pipeline creation failed: invalid device.");
        this->Pipeline = VK_NULL_HANDLE;
        this->PipelineLayout = VK_NULL_HANDLE;
        return;
    }

    const bool bHasPushConstants = !Desc.PushConstants.IsDisabled();
    if (bHasPushConstants && !Desc.PushConstants.IsValid())
    {
        LE_LOG(LogRHI, Error, "Pipeline creation failed: push constants require non-empty stages and an aligned size in [4, 128]. Stages={}, Size={}.", static_cast<uint32>(Desc.PushConstants.StageFlags), Desc.PushConstants.Size);
        this->Pipeline = VK_NULL_HANDLE;
        this->PipelineLayout = VK_NULL_HANDLE;
        return;
    }
    VkPushConstantRange PushConstantRange{};
    if (bHasPushConstants)
    {
        PushConstantRange.stageFlags = ToVkShaderStageFlags(Desc.PushConstants.StageFlags);
        PushConstantRange.offset = 0;
        PushConstantRange.size = Desc.PushConstants.Size;
        if (PushConstantRange.stageFlags == 0)
        {
            LE_LOG(LogRHI, Error, "Pipeline creation failed: push constant stages are unsupported.");
            this->Pipeline = VK_NULL_HANDLE;
            this->PipelineLayout = VK_NULL_HANDLE;
            return;
        }
    }

    LE::Array<VkDescriptorSetLayout> SetLayouts;
    SetLayouts.Reserve(Desc.BindGroupLayouts.Size());
    for (FRHIBindGroupLayout* SetLayout : Desc.BindGroupLayouts)
    {
        if (SetLayout == nullptr)
        {
            LE_LOG(LogRHI, Error, "Pipeline creation failed: bind group layout is null.");
            this->Pipeline = VK_NULL_HANDLE;
            this->PipelineLayout = VK_NULL_HANDLE;
            return;
        }
        FVulkanRHIBindGroupLayout* VkLayout = static_cast<FVulkanRHIBindGroupLayout*>(SetLayout);
        SetLayouts.PushBack(VkLayout->Handle);
    }

    VkPipelineLayoutCreateInfo LayoutInfo{};
    {
        LayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        LayoutInfo.setLayoutCount = static_cast<uint32>(SetLayouts.Size());
        LayoutInfo.pSetLayouts = SetLayouts.Data();
        LayoutInfo.pushConstantRangeCount = bHasPushConstants ? 1u : 0u;
        LayoutInfo.pPushConstantRanges = bHasPushConstants ? &PushConstantRange : nullptr;
    }
    VkResult Result = vkCreatePipelineLayout(this->Device->VkContext.LogicalDevice, &LayoutInfo, nullptr, &this->PipelineLayout);
    if (Result != VK_SUCCESS)
    {
        LE_LOG(LogRHI, Error, "vkCreatePipelineLayout failed. VkResult={}", static_cast<int32>(Result));
        this->PipelineLayout = VK_NULL_HANDLE;
        return;
    }

    if (!this->Device->VkContext.bDynamicRenderingEnabled)
    {
        LE_LOG(LogRHI, Error, "Pipeline creation failed: dynamic rendering is unavailable.");
        return;
    }

    // Shader stages
    LE::Array<VkPipelineShaderStageCreateInfo> ShaderStages;
    ShaderStages.Reserve(2); // TODO: kodak vs and ps

    if (this->Desc.VertexShader)
    {
        FVulkanRHIShader* VS = static_cast<FVulkanRHIShader*>(this->Desc.VertexShader);
        if (VS->Module == VK_NULL_HANDLE)
        {
            LE_LOG(LogRHI, Error, "Pipeline creation failed: vertex shader module is null.");
            return;
        }
        VkPipelineShaderStageCreateInfo ShaderStage{};
        {
            ShaderStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            ShaderStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
            ShaderStage.module = VS->Module;
            ShaderStage.pName = VS->GetEntryPoint().GetData();
            ShaderStages.EmplaceBack(ShaderStage);
        }
    }
    if (this->Desc.PixelShader)
    {
        FVulkanRHIShader* PS = static_cast<FVulkanRHIShader*>(this->Desc.PixelShader);
        if (PS->Module == VK_NULL_HANDLE)
        {
            LE_LOG(LogRHI, Error, "Pipeline creation failed: pixel shader module is null.");
            return;
        }
        VkPipelineShaderStageCreateInfo ShaderStage{};
        {
            ShaderStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            ShaderStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            ShaderStage.module = PS->Module;
            ShaderStage.pName = PS->GetEntryPoint().GetData();
            ShaderStages.EmplaceBack(ShaderStage);
        }
    }

    // 将 RHI 顶点输入转换为 Vulkan
    LE::Array<VkVertexInputBindingDescription> VkBindings;
    for (const auto& Binding : Desc.VertexBindings)
    {
        VkVertexInputBindingDescription VkBinding{};
        VkBinding.binding = Binding.Binding;
        VkBinding.stride = Binding.Stride;
        VkBinding.inputRate = Binding.bPerInstance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
        VkBindings.PushBack(VkBinding);
    }

    LE::Array<VkVertexInputAttributeDescription> VkAttributes;
    for (const auto& Attr : Desc.VertexAttributes)
    {
        VkVertexInputAttributeDescription VkAttr{};
        VkAttr.location = Attr.Location;
        VkAttr.binding = Attr.Binding;
        VkAttr.format = ToVkFormat(Attr.Format);
        if (VkAttr.format == VK_FORMAT_UNDEFINED)
        {
            LE_LOG(LogRHI, Error, "Pipeline creation failed: invalid vertex attribute format at location {}.", Attr.Location);
            return;
        }
        VkAttr.offset = Attr.Offset;
        VkAttributes.PushBack(VkAttr);
    }

    VkPipelineVertexInputStateCreateInfo VertexInput{};
    {
        VertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        VertexInput.vertexBindingDescriptionCount = static_cast<uint32>(VkBindings.Size());
        VertexInput.pVertexBindingDescriptions = VkBindings.Data();
        VertexInput.vertexAttributeDescriptionCount = static_cast<uint32>(VkAttributes.Size());
        VertexInput.pVertexAttributeDescriptions = VkAttributes.Data();
    }

    VkPipelineInputAssemblyStateCreateInfo InputAssembly{};
    {
        InputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        InputAssembly.topology = ToVkPrimitiveTopology(this->Desc.Topology);
    }

    VkPipelineViewportStateCreateInfo ViewportState{};
    {
        ViewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        ViewportState.viewportCount = 1;
        ViewportState.scissorCount = 1;
    }

    VkPipelineRasterizationStateCreateInfo Rasterizer{};
    {
        Rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        Rasterizer.polygonMode = ToVkPolygonMode(this->Desc.RasterizerState.FillMode);
        Rasterizer.cullMode = ToVkCullMode(this->Desc.RasterizerState.CullMode);
        Rasterizer.frontFace = this->Desc.RasterizerState.bFrontCounterClockwise ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
        Rasterizer.lineWidth = 1.f; // TODO: kodak
    }

    VkPipelineMultisampleStateCreateInfo Multisampling{};
    {
        Multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        Multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT; // TODO: kodak
    }

    VkPipelineDepthStencilStateCreateInfo DepthStencil{};
    {
        DepthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        if (this->Desc.DepthStencilFormat != EPixelFormat::Unknown)
        {
            DepthStencil.depthTestEnable = this->Desc.DepthStencilState.bDepthTestEnable ? VK_TRUE : VK_FALSE;
            DepthStencil.depthWriteEnable = this->Desc.DepthStencilState.bDepthWriteEnable ? VK_TRUE : VK_FALSE;
            DepthStencil.depthCompareOp = ToVkCompareOp(this->Desc.DepthStencilState.DepthFunc);
        }
        else
        {
            DepthStencil.depthTestEnable = VK_FALSE;
            DepthStencil.depthWriteEnable = VK_FALSE;
        }
    }

    LE::Array<VkPipelineColorBlendAttachmentState> ColorBlendAttachments;
    ColorBlendAttachments.Resize(this->Desc.RenderTargetCount);
    for (uint32 i = 0; i < this->Desc.RenderTargetCount; ++i)
    {
        VkPipelineColorBlendAttachmentState BlendAttachment{};
        {
            BlendAttachment.colorWriteMask = ToVkColorWriteMask(this->Desc.BlendState.ColorWriteMask);
            BlendAttachment.blendEnable = this->Desc.BlendState.bEnable ? VK_TRUE : VK_FALSE;
            BlendAttachment.srcColorBlendFactor = ToVkBlendFactor(this->Desc.BlendState.SrcColorFactor);
            BlendAttachment.dstColorBlendFactor = ToVkBlendFactor(this->Desc.BlendState.DstColorFactor);
            BlendAttachment.colorBlendOp = ToVkBlendOp(this->Desc.BlendState.ColorBlendOp);
            BlendAttachment.srcAlphaBlendFactor = ToVkBlendFactor(this->Desc.BlendState.SrcAlphaFactor);
            BlendAttachment.dstAlphaBlendFactor = ToVkBlendFactor(this->Desc.BlendState.DstAlphaFactor);
            BlendAttachment.alphaBlendOp = ToVkBlendOp(this->Desc.BlendState.AlphaBlendOp);
        }
        ColorBlendAttachments[i] = BlendAttachment;
    }

    VkPipelineColorBlendStateCreateInfo ColorBlendInfo{};
    {
        ColorBlendInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        ColorBlendInfo.attachmentCount = this->Desc.RenderTargetCount;
        ColorBlendInfo.pAttachments = ColorBlendAttachments.Data();
    }

    VkDynamicState Dynamics[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo DynamicState{};
    {
        DynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        DynamicState.dynamicStateCount = 2;
        DynamicState.pDynamicStates = Dynamics;
    }

    LE::Array<VkFormat> ColorAttachmentFormats;
    ColorAttachmentFormats.Reserve(this->Desc.RenderTargetCount);
    for (uint32 i = 0; i < this->Desc.RenderTargetCount; ++i)
    {
        const VkFormat Format = ToVkFormat(this->Desc.RenderTargetFormats[i]);
        if (Format == VK_FORMAT_UNDEFINED)
        {
            LE_LOG(LogRHI, Error, "Pipeline creation failed: invalid render target format at index {}.", i);
            return;
        }
        ColorAttachmentFormats.PushBack(Format);
    }

    const VkFormat DepthStencilFormat = ToVkFormat(this->Desc.DepthStencilFormat);
    if (this->Desc.DepthStencilFormat != EPixelFormat::Unknown && this->Desc.DepthStencilFormat != EPixelFormat::D32_FLOAT && this->Desc.DepthStencilFormat != EPixelFormat::D24_UNORM_S8_UINT)
    {
        LE_LOG(LogRHI, Error, "Pipeline creation failed: invalid depth/stencil format={}.", static_cast<uint32>(this->Desc.DepthStencilFormat));
        return;
    }

    VkPipelineRenderingCreateInfo RenderingInfo{};
    {
        RenderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        RenderingInfo.colorAttachmentCount = static_cast<uint32>(ColorAttachmentFormats.Size());
        RenderingInfo.pColorAttachmentFormats = ColorAttachmentFormats.Data();
        RenderingInfo.depthAttachmentFormat = DepthStencilFormat;
        RenderingInfo.stencilAttachmentFormat = this->Desc.DepthStencilFormat == EPixelFormat::D24_UNORM_S8_UINT ? DepthStencilFormat : VK_FORMAT_UNDEFINED;
    }

    VkGraphicsPipelineCreateInfo PipelineInfo{};
    {
        PipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        PipelineInfo.pNext = &RenderingInfo;
        PipelineInfo.stageCount = static_cast<uint32>(ShaderStages.Size());

        PipelineInfo.pStages = ShaderStages.Data();
        PipelineInfo.pVertexInputState = &VertexInput;
        PipelineInfo.pInputAssemblyState = &InputAssembly;
        PipelineInfo.pViewportState = &ViewportState;
        PipelineInfo.pRasterizationState = &Rasterizer;
        PipelineInfo.pMultisampleState = &Multisampling;
        PipelineInfo.pDepthStencilState = &DepthStencil;
        PipelineInfo.pColorBlendState = &ColorBlendInfo;
        PipelineInfo.pDynamicState = &DynamicState;

        PipelineInfo.layout = this->PipelineLayout;
        PipelineInfo.renderPass = VK_NULL_HANDLE;
        PipelineInfo.subpass = 0;
    }
    Result = vkCreateGraphicsPipelines(this->Device->VkContext.LogicalDevice, VK_NULL_HANDLE, 1, &PipelineInfo, nullptr, &this->Pipeline);
    if (Result != VK_SUCCESS)
    {
        LE_LOG(LogRHI, Error, "vkCreateGraphicsPipelines failed. VkResult={}", static_cast<int32>(Result));
        this->Pipeline = VK_NULL_HANDLE;
        return;
    }

    LE_LOG(LogRHI, Info, "Vulkan graphics pipeline created. RenderTargets={}, HasDepth={}", this->Desc.RenderTargetCount, this->Desc.DepthStencilFormat != EPixelFormat::Unknown);
}

FVulkanRHIPipeline_Graphics::~FVulkanRHIPipeline_Graphics()
{
    if (this->Device == nullptr || this->Device->VkContext.LogicalDevice == VK_NULL_HANDLE)
    {
        this->Pipeline = VK_NULL_HANDLE;
        this->PipelineLayout = VK_NULL_HANDLE;
        return;
    }

    if (this->Pipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(Device->VkContext.LogicalDevice, this->Pipeline, nullptr);
        this->Pipeline = VK_NULL_HANDLE;
    }
    if (this->PipelineLayout != VK_NULL_HANDLE)
    {
        vkDestroyPipelineLayout(Device->VkContext.LogicalDevice, this->PipelineLayout, nullptr);
        this->PipelineLayout = VK_NULL_HANDLE;
    }
}

} // namespace LE
