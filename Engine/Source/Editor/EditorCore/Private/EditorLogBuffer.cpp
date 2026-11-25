#include "EditorCore/EditorLogBuffer.h"

#include "Math/MathUtility.h"

#include <mutex>

namespace LE
{

struct FEditorLogBuffer::FState
{
    explicit FState(const std::size_t InCapacity) noexcept : Capacity(Math::Max<std::size_t>(InCapacity, 1)) {}

    std::mutex Mutex;
    Array<FEditorLogRecord> Ring;
    std::size_t Capacity = 2048;
    std::size_t Head = 0;
    std::size_t Count = 0;
    uint64 NextSequence = 1;
    uint64 Revision = 0;
    FLogListenerHandle ListenerHandle = InvalidLogListenerHandle;
};

FEditorLogBuffer::FEditorLogBuffer(const std::size_t MaxEntries) noexcept
    : State(TryMakeUnique<FState>(MaxEntries))
{
}

FEditorLogBuffer::~FEditorLogBuffer() noexcept
{
    Detach();
}

bool FEditorLogBuffer::Attach() noexcept
{
    if (!State)
    {
        return false;
    }
    std::lock_guard<std::mutex> Lock(State->Mutex);
    if (State->ListenerHandle != InvalidLogListenerHandle)
    {
        return true;
    }
    State->ListenerHandle = Log::AddListener(&FEditorLogBuffer::OnLogEntry, this);
    return State->ListenerHandle != InvalidLogListenerHandle;
}

void FEditorLogBuffer::Detach() noexcept
{
    if (!State)
    {
        return;
    }
    FLogListenerHandle Handle = InvalidLogListenerHandle;
    {
        std::lock_guard<std::mutex> Lock(State->Mutex);
        Handle = State->ListenerHandle;
        State->ListenerHandle = InvalidLogListenerHandle;
    }
    if (Handle != InvalidLogListenerHandle)
    {
        Log::RemoveListener(Handle);
    }
}

void FEditorLogBuffer::OnLogEntry(void* const UserData, const FLogEntry& Entry)
{
    auto* const Self = static_cast<FEditorLogBuffer*>(UserData);
    if (Self != nullptr)
    {
        Self->Push(Entry.Level, Entry.Category, Entry.Message);
    }
}

void FEditorLogBuffer::Push(const LogLevel Level, const StringView Category, const StringView Message) noexcept
{
    if (!State)
    {
        return;
    }
    std::lock_guard<std::mutex> Lock(State->Mutex);
    if (State->Ring.Size() < State->Capacity)
    {
        if (!State->Ring.TryResize(State->Capacity))
        {
            return;
        }
    }
    const std::size_t WriteIndex = (State->Head + State->Count) % State->Capacity;
    FEditorLogRecord& Slot = State->Ring[WriteIndex];
    Slot.Sequence = State->NextSequence++;
    Slot.Level = Level;
    static_cast<void>(Slot.Category.TryAssign(Category));
    static_cast<void>(Slot.Message.TryAssign(Message));
    if (State->Count < State->Capacity)
    {
        ++State->Count;
    }
    else
    {
        State->Head = (State->Head + 1) % State->Capacity;
    }
    ++State->Revision;
}

void FEditorLogBuffer::CopyRecords(Array<FEditorLogRecord>& OutRecords) const noexcept
{
    OutRecords.Clear();
    if (!State)
    {
        return;
    }
    std::lock_guard<std::mutex> Lock(State->Mutex);
    if (State->Count == 0 || !OutRecords.TryReserve(State->Count))
    {
        return;
    }
    for (std::size_t Index = 0; Index < State->Count; ++Index)
    {
        const FEditorLogRecord& Src = State->Ring[(State->Head + Index) % State->Capacity];
        FEditorLogRecord Copy;
        Copy.Sequence = Src.Sequence;
        Copy.Level = Src.Level;
        static_cast<void>(Copy.Category.TryAssign(Src.Category.View()));
        static_cast<void>(Copy.Message.TryAssign(Src.Message.View()));
        if (!OutRecords.TryPushBack(std::move(Copy)))
        {
            break;
        }
    }
}

void FEditorLogBuffer::Clear() noexcept
{
    if (!State)
    {
        return;
    }
    std::lock_guard<std::mutex> Lock(State->Mutex);
    State->Head = 0;
    State->Count = 0;
    ++State->Revision;
}

std::size_t FEditorLogBuffer::GetCount() const noexcept
{
    if (!State)
    {
        return 0;
    }
    std::lock_guard<std::mutex> Lock(State->Mutex);
    return State->Count;
}

uint64 FEditorLogBuffer::GetRevision() const noexcept
{
    if (!State)
    {
        return 0;
    }
    std::lock_guard<std::mutex> Lock(State->Mutex);
    return State->Revision;
}

} // namespace LE
