#pragma once

#include "Types/EngineTypes.h"

namespace LE
{

enum class EEditorDocumentAction : uint8
{
    None,
    NewScene,
    OpenScene,
    OpenSample,
    Reload,
    Refresh,
    Exit,
    Save,
    SaveAs,
};

enum class EEditorSaveChoice : uint8
{
    Save,
    Discard,
    Cancel,
};

// Keep the original intent until a replacement is authorized. Discard never
// marks the scene clean: a failed replacement must leave the original dirty.
class EDITORCORE_API FEditorDocumentActions
{
public:
    bool Request(EEditorDocumentAction Action, bool bDirty) noexcept;
    void Decide(EEditorSaveChoice Choice) noexcept;
    void CompleteSave(bool bSaved) noexcept;
    EEditorDocumentAction TakeReadyAction() noexcept;

    EEditorDocumentAction GetPending() const noexcept { return Pending; }
    bool IsBusy() const noexcept { return Pending != EEditorDocumentAction::None; }
    bool NeedsConfirmation() const noexcept { return Step == EStep::Confirm; }
    bool NeedsSave() const noexcept { return Step == EStep::Save; }

private:
    enum class EStep : uint8 { Idle, Confirm, Save, Ready };
    EEditorDocumentAction Pending = EEditorDocumentAction::None;
    EStep Step = EStep::Idle;
};

} // namespace LE
