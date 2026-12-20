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

    bool WasCtrlNPressed() const noexcept { return bCtrlNPressed; }
    bool WasCtrlOPressed() const noexcept { return bCtrlOPressed; }
    bool WasCtrlShiftSPressed() const noexcept { return bCtrlShiftSPressed; }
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

    bool WasRightMousePressed() const noexcept { return bRightMousePressed; }
    bool WasRightMouseReleased() const noexcept { return bRightMouseReleased; }
    bool IsRightMouseDown() const noexcept { return bRightMouseDown; }

    float GetWheelDeltaY() const noexcept { return WheelDeltaY; }

private:
    void SyncModifierKeys() noexcept;

    bool bLeftCtrlDown = false;
    bool bRightCtrlDown = false;
    bool bLeftShiftDown = false;
    bool bRightShiftDown = false;
    bool bLeftAltDown = false;
    bool bRightAltDown = false;
    bool bRightMouseDown = false;
    bool bRightMousePressed = false;
    bool bRightMouseReleased = false;
    bool bCtrlNPressed = false;
    bool bCtrlOPressed = false;
    bool bCtrlShiftSPressed = false;
    bool bCtrlSPressed = false;
    bool bCtrlZPressed = false;
    bool bCtrlYPressed = false;
    bool bQPressed = false;
    bool bWPressed = false;
    bool bEPressed = false;
    bool bRPressed = false;
    bool bFPressed = false;
    float WheelDeltaY = 0.0f;
};

} // namespace LE
