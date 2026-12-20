#include "Windows/WindowsPlatformWindow.h"

#include "Containers/Array.h"
#include "Containers/String.h"
#include "Logger/Log.h"

#include <commdlg.h>
#include <hidusage.h>

#include <cstddef>
#include <new>

namespace LE
{

namespace
{
EPlatformKey GetPlatformKey(const WPARAM VirtualKey, const LPARAM KeyFlags) noexcept
{
    const bool bExtended = (KeyFlags & (LPARAM{1} << 24)) != 0;
    const UINT ScanCode = static_cast<UINT>((KeyFlags >> 16) & 0xFFu);
    switch (VirtualKey)
    {
    case 'A': return EPlatformKey::A;
    case 'B': return EPlatformKey::B;
    case 'C': return EPlatformKey::C;
    case 'D': return EPlatformKey::D;
    case 'E': return EPlatformKey::E;
    case 'F': return EPlatformKey::F;
    case 'G': return EPlatformKey::G;
    case 'H': return EPlatformKey::H;
    case 'I': return EPlatformKey::I;
    case 'J': return EPlatformKey::J;
    case 'K': return EPlatformKey::K;
    case 'L': return EPlatformKey::L;
    case 'M': return EPlatformKey::M;
    case 'N': return EPlatformKey::N;
    case 'O': return EPlatformKey::O;
    case 'P': return EPlatformKey::P;
    case 'Q': return EPlatformKey::Q;
    case 'R': return EPlatformKey::R;
    case 'S': return EPlatformKey::S;
    case 'T': return EPlatformKey::T;
    case 'U': return EPlatformKey::U;
    case 'V': return EPlatformKey::V;
    case 'W': return EPlatformKey::W;
    case 'X': return EPlatformKey::X;
    case 'Y': return EPlatformKey::Y;
    case 'Z': return EPlatformKey::Z;
    case '0': return EPlatformKey::Digit0;
    case '1': return EPlatformKey::Digit1;
    case '2': return EPlatformKey::Digit2;
    case '3': return EPlatformKey::Digit3;
    case '4': return EPlatformKey::Digit4;
    case '5': return EPlatformKey::Digit5;
    case '6': return EPlatformKey::Digit6;
    case '7': return EPlatformKey::Digit7;
    case '8': return EPlatformKey::Digit8;
    case '9': return EPlatformKey::Digit9;
    case VK_TAB: return EPlatformKey::Tab;
    case VK_LEFT: return EPlatformKey::Left;
    case VK_RIGHT: return EPlatformKey::Right;
    case VK_UP: return EPlatformKey::Up;
    case VK_DOWN: return EPlatformKey::Down;
    case VK_PRIOR: return EPlatformKey::PageUp;
    case VK_NEXT: return EPlatformKey::PageDown;
    case VK_HOME: return EPlatformKey::Home;
    case VK_END: return EPlatformKey::End;
    case VK_INSERT: return EPlatformKey::Insert;
    case VK_DELETE: return EPlatformKey::Delete;
    case VK_BACK: return EPlatformKey::Backspace;
    case VK_SPACE: return EPlatformKey::Space;
    case VK_RETURN: return EPlatformKey::Enter;
    case VK_ESCAPE: return EPlatformKey::Escape;
    case VK_CONTROL: return bExtended ? EPlatformKey::RightCtrl : EPlatformKey::LeftCtrl;
    case VK_LCONTROL: return EPlatformKey::LeftCtrl;
    case VK_RCONTROL: return EPlatformKey::RightCtrl;
    case VK_SHIFT:
        return MapVirtualKeyA(ScanCode, MAPVK_VSC_TO_VK_EX) == VK_RSHIFT ? EPlatformKey::RightShift : EPlatformKey::LeftShift;
    case VK_LSHIFT: return EPlatformKey::LeftShift;
    case VK_RSHIFT: return EPlatformKey::RightShift;
    case VK_MENU: return bExtended ? EPlatformKey::RightAlt : EPlatformKey::LeftAlt;
    case VK_LMENU: return EPlatformKey::LeftAlt;
    case VK_RMENU: return EPlatformKey::RightAlt;
    case VK_F1: return EPlatformKey::F1;
    case VK_F2: return EPlatformKey::F2;
    case VK_F3: return EPlatformKey::F3;
    case VK_F4: return EPlatformKey::F4;
    case VK_F5: return EPlatformKey::F5;
    case VK_F6: return EPlatformKey::F6;
    case VK_F7: return EPlatformKey::F7;
    case VK_F8: return EPlatformKey::F8;
    case VK_F9: return EPlatformKey::F9;
    case VK_F10: return EPlatformKey::F10;
    case VK_F11: return EPlatformKey::F11;
    case VK_F12: return EPlatformKey::F12;
    case VK_OEM_MINUS: return EPlatformKey::Minus;
    case VK_OEM_PLUS: return EPlatformKey::Equal;
    case VK_OEM_PERIOD: return EPlatformKey::Period;
    case VK_OEM_COMMA: return EPlatformKey::Comma;
    case VK_OEM_2: return EPlatformKey::Slash;
    case VK_OEM_1: return EPlatformKey::Semicolon;
    case VK_OEM_7: return EPlatformKey::Apostrophe;
    case VK_OEM_4: return EPlatformKey::LeftBracket;
    case VK_OEM_6: return EPlatformKey::RightBracket;
    case VK_OEM_5: return EPlatformKey::Backslash;
    case VK_OEM_3: return EPlatformKey::GraveAccent;
    default: return EPlatformKey::Unknown;
    }
}

void DestroyPlatformWindow(void*, FPlatformWindow* const Window) noexcept
{
    delete Window;
}
}

FWindowsPlatformWindow::FWindowsPlatformWindow(const FPlatformWindowDesc& Description) : Width(Description.Width), Height(Description.Height), bInputEnabled(Description.bEnableInput), bAutoCaptureRightButton(Description.bAutoCaptureRightButton)
{
    WNDCLASSEXW WindowClass = {};
    WindowClass.cbSize = sizeof(WNDCLASSEXW);
    WindowClass.style = CS_HREDRAW | CS_VREDRAW;
    WindowClass.lpfnWndProc = &FWindowsPlatformWindow::WndProc;
    WindowClass.hInstance = GetModuleHandleW(nullptr);
    WindowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
    WindowClass.lpszClassName = L"LimitlessEngineWindowClass";
    if (RegisterClassExW(&WindowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    {
        return;
    }

    RECT WindowRect = {0, 0, static_cast<LONG>(Width), static_cast<LONG>(Height)};
    if (!AdjustWindowRect(&WindowRect, WS_OVERLAPPEDWINDOW, FALSE))
    {
        return;
    }

    const LE::String Title(Description.Title);
    Array<wchar_t> Caption;
    const int Length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Title.Data(), -1, nullptr, 0);
    if (Length < 1 || !Caption.TryResize(static_cast<uint32>(Length)) ||
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Title.Data(), -1, Caption.Data(), Length) != Length)
    {
        return;
    }
    Hwnd = CreateWindowExW(0, WindowClass.lpszClassName, Title.IsEmpty() ? L"Limitless Engine" : Caption.Data(), WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, WindowRect.right - WindowRect.left, WindowRect.bottom - WindowRect.top, nullptr, nullptr, WindowClass.hInstance, this);
    if (Hwnd == nullptr)
    {
        return;
    }
    bHasFocus = GetFocus() == Hwnd;
    if (bInputEnabled)
    {
        RegisterRawMouse();
    }
}

FWindowsPlatformWindow::~FWindowsPlatformWindow()
{
    if (Hwnd != nullptr)
    {
        RequestClose();
        DestroyWindow(Hwnd);
        Hwnd = nullptr;
    }
    PendingEvents.Clear();
}

FPlatformSurface FWindowsPlatformWindow::GetSurface() const noexcept
{
    FPlatformSurface Surface;
    Surface.Type = EPlatformSurfaceType::Win32;
    Surface.WindowHandle = static_cast<void*>(Hwnd);
    return Surface;
}

void FWindowsPlatformWindow::PumpEvents(FPlatformEventQueue& OutEvents)
{
    MSG Message;
    while (PeekMessageW(&Message, nullptr, 0, 0, PM_REMOVE))
    {
        if (Message.message == WM_QUIT)
        {
            RequestClose();
            continue;
        }
        TranslateMessage(&Message);
        DispatchMessageW(&Message);
    }

    DrainPendingEvents(OutEvents);
}

void FWindowsPlatformWindow::PushEvent(FPlatformEvent Event)
{
    Event.WindowId = GetId();
    Event.Width = Width;
    Event.Height = Height;
    PendingEvents.Push(Event);
}

void FWindowsPlatformWindow::DrainPendingEvents(FPlatformEventQueue& OutEvents)
{
    FPlatformEvent Event;
    while (PendingEvents.Poll(Event))
    {
        OutEvents.Push(Event);
    }
}

bool FWindowsPlatformWindow::CanReceiveInput() const noexcept
{
    return bInputEnabled && bHasFocus && !bCloseRequested && !bMinimized && Width != 0 && Height != 0;
}

void FWindowsPlatformWindow::HandleKey(const EPlatformEventType Type, const WPARAM VirtualKey, const LPARAM KeyFlags)
{
    const EPlatformKey Key = GetPlatformKey(VirtualKey, KeyFlags);
    if (CanReceiveInput() && Key != EPlatformKey::Unknown)
    {
        FPlatformEvent Event{Type};
        Event.Key = Key;
        constexpr LPARAM PreviousKeyStateBit = LPARAM{1} << 30;
        Event.bRepeat = Type == EPlatformEventType::KeyPressed && (KeyFlags & PreviousKeyStateBit) != 0;
        PushEvent(Event);
    }
}

void FWindowsPlatformWindow::HandleMouseButton(const EPlatformEventType Type, const EPlatformMouseButton Button, const LPARAM LParam)
{
    if (!bInputEnabled || bCloseRequested || bMinimized || Width == 0 || Height == 0)
    {
        return;
    }
    FPlatformEvent Event{Type};
    Event.MouseButton = Button;
    Event.MouseX = static_cast<int32>(static_cast<short>(LOWORD(LParam)));
    Event.MouseY = static_cast<int32>(static_cast<short>(HIWORD(LParam)));
    PushEvent(Event);
}

void FWindowsPlatformWindow::HandleMousePosition(const LPARAM LParam)
{
    if (!bInputEnabled || bCloseRequested || bMinimized || Width == 0 || Height == 0)
    {
        return;
    }
    FPlatformEvent Event{EPlatformEventType::MousePosition};
    Event.MouseX = static_cast<int32>(static_cast<short>(LOWORD(LParam)));
    Event.MouseY = static_cast<int32>(static_cast<short>(HIWORD(LParam)));
    PushEvent(Event);
}

void FWindowsPlatformWindow::HandleMouseWheel(const WPARAM WParam, const bool bHorizontal)
{
    if (!CanReceiveInput())
    {
        return;
    }
    const float Delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(WParam)) / static_cast<float>(WHEEL_DELTA);
    FPlatformEvent Event{EPlatformEventType::MouseScrolled};
    if (bHorizontal)
    {
        Event.WheelDeltaX = Delta;
    }
    else
    {
        Event.WheelDeltaY = Delta;
    }
    PushEvent(Event);
}

void FWindowsPlatformWindow::HandleChar(const WPARAM WParam)
{
    if (!CanReceiveInput())
    {
        return;
    }
    uint32 Codepoint = static_cast<uint32>(WParam);
    const uint32 High = PendingHighSurrogate;
    PendingHighSurrogate = 0;
    if (Codepoint >= 0xd800 && Codepoint <= 0xdbff)
    {
        PendingHighSurrogate = Codepoint;
        return;
    }
    if (Codepoint >= 0xdc00 && Codepoint <= 0xdfff)
    {
        if (!High) return;
        Codepoint = 0x10000 + ((High - 0xd800) << 10) + (Codepoint - 0xdc00);
    }
    if (Codepoint < 0x20u || Codepoint == 0x7Fu)
    {
        return;
    }
    FPlatformEvent Event{EPlatformEventType::TextInput};
    Event.Codepoint = Codepoint;
    PushEvent(Event);
}

void FWindowsPlatformWindow::SetMouseCapture(const bool bCapture)
{
    if (bCapture)
    {
        BeginMouseCapture();
    }
    else
    {
        EndMouseCapture();
    }
}

void FWindowsPlatformWindow::RegisterRawMouse()
{
    const RAWINPUTDEVICE Device{HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_MOUSE, 0, Hwnd};
    bRawMouseRegistered = RegisterRawInputDevices(&Device, 1, sizeof(Device)) != FALSE;
    if (!bRawMouseRegistered)
    {
        const DWORD Error = GetLastError();
        auto* const Logger = Log::GetLoggerOrCreate("Platform");
        LE_LOG(Logger, Warn, "Could not register raw mouse input for window {} (Win32 error {}).", GetId(), Error);
    }
}

void FWindowsPlatformWindow::UnregisterRawMouse()
{
    if (!bRawMouseRegistered)
    {
        return;
    }
    bRawMouseRegistered = false;
    const RAWINPUTDEVICE Device{HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_MOUSE, RIDEV_REMOVE, nullptr};
    if (!RegisterRawInputDevices(&Device, 1, sizeof(Device)))
    {
        const DWORD Error = GetLastError();
        auto* const Logger = Log::GetLoggerOrCreate("Platform");
        LE_LOG(Logger, Warn, "Could not unregister raw mouse input for window {} (Win32 error {}).", GetId(), Error);
    }
}

void FWindowsPlatformWindow::HandleRawMouse(const HRAWINPUT Input)
{
    if (!bMouseCaptured || !CanReceiveInput())
    {
        return;
    }

    RAWINPUT Raw{};
    UINT Size = sizeof(Raw);
    const UINT Bytes = GetRawInputData(Input, RID_INPUT, &Raw, &Size, sizeof(RAWINPUTHEADER));
    if (Bytes == static_cast<UINT>(-1) || Bytes < offsetof(RAWINPUT, data) + sizeof(RAWMOUSE) || Raw.header.dwType != RIM_TYPEMOUSE || (Raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) != 0 || (Raw.data.mouse.lLastX == 0 && Raw.data.mouse.lLastY == 0))
    {
        return;
    }

    FPlatformEvent Event{EPlatformEventType::MouseMoved};
    Event.MouseDeltaX = Raw.data.mouse.lLastX;
    Event.MouseDeltaY = Raw.data.mouse.lLastY;
    PushEvent(Event);
}

void FWindowsPlatformWindow::BeginMouseCapture()
{
    if (!CanReceiveInput() || !bRawMouseRegistered || bMouseCaptured)
    {
        return;
    }

    SetCapture(Hwnd);
    if (GetCapture() != Hwnd)
    {
        auto* const Logger = Log::GetLoggerOrCreate("Platform");
        LE_LOG(Logger, Warn, "Window {} could not acquire right-button mouse capture.", GetId());
        return;
    }
    bMouseCaptured = true;
    PushEvent(EPlatformEventType::MouseCaptureStarted);
}

void FWindowsPlatformWindow::EndMouseCapture()
{
    if (!bMouseCaptured)
    {
        return;
    }
    bMouseCaptured = false;
    PushEvent(EPlatformEventType::MouseCaptureEnded);
    if (GetCapture() == Hwnd)
    {
        ReleaseCapture();
    }
}

void FWindowsPlatformWindow::CancelInput()
{
    PendingHighSurrogate = 0;
    if (!bInputEnabled)
    {
        return;
    }
    const bool bReleaseCapture = bMouseCaptured && GetCapture() == Hwnd;
    // The synchronous WM_CAPTURECHANGED from our own release is not a cancellation.
    bMouseCaptured = false;
    PushEvent(EPlatformEventType::InputCanceled);
    if (bReleaseCapture)
    {
        ReleaseCapture();
    }
}

bool FWindowsPlatformWindow::CancelCloseRequest() noexcept
{
    if (!Hwnd || !bCloseRequested)
    {
        return false;
    }
    bCloseRequested = false;
    if (bMinimized)
    {
        ShowWindow(Hwnd, SW_RESTORE);
    }
    return true;
}

bool FWindowsPlatformWindow::TryGetSystemFontDirectory(String& OutPath) const noexcept
{
    wchar_t Windows[MAX_PATH];
    const auto Count = GetWindowsDirectoryW(Windows, MAX_PATH);
    if (!Count || Count >= MAX_PATH) return false;
    char Utf8[MAX_PATH * 4];
    String Path;
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Windows, -1, Utf8, sizeof(Utf8), nullptr, nullptr) ||
        !Path.TryAssign(Utf8) || !Path.TryAppend("/Fonts")) return false;
    OutPath.Swap(Path);
    return true;
}

EPlatformFileDialogResult FWindowsPlatformWindow::ChooseJsonFile(EPlatformFileDialog Mode, String& OutPath) noexcept
{
    Array<wchar_t> Buffer;
    if (!Hwnd || !Buffer.TryResize(32768))
    {
        return EPlatformFileDialogResult::Failed;
    }
    Buffer[0] = L'\0';
    const bool bSave = Mode == EPlatformFileDialog::Save;
    OPENFILENAMEW Dialog{};
    Dialog.lStructSize = sizeof(Dialog);
    Dialog.hwndOwner = Hwnd;
    Dialog.lpstrTitle = bSave ? L"Save Scene As" : L"Open Scene";
    Dialog.lpstrFilter = L"Scene JSON (*.json)\0*.json\0";
    Dialog.lpstrDefExt = L"json";
    Dialog.lpstrFile = Buffer.Data();
    Dialog.nMaxFile = static_cast<DWORD>(Buffer.Size());
    Dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
                   (bSave ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (!(bSave ? GetSaveFileNameW(&Dialog) : GetOpenFileNameW(&Dialog)))
    {
        return CommDlgExtendedError() == 0 ? EPlatformFileDialogResult::Cancelled : EPlatformFileDialogResult::Failed;
    }
    const int Length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Buffer.Data(), -1, nullptr, 0, nullptr, nullptr);
    Array<char> Utf8;
    if (Length < 2 || !Utf8.TryResize(static_cast<uint32>(Length)) ||
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Buffer.Data(), -1, Utf8.Data(), Length, nullptr, nullptr) != Length ||
        !OutPath.TryAssign(Utf8.Data()))
    {
        return EPlatformFileDialogResult::Failed;
    }
    return EPlatformFileDialogResult::Selected;
}

void FWindowsPlatformWindow::RequestClose()
{
    if (!bCloseRequested)
    {
        bCloseRequested = true;
        CancelInput();
        PushEvent(EPlatformEventType::CloseRequested);
    }
}

LRESULT CALLBACK FWindowsPlatformWindow::WndProc(const HWND WindowHandle, const UINT Message, const WPARAM WParam, const LPARAM LParam)
{
    FWindowsPlatformWindow* Window = reinterpret_cast<FWindowsPlatformWindow*>(GetWindowLongPtrW(WindowHandle, GWLP_USERDATA));
    if (Message == WM_NCCREATE)
    {
        CREATESTRUCTW* const Create = reinterpret_cast<CREATESTRUCTW*>(LParam);
        Window = static_cast<FWindowsPlatformWindow*>(Create->lpCreateParams);
        if (Window != nullptr)
        {
            Window->Hwnd = WindowHandle;
            SetWindowLongPtrW(WindowHandle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(Window));
        }
    }

    switch (Message)
    {
    case WM_CLOSE:
        if (Window != nullptr)
        {
            Window->RequestClose();
        }
        return 0;

    case WM_DESTROY:
        if (Window != nullptr)
        {
            Window->RequestClose();
            Window->UnregisterRawMouse();
        }
        return 0;

    case WM_NCDESTROY:
        SetWindowLongPtrW(WindowHandle, GWLP_USERDATA, 0);
        if (Window != nullptr && Window->Hwnd == WindowHandle)
        {
            Window->Hwnd = nullptr;
        }
        return DefWindowProcW(WindowHandle, Message, WParam, LParam);

    case WM_SIZE:
        if (Window != nullptr)
        {
            const bool bWasMinimized = Window->bMinimized;
            Window->Width = static_cast<uint32>(LOWORD(LParam));
            Window->Height = static_cast<uint32>(HIWORD(LParam));
            Window->bMinimized = WParam == SIZE_MINIMIZED;

            if (Window->bMinimized || Window->Width == 0 || Window->Height == 0)
            {
                Window->CancelInput();
            }
            if (Window->bMinimized && !bWasMinimized)
            {
                Window->PushEvent(EPlatformEventType::Minimized);
            }
            else if (!Window->bMinimized && bWasMinimized)
            {
                Window->PushEvent(EPlatformEventType::Restored);
            }
            if (!Window->bMinimized)
            {
                Window->PushEvent(EPlatformEventType::Resized);
            }
        }
        return 0;

    case WM_SETFOCUS:
        if (Window != nullptr)
        {
            Window->bHasFocus = true;
            FPlatformEvent FocusEvent{EPlatformEventType::FocusChanged};
            FocusEvent.bFocused = true;
            Window->PushEvent(FocusEvent);
        }
        break;

    case WM_KILLFOCUS:
        if (Window != nullptr)
        {
            Window->bHasFocus = false;
            FPlatformEvent FocusEvent{EPlatformEventType::FocusChanged};
            FocusEvent.bFocused = false;
            Window->PushEvent(FocusEvent);
            Window->CancelInput();
        }
        break;

    case WM_CANCELMODE:
        if (Window != nullptr)
        {
            Window->CancelInput();
        }
        break;

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (Window != nullptr)
        {
            Window->HandleKey(EPlatformEventType::KeyPressed, WParam, LParam);
        }
        break;

    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (Window != nullptr)
        {
            Window->HandleKey(EPlatformEventType::KeyReleased, WParam, LParam);
        }
        break;

    case WM_CHAR:
        if (Window != nullptr)
        {
            Window->HandleChar(WParam);
        }
        break;

    case WM_MOUSEMOVE:
        if (Window != nullptr)
        {
            Window->HandleMousePosition(LParam);
        }
        break;

    case WM_LBUTTONDOWN:
        if (Window != nullptr)
        {
            Window->HandleMouseButton(EPlatformEventType::MouseButtonPressed, EPlatformMouseButton::Left, LParam);
        }
        break;

    case WM_LBUTTONUP:
        if (Window != nullptr)
        {
            Window->HandleMouseButton(EPlatformEventType::MouseButtonReleased, EPlatformMouseButton::Left, LParam);
        }
        break;

    case WM_MBUTTONDOWN:
        if (Window != nullptr)
        {
            Window->HandleMouseButton(EPlatformEventType::MouseButtonPressed, EPlatformMouseButton::Middle, LParam);
        }
        break;

    case WM_MBUTTONUP:
        if (Window != nullptr)
        {
            Window->HandleMouseButton(EPlatformEventType::MouseButtonReleased, EPlatformMouseButton::Middle, LParam);
        }
        break;

    case WM_RBUTTONDOWN:
        if (Window != nullptr)
        {
            Window->HandleMouseButton(EPlatformEventType::MouseButtonPressed, EPlatformMouseButton::Right, LParam);
            if (Window->bAutoCaptureRightButton)
            {
                Window->BeginMouseCapture();
            }
        }
        break;

    case WM_RBUTTONUP:
        if (Window != nullptr)
        {
            Window->HandleMouseButton(EPlatformEventType::MouseButtonReleased, EPlatformMouseButton::Right, LParam);
            Window->EndMouseCapture();
        }
        break;

    case WM_MOUSEWHEEL:
        if (Window != nullptr)
        {
            Window->HandleMouseWheel(WParam, false);
        }
        break;

    case WM_MOUSEHWHEEL:
        if (Window != nullptr)
        {
            Window->HandleMouseWheel(WParam, true);
        }
        break;

    case WM_CAPTURECHANGED:
        if (Window != nullptr && Window->bMouseCaptured)
        {
            Window->CancelInput();
        }
        break;

    case WM_INPUT:
        if (GET_RAWINPUT_CODE_WPARAM(WParam) == RIM_INPUT)
        {
            if (Window != nullptr)
            {
                Window->HandleRawMouse(reinterpret_cast<HRAWINPUT>(LParam));
            }
            // DefWindowProc performs foreground raw-input cleanup.
            break;
        }
        return 0;

    default:
        break;
    }
    return DefWindowProcW(WindowHandle, Message, WParam, LParam);
}

FPlatformWindowPtr CreatePlatformWindow(const FPlatformWindowDesc& Description)
{
    FWindowsPlatformWindow* const Window = new (std::nothrow) FWindowsPlatformWindow(Description);
    if (Window == nullptr)
    {
        return {};
    }
    if (!Window->IsValid())
    {
        delete Window;
        return {};
    }
    return FPlatformWindowPtr::Adopt(Window, nullptr, &DestroyPlatformWindow);
}

} // namespace LE
