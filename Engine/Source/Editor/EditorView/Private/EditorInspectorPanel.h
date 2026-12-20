#pragma once

#include "EditorCore/EditorInspector.h"

namespace LE
{

class FEditorInspectorPanel
{
public:
    // Returns a user-facing error only when a read or edit fails.
    const char* Draw(FEditorSession& Session, FSceneEntityId Id, FRenderFrameScheduler& Scheduler);
    void ClearFilter() noexcept { Filter[0] = 0; }

private:
    FEditorInspection View;
    char Filter[128]{};
};

} // namespace LE
