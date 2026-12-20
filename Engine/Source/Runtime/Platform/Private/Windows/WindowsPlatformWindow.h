#pragma once

#include "Platform/PlatformWindow.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

namespace LE
{

class FWindowsPlatformWindow final : public FPlatformWindow
{
public:
    explicit FWindowsPlatformWindow(const FPlatformWindowDesc& Description);
    ~FWindowsPlatformWindow() override;

    bool IsValid() const noexcept override { return Hwnd != nullptr; }
    FPlatformSurface GetSurface() const noexcept override;
    void PumpEvents(FPlatformEventQueue& OutEvents) override;
    FPlatformWindowSize GetSize() const noexcept override { return {Width, Height}; }
    bool IsMinimized() const noexcept override { return bMinimized; }
    bool IsCloseRequested() const noexcept override { return bCloseRequested; }
    bool CancelCloseRequest() noexcept override;
    EPlatformFileDialogResult ChooseJsonFile(EPlatformFileDialog Mode, String& OutPath) noexcept override;
    bool TryGetSystemFontDirectory(String& OutPath) const noexcept override;
    void SetMouseCapture(bool bCapture) override;

private:
    void PushEvent(FPlatformEvent Event);
    void PushEvent(EPlatformEventType Type) { PushEvent(FPlatformEvent{Type}); }
    void DrainPendingEvents(FPlatformEventQueue& OutEvents);
    bool CanReceiveInput() const noexcept;
    void HandleKey(EPlatformEventType Type, WPARAM VirtualKey, LPARAM KeyFlags);
    void HandleMouseButton(EPlatformEventType Type, EPlatformMouseButton Button, LPARAM LParam);
    void HandleMousePosition(LPARAM LParam);
    void HandleMouseWheel(WPARAM WParam, bool bHorizontal);
    void HandleChar(WPARAM WParam);
    uint32 PendingHighSurrogate = 0;
    void RegisterRawMouse();
    void UnregisterRawMouse();
    void HandleRawMouse(HRAWINPUT Input);
    void BeginMouseCapture();
    void EndMouseCapture();
    void CancelInput();
    void RequestClose();
    static LRESULT CALLBACK WndProc(HWND WindowHandle, UINT Message, WPARAM WParam, LPARAM LParam);

    HWND Hwnd = nullptr;
    uint32 Width = 0;
    uint32 Height = 0;
    bool bInputEnabled = false;
    bool bAutoCaptureRightButton = true;
    bool bHasFocus = false;
    bool bRawMouseRegistered = false;
    bool bMouseCaptured = false;
    bool bMinimized = false;
    bool bCloseRequested = false;
    FPlatformEventQueue PendingEvents;
};

} // namespace LE
