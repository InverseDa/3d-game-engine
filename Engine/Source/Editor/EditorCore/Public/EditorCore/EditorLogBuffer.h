#pragma once

#include "Containers/Array.h"
#include "Containers/String.h"
#include "Logger/Log.h"
#include "Memory/UniquePtr.h"
#include "Types/EngineTypes.h"

namespace LE
{

struct FEditorLogRecord
{
    uint64 Sequence = 0;
    LogLevel Level = LogLevel::Info;
    String Category;
    String Message;
};

// Thread-safe bounded ring buffer subscribed via LE::Log::AddListener.
// Zero third-party UI or spdlog sink surface.
class EDITORCORE_API FEditorLogBuffer final : public FNonCopyable
{
public:
    explicit FEditorLogBuffer(std::size_t MaxEntries = 2048) noexcept;
    ~FEditorLogBuffer() noexcept;

    bool Attach() noexcept;
    void Detach() noexcept;

    void Push(LogLevel Level, StringView Category, StringView Message) noexcept;
    void CopyRecords(Array<FEditorLogRecord>& OutRecords) const noexcept;
    void Clear() noexcept;
    std::size_t GetCount() const noexcept;
    uint64 GetRevision() const noexcept;

private:
    static void OnLogEntry(void* UserData, const FLogEntry& Entry);

    struct FState;
    UniquePtr<FState> State;
};

} // namespace LE
