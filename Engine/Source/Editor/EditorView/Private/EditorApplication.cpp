#include "EditorView/EditorApplication.h"

#include "Application/RuntimeModule.h"
#include "CoreMinimal.h"
#include "EditorCore/EditorContentGeneration.h"
#include "EditorCore/EditorLogBuffer.h"
#include "EditorCore/EditorSession.h"
#include "ImGuiCanvasTranslator.h"
#include "ImGuiPlatformBridge.h"
#include "Logger/Log.h"
#include "Math/MathUtility.h"
#include "Platform/Platform.h"
#include "RHIMinimal.h"
#include "Renderer/CanvasPass.h"
#include "Renderer/OverlayPass.h"
#include "Renderer/RenderFrameScheduler.h"
#include "Renderer/SceneRenderer.h"
#include "Scene/Scene.h"
#include "World/World.h"
#include "WorldRenderer/WorldRenderer.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <imgui.h>
#include <imgui_internal.h>

namespace LE
{

LE_DECLARE_LOG_CATEGORY(LogEditorView);

namespace
{

static constexpr EPixelFormat EditorBackBufferFormat = EPixelFormat::B8G8R8A8_SRGB;
static constexpr uint32 DefaultEditorWidth = 1600;
static constexpr uint32 DefaultEditorHeight = 900;
static constexpr float Pi = 3.14159265358979323846f;
static constexpr float DegToRad = Pi / 180.0f;
static constexpr float RadToDeg = 180.0f / Pi;

FSceneRenderTargetDesc GetBackBufferTarget(const FRHISwapchain& Swapchain, const FPlatformWindowSize FallbackSize)
{
    const FRHITextureView* const View = Swapchain.GetCurrentBackBufferView();
    if (View == nullptr || View->GetTexture() == nullptr)
    {
        return {FallbackSize.Width, FallbackSize.Height, EditorBackBufferFormat};
    }
    const FRHITextureDesc& Desc = View->GetTexture()->GetDesc();
    const EPixelFormat ViewFormat = View->GetDesc().Format;
    return {Desc.Width, Desc.Height, ViewFormat == EPixelFormat::Unknown ? Desc.Format : ViewFormat};
}

Math::Vector3f QuaternionToEulerDegrees(const Math::Quaternionf& Q) noexcept
{
    const float SinrCosp = 2.0f * (Q.w * Q.x + Q.y * Q.z);
    const float CosrCosp = 1.0f - 2.0f * (Q.x * Q.x + Q.y * Q.y);
    const float Roll = std::atan2(SinrCosp, CosrCosp);

    const float Sinp = Math::Clamp(2.0f * (Q.w * Q.y - Q.z * Q.x), -1.0f, 1.0f);
    const float Pitch = std::asin(Sinp);

    const float SinyCosp = 2.0f * (Q.w * Q.z + Q.x * Q.y);
    const float CosyCosp = 1.0f - 2.0f * (Q.y * Q.y + Q.z * Q.z);
    const float Yaw = std::atan2(SinyCosp, CosyCosp);

    return Math::Vector3f(Roll * RadToDeg, Pitch * RadToDeg, Yaw * RadToDeg);
}

Math::Quaternionf EulerDegreesToQuaternion(const Math::Vector3f& Degrees) noexcept
{
    const float HalfX = Degrees.Values[0] * DegToRad * 0.5f;
    const float HalfY = Degrees.Values[1] * DegToRad * 0.5f;
    const float HalfZ = Degrees.Values[2] * DegToRad * 0.5f;

    const float Cx = std::cos(HalfX);
    const float Sx = std::sin(HalfX);
    const float Cy = std::cos(HalfY);
    const float Sy = std::sin(HalfY);
    const float Cz = std::cos(HalfZ);
    const float Sz = std::sin(HalfZ);

    Math::Quaternionf Result;
    Result.w = Cx * Cy * Cz + Sx * Sy * Sz;
    Result.x = Sx * Cy * Cz - Cx * Sy * Sz;
    Result.y = Cx * Sy * Cz + Sx * Cy * Sz;
    Result.z = Cx * Cy * Sz - Sx * Sy * Cz;
    return Result;
}

const char* GetAssetTypeLabel(const FAssetTypeId Type) noexcept
{
    if (Type == GetAssetTypeId<FMeshAsset>()) return "Mesh";
    if (Type == GetAssetTypeId<FMaterialAsset>()) return "Material";
    if (Type == GetAssetTypeId<FCpuTextureAsset>()) return "Texture";
    return "Asset";
}

const char* GetLogLevelLabel(const LogLevel Level) noexcept
{
    switch (Level)
    {
    case LogLevel::Trace: return "TRACE";
    case LogLevel::Info: return "INFO";
    case LogLevel::Warn: return "WARN";
    case LogLevel::Error: return "ERROR";
    case LogLevel::Fatal: return "FATAL";
    }
    return "INFO";
}

ImVec4 GetLogLevelColor(const LogLevel Level) noexcept
{
    switch (Level)
    {
    case LogLevel::Trace: return ImVec4(0.60f, 0.62f, 0.66f, 1.0f);
    case LogLevel::Info: return ImVec4(0.84f, 0.87f, 0.91f, 1.0f);
    case LogLevel::Warn: return ImVec4(0.96f, 0.78f, 0.30f, 1.0f);
    case LogLevel::Error: return ImVec4(0.95f, 0.38f, 0.36f, 1.0f);
    case LogLevel::Fatal: return ImVec4(1.00f, 0.24f, 0.32f, 1.0f);
    }
    return ImVec4(0.84f, 0.87f, 0.91f, 1.0f);
}

void ApplyLimitlessDarkTheme() noexcept
{
    ImGui::StyleColorsDark();
    ImGuiStyle& Style = ImGui::GetStyle();
    Style.WindowRounding = 4.0f;
    Style.ChildRounding = 3.0f;
    Style.FrameRounding = 3.0f;
    Style.PopupRounding = 4.0f;
    Style.ScrollbarRounding = 6.0f;
    Style.GrabRounding = 3.0f;
    Style.TabRounding = 4.0f;
    Style.WindowBorderSize = 1.0f;
    Style.FrameBorderSize = 0.0f;
    Style.WindowPadding = ImVec2(8.0f, 8.0f);
    Style.FramePadding = ImVec2(6.0f, 4.0f);
    Style.ItemSpacing = ImVec2(8.0f, 5.0f);

    ImVec4* const C = Style.Colors;
    C[ImGuiCol_Text] = ImVec4(0.90f, 0.92f, 0.95f, 1.00f);
    C[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.54f, 0.60f, 1.00f);
    C[ImGuiCol_WindowBg] = ImVec4(0.11f, 0.12f, 0.14f, 1.00f);
    C[ImGuiCol_ChildBg] = ImVec4(0.09f, 0.10f, 0.12f, 1.00f);
    C[ImGuiCol_PopupBg] = ImVec4(0.12f, 0.13f, 0.16f, 0.98f);
    C[ImGuiCol_Border] = ImVec4(0.22f, 0.24f, 0.29f, 1.00f);
    C[ImGuiCol_FrameBg] = ImVec4(0.16f, 0.18f, 0.22f, 1.00f);
    C[ImGuiCol_FrameBgHovered] = ImVec4(0.21f, 0.24f, 0.30f, 1.00f);
    C[ImGuiCol_FrameBgActive] = ImVec4(0.25f, 0.29f, 0.36f, 1.00f);
    C[ImGuiCol_TitleBg] = ImVec4(0.09f, 0.10f, 0.12f, 1.00f);
    C[ImGuiCol_TitleBgActive] = ImVec4(0.13f, 0.15f, 0.19f, 1.00f);
    C[ImGuiCol_MenuBarBg] = ImVec4(0.10f, 0.11f, 0.13f, 1.00f);
    C[ImGuiCol_Header] = ImVec4(0.19f, 0.24f, 0.34f, 1.00f);
    C[ImGuiCol_HeaderHovered] = ImVec4(0.24f, 0.32f, 0.46f, 1.00f);
    C[ImGuiCol_HeaderActive] = ImVec4(0.27f, 0.38f, 0.56f, 1.00f);
    C[ImGuiCol_Button] = ImVec4(0.18f, 0.21f, 0.26f, 1.00f);
    C[ImGuiCol_ButtonHovered] = ImVec4(0.24f, 0.31f, 0.44f, 1.00f);
    C[ImGuiCol_ButtonActive] = ImVec4(0.23f, 0.48f, 0.98f, 1.00f);
    C[ImGuiCol_CheckMark] = ImVec4(0.32f, 0.60f, 1.00f, 1.00f);
    C[ImGuiCol_SliderGrab] = ImVec4(0.30f, 0.56f, 0.96f, 1.00f);
    C[ImGuiCol_SliderGrabActive] = ImVec4(0.42f, 0.67f, 1.00f, 1.00f);
    C[ImGuiCol_Tab] = ImVec4(0.12f, 0.13f, 0.16f, 1.00f);
    C[ImGuiCol_TabHovered] = ImVec4(0.22f, 0.30f, 0.45f, 1.00f);
    C[ImGuiCol_TabSelected] = ImVec4(0.18f, 0.23f, 0.34f, 1.00f);
    C[ImGuiCol_TabDimmed] = ImVec4(0.10f, 0.11f, 0.13f, 1.00f);
    C[ImGuiCol_TabDimmedSelected] = ImVec4(0.14f, 0.16f, 0.21f, 1.00f);
    C[ImGuiCol_DockingPreview] = ImVec4(0.23f, 0.48f, 0.98f, 0.55f);
}

class FEditorApplication final : public IApplication
{
public:
    FEditorApplication() noexcept = default;
    ~FEditorApplication() override { Shutdown(); }

    void RegisterModules(FRuntimeModuleRegistry& Registry) override
    {
        FRuntimeModuleDescriptor WindowDesc;
        WindowDesc.Name = "Editor.Window";
        WindowDesc.Context = this;
        WindowDesc.Startup = &FEditorApplication::StartupWindowThunk;
        WindowDesc.Shutdown = &FEditorApplication::ShutdownWindowThunk;
        static_cast<void>(Registry.RegisterModule(WindowDesc));

        const StringView RenderDeps[] = {"Editor.Window"};
        FRuntimeModuleDescriptor RenderDesc;
        RenderDesc.Name = "Editor.Runtime";
        RenderDesc.Dependencies = Span<const StringView>(RenderDeps);
        RenderDesc.Context = this;
        RenderDesc.Startup = &FEditorApplication::StartupRuntimeThunk;
        RenderDesc.Shutdown = &FEditorApplication::ShutdownRuntimeThunk;
        static_cast<void>(Registry.RegisterModule(RenderDesc));
    }

    bool Initialize() override
    {
        LE_LOG(LogEditorView, Info, "Limitless Editor initialized. Entering main loop...");
        return true;
    }

    EApplicationTickResult Tick(const FApplicationTickContext& Context) override
    {
        switch (Context.Phase)
        {
        case EApplicationFramePhase::ProcessPlatformEvents:
            return ProcessPlatformEvents(Context.DeltaSeconds);
        case EApplicationFramePhase::Update:
            return Update(Context);
        case EApplicationFramePhase::Render:
            return Render();
        }
        return EApplicationTickResult::Exit;
    }

    void Shutdown() noexcept override
    {
        if (bShutdown)
        {
            return;
        }
        bShutdown = true;
        ShutdownRuntime();
        ShutdownWindow();
        LE_LOG(LogEditorView, Info, "Limitless Editor shutdown complete.");
    }

private:
    static bool StartupWindowThunk(void* Ctx) noexcept { return static_cast<FEditorApplication*>(Ctx)->StartupWindow(); }
    static void ShutdownWindowThunk(void* Ctx) noexcept { static_cast<FEditorApplication*>(Ctx)->ShutdownWindow(); }
    static bool StartupRuntimeThunk(void* Ctx) noexcept { return static_cast<FEditorApplication*>(Ctx)->StartupRuntime(); }
    static void ShutdownRuntimeThunk(void* Ctx) noexcept { static_cast<FEditorApplication*>(Ctx)->ShutdownRuntime(); }

    bool StartupWindow() noexcept
    {
        static_cast<void>(Session.InitializeLogBuffer());
        LE_LOG(LogEditorView, Info, "=== Limitless Editor (Stage 2B) ===");

        FPlatformWindowDesc WindowDesc;
        WindowDesc.Width = DefaultEditorWidth;
        WindowDesc.Height = DefaultEditorHeight;
        WindowDesc.Title = "Limitless Editor";
        WindowDesc.bEnableInput = true;
        WindowDesc.bAutoCaptureRightButton = false;
        Window = CreatePlatformWindow(WindowDesc);
        if (!Window)
        {
            LE_LOG(LogEditorView, Error, "Failed to create Editor platform window.");
            return false;
        }
        return true;
    }

    void ShutdownWindow() noexcept
    {
        if (bWindowShutdown)
        {
            return;
        }
        bWindowShutdown = true;
        Window.Reset();
        PlatformEvents.Clear();
        Input.Reset();
        Session.ShutdownLogBuffer();
    }

    bool StartupRuntime() noexcept
    {
        if (!Window)
        {
            return false;
        }

        const String ExecutableDir = GetEditorExecutableDirectory();
        if (ExecutableDir.IsEmpty())
        {
            LE_LOG(LogEditorView, Error, "Could not locate Editor executable directory.");
            return false;
        }
        if (!ShaderBundle.Load(ExecutableDir.View()))
        {
            return false;
        }

        Device = RHI::CreateDevice();
        if (Device == nullptr)
        {
            LE_LOG(LogEditorView, Error, "Failed to create RHI Device for Editor.");
            return false;
        }

        const FPlatformWindowSize Size = Window->GetSize();
        const uint32 InitW = Size.Width > 0 ? Size.Width : DefaultEditorWidth;
        const uint32 InitH = Size.Height > 0 ? Size.Height : DefaultEditorHeight;

        FRHISwapchainDesc SwapchainDesc;
        SwapchainDesc.Surface = Window->GetSurface();
        SwapchainDesc.Width = InitW;
        SwapchainDesc.Height = InitH;
        SwapchainDesc.BackBufferFormat = EditorBackBufferFormat;
        SwapchainDesc.bEnableVsync = true;
        Swapchain = Device->CreateSwapchain(SwapchainDesc);
        if (Swapchain == nullptr)
        {
            LE_LOG(LogEditorView, Error, "Failed to create Editor swapchain.");
            return false;
        }

        const FSceneRenderTargetDesc InitialTarget = GetBackBufferTarget(*Swapchain, {InitW, InitH});
        if (!Renderer.Initialize(*Device, ShaderBundle.GetShaders(), InitialTarget))
        {
            LE_LOG(LogEditorView, Error, "Failed to initialize Editor SceneRenderer.");
            return false;
        }

        if (!FrameScheduler.Initialize(Device))
        {
            LE_LOG(LogEditorView, Error, "Failed to initialize Editor frame scheduler.");
            return false;
        }

        IMGUI_CHECKVERSION();
        ImGuiCtx = ImGui::CreateContext();
        if (ImGuiCtx == nullptr)
        {
            LE_LOG(LogEditorView, Error, "Failed to create ImGui context.");
            return false;
        }
        ImGui::SetCurrentContext(ImGuiCtx);
        ImGuiIO& IO = ImGui::GetIO();
        IO.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        IO.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        IO.ConfigWindowsMoveFromTitleBarOnly = true;
        IO.IniFilename = nullptr;
        ApplyLimitlessDarkTheme();

        if (!CanvasTranslator.UploadFontAtlas(*Device))
        {
            return false;
        }

        if (!Session.Startup(ExecutableDir.View(), FrameScheduler, Renderer))
        {
            LE_LOG(LogEditorView, Error, "EditorSession startup failed.");
            return false;
        }

        CachedWindowSize = {InitialTarget.Width, InitialTarget.Height};
        DesiredViewportWidth = InitialTarget.Width;
        DesiredViewportHeight = InitialTarget.Height;
        bCanRender = true;
        return true;
    }

    void ShutdownRuntime() noexcept
    {
        if (bRuntimeShutdown)
        {
            return;
        }
        bRuntimeShutdown = true;

        if (bViewportNavigating && Window)
        {
            Window->SetMouseCapture(false);
            bViewportNavigating = false;
        }
        FrameScheduler.Shutdown();
        Session.Shutdown();
        Renderer.Shutdown();
        CanvasTranslator.Shutdown();
        if (ImGuiCtx != nullptr)
        {
            ImGui::DestroyContext(ImGuiCtx);
            ImGuiCtx = nullptr;
        }
        ShaderBundle = FEditorShaderBundle{};
        RHI::DestroyResource(Swapchain);
        Swapchain = nullptr;
        RHI::DestroyResource(Device);
        Device = nullptr;
    }

    EApplicationTickResult ProcessPlatformEvents(double DeltaSeconds)
    {
        Input.BeginFrame();
        if (ImGuiCtx != nullptr)
        {
            const FPlatformWindowSize Size = Window->GetSize();
            ImGuiBridge.BeginFrame(Size.Width, Size.Height, DeltaSeconds);
        }

        Window->PumpEvents(PlatformEvents);
        FPlatformEvent Event;
        while (PlatformEvents.Poll(Event))
        {
            Input.Apply(Window->GetId(), Event);
            if (ImGuiCtx != nullptr)
            {
                ImGuiBridge.ProcessEvent(Window->GetId(), Event);
            }
            if (Event.WindowId == Window->GetId() && Event.Type == EPlatformEventType::CloseRequested)
            {
                return EApplicationTickResult::Exit;
            }
            if (Event.WindowId == Window->GetId() &&
                (Event.Type == EPlatformEventType::InputCanceled ||
                 (Event.Type == EPlatformEventType::FocusChanged && !Event.bFocused)))
            {
                if (bViewportNavigating)
                {
                    Window->SetMouseCapture(false);
                    bViewportNavigating = false;
                }
                Session.GetViewportInteraction().CancelDrag();
                bPendingViewportPick = false;
            }
        }
        return (Window->IsCloseRequested() || bExitRequested) ? EApplicationTickResult::Exit : EApplicationTickResult::Continue;
    }

    EApplicationTickResult Update(const FApplicationTickContext& Context)
    {
        LastDeltaSeconds = Context.DeltaSeconds;
        if (Context.DeltaSeconds > 1e-6 && Math::IsFinite(Context.DeltaSeconds))
        {
            const float InstantFps = static_cast<float>(1.0 / Context.DeltaSeconds);
            SmoothedFps = SmoothedFps <= 0.0f ? InstantFps : (SmoothedFps * 0.9f + InstantFps * 0.1f);
            SmoothedFrameMs = SmoothedFrameMs <= 0.0f ? static_cast<float>(Context.DeltaSeconds * 1000.0)
                                                      : (SmoothedFrameMs * 0.9f + static_cast<float>(Context.DeltaSeconds * 1000.0) * 0.1f);
        }

        if (bPreviousFramePresented)
        {
            bPreviousFramePresented = false;
            Session.ConfirmFramePresented();
        }

        // Handle right-mouse capture transitions for Viewport navigation.
        if (ImGuiBridge.WasRightMousePressed() && bViewportHovered)
        {
            Session.GetViewportInteraction().CancelDrag();
            bPendingViewportPick = false;
            Window->SetMouseCapture(true);
            bViewportNavigating = true;
        }
        if ((ImGuiBridge.WasRightMouseReleased() || !ImGuiBridge.IsRightMouseDown()) && bViewportNavigating)
        {
            Window->SetMouseCapture(false);
            bViewportNavigating = false;
        }

        const ImGuiIO& IO = ImGui::GetIO();
        // Capture global shortcuts before any scene reload resets input.
        const bool bReloadShortcut = Input.GetFrame().WasKeyPressed(EPlatformKey::F5);
        const bool bRefreshShortcut = Input.GetFrame().WasKeyPressed(EPlatformKey::F6);
        const bool bShaderShortcut = Input.GetFrame().WasKeyPressed(EPlatformKey::F7);
        const bool bSaveShortcut = ImGuiBridge.WasCtrlSPressed();
        const bool bUndoShortcut = !IO.WantTextInput && ImGuiBridge.WasCtrlZPressed();
        const bool bRedoShortcut = !IO.WantTextInput && ImGuiBridge.WasCtrlYPressed();

        if (!IO.WantTextInput && !bViewportNavigating && !ImGuiBridge.IsCtrlDown() && !ImGuiBridge.IsAltDown())
        {
            FEditorViewportInteraction& Interaction = Session.GetViewportInteraction();
            if (ImGuiBridge.WasQPressed())
            {
                Interaction.SetMode(EEditorGizmoMode::Select);
            }
            else if (ImGuiBridge.WasWPressed())
            {
                Interaction.SetMode(EEditorGizmoMode::Translate);
            }
            else if (ImGuiBridge.WasEPressed())
            {
                Interaction.SetMode(EEditorGizmoMode::Rotate);
            }
            else if (ImGuiBridge.WasRPressed())
            {
                Interaction.SetMode(EEditorGizmoMode::Scale);
            }
            else if (ImGuiBridge.WasFPressed())
            {
                static_cast<void>(Session.FocusSelectedEntity());
            }
        }

        if (bPendingSampleSwitch)
        {
            bPendingSampleSwitch = false;
            Session.GetViewportInteraction().CancelDrag();
            bPendingViewportPick = false;
            if (Session.OpenSample(PendingSample, FrameScheduler, Renderer))
            {
                Input.ResetKeysAndMotion();
            }
        }
        if (bPendingReload || bReloadShortcut)
        {
            bPendingReload = false;
            Session.GetViewportInteraction().CancelDrag();
            bPendingViewportPick = false;
            if (Session.ReloadActiveScene(FrameScheduler, Renderer))
            {
                Input.ResetKeysAndMotion();
            }
        }
        if (bPendingRefresh || bRefreshShortcut)
        {
            bPendingRefresh = false;
            Session.GetViewportInteraction().CancelDrag();
            bPendingViewportPick = false;
            static_cast<void>(Session.RefreshPublishedGeneration(FrameScheduler, Renderer));
        }
        if (bPendingUndo || bUndoShortcut)
        {
            bPendingUndo = false;
            Session.GetViewportInteraction().CancelDrag();
            bPendingViewportPick = false;
            const StringView UndoDesc = Session.GetUndoDescription();
            String DescCopy;
            static_cast<void>(DescCopy.TryAssign(UndoDesc));
            if (Session.Undo(&FrameScheduler))
            {
                char Banner[160];
                std::snprintf(Banner, sizeof(Banner), "Undo: %s", DescCopy.IsEmpty() ? "Edit" : DescCopy.Data());
                static_cast<void>(StatusBanner.TryAssign(Banner));
                bStatusBannerError = false;
            }
        }
        if (bPendingRedo || bRedoShortcut)
        {
            bPendingRedo = false;
            Session.GetViewportInteraction().CancelDrag();
            bPendingViewportPick = false;
            const StringView RedoDesc = Session.GetRedoDescription();
            String DescCopy;
            static_cast<void>(DescCopy.TryAssign(RedoDesc));
            if (Session.Redo(&FrameScheduler))
            {
                char Banner[160];
                std::snprintf(Banner, sizeof(Banner), "Redo: %s", DescCopy.IsEmpty() ? "Edit" : DescCopy.Data());
                static_cast<void>(StatusBanner.TryAssign(Banner));
                bStatusBannerError = false;
            }
        }
        if (bPendingSave || bSaveShortcut)
        {
            bPendingSave = false;
            const FEditorSaveResult SaveRes = Session.SaveActiveScene();
            static_cast<void>(StatusBanner.TryAssign(SaveRes.Message.View()));
            bStatusBannerError = !SaveRes.bSuccess;
        }

        const bool bTriggerShaderPreview = bPendingShaderPreview || bShaderShortcut;
        bPendingShaderPreview = false;
        Session.UpdateShaderPreview(bTriggerShaderPreview, ShaderBundle.GetBaselineBasePassPixelBytes(), FrameScheduler, Renderer);

        const FWorldTickContext WorldCtx{Context.FrameIndex, Context.DeltaSeconds, Context.ElapsedSeconds};
        if (!Session.TickWorld(WorldCtx))
        {
            return EApplicationTickResult::Exit;
        }

        if (bViewportNavigating)
        {
            if (ImGuiBridge.GetWheelDeltaY() != 0.0f)
            {
                Session.GetCameraNavigation().AdjustMoveSpeedByWheel(ImGuiBridge.GetWheelDeltaY());
            }
            static_cast<void>(Session.UpdateCameraNavigation(Input.GetFrame(), Context.DeltaSeconds));
        }

        if (!UpdateRenderResources())
        {
            return EApplicationTickResult::Continue;
        }

        BuildEditorUI();
        return bExitRequested ? EApplicationTickResult::Exit : EApplicationTickResult::Continue;
    }

    bool UpdateRenderResources() noexcept
    {
        const FPlatformWindowSize WindowSize = Window->GetSize();
        if (Window->IsMinimized() || WindowSize.Width == 0 || WindowSize.Height == 0)
        {
            if (!bRenderingSuspended)
            {
                LE_LOG(LogEditorView, Info, "Editor window minimized; rendering suspended.");
                bRenderingSuspended = true;
            }
            bCanRender = false;
            FPlatformTime::SleepForMilliseconds(16);
            return false;
        }
        if (bRenderingSuspended)
        {
            LE_LOG(LogEditorView, Info, "Editor window restored; resuming rendering.");
            bRenderingSuspended = false;
        }

        const bool bResizeSwapchain = bSwapchainRecreateRequested || WindowSize.Width != CachedWindowSize.Width || WindowSize.Height != CachedWindowSize.Height;
        if (bResizeSwapchain)
        {
            FrameScheduler.WaitForAllFrames();
            LE_LOG(LogEditorView, Info, "Recreating Editor swapchain at {}x{} (scene texture uploads: {}).",
                   WindowSize.Width, WindowSize.Height, Session.GetTextureUploadCount());
            if (!Swapchain->Resize(WindowSize.Width, WindowSize.Height))
            {
                bCanRender = false;
                return false;
            }
            CachedWindowSize = WindowSize;
            bSwapchainRecreateRequested = false;
        }

        const FSceneRenderTargetDesc SwapTarget = GetBackBufferTarget(*Swapchain, CachedWindowSize);
        if (!Renderer.Resize(FrameScheduler, SwapTarget))
        {
            LE_LOG(LogEditorView, Error, "Editor swapchain target resize failed.");
        }

        const FSceneRenderTargetDesc CurrentVp = Renderer.GetViewportDesc();
        if (DesiredViewportWidth >= 64 && DesiredViewportHeight >= 64 &&
            (DesiredViewportWidth != CurrentVp.Width || DesiredViewportHeight != CurrentVp.Height))
        {
            if (Renderer.ResizeViewport(FrameScheduler, DesiredViewportWidth, DesiredViewportHeight))
            {
                LE_LOG(LogEditorView, Info, "Resized Editor viewport to {}x{} (scene texture uploads: {}).",
                       DesiredViewportWidth, DesiredViewportHeight, Session.GetTextureUploadCount());
            }
        }

        bCanRender = Renderer.GetTargetDesc().Format == SwapTarget.Format;
        return bCanRender;
    }

    void BuildEditorUI() noexcept
    {
        ImGui::NewFrame();
        BuildDockspaceAndMenuBar();
        if (bShowViewportPanel) BuildViewportPanel();
        if (bShowOutlinerPanel) BuildOutlinerPanel();
        if (bShowInspectorPanel) BuildInspectorPanel();
        if (bShowContentPanel) BuildContentPanel();
        if (bShowConsolePanel) BuildConsolePanel();
        ImGui::Render();
        CanvasTranslator.Translate(ImGui::GetDrawData(), CanvasDrawList);
    }

    void BuildDockspaceAndMenuBar() noexcept
    {
        const ImGuiViewport* const MainVp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(MainVp->WorkPos);
        ImGui::SetNextWindowSize(MainVp->WorkSize);
        ImGui::SetNextWindowViewport(MainVp->ID);

        ImGuiWindowFlags HostFlags = ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking |
                                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
                                     ImGuiWindowFlags_NoBackground;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::Begin("LimitlessDockspaceHost", nullptr, HostFlags);
        ImGui::PopStyleVar(3);

        if (ImGui::BeginMenuBar())
        {
            if (ImGui::BeginMenu("File"))
            {
                if (ImGui::BeginMenu("Open Sample"))
                {
                    const EEditorSampleKind Samples[] = {
                        EEditorSampleKind::Lantern,
                        EEditorSampleKind::SolidGeometry,
                        EEditorSampleKind::DirectionalLight,
                        EEditorSampleKind::Demo,
                    };
                    for (const EEditorSampleKind Sample : Samples)
                    {
                        const bool bCurrent = Session.GetActiveSample() == Sample;
                        if (ImGui::MenuItem(GetEditorSampleDisplayName(Sample), nullptr, bCurrent))
                        {
                            PendingSample = Sample;
                            bPendingSampleSwitch = true;
                        }
                    }
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem("Save Scene", "Ctrl+S"))
                {
                    bPendingSave = true;
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Exit"))
                {
                    bExitRequested = true;
                }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Edit"))
            {
                char UndoLabel[128];
                if (Session.CanUndo())
                {
                    std::snprintf(UndoLabel, sizeof(UndoLabel), "Undo %.*s",
                                  static_cast<int>(Session.GetUndoDescription().Size()),
                                  Session.GetUndoDescription().Data());
                }
                else
                {
                    std::snprintf(UndoLabel, sizeof(UndoLabel), "Undo");
                }
                if (ImGui::MenuItem(UndoLabel, "Ctrl+Z", false, Session.CanUndo()))
                {
                    bPendingUndo = true;
                }

                char RedoLabel[128];
                if (Session.CanRedo())
                {
                    std::snprintf(RedoLabel, sizeof(RedoLabel), "Redo %.*s",
                                  static_cast<int>(Session.GetRedoDescription().Size()),
                                  Session.GetRedoDescription().Data());
                }
                else
                {
                    std::snprintf(RedoLabel, sizeof(RedoLabel), "Redo");
                }
                if (ImGui::MenuItem(RedoLabel, "Ctrl+Y", false, Session.CanRedo()))
                {
                    bPendingRedo = true;
                }

                ImGui::Separator();
                if (ImGui::MenuItem("Focus Selected", "F", false, Session.GetSelectedEntity().IsValid()))
                {
                    static_cast<void>(Session.FocusSelectedEntity());
                }
                if (ImGui::MenuItem("Delete Selected", nullptr, false, Session.GetSelectedEntity().IsValid()))
                {
                    static_cast<void>(Session.DeleteSelectedEntity());
                }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Tools"))
            {
                if (ImGui::MenuItem("Reload Scene", "F5"))
                {
                    bPendingReload = true;
                }
                if (ImGui::MenuItem("Refresh Published Content", "F6"))
                {
                    bPendingRefresh = true;
                }
                if (ImGui::MenuItem("Preview BasePass Shader", "F7"))
                {
                    bPendingShaderPreview = true;
                }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Window"))
            {
                ImGui::MenuItem("Viewport", nullptr, &bShowViewportPanel);
                ImGui::MenuItem("Scene Outliner", nullptr, &bShowOutlinerPanel);
                ImGui::MenuItem("Inspector", nullptr, &bShowInspectorPanel);
                ImGui::MenuItem("Content / Assets", nullptr, &bShowContentPanel);
                ImGui::MenuItem("Console", nullptr, &bShowConsolePanel);
                ImGui::EndMenu();
            }

            ImGui::Separator();
            const char* const DirtyMark = Session.IsSceneDirty() ? "*" : "";
            ImGui::TextDisabled("Sample: %s%s", GetEditorSampleDisplayName(Session.GetActiveSample()), DirtyMark);
            if (!StatusBanner.IsEmpty())
            {
                ImGui::Separator();
                ImGui::TextColored(bStatusBannerError ? ImVec4(0.95f, 0.38f, 0.36f, 1.0f) : ImVec4(0.42f, 0.85f, 0.56f, 1.0f),
                                   "%s", StatusBanner.Data());
            }
            ImGui::EndMenuBar();
        }

        const ImGuiID DockspaceId = ImGui::GetID("LimitlessMainDockspace");
        ImGui::DockSpace(DockspaceId, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_PassthruCentralNode);

        if (!bDockLayoutBuilt)
        {
            bDockLayoutBuilt = true;
            ImGui::DockBuilderRemoveNode(DockspaceId);
            ImGui::DockBuilderAddNode(DockspaceId, ImGuiDockNodeFlags_DockSpace);
            ImGui::DockBuilderSetNodeSize(DockspaceId, MainVp->WorkSize);

            ImGuiID DockMain = DockspaceId;
            ImGuiID DockLeft = ImGui::DockBuilderSplitNode(DockMain, ImGuiDir_Left, 0.19f, nullptr, &DockMain);
            ImGuiID DockRight = ImGui::DockBuilderSplitNode(DockMain, ImGuiDir_Right, 0.27f, nullptr, &DockMain);
            ImGuiID DockBottom = ImGui::DockBuilderSplitNode(DockMain, ImGuiDir_Down, 0.25f, nullptr, &DockMain);

            ImGui::DockBuilderDockWindow("Scene Outliner", DockLeft);
            ImGui::DockBuilderDockWindow("Inspector", DockRight);
            ImGui::DockBuilderDockWindow("Content / Assets", DockBottom);
            ImGui::DockBuilderDockWindow("Console", DockBottom);
            ImGui::DockBuilderDockWindow("Viewport", DockMain);
            ImGui::DockBuilderFinish(DockspaceId);
        }

        ImGui::End();
    }

    void BuildViewportPanel() noexcept
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        const bool bVisible = ImGui::Begin("Viewport", &bShowViewportPanel, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();

        bViewportHovered = false;
        bViewportFocused = false;
        if (bVisible)
        {
            bViewportHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            bViewportFocused = ImGui::IsWindowFocused();

            const ImVec2 Avail = ImGui::GetContentRegionAvail();
            if (Avail.x >= 64.0f && Avail.y >= 64.0f)
            {
                DesiredViewportWidth = static_cast<uint32>(Avail.x);
                DesiredViewportHeight = static_cast<uint32>(Avail.y);
            }

            FRHITextureView* const ViewportView = Renderer.GetViewportTextureView();
            const ImVec2 ImageTopLeft = ImGui::GetCursorScreenPos();
            if (ViewportView != nullptr && Avail.x > 1.0f && Avail.y > 1.0f)
            {
                const ImTextureID TexId = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(ViewportView));
                ImGui::Image(TexId, Avail);
            }

            // Top-left FPS / resolution / speed overlay
            const FSceneRenderTargetDesc VpDesc = Renderer.GetViewportDesc();
            ImDrawList* const DrawList = ImGui::GetWindowDrawList();
            char OverlayText[160];
            std::snprintf(OverlayText, sizeof(OverlayText), "%.1f FPS (%.2f ms) | %ux%u | Speed %.2f m/s | RMB+WASD+Wheel",
                          SmoothedFps, SmoothedFrameMs, VpDesc.Width, VpDesc.Height,
                          Session.GetCameraNavigation().GetMoveSpeed());
            const ImVec2 TextSize = ImGui::CalcTextSize(OverlayText);
            const ImVec2 BoxMin(ImageTopLeft.x + 10.0f, ImageTopLeft.y + 10.0f);
            const ImVec2 BoxMax(BoxMin.x + TextSize.x + 14.0f, BoxMin.y + TextSize.y + 8.0f);
            DrawList->AddRectFilled(BoxMin, BoxMax, IM_COL32(14, 16, 20, 190), 4.0f);
            DrawList->AddText(ImVec2(BoxMin.x + 7.0f, BoxMin.y + 4.0f), IM_COL32(230, 236, 245, 255), OverlayText);

            // Floating Viewport Gizmo & Edit Toolbar (top-left below FPS badge)
            FEditorViewportInteraction& Interaction = Session.GetViewportInteraction();
            const ImVec2 ToolbarPos(ImageTopLeft.x + 10.0f, BoxMax.y + 6.0f);
            ImGui::SetCursorScreenPos(ToolbarPos);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.06f, 0.07f, 0.09f, 0.82f));
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 4.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 4.0f));
            bool bToolbarHovered = false;
            if (ImGui::BeginChild("ViewportToolbar", ImVec2(0.0f, 0.0f),
                                  ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
            {
                auto DrawModeButton = [&](const char* Label, const EEditorGizmoMode TargetMode) {
                    const bool bActive = Interaction.GetMode() == TargetMode;
                    if (bActive)
                    {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.23f, 0.48f, 0.98f, 1.0f));
                    }
                    if (ImGui::SmallButton(Label))
                    {
                        Interaction.SetMode(TargetMode);
                    }
                    if (bActive)
                    {
                        ImGui::PopStyleColor();
                    }
                };

                DrawModeButton("Select (Q)", EEditorGizmoMode::Select);
                ImGui::SameLine();
                DrawModeButton("Move (W)", EEditorGizmoMode::Translate);
                ImGui::SameLine();
                DrawModeButton("Rotate (E)", EEditorGizmoMode::Rotate);
                ImGui::SameLine();
                DrawModeButton("Scale (R)", EEditorGizmoMode::Scale);
                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();
                const bool bLocalSpace = Interaction.GetSpace() == EEditorGizmoSpace::Local;
                if (ImGui::SmallButton(bLocalSpace ? "Local" : "World"))
                {
                    Interaction.SetSpace(bLocalSpace ? EEditorGizmoSpace::World : EEditorGizmoSpace::Local);
                }
                ImGui::SameLine();
                const bool bGridOn = Interaction.IsGridVisible();
                if (bGridOn)
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.36f, 0.56f, 1.0f));
                }
                if (ImGui::SmallButton("Grid"))
                {
                    Interaction.SetGridVisible(!bGridOn);
                }
                if (bGridOn)
                {
                    ImGui::PopStyleColor();
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(!Session.GetSelectedEntity().IsValid());
                if (ImGui::SmallButton("Focus (F)"))
                {
                    static_cast<void>(Session.FocusSelectedEntity());
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();
                ImGui::BeginDisabled(!Session.CanUndo());
                if (ImGui::SmallButton("Undo"))
                {
                    bPendingUndo = true;
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled(!Session.CanRedo());
                if (ImGui::SmallButton("Redo"))
                {
                    bPendingRedo = true;
                }
                ImGui::EndDisabled();

                bToolbarHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            }
            ImGui::EndChild();
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor();

            // 3D Viewport Picking & Engine-Native 3D Transform Gizmo interaction
            const FScene* const Scene = Session.GetScene();
            FEditorViewportCameraState CamState;
            if (Scene != nullptr && Avail.x > 1.0f && Avail.y > 1.0f &&
                Session.BuildViewportCameraState(VpDesc.Width, VpDesc.Height, CamState))
            {
                const float MouseX = ImGuiBridge.GetMouseX();
                const float MouseY = ImGuiBridge.GetMouseY();
                const float ScaleX = static_cast<float>(VpDesc.Width) / Avail.x;
                const float ScaleY = static_cast<float>(VpDesc.Height) / Avail.y;
                const float LocalX = (MouseX - ImageTopLeft.x) * ScaleX;
                const float LocalY = (MouseY - ImageTopLeft.y) * ScaleY;
                const bool bInImage = MouseX >= ImageTopLeft.x && MouseX < ImageTopLeft.x + Avail.x &&
                                      MouseY >= ImageTopLeft.y && MouseY < ImageTopLeft.y + Avail.y &&
                                      !bToolbarHovered;
                const FSceneEntityId SelectedId = Session.GetSelectedEntity();

                if (Interaction.IsDragging())
                {
                    FTransform UpdatedLocal;
                    if (Interaction.UpdateDrag(*Scene, SelectedId, CamState, LocalX, LocalY, UpdatedLocal))
                    {
                        static_cast<void>(Session.SetEntityTransform(SelectedId, UpdatedLocal));
                    }
                    if (ImGuiBridge.WasLeftMouseReleased() || !ImGuiBridge.IsLeftMouseDown())
                    {
                        FSceneEntityId DragId;
                        FTransform BeforeT, AfterT;
                        if (Interaction.EndDrag(DragId, BeforeT, AfterT))
                        {
                            const char* Desc = "Gizmo Transform";
                            if (Interaction.GetMode() == EEditorGizmoMode::Translate) Desc = "Gizmo Translate";
                            else if (Interaction.GetMode() == EEditorGizmoMode::Rotate) Desc = "Gizmo Rotate";
                            else if (Interaction.GetMode() == EEditorGizmoMode::Scale) Desc = "Gizmo Scale";
                            Session.RecordTransformChange(DragId, BeforeT, AfterT, Desc);
                        }
                    }
                }
                else if (bPendingViewportPick)
                {
                    if (ImGuiBridge.WasLeftMouseReleased() || !ImGuiBridge.IsLeftMouseDown())
                    {
                        bPendingViewportPick = false;
                        const float Dx = MouseX - PickPressMouseX;
                        const float Dy = MouseY - PickPressMouseY;
                        if ((Dx * Dx + Dy * Dy) <= 36.0f && bInImage)
                        {
                            FSceneEntityId PickedId;
                            if (FEditorViewportInteraction::TryPickEntity(*Scene, Session.GetAssetRegistry(), CamState, LocalX, LocalY, PickedId))
                            {
                                Session.SelectEntity(PickedId);
                            }
                            else
                            {
                                Session.ClearSelection();
                            }
                        }
                    }
                }
                else if (bViewportHovered && bInImage && !bViewportNavigating)
                {
                    Interaction.UpdateHover(*Scene, SelectedId, CamState, LocalX, LocalY);
                    if (ImGuiBridge.WasLeftMousePressed())
                    {
                        if (!Interaction.BeginDrag(*Scene, SelectedId, CamState, LocalX, LocalY))
                        {
                            bPendingViewportPick = true;
                            PickPressMouseX = MouseX;
                            PickPressMouseY = MouseY;
                        }
                    }
                }
                else
                {
                    Interaction.UpdateHover(*Scene, SelectedId, CamState, -10000.0f, -10000.0f);
                }
            }
        }
        ImGui::End();
    }

    void DrawEntityTreeNode(const FScene& Scene, FEntity Entity, FSceneEntityId EntityId) noexcept
    {
        const FWorld& World = Scene.GetWorld();
        const auto AllEntities = Scene.GetEntities();
        const auto AllIds = Scene.GetEntityIds();

        bool bHasChildren = false;
        for (std::size_t Index = 0; Index < AllEntities.Size(); ++Index)
        {
            FEntity Parent;
            if (World.IsAlive(AllEntities[Index]) && World.TryGetTransformParent(AllEntities[Index], Parent) && Parent == Entity)
            {
                bHasChildren = true;
                break;
            }
        }

        const char* Tag = "Entity";
        const char* DebugName = nullptr;
        if (const auto* Meshes = World.GetMeshComponents())
        {
            if (const auto* Comp = World.GetComponent(*Meshes, Entity))
            {
                Tag = "Mesh";
                if (!Comp->DebugName.IsEmpty()) DebugName = Comp->DebugName.Data();
            }
        }
        if (const auto* Cameras = World.GetCameraComponents())
        {
            if (const auto* Comp = World.GetComponent(*Cameras, Entity))
            {
                Tag = "Camera";
                if (!Comp->DebugName.IsEmpty()) DebugName = Comp->DebugName.Data();
            }
        }
        if (const auto* Lights = World.GetDirectionalLightComponents())
        {
            if (World.GetComponent(*Lights, Entity) != nullptr)
            {
                Tag = "DirectionalLight";
            }
        }
        if (const auto* SkyAtmos = World.GetSkyAtmosphereComponents())
        {
            if (World.GetComponent(*SkyAtmos, Entity) != nullptr)
            {
                Tag = "SkyAtmosphere";
            }
        }
        if (const auto* SkyLights = World.GetSkyLightComponents())
        {
            if (World.GetComponent(*SkyLights, Entity) != nullptr)
            {
                Tag = "SkyLight";
            }
        }

        const String IdText = EntityId.ToString();
        char Label[256];
        if (DebugName != nullptr)
        {
            std::snprintf(Label, sizeof(Label), "[%s] %s##%s", Tag, DebugName, IdText.Data());
        }
        else
        {
            std::snprintf(Label, sizeof(Label), "[%s] %.8s##%s", Tag, IdText.Data(), IdText.Data());
        }

        ImGuiTreeNodeFlags Flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
        if (!bHasChildren)
        {
            Flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        }
        if (Session.GetSelectedEntity() == EntityId)
        {
            Flags |= ImGuiTreeNodeFlags_Selected;
        }

        const bool bOpened = ImGui::TreeNodeEx(Label, Flags);
        if (ImGui::IsItemClicked())
        {
            Session.SelectEntity(EntityId);
        }

        if (bHasChildren && bOpened)
        {
            for (std::size_t Index = 0; Index < AllEntities.Size(); ++Index)
            {
                FEntity Parent;
                if (World.IsAlive(AllEntities[Index]) && World.TryGetTransformParent(AllEntities[Index], Parent) && Parent == Entity)
                {
                    DrawEntityTreeNode(Scene, AllEntities[Index], AllIds[Index]);
                }
            }
            ImGui::TreePop();
        }
    }

    void BuildOutlinerPanel() noexcept
    {
        if (ImGui::Begin("Scene Outliner", &bShowOutlinerPanel))
        {
            if (ImGui::Button("+ Create Empty"))
            {
                static_cast<void>(Session.CreateEmptyEntity());
            }
            ImGui::SameLine();
            const bool bHasSelection = Session.GetSelectedEntity().IsValid();
            ImGui::BeginDisabled(!bHasSelection);
            if (ImGui::Button("Delete Selected"))
            {
                static_cast<void>(Session.DeleteSelectedEntity());
            }
            ImGui::EndDisabled();
            ImGui::Separator();

            if (const FScene* const Scene = Session.GetScene())
            {
                const FWorld& World = Scene->GetWorld();
                const auto Entities = Scene->GetEntities();
                const auto Ids = Scene->GetEntityIds();
                for (std::size_t Index = 0; Index < Entities.Size(); ++Index)
                {
                    if (!World.IsAlive(Entities[Index]))
                    {
                        continue;
                    }
                    FEntity Parent;
                    if (!World.TryGetTransformParent(Entities[Index], Parent) || !World.IsAlive(Parent))
                    {
                        DrawEntityTreeNode(*Scene, Entities[Index], Ids[Index]);
                    }
                }
            }
            else
            {
                ImGui::TextDisabled("No active scene.");
            }
        }
        ImGui::End();
    }

    void BuildInspectorPanel() noexcept
    {
        if (ImGui::Begin("Inspector", &bShowInspectorPanel))
        {
            const FScene* const Scene = Session.GetScene();
            const FSceneEntityId SelectedId = Session.GetSelectedEntity();
            FEntity Entity;
            if (Scene == nullptr || !SelectedId.IsValid() || !Scene->TryFindEntity(SelectedId, Entity) || !Scene->GetWorld().IsAlive(Entity))
            {
                ImGui::TextDisabled("Select an entity in the Scene Outliner.");
                ImGui::End();
                return;
            }

            if (InspectorEditEntity != SelectedId)
            {
                InspectorEditEntity = SelectedId;
                bEditingTransform = false;
                bEditingLight = false;
                bEditingCamera = false;
                bEditingSkyAtmosphere = false;
                bEditingSkyLight = false;
                bEditingMaterial = false;
            }

            const FWorld& World = Scene->GetWorld();
            const String IdStr = SelectedId.ToString();
            ImGui::Text("Entity UUID");
            ImGui::TextDisabled("%s", IdStr.Data());
            ImGui::Separator();

            // Transform
            FTransform Transform;
            if (World.TryGetLocalTransform(Entity, Transform) && ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen))
            {
                const FTransform PreTransform = Transform;
                bool bChanged = false;
                bool bActivated = false;
                bool bDeactivated = false;

                float Pos[3] = {Transform.Translation[0], Transform.Translation[1], Transform.Translation[2]};
                if (ImGui::DragFloat3("Translation", Pos, 0.05f))
                {
                    Transform.Translation = Math::Vector3f(Pos[0], Pos[1], Pos[2]);
                    bChanged = true;
                }
                bActivated |= ImGui::IsItemActivated();
                bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                Math::Vector3f Euler = QuaternionToEulerDegrees(Transform.Rotation);
                float Rot[3] = {Euler[0], Euler[1], Euler[2]};
                if (ImGui::DragFloat3("Rotation (deg)", Rot, 0.5f))
                {
                    Transform.Rotation = EulerDegreesToQuaternion(Math::Vector3f(Rot[0], Rot[1], Rot[2]));
                    bChanged = true;
                }
                bActivated |= ImGui::IsItemActivated();
                bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                float Scale[3] = {Transform.Scale[0], Transform.Scale[1], Transform.Scale[2]};
                if (ImGui::DragFloat3("Scale", Scale, 0.02f, 0.001f, 1000.0f))
                {
                    Transform.Scale = Math::Vector3f(Scale[0], Scale[1], Scale[2]);
                    bChanged = true;
                }
                bActivated |= ImGui::IsItemActivated();
                bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                if ((bActivated || bChanged) && !bEditingTransform)
                {
                    bEditingTransform = true;
                    TransformBeforeEdit = PreTransform;
                }
                if (bChanged)
                {
                    static_cast<void>(Session.SetEntityTransform(SelectedId, Transform));
                }
                if (bEditingTransform && bDeactivated)
                {
                    Session.RecordTransformChange(SelectedId, TransformBeforeEdit, Transform, "Inspector Transform");
                    bEditingTransform = false;
                }
            }

            // Directional Light
            if (const auto* Lights = World.GetDirectionalLightComponents())
            {
                if (const auto* LightPtr = World.GetComponent(*Lights, Entity))
                {
                    if (ImGui::CollapsingHeader("Directional Light", ImGuiTreeNodeFlags_DefaultOpen))
                    {
                        const FWorldDirectionalLightComponent PreLight = *LightPtr;
                        FWorldDirectionalLightComponent Light = *LightPtr;
                        bool bChanged = false;
                        bool bActivated = false;
                        bool bDeactivated = false;

                        bChanged |= ImGui::Checkbox("Active##Light", &Light.bActive);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        float Dir[3] = {Light.Direction[0], Light.Direction[1], Light.Direction[2]};
                        if (ImGui::DragFloat3("Direction", Dir, 0.02f, -10.0f, 10.0f))
                        {
                            Light.Direction = Math::Vector3f(Dir[0], Dir[1], Dir[2]);
                            bChanged = true;
                        }
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        float Color[3] = {Light.Color[0], Light.Color[1], Light.Color[2]};
                        if (ImGui::ColorEdit3("Color##Light", Color))
                        {
                            Light.Color = Math::Vector3f(Color[0], Color[1], Color[2]);
                            bChanged = true;
                        }
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        bChanged |= ImGui::DragFloat("Intensity", &Light.Intensity, 0.05f, 0.0f, 100.0f);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        if ((bActivated || bChanged) && !bEditingLight)
                        {
                            bEditingLight = true;
                            LightBeforeEdit = PreLight;
                        }
                        if (bChanged)
                        {
                            static_cast<void>(Session.SetEntityDirectionalLight(SelectedId, Light));
                        }
                        if (bEditingLight && bDeactivated)
                        {
                            Session.RecordDirectionalLightChange(SelectedId, LightBeforeEdit, Light);
                            bEditingLight = false;
                        }
                    }
                }
            }

            // Sky Atmosphere
            if (const auto* SkyAtmos = World.GetSkyAtmosphereComponents())
            {
                if (const auto* AtmoPtr = World.GetComponent(*SkyAtmos, Entity))
                {
                    if (ImGui::CollapsingHeader("Sky Atmosphere", ImGuiTreeNodeFlags_DefaultOpen))
                    {
                        const FWorldSkyAtmosphereComponent PreAtmo = *AtmoPtr;
                        FWorldSkyAtmosphereComponent Atmo = *AtmoPtr;
                        bool bChanged = false;
                        bool bActivated = false;
                        bool bDeactivated = false;

                        bChanged |= ImGui::Checkbox("Active##SkyAtmo", &Atmo.bActive);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        bChanged |= ImGui::SliderFloat("Sky Luminance", &Atmo.SkyLuminanceFactor, 0.0f, 8.0f);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        bChanged |= ImGui::SliderFloat("Sun Disc Intensity", &Atmo.SunDiscIntensity, 0.0f, 64.0f);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        bChanged |= ImGui::SliderFloat("Mie Anisotropy", &Atmo.MieAnisotropy, -0.95f, 0.95f);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        bChanged |= ImGui::DragFloat("Atmosphere Height (km)", &Atmo.AtmosphereHeightKm, 1.0f, 1.0f, 200.0f);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        float Rayleigh[3] = {Atmo.RayleighScattering[0], Atmo.RayleighScattering[1], Atmo.RayleighScattering[2]};
                        if (ImGui::DragFloat3("Rayleigh Scattering", Rayleigh, 0.0005f, 0.0f, 1.0f, "%.5f"))
                        {
                            Atmo.RayleighScattering = Math::Vector3f(Rayleigh[0], Rayleigh[1], Rayleigh[2]);
                            bChanged = true;
                        }
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        float Mie[3] = {Atmo.MieScattering[0], Atmo.MieScattering[1], Atmo.MieScattering[2]};
                        if (ImGui::DragFloat3("Mie Scattering", Mie, 0.0005f, 0.0f, 1.0f, "%.5f"))
                        {
                            Atmo.MieScattering = Math::Vector3f(Mie[0], Mie[1], Mie[2]);
                            bChanged = true;
                        }
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        float Ground[3] = {Atmo.GroundAlbedo[0], Atmo.GroundAlbedo[1], Atmo.GroundAlbedo[2]};
                        if (ImGui::ColorEdit3("Ground Albedo", Ground))
                        {
                            Atmo.GroundAlbedo = Math::Vector3f(Ground[0], Ground[1], Ground[2]);
                            bChanged = true;
                        }
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        if ((bActivated || bChanged) && !bEditingSkyAtmosphere)
                        {
                            bEditingSkyAtmosphere = true;
                            SkyAtmosphereBeforeEdit = PreAtmo;
                        }
                        if (bChanged)
                        {
                            static_cast<void>(Session.SetEntitySkyAtmosphere(SelectedId, Atmo));
                        }
                        if (bEditingSkyAtmosphere && bDeactivated)
                        {
                            Session.RecordSkyAtmosphereChange(SelectedId, SkyAtmosphereBeforeEdit, Atmo);
                            bEditingSkyAtmosphere = false;
                        }
                    }
                }
            }

            // Sky Light (IBL)
            if (const auto* SkyLights = World.GetSkyLightComponents())
            {
                if (const auto* SkyLightPtr = World.GetComponent(*SkyLights, Entity))
                {
                    if (ImGui::CollapsingHeader("Sky Light (IBL)", ImGuiTreeNodeFlags_DefaultOpen))
                    {
                        const FWorldSkyLightComponent PreSkyLight = *SkyLightPtr;
                        FWorldSkyLightComponent SkyLight = *SkyLightPtr;
                        bool bChanged = false;
                        bool bActivated = false;
                        bool bDeactivated = false;

                        bChanged |= ImGui::Checkbox("Active##SkyLight", &SkyLight.bActive);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        const char* ModeLabels[] = {"Capture Atmosphere", "Specified Color"};
                        int ModeIndex = SkyLight.SourceMode == ESkyLightSourceMode::SpecifiedColor ? 1 : 0;
                        if (ImGui::Combo("Source Mode", &ModeIndex, ModeLabels, 2))
                        {
                            SkyLight.SourceMode = ModeIndex == 1 ? ESkyLightSourceMode::SpecifiedColor : ESkyLightSourceMode::CaptureAtmosphere;
                            bChanged = true;
                            bDeactivated = true;
                        }
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        float Tint[3] = {SkyLight.TintColor[0], SkyLight.TintColor[1], SkyLight.TintColor[2]};
                        if (ImGui::ColorEdit3("Tint Color", Tint))
                        {
                            SkyLight.TintColor = Math::Vector3f(Tint[0], Tint[1], Tint[2]);
                            bChanged = true;
                        }
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        bChanged |= ImGui::SliderFloat("Intensity##SkyLight", &SkyLight.Intensity, 0.0f, 8.0f);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        bChanged |= ImGui::SliderFloat("Lower Hemisphere", &SkyLight.LowerHemisphereLuminance, 0.0f, 1.0f);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        if ((bActivated || bChanged) && !bEditingSkyLight)
                        {
                            bEditingSkyLight = true;
                            SkyLightBeforeEdit = PreSkyLight;
                        }
                        if (bChanged)
                        {
                            static_cast<void>(Session.SetEntitySkyLight(SelectedId, SkyLight));
                        }
                        if (bEditingSkyLight && bDeactivated)
                        {
                            Session.RecordSkyLightChange(SelectedId, SkyLightBeforeEdit, SkyLight);
                            bEditingSkyLight = false;
                        }
                    }
                }
            }

            // Camera
            if (const auto* Cameras = World.GetCameraComponents())
            {
                if (const auto* CamPtr = World.GetComponent(*Cameras, Entity))
                {
                    if (ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen))
                    {
                        const FWorldCameraComponent PreCam = *CamPtr;
                        FWorldCameraComponent Cam = *CamPtr;
                        bool bChanged = false;
                        bool bActivated = false;
                        bool bDeactivated = false;

                        bChanged |= ImGui::Checkbox("Active##Cam", &Cam.bActive);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        float FovDeg = Cam.VerticalFieldOfViewRadians * RadToDeg;
                        if (ImGui::SliderFloat("Vertical FOV (deg)", &FovDeg, 15.0f, 120.0f))
                        {
                            Cam.VerticalFieldOfViewRadians = FovDeg * DegToRad;
                            bChanged = true;
                        }
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        bChanged |= ImGui::DragFloat("Near Plane", &Cam.NearPlane, 0.01f, 0.001f, 100.0f);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        bChanged |= ImGui::DragFloat("Far Plane", &Cam.FarPlane, 1.0f, Cam.NearPlane + 0.1f, 100000.0f);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        bChanged |= ImGui::InputInt("Priority", &Cam.Priority);
                        bActivated |= ImGui::IsItemActivated();
                        bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                        if ((bActivated || bChanged) && !bEditingCamera)
                        {
                            bEditingCamera = true;
                            CameraBeforeEdit = PreCam;
                        }
                        if (bChanged)
                        {
                            static_cast<void>(Session.SetEntityCamera(SelectedId, Cam));
                        }
                        if (bEditingCamera && bDeactivated)
                        {
                            Session.RecordCameraChange(SelectedId, CameraBeforeEdit, Cam);
                            bEditingCamera = false;
                        }
                    }
                }
            }

            // Mesh + Live PBR Material Factors
            FEditorMaterialView MatView;
            if (Session.TryGetEntityMaterialView(SelectedId, MatView) && MatView.bValid)
            {
                if (ImGui::CollapsingHeader("Mesh & PBR Material", ImGuiTreeNodeFlags_DefaultOpen))
                {
                    ImGui::TextDisabled("Mesh:     %s", MatView.MeshId.ToString().Data());
                    ImGui::TextDisabled("Material: %s", MatView.MaterialId.ToString().Data());
                    ImGui::Separator();

                    const FMaterialPBRFactors PreFactors = MatView.CurrentFactors;
                    FMaterialPBRFactors Factors = MatView.CurrentFactors;
                    bool bMatChanged = false;
                    bool bActivated = false;
                    bool bDeactivated = false;

                    float BaseColor[3] = {Factors.BaseColor[0], Factors.BaseColor[1], Factors.BaseColor[2]};
                    if (ImGui::ColorEdit3("BaseColor", BaseColor))
                    {
                        Factors.BaseColor = Math::Vector3f(BaseColor[0], BaseColor[1], BaseColor[2]);
                        bMatChanged = true;
                    }
                    bActivated |= ImGui::IsItemActivated();
                    bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                    bMatChanged |= ImGui::SliderFloat("Metallic", &Factors.MetallicFactor, 0.0f, 1.0f);
                    bActivated |= ImGui::IsItemActivated();
                    bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                    bMatChanged |= ImGui::SliderFloat("Roughness", &Factors.RoughnessFactor, 0.0f, 1.0f);
                    bActivated |= ImGui::IsItemActivated();
                    bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                    bMatChanged |= ImGui::SliderFloat("Normal Scale", &Factors.NormalScale, 0.0f, 4.0f);
                    bActivated |= ImGui::IsItemActivated();
                    bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                    bMatChanged |= ImGui::SliderFloat("Occlusion", &Factors.OcclusionStrength, 0.0f, 1.0f);
                    bActivated |= ImGui::IsItemActivated();
                    bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                    float Emissive[3] = {Factors.EmissiveFactor[0], Factors.EmissiveFactor[1], Factors.EmissiveFactor[2]};
                    if (ImGui::DragFloat3("Emissive", Emissive, 0.05f, 0.0f, 50.0f))
                    {
                        Factors.EmissiveFactor = Math::Vector3f(Emissive[0], Emissive[1], Emissive[2]);
                        bMatChanged = true;
                    }
                    bActivated |= ImGui::IsItemActivated();
                    bDeactivated |= ImGui::IsItemDeactivatedAfterEdit();

                    if ((bActivated || bMatChanged) && !bEditingMaterial)
                    {
                        bEditingMaterial = true;
                        MaterialBeforeEdit = PreFactors;
                    }
                    if (bMatChanged)
                    {
                        static_cast<void>(Session.UpdateEntityMaterialPBRFactors(SelectedId, Factors, &FrameScheduler));
                    }
                    if (bEditingMaterial && bDeactivated)
                    {
                        Session.RecordMaterialPBRChange(SelectedId, MaterialBeforeEdit, Factors, "Inspector Material PBR");
                        bEditingMaterial = false;
                    }
                    if (ImGui::Button("Reset to Asset Defaults"))
                    {
                        const FMaterialPBRFactors BeforeReset = MatView.CurrentFactors;
                        if (Session.ResetEntityMaterialPBRFactors(SelectedId, &FrameScheduler))
                        {
                            FEditorMaterialView AfterReset;
                            if (Session.TryGetEntityMaterialView(SelectedId, AfterReset) && AfterReset.bValid)
                            {
                                Session.RecordMaterialPBRChange(SelectedId, BeforeReset, AfterReset.CurrentFactors, "Reset Material PBR");
                            }
                            bEditingMaterial = false;
                        }
                    }
                }
            }
        }
        ImGui::End();
    }

    void BuildContentPanel() noexcept
    {
        if (ImGui::Begin("Content / Assets", &bShowContentPanel))
        {
            ImGui::Text("Active Sample: %s", GetEditorSampleDisplayName(Session.GetActiveSample()));
            ImGui::SameLine();
            if (ImGui::Button("Reload Scene (F5)")) bPendingReload = true;
            ImGui::SameLine();
            if (ImGui::Button("Refresh Generation (F6)")) bPendingRefresh = true;
            ImGui::SameLine();
            if (ImGui::Button("Preview Shader (F7)")) bPendingShaderPreview = true;

            ImGui::TextDisabled("Scene: %s", Session.GetActiveScenePath().Data());
            if (Session.GetActiveGeneration().IsValid())
            {
                ImGui::TextDisabled("Generation: %s", Session.GetActiveGeneration().ToString().Data());
            }
            ImGui::TextDisabled("GPU Texture Uploads: %zu", Session.GetTextureUploadCount());
            ImGui::Separator();

            Session.CollectCatalogItems(CachedCatalogItems);
            if (ImGui::BeginTable("CatalogTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable))
            {
                ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 80.0f);
                ImGui::TableSetupColumn("Asset Path", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("UUID", ImGuiTableColumnFlags_WidthFixed, 260.0f);
                ImGui::TableHeadersRow();
                for (std::size_t Index = 0; Index < CachedCatalogItems.Size(); ++Index)
                {
                    const FEditorCatalogItem& Item = CachedCatalogItems[Index];
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(GetAssetTypeLabel(Item.Type));
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(Item.Path.Data());
                    ImGui::TableSetColumnIndex(2);
                    const String IdStr = Item.Id.ToString();
                    ImGui::TextDisabled("%s", IdStr.Data());
                }
                ImGui::EndTable();
            }
        }
        ImGui::End();
    }

    void BuildConsolePanel() noexcept
    {
        if (ImGui::Begin("Console", &bShowConsolePanel))
        {
            ImGui::Checkbox("Trace", &bFilterTrace);
            ImGui::SameLine();
            ImGui::Checkbox("Info", &bFilterInfo);
            ImGui::SameLine();
            ImGui::Checkbox("Warn", &bFilterWarn);
            ImGui::SameLine();
            ImGui::Checkbox("Error", &bFilterError);
            ImGui::SameLine();
            ImGui::Checkbox("Auto-scroll", &bConsoleAutoScroll);
            ImGui::SameLine();
            if (ImGui::Button("Clear"))
            {
                Session.GetLogBuffer().Clear();
            }

            const FEditorShaderPreviewStatus PreviewStatus = Session.GetShaderPreviewStatus();
            if (PreviewStatus.RequestId != 0)
            {
                ImGui::SameLine();
                ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
                ImGui::SameLine();
                const bool bOk = PreviewStatus.Status.View() == StringView("presented") || PreviewStatus.Status.View() == StringView("installed");
                const ImVec4 Color = PreviewStatus.bBusy ? ImVec4(0.45f, 0.72f, 1.0f, 1.0f)
                                                         : (bOk ? ImVec4(0.42f, 0.85f, 0.56f, 1.0f) : ImVec4(0.95f, 0.38f, 0.36f, 1.0f));
                ImGui::TextColored(Color, "F7 Shader #%llu: %s (%s)",
                                   static_cast<unsigned long long>(PreviewStatus.RequestId),
                                   PreviewStatus.Status.Data(), PreviewStatus.Code.Data());
            }

            ImGui::Separator();

            const uint64 Revision = Session.GetLogBuffer().GetRevision();
            if (Revision != CachedLogRevision)
            {
                Session.GetLogBuffer().CopyRecords(CachedLogRecords);
                CachedLogRevision = Revision;
            }

            if (ImGui::BeginChild("ConsoleScrollRegion", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_HorizontalScrollbar))
            {
                for (std::size_t Index = 0; Index < CachedLogRecords.Size(); ++Index)
                {
                    const FEditorLogRecord& Rec = CachedLogRecords[Index];
                    if ((Rec.Level == LogLevel::Trace && !bFilterTrace) ||
                        (Rec.Level == LogLevel::Info && !bFilterInfo) ||
                        (Rec.Level == LogLevel::Warn && !bFilterWarn) ||
                        ((Rec.Level == LogLevel::Error || Rec.Level == LogLevel::Fatal) && !bFilterError))
                    {
                        continue;
                    }
                    ImGui::TextColored(GetLogLevelColor(Rec.Level), "[%s][%s] %s",
                                       GetLogLevelLabel(Rec.Level), Rec.Category.Data(), Rec.Message.Data());
                }
                if (bConsoleAutoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
                {
                    ImGui::SetScrollHereY(1.0f);
                }
            }
            ImGui::EndChild();
        }
        ImGui::End();
    }

    EApplicationTickResult Render()
    {
        if (!bCanRender)
        {
            return EApplicationTickResult::Continue;
        }

        uint64 RecordedShaderRequest = 0;
        auto RecordFrame = [this, &RecordedShaderRequest](FRenderFrameScope& ScheduledFrame) {
            FWorldRenderSnapshot RenderSnapshot;
            FWorldRenderSnapshotBuildReport SnapshotReport;
            const FSceneRenderTargetDesc VpDesc = Renderer.GetViewportDesc();
            if (Session.BuildRenderSnapshot(ScheduledFrame.GetFrameIndex(), VpDesc.Width, VpDesc.Height, RenderSnapshot, &SnapshotReport) != EWorldRenderSnapshotBuildResult::Success)
            {
                LE_LOG(LogEditorView, Error, "Editor World snapshot build failed: Result={} MeshIndex={}.",
                       static_cast<uint32>(SnapshotReport.Result), SnapshotReport.MeshIndex);
                return ERenderFrameRecordResult::Error;
            }

            OverlayDrawList.Clear();
            FEditorViewportCameraState CamState;
            if (const FScene* const Scene = Session.GetScene();
                Scene != nullptr && Session.BuildViewportCameraState(VpDesc.Width, VpDesc.Height, CamState))
            {
                Session.GetViewportInteraction().BuildOverlayDrawList(
                    *Scene, Session.GetAssetRegistry(), Session.GetSelectedEntity(), CamState, OverlayDrawList);
            }

            RecordedShaderRequest = Session.GetPendingShaderPreviewPresentation();
            return Renderer.RecordFrameWithCanvas(ScheduledFrame, *Swapchain, RenderSnapshot.GetRenderScene(), CanvasDrawList, &OverlayDrawList);
        };

        const FRenderFrameResult FrameResult = FrameScheduler.ExecuteFrame(Swapchain, RecordFrame);
        if (FrameResult.PresentStatus == ERHISwapchainStatus::Success)
        {
            Session.ConfirmShaderPreviewPresentation(RecordedShaderRequest);
        }
        if (FrameResult.Action == ERenderFrameAction::RecreateSwapchain)
        {
            bSwapchainRecreateRequested = true;
            return EApplicationTickResult::Continue;
        }
        if (FrameResult.Action == ERenderFrameAction::Exit)
        {
            LE_LOG(LogEditorView, Error, "Editor frame failed. Acquire={}, Submit={}, Present={}.",
                   static_cast<uint32>(FrameResult.AcquireStatus), static_cast<uint32>(FrameResult.SubmitResult),
                   static_cast<uint32>(FrameResult.PresentStatus));
            return EApplicationTickResult::Exit;
        }
        bPreviousFramePresented = FrameResult.PresentStatus == ERHISwapchainStatus::Success;
        return EApplicationTickResult::Continue;
    }

    FPlatformWindowPtr Window;
    FPlatformEventQueue PlatformEvents;
    FPlatformWindowInput Input;
    FImGuiPlatformBridge ImGuiBridge;
    FImGuiCanvasTranslator CanvasTranslator;
    FCanvasDrawList CanvasDrawList;
    FOverlayDrawList OverlayDrawList;

    FRHIDevice* Device = nullptr;
    FRHISwapchain* Swapchain = nullptr;
    FRenderFrameScheduler FrameScheduler;
    FEditorShaderBundle ShaderBundle;
    FSceneRenderer Renderer;
    FEditorSession Session;
    ImGuiContext* ImGuiCtx = nullptr;

    FPlatformWindowSize CachedWindowSize{DefaultEditorWidth, DefaultEditorHeight};
    uint32 DesiredViewportWidth = DefaultEditorWidth;
    uint32 DesiredViewportHeight = DefaultEditorHeight;
    double LastDeltaSeconds = 1.0 / 60.0;
    float SmoothedFps = 0.0f;
    float SmoothedFrameMs = 0.0f;

    Array<FEditorCatalogItem> CachedCatalogItems;
    Array<FEditorLogRecord> CachedLogRecords;
    uint64 CachedLogRevision = 0;
    String StatusBanner;
    bool bStatusBannerError = false;

    EEditorSampleKind PendingSample = EEditorSampleKind::Lantern;
    bool bPendingSampleSwitch = false;
    bool bPendingReload = false;
    bool bPendingRefresh = false;
    bool bPendingSave = false;
    bool bPendingShaderPreview = false;
    bool bPendingUndo = false;
    bool bPendingRedo = false;
    bool bPendingViewportPick = false;
    float PickPressMouseX = 0.0f;
    float PickPressMouseY = 0.0f;

    FSceneEntityId InspectorEditEntity;
    bool bEditingTransform = false;
    FTransform TransformBeforeEdit;
    bool bEditingLight = false;
    FWorldDirectionalLightComponent LightBeforeEdit;
    bool bEditingCamera = false;
    FWorldCameraComponent CameraBeforeEdit;
    bool bEditingSkyAtmosphere = false;
    FWorldSkyAtmosphereComponent SkyAtmosphereBeforeEdit;
    bool bEditingSkyLight = false;
    FWorldSkyLightComponent SkyLightBeforeEdit;
    bool bEditingMaterial = false;
    FMaterialPBRFactors MaterialBeforeEdit;

    bool bShowViewportPanel = true;
    bool bShowOutlinerPanel = true;
    bool bShowInspectorPanel = true;
    bool bShowContentPanel = true;
    bool bShowConsolePanel = true;
    bool bFilterTrace = false;
    bool bFilterInfo = true;
    bool bFilterWarn = true;
    bool bFilterError = true;
    bool bConsoleAutoScroll = true;

    bool bDockLayoutBuilt = false;
    bool bViewportHovered = false;
    bool bViewportFocused = false;
    bool bViewportNavigating = false;
    bool bCanRender = false;
    bool bPreviousFramePresented = false;
    bool bRenderingSuspended = false;
    bool bSwapchainRecreateRequested = false;
    bool bExitRequested = false;
    bool bWindowShutdown = false;
    bool bRuntimeShutdown = false;
    bool bShutdown = false;
};

void DestroyEditorApplication(void*, IApplication* Application) noexcept
{
    delete static_cast<FEditorApplication*>(Application);
}

} // namespace

FApplicationPtr CreateEditorApplication()
{
    auto* const Application = new (std::nothrow) FEditorApplication();
    return FApplicationPtr::Adopt(Application, nullptr, &DestroyEditorApplication);
}

} // namespace LE
