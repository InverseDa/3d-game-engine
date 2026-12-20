#include "EditorCore/EditorDocumentActions.h"

namespace LE
{

bool FEditorDocumentActions::Request(EEditorDocumentAction Action, bool bDirty) noexcept
{
    if (IsBusy() || Action == EEditorDocumentAction::None)
    {
        return false;
    }
    Pending = Action;
    if (Action == EEditorDocumentAction::Save || Action == EEditorDocumentAction::SaveAs)
    {
        Step = EStep::Save;
    }
    else
    {
        Step = bDirty ? EStep::Confirm : EStep::Ready;
    }
    return true;
}

void FEditorDocumentActions::Decide(EEditorSaveChoice Choice) noexcept
{
    if (!NeedsConfirmation())
    {
        return;
    }
    switch (Choice)
    {
    case EEditorSaveChoice::Save: Step = EStep::Save; break;
    case EEditorSaveChoice::Discard: Step = EStep::Ready; break;
    case EEditorSaveChoice::Cancel: *this = {}; break;
    }
}

void FEditorDocumentActions::CompleteSave(bool bSaved) noexcept
{
    if (!NeedsSave())
    {
        return;
    }
    if (bSaved && Pending != EEditorDocumentAction::Save && Pending != EEditorDocumentAction::SaveAs)
    {
        Step = EStep::Ready;
    }
    else
    {
        *this = {};
    }
}

EEditorDocumentAction FEditorDocumentActions::TakeReadyAction() noexcept
{
    if (Step != EStep::Ready)
    {
        return EEditorDocumentAction::None;
    }
    const auto Action = Pending;
    *this = {};
    return Action;
}

} // namespace LE
