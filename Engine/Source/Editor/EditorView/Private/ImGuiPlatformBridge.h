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
    bool WasRightMousePressed() const noexcept { return bRightMousePressed; }
    bool WasRightMouseReleased() const noexcept { return bRightMouseReleased; }
    bool IsRightMouseDown() const noexcept { return bRightMouseDown; }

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
    bool bCtrlSPressed = false;
};

} // namespace LE
