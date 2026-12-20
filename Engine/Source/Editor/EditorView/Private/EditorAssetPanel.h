#pragma once

#include "EditorCore/EditorSession.h"

namespace LE
{
class FEditorAssetPanel
{
public:
    void Draw(FEditorSession& Session, FRenderFrameScheduler& Scheduler);
    bool AcceptOnImage() const;
    void Drop(FEditorSession& Session, FRenderFrameScheduler& Scheduler, const FEditorViewportCameraState& Camera, float X, float Y);
    void EndFrame() noexcept;
    void Reset() noexcept;

    const char* Message = nullptr;
    bool bError = false;

private:
    void Execute(FEditorSession& Session, FRenderFrameScheduler& Scheduler, FAssetId Id, bool bMesh,
                 FSceneEntityId Target, const Math::Vector3f& Position);
    Array<FEditorCatalogItem> Items;
    FAssetId PlacementMaterial;
    FAssetId Pressed;
    bool bPressedMesh = false;
};
} // namespace LE
