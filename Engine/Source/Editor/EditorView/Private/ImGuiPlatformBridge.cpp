#include "ImGuiPlatformBridge.h"

#include "Math/MathUtility.h"

#include <imgui.h>

namespace LE
{

namespace
{

ImGuiKey TranslatePlatformKey(EPlatformKey Key) noexcept
{
    switch (Key)
    {
    case EPlatformKey::W: return ImGuiKey_W;
    case EPlatformKey::A: return ImGuiKey_A;
    case EPlatformKey::S: return ImGuiKey_S;
    case EPlatformKey::D: return ImGuiKey_D;
    case EPlatformKey::B: return ImGuiKey_B;
    case EPlatformKey::C: return ImGuiKey_C;
    case EPlatformKey::E: return ImGuiKey_E;
    case EPlatformKey::F: return ImGuiKey_F;
    case EPlatformKey::G: return ImGuiKey_G;
    case EPlatformKey::H: return ImGuiKey_H;
    case EPlatformKey::I: return ImGuiKey_I;
    case EPlatformKey::J: return ImGuiKey_J;
    case EPlatformKey::K: return ImGuiKey_K;
    case EPlatformKey::L: return ImGuiKey_L;
    case EPlatformKey::M: return ImGuiKey_M;
    case EPlatformKey::N: return ImGuiKey_N;
    case EPlatformKey::O: return ImGuiKey_O;
    case EPlatformKey::P: return ImGuiKey_P;
    case EPlatformKey::Q: return ImGuiKey_Q;
    case EPlatformKey::R: return ImGuiKey_R;
    case EPlatformKey::T: return ImGuiKey_T;
    case EPlatformKey::U: return ImGuiKey_U;
    case EPlatformKey::V: return ImGuiKey_V;
    case EPlatformKey::X: return ImGuiKey_X;
    case EPlatformKey::Y: return ImGuiKey_Y;
    case EPlatformKey::Z: return ImGuiKey_Z;
    case EPlatformKey::Digit0: return ImGuiKey_0;
    case EPlatformKey::Digit1: return ImGuiKey_1;
    case EPlatformKey::Digit2: return ImGuiKey_2;
    case EPlatformKey::Digit3: return ImGuiKey_3;
    case EPlatformKey::Digit4: return ImGuiKey_4;
    case EPlatformKey::Digit5: return ImGuiKey_5;
    case EPlatformKey::Digit6: return ImGuiKey_6;
    case EPlatformKey::Digit7: return ImGuiKey_7;
    case EPlatformKey::Digit8: return ImGuiKey_8;
    case EPlatformKey::Digit9: return ImGuiKey_9;
    case EPlatformKey::Tab: return ImGuiKey_Tab;
    case EPlatformKey::Left: return ImGuiKey_LeftArrow;
    case EPlatformKey::Right: return ImGuiKey_RightArrow;
    case EPlatformKey::Up: return ImGuiKey_UpArrow;
    case EPlatformKey::Down: return ImGuiKey_DownArrow;
    case EPlatformKey::PageUp: return ImGuiKey_PageUp;
    case EPlatformKey::PageDown: return ImGuiKey_PageDown;
    case EPlatformKey::Home: return ImGuiKey_Home;
    case EPlatformKey::End: return ImGuiKey_End;
    case EPlatformKey::Insert: return ImGuiKey_Insert;
    case EPlatformKey::Delete: return ImGuiKey_Delete;
    case EPlatformKey::Backspace: return ImGuiKey_Backspace;
    case EPlatformKey::Space: return ImGuiKey_Space;
    case EPlatformKey::Enter: return ImGuiKey_Enter;
    case EPlatformKey::Escape: return ImGuiKey_Escape;
    case EPlatformKey::LeftCtrl: return ImGuiKey_LeftCtrl;
    case EPlatformKey::RightCtrl: return ImGuiKey_RightCtrl;
    case EPlatformKey::LeftShift: return ImGuiKey_LeftShift;
    case EPlatformKey::RightShift: return ImGuiKey_RightShift;
    case EPlatformKey::LeftAlt: return ImGuiKey_LeftAlt;
    case EPlatformKey::RightAlt: return ImGuiKey_RightAlt;
    case EPlatformKey::F1: return ImGuiKey_F1;
    case EPlatformKey::F2: return ImGuiKey_F2;
    case EPlatformKey::F3: return ImGuiKey_F3;
    case EPlatformKey::F4: return ImGuiKey_F4;
    case EPlatformKey::F5: return ImGuiKey_F5;
    case EPlatformKey::F6: return ImGuiKey_F6;
    case EPlatformKey::F7: return ImGuiKey_F7;
    case EPlatformKey::F8: return ImGuiKey_F8;
    case EPlatformKey::F9: return ImGuiKey_F9;
    case EPlatformKey::F10: return ImGuiKey_F10;
    case EPlatformKey::F11: return ImGuiKey_F11;
    case EPlatformKey::F12: return ImGuiKey_F12;
    case EPlatformKey::Minus: return ImGuiKey_Minus;
    case EPlatformKey::Equal: return ImGuiKey_Equal;
    case EPlatformKey::Period: return ImGuiKey_Period;
    case EPlatformKey::Comma: return ImGuiKey_Comma;
    case EPlatformKey::Slash: return ImGuiKey_Slash;
    case EPlatformKey::Semicolon: return ImGuiKey_Semicolon;
    case EPlatformKey::Apostrophe: return ImGuiKey_Apostrophe;
    case EPlatformKey::LeftBracket: return ImGuiKey_LeftBracket;
    case EPlatformKey::RightBracket: return ImGuiKey_RightBracket;
    case EPlatformKey::Backslash: return ImGuiKey_Backslash;
    case EPlatformKey::GraveAccent: return ImGuiKey_GraveAccent;
    case EPlatformKey::Unknown:
    default:
        return ImGuiKey_None;
    }
}

int TranslateMouseButton(EPlatformMouseButton Button) noexcept
{
    switch (Button)
    {
    case EPlatformMouseButton::Left: return ImGuiMouseButton_Left;
    case EPlatformMouseButton::Right: return ImGuiMouseButton_Right;
    case EPlatformMouseButton::Middle: return ImGuiMouseButton_Middle;
    }
    return -1;
}

} // namespace

void FImGuiPlatformBridge::BeginFrame(uint32 DisplayWidth, uint32 DisplayHeight, double DeltaSeconds) noexcept
{
    bLeftMousePressed = false;
    bLeftMouseReleased = false;
    bRightMousePressed = false;
    bRightMouseReleased = false;
    bCtrlSPressed = false;
    bCtrlZPressed = false;
    bCtrlYPressed = false;
    bQPressed = false;
    bWPressed = false;
    bEPressed = false;
    bRPressed = false;
    bFPressed = false;
    WheelDeltaY = 0.0f;

    ImGuiIO& IO = ImGui::GetIO();
    IO.DisplaySize = ImVec2(static_cast<float>(DisplayWidth), static_cast<float>(DisplayHeight));
    IO.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    const double SafeDt = (Math::IsFinite(DeltaSeconds) && DeltaSeconds > 1e-5) ? Math::Min(DeltaSeconds, 0.25) : (1.0 / 60.0);
    IO.DeltaTime = static_cast<float>(SafeDt);
}

void FImGuiPlatformBridge::ProcessEvent(FPlatformWindowId WindowId, const FPlatformEvent& Event) noexcept
{
    if (WindowId == InvalidPlatformWindowId || Event.WindowId != WindowId)
    {
        return;
    }

    ImGuiIO& IO = ImGui::GetIO();
    switch (Event.Type)
    {
    case EPlatformEventType::MousePosition:
        MouseX = static_cast<float>(Event.MouseX);
        MouseY = static_cast<float>(Event.MouseY);
        IO.AddMousePosEvent(MouseX, MouseY);
        break;
    case EPlatformEventType::MouseButtonPressed:
    {
        const int Button = TranslateMouseButton(Event.MouseButton);
        if (Button >= 0)
        {
            IO.AddMouseButtonEvent(Button, true);
        }
        if (Event.MouseButton == EPlatformMouseButton::Left)
        {
            bLeftMouseDown = true;
            bLeftMousePressed = true;
        }
        else if (Event.MouseButton == EPlatformMouseButton::Right)
        {
            bRightMouseDown = true;
            bRightMousePressed = true;
        }
        break;
    }
    case EPlatformEventType::MouseButtonReleased:
    {
        const int Button = TranslateMouseButton(Event.MouseButton);
        if (Button >= 0)
        {
            IO.AddMouseButtonEvent(Button, false);
        }
        if (Event.MouseButton == EPlatformMouseButton::Left)
        {
            bLeftMouseDown = false;
            bLeftMouseReleased = true;
        }
        else if (Event.MouseButton == EPlatformMouseButton::Right)
        {
            bRightMouseDown = false;
            bRightMouseReleased = true;
        }
        break;
    }
    case EPlatformEventType::MouseScrolled:
        WheelDeltaY += Event.WheelDeltaY;
        IO.AddMouseWheelEvent(Event.WheelDeltaX, Event.WheelDeltaY);
        break;
    case EPlatformEventType::TextInput:
        if (Event.Codepoint != 0)
        {
            IO.AddInputCharacter(Event.Codepoint);
        }
        break;
    case EPlatformEventType::KeyPressed:
    case EPlatformEventType::KeyReleased:
    {
        const bool bDown = Event.Type == EPlatformEventType::KeyPressed;
        if (Event.Key == EPlatformKey::LeftCtrl) bLeftCtrlDown = bDown;
        else if (Event.Key == EPlatformKey::RightCtrl) bRightCtrlDown = bDown;
        else if (Event.Key == EPlatformKey::LeftShift) bLeftShiftDown = bDown;
        else if (Event.Key == EPlatformKey::RightShift) bRightShiftDown = bDown;
        else if (Event.Key == EPlatformKey::LeftAlt) bLeftAltDown = bDown;
        else if (Event.Key == EPlatformKey::RightAlt) bRightAltDown = bDown;

        SyncModifierKeys();
        const ImGuiKey Key = TranslatePlatformKey(Event.Key);
        if (Key != ImGuiKey_None)
        {
            IO.AddKeyEvent(Key, bDown);
        }
        if (bDown && !Event.bRepeat)
        {
            if (bLeftCtrlDown || bRightCtrlDown)
            {
                if (Event.Key == EPlatformKey::S)
                {
                    bCtrlSPressed = true;
                }
                else if (Event.Key == EPlatformKey::Z)
                {
                    if (bLeftShiftDown || bRightShiftDown)
                    {
                        bCtrlYPressed = true;
                    }
                    else
                    {
                        bCtrlZPressed = true;
                    }
                }
                else if (Event.Key == EPlatformKey::Y)
                {
                    bCtrlYPressed = true;
                }
            }
            else if (!bLeftAltDown && !bRightAltDown)
            {
                if (Event.Key == EPlatformKey::Q) bQPressed = true;
                else if (Event.Key == EPlatformKey::W) bWPressed = true;
                else if (Event.Key == EPlatformKey::E) bEPressed = true;
                else if (Event.Key == EPlatformKey::R) bRPressed = true;
                else if (Event.Key == EPlatformKey::F) bFPressed = true;
            }
        }
        break;
    }
    case EPlatformEventType::FocusChanged:
        IO.AddFocusEvent(Event.bFocused);
        if (!Event.bFocused)
        {
            ResetModifiersAndButtons();
        }
        break;
    case EPlatformEventType::InputCanceled:
        IO.AddFocusEvent(false);
        ResetModifiersAndButtons();
        break;
    default:
        break;
    }
}

void FImGuiPlatformBridge::ResetModifiersAndButtons() noexcept
{
    ImGuiIO& IO = ImGui::GetIO();
    if (bLeftMouseDown)
    {
        bLeftMouseReleased = true;
    }
    if (bRightMouseDown)
    {
        bRightMouseReleased = true;
    }
    bLeftCtrlDown = false;
    bRightCtrlDown = false;
    bLeftShiftDown = false;
    bRightShiftDown = false;
    bLeftAltDown = false;
    bRightAltDown = false;
    bLeftMouseDown = false;
    bRightMouseDown = false;
    IO.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    IO.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    IO.AddMouseButtonEvent(ImGuiMouseButton_Middle, false);
    SyncModifierKeys();
}

void FImGuiPlatformBridge::SyncModifierKeys() noexcept
{
    ImGuiIO& IO = ImGui::GetIO();
    IO.AddKeyEvent(ImGuiMod_Ctrl, bLeftCtrlDown || bRightCtrlDown);
    IO.AddKeyEvent(ImGuiMod_Shift, bLeftShiftDown || bRightShiftDown);
    IO.AddKeyEvent(ImGuiMod_Alt, bLeftAltDown || bRightAltDown);
}

} // namespace LE
