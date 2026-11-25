#include "Logger/Log.h"

#include <spdlog/pattern_formatter.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_sinks.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#if PLATFORM_WINDOWS
#include <spdlog/details/windows_include.h>
#endif

namespace LE
{

namespace
{

struct FRegisteredLogListener
{
    FLogListenerHandle Handle = InvalidLogListenerHandle;
    FLogListenerCallback Callback = nullptr;
    void* UserData = nullptr;
};

LogLevel SpdlogLevelToEngine(const spdlog::level::level_enum Level) noexcept
{
    switch (Level)
    {
    case spdlog::level::trace:
    case spdlog::level::debug:
        return LogLevel::Trace;
    case spdlog::level::info:
        return LogLevel::Info;
    case spdlog::level::warn:
        return LogLevel::Warn;
    case spdlog::level::err:
        return LogLevel::Error;
    case spdlog::level::critical:
        return LogLevel::Fatal;
    default:
        return LogLevel::Info;
    }
}

class FListenerDispatchSink final : public spdlog::sinks::base_sink<std::mutex>
{
public:
    FLogListenerHandle Add(const FLogListenerCallback Callback, void* const UserData) noexcept
    {
        if (Callback == nullptr)
        {
            return InvalidLogListenerHandle;
        }
        try
        {
            std::lock_guard<std::mutex> Lock(ListenerMutex);
            const FLogListenerHandle Handle = NextHandle++;
            Listeners.push_back({Handle, Callback, UserData});
            return Handle;
        }
        catch (...)
        {
            return InvalidLogListenerHandle;
        }
    }

    void Remove(const FLogListenerHandle Handle) noexcept
    {
        if (Handle == InvalidLogListenerHandle)
        {
            return;
        }
        std::lock_guard<std::mutex> Lock(ListenerMutex);
        for (auto It = Listeners.begin(); It != Listeners.end(); ++It)
        {
            if (It->Handle == Handle)
            {
                Listeners.erase(It);
                return;
            }
        }
    }

protected:
    void sink_it_(const spdlog::details::log_msg& Msg) override
    {
        std::vector<FRegisteredLogListener> Snapshot;
        {
            std::lock_guard<std::mutex> Lock(ListenerMutex);
            if (Listeners.empty())
            {
                return;
            }
            Snapshot = Listeners;
        }

        FLogEntry Entry;
        Entry.Level = SpdlogLevelToEngine(Msg.level);
        Entry.Category = StringView(Msg.logger_name.data(), Msg.logger_name.size());
        Entry.Message = StringView(Msg.payload.data(), Msg.payload.size());
        for (const FRegisteredLogListener& Listener : Snapshot)
        {
            if (Listener.Callback != nullptr)
            {
                Listener.Callback(Listener.UserData, Entry);
            }
        }
    }

    void flush_() override {}

private:
    std::mutex ListenerMutex;
    std::vector<FRegisteredLogListener> Listeners;
    FLogListenerHandle NextHandle = 1;
};

std::shared_ptr<FListenerDispatchSink>& GetListenerSink()
{
    static std::shared_ptr<FListenerDispatchSink> Instance = std::make_shared<FListenerDispatchSink>();
    return Instance;
}

void EnsureSinkAttached(const std::shared_ptr<spdlog::logger>& Logger, const spdlog::sink_ptr& Sink)
{
    auto& Sinks = Logger->sinks();
    for (const spdlog::sink_ptr& Existing : Sinks)
    {
        if (Existing.get() == Sink.get())
        {
            return;
        }
    }
    Sinks.push_back(Sink);
}

} // namespace

spdlog::logger* s_CoreLogger = nullptr;
std::vector<spdlog::sink_ptr> s_Sinks;

class LevelTagFormatter final : public spdlog::custom_flag_formatter
{
public:
    void format(const spdlog::details::log_msg& msg, const std::tm&, spdlog::memory_buf_t& dest) override
    {
        const char* tag = "INFO";
        switch (msg.level)
        {
        case spdlog::level::trace:
            tag = "Trace";
            break;
        case spdlog::level::debug:
            tag = "Debug";
            break;
        case spdlog::level::info:
            tag = "Info";
            break;
        case spdlog::level::warn:
            tag = "WARNING";
            break;
        case spdlog::level::err:
            tag = "ERROR";
            break;
        case spdlog::level::critical:
            tag = "FATAL";
            break;
        case spdlog::level::off:
            tag = "OFF";
            break;
        default:
            tag = "Info";
            break;
        }

        const size_t len = std::char_traits<char>::length(tag);
        dest.push_back('[');
        dest.append(tag, tag + len);
        dest.push_back(']');
    }

    std::unique_ptr<spdlog::custom_flag_formatter> clone() const override { return std::make_unique<LevelTagFormatter>(); }
};

class LevelAnsiBeginFormatter final : public spdlog::custom_flag_formatter
{
public:
    void format(const spdlog::details::log_msg& msg, const std::tm&, spdlog::memory_buf_t& dest) override
    {
        const char* code = "";
        switch (msg.level)
        {
        case spdlog::level::warn:
            code = "\x1b[33;1m";
            break; // yellow
        case spdlog::level::err:
        case spdlog::level::critical:
            code = "\x1b[31;1m";
            break; // red
        default:
            break;
        }

        if (code[0] != '\0')
        {
            dest.append(code, code + std::char_traits<char>::length(code));
        }
    }

    std::unique_ptr<spdlog::custom_flag_formatter> clone() const override { return std::make_unique<LevelAnsiBeginFormatter>(); }
};

class LevelAnsiEndFormatter final : public spdlog::custom_flag_formatter
{
public:
    void format(const spdlog::details::log_msg& msg, const std::tm&, spdlog::memory_buf_t& dest) override
    {
        if (msg.level == spdlog::level::warn || msg.level == spdlog::level::err || msg.level == spdlog::level::critical)
        {
            constexpr const char* reset = "\x1b[0m";
            dest.append(reset, reset + std::char_traits<char>::length(reset));
        }
    }

    std::unique_ptr<spdlog::custom_flag_formatter> clone() const override { return std::make_unique<LevelAnsiEndFormatter>(); }
};

void Log::Init()
{
#if PLATFORM_WINDOWS
    HANDLE hOut = ::GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut != nullptr && hOut != INVALID_HANDLE_VALUE)
    {
        DWORD mode = 0;
        if (::GetConsoleMode(hOut, &mode) != 0)
        {
            ::SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
    }
#endif

    auto consoleSink = std::make_shared<spdlog::sinks::stdout_sink_mt>();

    auto makeFormatter = [](const std::string& pattern) {
        auto formatter = std::make_unique<spdlog::pattern_formatter>();
        formatter->add_flag<LevelAnsiBeginFormatter>('K');
        formatter->add_flag<LevelAnsiEndFormatter>('k');
        formatter->add_flag<LevelTagFormatter>('q');
        formatter->set_pattern(pattern);
        return formatter;
    };

    consoleSink->set_formatter(makeFormatter("%K[%T] [%n] %q: %v%k"));

    auto fileSink = std::make_shared<spdlog::sinks::basic_file_sink_mt>("Firefly.log", true);
    fileSink->set_formatter(makeFormatter("[%T] [%n] %q: %v"));

    s_Sinks = {consoleSink, fileSink, GetListenerSink()};

    std::shared_ptr<spdlog::logger> CoreLogger = std::make_shared<spdlog::logger>("CORE", begin(s_Sinks), end(s_Sinks));
    spdlog::register_logger(CoreLogger);
    s_CoreLogger = CoreLogger.get();
    s_CoreLogger->set_level(spdlog::level::trace);
    s_CoreLogger->flush_on(spdlog::level::trace);

    spdlog::apply_all([&](std::shared_ptr<spdlog::logger> l) {
        for (const spdlog::sink_ptr& Sink : s_Sinks)
        {
            EnsureSinkAttached(l, Sink);
        }
        l->set_level(spdlog::level::trace);
        l->flush_on(spdlog::level::trace);
    });
}

spdlog::logger* Log::GetCoreLogger()
{
    return s_CoreLogger;
}

spdlog::logger* Log::GetLoggerOrCreate(const StringView Name)
{
    // spdlog owns its registry keys and requires std::string-compatible input;
    // keep that ownership at this exact third-party boundary.
    const std::string name(Name.Data() == nullptr ? "" : Name.Data(), Name.Size());
    auto logger = spdlog::get(name);
    if (logger)
    {
        EnsureSinkAttached(logger, GetListenerSink());
        return logger.get();
    }

    if (s_Sinks.empty())
    {
        spdlog::sink_ptr ListenerSink = GetListenerSink();
        logger = std::make_shared<spdlog::logger>(name, ListenerSink);
    }
    else
    {
        logger = std::make_shared<spdlog::logger>(name, begin(s_Sinks), end(s_Sinks));
    }
    spdlog::register_logger(logger);
    logger->set_level(spdlog::level::trace);
    logger->flush_on(spdlog::level::trace);
    return logger.get();
}

FLogListenerHandle Log::AddListener(const FLogListenerCallback Callback, void* const UserData) noexcept
{
    auto& Sink = GetListenerSink();
    const FLogListenerHandle Handle = Sink->Add(Callback, UserData);
    if (Handle != InvalidLogListenerHandle)
    {
        spdlog::apply_all([&](std::shared_ptr<spdlog::logger> Logger) { EnsureSinkAttached(Logger, Sink); });
    }
    return Handle;
}

void Log::RemoveListener(const FLogListenerHandle Handle) noexcept
{
    GetListenerSink()->Remove(Handle);
}
}
