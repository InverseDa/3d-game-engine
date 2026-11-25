#include "Containers/String.h"
#include "Logger/Log.h"
#include "Platform/PlatformEvents.h"
#include "RHI/RHIDescription.h"

#include <cstdio>
#include <utility>

namespace LE
{
namespace
{

bool ExpectInput(const bool bCondition, const char* const Label)
{
    if (!bCondition)
    {
        std::fprintf(stderr, "FAILED: Platform input: %s\n", Label);
    }
    return bCondition;
}

bool TestWindowInput()
{
    constexpr FPlatformWindowId WindowId = 1;
    constexpr FPlatformWindowId OtherWindowId = 2;
    FPlatformWindowInput Input;
    const FPlatformInputFrame& Frame = Input.GetFrame();
    const FPlatformEvent KeyDown{EPlatformEventType::KeyPressed, WindowId, 0, 0, EPlatformKey::W};
    const FPlatformEvent KeyUp{EPlatformEventType::KeyReleased, WindowId, 0, 0, EPlatformKey::W};
    FPlatformEvent Repeat = KeyDown;
    Repeat.bRepeat = true;
    const FPlatformEvent StartCapture{EPlatformEventType::MouseCaptureStarted, WindowId};
    const FPlatformEvent EndCapture{EPlatformEventType::MouseCaptureEnded, WindowId};
    const FPlatformEvent Cancel{EPlatformEventType::InputCanceled, WindowId};
    FPlatformEvent Motion{EPlatformEventType::MouseMoved, WindowId};
    Motion.MouseDeltaX = 16;
    Motion.MouseDeltaY = -8;

    Input.BeginFrame();
    Input.Apply(WindowId, {EPlatformEventType::KeyPressed, OtherWindowId, 0, 0, EPlatformKey::A});
    Input.Apply(WindowId, KeyDown);
    Input.Apply(WindowId, KeyUp);
    bool bSuccess = ExpectInput(!Frame.IsKeyDown(EPlatformKey::A) && !Frame.IsKeyDown(EPlatformKey::W) && Frame.WasKeyPressed(EPlatformKey::W) && Frame.WasKeyReleased(EPlatformKey::W), "same-frame press and release preserve both edges and other windows are ignored");

    Input.BeginFrame();
    Input.Apply(WindowId, KeyDown);
    bSuccess &= ExpectInput(Frame.IsKeyDown(EPlatformKey::W) && Frame.WasKeyPressed(EPlatformKey::W), "fresh press starts a hold");
    Input.BeginFrame();
    Input.Apply(WindowId, Repeat);
    Input.Apply(WindowId, {EPlatformEventType::KeyReleased, OtherWindowId, 0, 0, EPlatformKey::W});
    bSuccess &= ExpectInput(Frame.IsKeyDown(EPlatformKey::W) && !Frame.WasKeyPressed(EPlatformKey::W) && !Frame.WasKeyReleased(EPlatformKey::W), "cross-frame hold and repeat have no extra edges");

    Input.Apply(WindowId, Motion);
    Input.Apply(WindowId, StartCapture);
    Input.Apply(WindowId, Motion);
    Input.Apply(WindowId, Motion);
    Input.Apply(WindowId, EndCapture);
    Input.Apply(WindowId, Motion);
    bSuccess &= ExpectInput(!Frame.bMouseCaptured && Frame.IsKeyDown(EPlatformKey::W) && Frame.MouseDeltaX == 32 && Frame.MouseDeltaY == -16, "normal release preserves motion accrued during capture and keyboard hold");
    Input.BeginFrame();
    bSuccess &= ExpectInput(Frame.MouseDeltaX == 0 && Frame.MouseDeltaY == 0, "motion is never carried to the next frame");

    Input.Apply(WindowId, StartCapture);
    Input.Apply(WindowId, Motion);
    Input.Apply(WindowId, {EPlatformEventType::InputCanceled, OtherWindowId});
    bSuccess &= ExpectInput(Frame.bMouseCaptured && Frame.IsKeyDown(EPlatformKey::W) && Frame.MouseDeltaX == 16, "other window cancellation cannot interrupt the active window");
    Input.Apply(WindowId, EndCapture);
    Input.Apply(WindowId, Cancel);
    Input.Apply(WindowId, Repeat);
    Input.Apply(WindowId, Motion);
    bSuccess &= ExpectInput(!Frame.bMouseCaptured && !Frame.IsKeyDown(EPlatformKey::W) && !Frame.WasKeyPressed(EPlatformKey::W) && Frame.MouseDeltaX == 0 && Frame.MouseDeltaY == 0, "cancellation clears same-frame motion and repeats cannot restore a canceled hold");
    Input.Apply(WindowId, KeyDown);
    Input.Apply(WindowId, StartCapture);
    Input.Apply(WindowId, Motion);
    Input.Apply(WindowId, Cancel);
    bSuccess &= ExpectInput(!Frame.bMouseCaptured && !Frame.IsKeyDown(EPlatformKey::W) && !Frame.WasKeyPressed(EPlatformKey::W) && Frame.MouseDeltaX == 0, "cancellation stops active capture and clears held state and key edges");
    Input.Apply(WindowId, KeyDown);
    bSuccess &= ExpectInput(Frame.IsKeyDown(EPlatformKey::W) && Frame.WasKeyPressed(EPlatformKey::W), "fresh key input works after cancellation");
    Input.Apply(WindowId, StartCapture);
    Input.Apply(WindowId, Motion);
    Input.ResetKeysAndMotion();
    Input.Apply(WindowId, Repeat);
    bSuccess &= ExpectInput(Frame.bMouseCaptured && !Frame.IsKeyDown(EPlatformKey::W) && Frame.MouseDeltaX == 0, "scene change clears pending input and keeps the native capture in sync");
    Input.Apply(WindowId, Motion);
    bSuccess &= ExpectInput(Frame.MouseDeltaX == 16, "new captured motion continues after scene change");
    return bSuccess;
}

bool TestInputQueue()
{
    FPlatformEventQueue Queue;
    for (int32 Index = 0; Index < 1024; ++Index)
    {
        FPlatformEvent Motion{EPlatformEventType::MouseMoved, 1};
        Motion.MouseDeltaX = Index;
        Queue.Push(Motion);
    }
    FPlatformEvent Event;
    bool bSuccess = ExpectInput(Queue.Poll(Event) && Event.MouseDeltaX == 0, "initial FIFO read");
    FPlatformEventQueue Moved = std::move(Queue);
    bSuccess &= ExpectInput(Queue.IsEmpty() && Moved.Size() == 1023, "moving a partially read queue retains unread events and empties the source");
    Moved.Push({EPlatformEventType::InputCanceled, 1});
    for (int32 Index = 1; Index < 1024; ++Index)
    {
        if (!ExpectInput(Moved.Poll(Event) && Event.Type == EPlatformEventType::MouseMoved && Event.MouseDeltaX == Index, "FIFO preserves motion order across compaction"))
        {
            return false;
        }
    }
    bSuccess &= ExpectInput(Moved.Poll(Event) && Event.Type == EPlatformEventType::InputCanceled && Moved.IsEmpty() && !Moved.Poll(Event), "cancellation follows preceding motion in the FIFO");
    return bSuccess;
}

bool TestReloadInput(EPlatformKey ReloadKey, EPlatformKey OtherReloadKey)
{
    constexpr FPlatformWindowId WindowId = 1;
    FPlatformWindowInput Input;
    const FPlatformInputFrame& Frame = Input.GetFrame();
    const FPlatformEvent Press{EPlatformEventType::KeyPressed, WindowId, 0, 0, ReloadKey};
    FPlatformEvent Repeat = Press;
    Repeat.bRepeat = true;

    Input.Apply(WindowId, Press);
    bool bSuccess = ExpectInput(Frame.WasKeyPressed(ReloadKey) && !Frame.WasKeyPressed(OtherReloadKey) && !Frame.WasKeyPressed(EPlatformKey::W), "reload keys record independent press edges");
    Input.ResetKeysAndMotion();
    Input.BeginFrame();
    Input.Apply(WindowId, Repeat);
    bSuccess &= ExpectInput(!Frame.WasKeyPressed(ReloadKey), "holding a reload key after publication does not request a second reload");
    Input.Apply(WindowId, {EPlatformEventType::KeyReleased, WindowId, 0, 0, ReloadKey});
    Input.Apply(WindowId, Press);
    bSuccess &= ExpectInput(Frame.WasKeyPressed(ReloadKey), "releasing and pressing a reload key requests another reload");
    return bSuccess;
}

bool TestGuiEventsAndLogListenerAndBlendState()
{
    bool bSuccess = true;

    // 1. GUI pointer / wheel / text / focus events preserve FIFO ordering without disturbing WASD capture
    FPlatformEventQueue Queue;
    FPlatformEvent Pos{EPlatformEventType::MousePosition, 1};
    Pos.MouseX = 320;
    Pos.MouseY = 180;
    FPlatformEvent Click{EPlatformEventType::MouseButtonPressed, 1};
    Click.MouseButton = EPlatformMouseButton::Left;
    Click.MouseX = 320;
    Click.MouseY = 180;
    FPlatformEvent Wheel{EPlatformEventType::MouseScrolled, 1};
    Wheel.WheelDeltaY = 1.5f;
    FPlatformEvent Char{EPlatformEventType::TextInput, 1};
    Char.Codepoint = static_cast<uint32>('A');
    FPlatformEvent FocusLost{EPlatformEventType::FocusChanged, 1};
    FocusLost.bFocused = false;
    Queue.Push(Pos);
    Queue.Push(Click);
    Queue.Push(Wheel);
    Queue.Push(Char);
    Queue.Push(FocusLost);

    FPlatformWindowInput Input;
    FPlatformEvent Polled;
    bSuccess &= ExpectInput(Queue.Poll(Polled) && Polled.Type == EPlatformEventType::MousePosition && Polled.MouseX == 320 && Polled.MouseY == 180, "mouse position event round-trips");
    Input.Apply(1, Polled);
    bSuccess &= ExpectInput(Queue.Poll(Polled) && Polled.Type == EPlatformEventType::MouseButtonPressed && Polled.MouseButton == EPlatformMouseButton::Left, "mouse button event round-trips");
    Input.Apply(1, Polled);
    bSuccess &= ExpectInput(Queue.Poll(Polled) && Polled.Type == EPlatformEventType::MouseScrolled && Polled.WheelDeltaY == 1.5f, "mouse wheel event round-trips");
    Input.Apply(1, Polled);
    bSuccess &= ExpectInput(Queue.Poll(Polled) && Polled.Type == EPlatformEventType::TextInput && Polled.Codepoint == static_cast<uint32>('A'), "text input codepoint event round-trips");
    Input.Apply(1, Polled);
    bSuccess &= ExpectInput(Queue.Poll(Polled) && Polled.Type == EPlatformEventType::FocusChanged && !Polled.bFocused, "focus lost event round-trips");
    Input.Apply(1, Polled);
    bSuccess &= ExpectInput(!Input.GetFrame().bMouseCaptured && Input.GetFrame().MouseDeltaX == 0 && Input.GetFrame().MouseDeltaY == 0, "GUI events without capture never inject camera motion");

    // 2. Core Log::AddListener / RemoveListener thread-safe callback test
    struct FLogCapture
    {
        uint32 Count = 0;
        LogLevel LastLevel = LogLevel::Trace;
        String LastCategory;
        String LastMessage;
    } Capture;

    auto Callback = [](void* UserData, const FLogEntry& Entry) {
        auto* const Self = static_cast<FLogCapture*>(UserData);
        if (Entry.Category == StringView("TestLogListener"))
        {
            ++Self->Count;
            Self->LastLevel = Entry.Level;
            Self->LastCategory.TryAssign(Entry.Category);
            Self->LastMessage.TryAssign(Entry.Message);
        }
    };
    const FLogListenerHandle Handle = Log::AddListener(Callback, &Capture);
    bSuccess &= ExpectInput(Handle != InvalidLogListenerHandle && Log::AddListener(nullptr, nullptr) == InvalidLogListenerHandle, "Log::AddListener validates callback and returns valid handle");
    auto* const TestLogger = Log::GetLoggerOrCreate("TestLogListener");
    LE_LOG(TestLogger, Warn, "hello editor {}", 42);
    bSuccess &= ExpectInput(Capture.Count == 1 && Capture.LastLevel == LogLevel::Warn && Capture.LastCategory == StringView("TestLogListener") && Capture.LastMessage == StringView("hello editor 42"), "Log listener receives formatted message and level");
    Log::RemoveListener(Handle);
    LE_LOG(TestLogger, Error, "after remove");
    bSuccess &= ExpectInput(Capture.Count == 1, "Log::RemoveListener stops further notifications");

    // 3. RHI FRHIBlendStateDesc defaults
    FRHIBlendStateDesc Blend;
    bSuccess &= ExpectInput(!Blend.bEnable && Blend.SrcColorFactor == EBlendFactor::SrcAlpha && Blend.DstColorFactor == EBlendFactor::OneMinusSrcAlpha && Blend.ColorBlendOp == EBlendOp::Add && Blend.SrcAlphaFactor == EBlendFactor::One && Blend.DstAlphaFactor == EBlendFactor::OneMinusSrcAlpha && Blend.AlphaBlendOp == EBlendOp::Add && Blend.ColorWriteMask == 0x0Fu, "RHI blend state defaults to standard alpha blending when enabled");
    return bSuccess;
}

} // namespace

bool RunPlatformInputTests()
{
    const bool bWindowInput = TestWindowInput();
    const bool bEventQueue = TestInputQueue();
    const bool bSceneReload = TestReloadInput(EPlatformKey::F5, EPlatformKey::F6);
    const bool bAssetRefresh = TestReloadInput(EPlatformKey::F6, EPlatformKey::F5);
    const bool bShaderPreview = TestReloadInput(EPlatformKey::F7, EPlatformKey::F6);
    const bool bGuiAndLogAndBlend = TestGuiEventsAndLogListenerAndBlendState();
    return bWindowInput && bEventQueue && bSceneReload && bAssetRefresh && bShaderPreview && bGuiAndLogAndBlend;
}

} // namespace LE
