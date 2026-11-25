#pragma once

#include "Platform/PlatformEvents.h"

namespace LE
{

// Translates backend-neutral Platform events into ImGuiIO without any Win32 includes.
class FImGuiPlatformBridge final
{
public:
    void BeginFrame(uint32 DisplayWidth, uint32 DisplayHeight, double DeltaSeconds) noexcept;
    void ProcessEvent(FPlatformWindowId WindowId, const FPlatformEvent& Event) noexcept;
    void ResetModifiersAndButtons() noexcept;

    bool WasCtrlSPressed() const noexcept { return bCtrlSPressed; }
    bool WasCtrlZPressed() const noexcept { return bCtrlZPressed; }
    bool WasCtrlYPressed() const noexcept { return bCtrlYPressed; }
    bool WasQPressed() const noexcept { return bQPressed; }
    bool WasWPressed() const noexcept { return bWPressed; }
    bool WasEPressed() const noexcept { return bEPressed; }
    bool WasRPressed() const noexcept { return bRPressed; }
    bool WasFPressed() const noexcept { return bFPressed; }
    bool IsCtrlDown() const noexcept { return bLeftCtrlDown || bRightCtrlDown; }
    bool IsShiftDown() const noexcept { return bLeftShiftDown || bRightShiftDown; }
    bool IsAltDown() const noexcept { return bLeftAltDown || bRightAltDown; }

    bool WasLeftMousePressed() const noexcept { return bLeftMousePressed; }
    bool WasLeftMouseReleased() const noexcept { return bLeftMouseReleased; }
    bool IsLeftMouseDown() const noexcept { return bLeftMouseDown; }
    bool WasRightMousePressed() const noexcept { return bRightMousePressed; }
    bool WasRightMouseReleased() const noexcept { return bRightMouseReleased; }
    bool IsRightMouseDown() const noexcept { return bRightMouseDown; }

    float GetMouseX() const noexcept { return MouseX; }
    float GetMouseY() const noexcept { return MouseY; }
    float GetWheelDeltaY() const noexcept { return WheelDeltaY; }

private:
    void SyncModifierKeys() noexcept;

    bool bLeftCtrlDown = false;
    bool bRightCtrlDown = false;
    bool bLeftShiftDown = false;
    bool bRightShiftDown = false;
    bool bLeftAltDown = false;
    bool bRightAltDown = false;
    bool bLeftMouseDown = false;
    bool bLeftMousePressed = false;
    bool bLeftMouseReleased = false;
    bool bRightMouseDown = false;
    bool bRightMousePressed = false;
    bool bRightMouseReleased = false;
    bool bCtrlSPressed = false;
    bool bCtrlZPressed = false;
    bool bCtrlYPressed = false;
    bool bQPressed = false;
    bool bWPressed = false;
    bool bEPressed = false;
    bool bRPressed = false;
    bool bFPressed = false;
    float MouseX = 0.0f;
    float MouseY = 0.0f;
    float WheelDeltaY = 0.0f;
};

} // namespace LE
