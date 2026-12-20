#pragma once

#include "EditorCore/EditorSession.h"

namespace LE
{

struct FComponentFeedback
{
    const char* Message = nullptr;
    bool bError = false;
};

// Asset choices stay local until Apply. Never retain World component pointers across frames.
class FEditorComponentPanel
{
public:
    FComponentFeedback Draw(FEditorSession& Session, FRenderFrameScheduler& Scheduler, FSceneEntityId Id, FEntity Entity);
    void Reset() noexcept;

private:
    void BeginBinding(FEditorSession& Session, FSceneEntityId Id);
    void DrawAssetChoice(const char* Label, FAssetTypeId Type, FAssetId& Choice) const;

    FSceneEntityId Target;
    FAssetId Mesh;
    FAssetId Material;
    Array<FEditorCatalogItem> Items;
};

} // namespace LE
