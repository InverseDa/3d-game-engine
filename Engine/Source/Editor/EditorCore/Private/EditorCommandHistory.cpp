#include "EditorCore/EditorCommandHistory.h"

#include "Math/MathUtility.h"

namespace LE
{

FEditorCommandHistory::FEditorCommandHistory(const std::size_t InMaxEntries) noexcept
    : MaxEntries(Math::Max<std::size_t>(InMaxEntries, 1))
{
}

void FEditorCommandHistory::Push(FEditorUndoCommand Command) noexcept
{
    if (Cursor < Entries.Size())
    {
        Entries.Erase(Cursor, Entries.Size() - Cursor);
    }
    if (Entries.Size() >= MaxEntries)
    {
        const std::size_t Overflow = Entries.Size() - MaxEntries + 1;
        Entries.Erase(0, Overflow);
        Cursor = Entries.Size();
    }
    if (Entries.TryPushBack(std::move(Command)))
    {
        Cursor = Entries.Size();
    }
}

void FEditorCommandHistory::Clear() noexcept
{
    Entries.Clear();
    Cursor = 0;
}

StringView FEditorCommandHistory::GetUndoDescription() const noexcept
{
    return CanUndo() ? Entries[Cursor - 1].Description.View() : StringView();
}

StringView FEditorCommandHistory::GetRedoDescription() const noexcept
{
    return CanRedo() ? Entries[Cursor].Description.View() : StringView();
}

const FEditorUndoCommand* FEditorCommandHistory::StepUndo() noexcept
{
    if (!CanUndo())
    {
        return nullptr;
    }
    --Cursor;
    return &Entries[Cursor];
}

const FEditorUndoCommand* FEditorCommandHistory::StepRedo() noexcept
{
    if (!CanRedo())
    {
        return nullptr;
    }
    const FEditorUndoCommand* const Cmd = &Entries[Cursor];
    ++Cursor;
    return Cmd;
}

} // namespace LE
