#include "ImGuiCanvasTranslator.h"

#include "Logger/Log.h"
#include "Math/MathUtility.h"
#include "RHIMinimal.h"

#include <cstdint>
#include <cstring>
#include <imgui.h>

namespace LE
{

LE_DECLARE_LOG_CATEGORY_EXTERN(LogEditorView);

namespace
{

template <typename ResourceType> void DestroyRHIResource(void*, ResourceType* Resource) noexcept
{
    RHI::DestroyResource(Resource);
}

template <typename ResourceType> UniquePtr<ResourceType> OwnRHI(ResourceType* Resource) noexcept
{
    return UniquePtr<ResourceType>::Adopt(Resource, nullptr, &DestroyRHIResource<ResourceType>);
}

} // namespace

bool FImGuiCanvasTranslator::UploadFontAtlas(FRHIDevice& Device) noexcept
{
    Shutdown();

    ImGuiIO& IO = ImGui::GetIO();
    unsigned char* Pixels = nullptr;
    int Width = 0;
    int Height = 0;
    IO.Fonts->GetTexDataAsRGBA32(&Pixels, &Width, &Height);
    if (Pixels == nullptr || Width <= 0 || Height <= 0)
    {
        LE_LOG(LogEditorView, Error, "ImGui font atlas generation returned empty pixel data.");
        return false;
    }

    const uint64 ByteSize = static_cast<uint64>(Width) * static_cast<uint64>(Height) * 4ull;
    FRHIBufferDesc StagingDesc;
    StagingDesc.Name = "ImGuiFontStagingBuffer";
    StagingDesc.Size = ByteSize;
    StagingDesc.Usage = static_cast<uint32>(EResourceUsage::Upload);
    StagingDesc.UsageFlag = static_cast<uint32>(EBufferUsageFlags::TransferSrc);
    auto Staging = OwnRHI(Device.CreateBuffer(StagingDesc));
    if (!Staging)
    {
        LE_LOG(LogEditorView, Error, "Failed to create staging buffer for ImGui font atlas.");
        return false;
    }
    void* const Mapped = Staging->Map(0, ByteSize);
    if (Mapped == nullptr)
    {
        LE_LOG(LogEditorView, Error, "Failed to map staging buffer for ImGui font atlas.");
        return false;
    }
    std::memcpy(Mapped, Pixels, static_cast<std::size_t>(ByteSize));
    Staging->Unmap();

    FRHITextureDesc TexDesc;
    TexDesc.Name = "ImGuiFontAtlas";
    TexDesc.Width = static_cast<uint32>(Width);
    TexDesc.Height = static_cast<uint32>(Height);
    TexDesc.Depth = 1;
    TexDesc.MipLevels = 1;
    TexDesc.ArrayLayers = 1;
    TexDesc.Format = EPixelFormat::R8G8B8A8_UNORM;
    TexDesc.bIsShaderResource = true;
    TexDesc.bIsTransferDestination = true;
    auto Texture = OwnRHI(Device.CreateTexture(TexDesc));
    if (!Texture)
    {
        LE_LOG(LogEditorView, Error, "Failed to create RHI texture for ImGui font atlas.");
        return false;
    }

    FRHIQueue* const Queue = Device.GetGraphicsQueue();
    auto Allocator = OwnRHI(Device.CreateCommandAllocator(EQueueType::Graphics));
    auto CommandList = Allocator ? OwnRHI(Device.CreateCommandList(Allocator.Get())) : UniquePtr<FRHICommandList>{};
    auto Fence = OwnRHI(Device.CreateFence(false));
    if (Queue == nullptr || !Allocator || !CommandList || !Fence)
    {
        LE_LOG(LogEditorView, Error, "Failed to create RHI upload objects for ImGui font atlas.");
        return false;
    }

    if (!CommandList->BeginChecked() ||
        !CommandList->TextureUploadBarrier(Texture.Get(), ERHIResourceState::Undefined, ERHIResourceState::CopyDestination) ||
        !CommandList->CopyBufferToTexture2D(Staging.Get(), Texture.Get(), 0, 0) ||
        !CommandList->TextureUploadBarrier(Texture.Get(), ERHIResourceState::CopyDestination, ERHIResourceState::ShaderResource) ||
        !CommandList->EndChecked())
    {
        LE_LOG(LogEditorView, Error, "Failed to record ImGui font atlas upload commands.");
        return false;
    }

    FRHISubmitInfo SubmitInfo;
    SubmitInfo.CmdList = CommandList.Get();
    SubmitInfo.FenceToSignal = Fence.Get();
    if (Queue->Submit(SubmitInfo) != ERHIQueueSubmitResult::Success)
    {
        LE_LOG(LogEditorView, Error, "Failed to submit ImGui font atlas upload.");
        return false;
    }
    if (Fence->WaitChecked() != ERHIFenceWaitResult::Success)
    {
        LE_LOG(LogEditorView, Error, "Failed to wait for ImGui font atlas upload fence.");
        return false;
    }

    FRHITextureViewDesc ViewDesc;
    ViewDesc.Texture = Texture.Get();
    ViewDesc.Format = EPixelFormat::R8G8B8A8_UNORM;
    ViewDesc.MipSlice = 0;
    ViewDesc.MipLevels = 1;
    ViewDesc.ArraySlice = 0;
    ViewDesc.ArrayLayers = 1;
    auto TextureView = OwnRHI(Device.CreateTextureView(ViewDesc));
    if (!TextureView)
    {
        LE_LOG(LogEditorView, Error, "Failed to create texture view for ImGui font atlas.");
        return false;
    }

    FontTexture = std::move(Texture);
    FontTextureView = std::move(TextureView);
    IO.Fonts->SetTexID(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(FontTextureView.Get())));
    IO.Fonts->ClearTexData();
    LE_LOG(LogEditorView, Info, "Uploaded ImGui font atlas ({}x{}).", Width, Height);
    return true;
}

void FImGuiCanvasTranslator::Translate(const ImDrawData* const DrawData, FCanvasDrawList& OutDrawList) const noexcept
{
    OutDrawList.Clear();
    OutDrawList.bDecodeVertexSRGB = true;
    OutDrawList.ClearColor[0] = 0.03f;
    OutDrawList.ClearColor[1] = 0.03f;
    OutDrawList.ClearColor[2] = 0.04f;
    OutDrawList.ClearColor[3] = 1.0f;

    if (DrawData == nullptr || !DrawData->Valid)
    {
        return;
    }

    const float DisplayWidth = DrawData->DisplaySize.x * DrawData->FramebufferScale.x;
    const float DisplayHeight = DrawData->DisplaySize.y * DrawData->FramebufferScale.y;
    OutDrawList.DisplaySize = Math::Vector2f(DisplayWidth, DisplayHeight);
    if (DisplayWidth <= 0.0f || DisplayHeight <= 0.0f || DrawData->CmdListsCount <= 0)
    {
        return;
    }

    static_cast<void>(OutDrawList.Vertices.TryReserve(static_cast<std::size_t>(DrawData->TotalVtxCount)));
    static_cast<void>(OutDrawList.Indices.TryReserve(static_cast<std::size_t>(DrawData->TotalIdxCount)));

    const ImVec2 ClipOff = DrawData->DisplayPos;
    const ImVec2 ClipScale = DrawData->FramebufferScale;

    for (int ListIndex = 0; ListIndex < DrawData->CmdListsCount; ++ListIndex)
    {
        const ImDrawList* const CmdList = DrawData->CmdLists[ListIndex];
        if (CmdList == nullptr)
        {
            continue;
        }
        const int32 BaseVertexOffset = static_cast<int32>(OutDrawList.Vertices.Size());
        const uint32 BaseIndexOffset = static_cast<uint32>(OutDrawList.Indices.Size());

        for (int VtxIndex = 0; VtxIndex < CmdList->VtxBuffer.Size; ++VtxIndex)
        {
            const ImDrawVert& Src = CmdList->VtxBuffer[VtxIndex];
            FCanvasVertex Dst;
            Dst.Position = Math::Vector2f((Src.pos.x - ClipOff.x) * ClipScale.x, (Src.pos.y - ClipOff.y) * ClipScale.y);
            Dst.UV = Math::Vector2f(Src.uv.x, Src.uv.y);
            Dst.ColorRGBA8 = Src.col;
            if (!OutDrawList.Vertices.TryPushBack(Dst))
            {
                OutDrawList.Clear();
                return;
            }
        }

        for (int IdxIndex = 0; IdxIndex < CmdList->IdxBuffer.Size; ++IdxIndex)
        {
            if (!OutDrawList.Indices.TryPushBack(static_cast<uint16>(CmdList->IdxBuffer[IdxIndex])))
            {
                OutDrawList.Clear();
                return;
            }
        }

        for (int CmdIndex = 0; CmdIndex < CmdList->CmdBuffer.Size; ++CmdIndex)
        {
            const ImDrawCmd& Cmd = CmdList->CmdBuffer[CmdIndex];
            if (Cmd.UserCallback != nullptr || Cmd.ElemCount == 0)
            {
                continue;
            }
            const float ClipMinX = Math::Max(0.0f, (Cmd.ClipRect.x - ClipOff.x) * ClipScale.x);
            const float ClipMinY = Math::Max(0.0f, (Cmd.ClipRect.y - ClipOff.y) * ClipScale.y);
            const float ClipMaxX = Math::Min(DisplayWidth, (Cmd.ClipRect.z - ClipOff.x) * ClipScale.x);
            const float ClipMaxY = Math::Min(DisplayHeight, (Cmd.ClipRect.w - ClipOff.y) * ClipScale.y);
            if (ClipMaxX <= ClipMinX || ClipMaxY <= ClipMinY)
            {
                continue;
            }

            FRHITextureView* const View = reinterpret_cast<FRHITextureView*>(static_cast<std::uintptr_t>(Cmd.GetTexID()));
            if (View == nullptr)
            {
                continue;
            }

            FCanvasDrawCommand DrawCmd;
            DrawCmd.IndexCount = static_cast<uint32>(Cmd.ElemCount);
            DrawCmd.IndexOffset = BaseIndexOffset + static_cast<uint32>(Cmd.IdxOffset);
            DrawCmd.VertexOffset = BaseVertexOffset + static_cast<int32>(Cmd.VtxOffset);
            DrawCmd.ClipRect.X = static_cast<int32>(ClipMinX);
            DrawCmd.ClipRect.Y = static_cast<int32>(ClipMinY);
            DrawCmd.ClipRect.Width = static_cast<uint32>(ClipMaxX - ClipMinX);
            DrawCmd.ClipRect.Height = static_cast<uint32>(ClipMaxY - ClipMinY);
            DrawCmd.TextureView = View;
            if (!OutDrawList.Commands.TryPushBack(DrawCmd))
            {
                OutDrawList.Clear();
                return;
            }
        }
    }
}

void FImGuiCanvasTranslator::Shutdown() noexcept
{
    FontTextureView.Reset();
    FontTexture.Reset();
}

} // namespace LE
