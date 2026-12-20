#pragma once

#include "EditorCore/EditorHierarchy.h"
#include "EditorCore/EditorSession.h"

namespace LE
{

class FEditorHierarchyPanel
{
public:
    void Draw(FEditorSession& Session, bool& bShowOutliner, bool bAllowShortcuts);
    void DrawInspector(FEditorSession& Session, FEntity Entity);
    void Duplicate(FEditorSession& Session);
    void Reset() noexcept;
    bool IsRenaming() const noexcept { return RenameTarget.IsValid(); }

    const char* Message = nullptr;
    bool bError = false;

private:
    void DrawTree(FEditorSession& Session);
    void DrawRename(FEditorSession& Session);
    void Reparent(FEditorSession& Session, FSceneEntityId Id, FSceneEntityId Parent);
    void Notify(const char* Text, bool bFailed = false) noexcept;

    FEditorHierarchy Tree;
    FSceneEntityId PressedRow;
    FSceneEntityId RenameTarget;
    FSceneEntityId Reveal;
    char Name[MaxSceneNameBytes + 1]{};
    bool bOpenRename = false;
    bool bKeepWorld = true;
};

} // namespace LE
