#include "EditorView/EditorApplication.h"

#include "Application/RuntimeModule.h"
#include "CoreMinimal.h"
#include "EditorCore/EditorContentGeneration.h"
#include "EditorCore/EditorDocumentActions.h"
#include "EditorCore/EditorLogBuffer.h"
#include "EditorCore/EditorSession.h"
#include "EditorAssetPanel.h"
#include "EditorComponentPanel.h"
#include "EditorHierarchyPanel.h"
#include "EditorInspectorPanel.h"
#include "FileSystem/FileSystem.h"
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

        // Font data is borrowed by ImGui only until the atlas is baked.
        Array<uint8> FontData;
        String FontPath;
        if (Window->TryGetSystemFontDirectory(FontPath) && FontPath.TryAppend("/msyh.ttc") &&
            ReadContentFile(FontPath.View(), 64 * 1024 * 1024, FontData) == EFileSystemResult::Success && !FontData.IsEmpty())
        {
            IO.Fonts->AddFontDefault();
            ImFontConfig Config;
            Config.MergeMode = true;
            Config.FontDataOwnedByAtlas = false;
            Config.OversampleH = Config.OversampleV = 1;
            IO.Fonts->AddFontFromMemoryTTF(FontData.Data(), static_cast<int>(FontData.Size()), 14.0f,
                                          &Config, IO.Fonts->GetGlyphRangesChineseFull());
        }
        const bool bUploaded = CanvasTranslator.UploadFontAtlas(*Device);
        IO.Fonts->ClearInputData();
        if (!bUploaded)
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

    void ResetViewportInput() noexcept
    {
        Session.GetViewportInteraction().CancelDrag();
        bPendingViewportPick = false;
        if (bViewportNavigating)
        {
            Window->SetMouseCapture(false);
            bViewportNavigating = false;
        }
        Input.ResetKeysAndMotion();
    }

    void ReturnToEdit(bool bFailure = false) noexcept
    {
        if (Session.IsPlaying() && !Session.StopPlay()) return;
        ResetViewportInput();
        SetDocumentStatus(bFailure ? "Play stopped after a runtime error. Check Console." : "Stopped. Author scene restored.", bFailure);
    }

    void TogglePlay() noexcept
    {
        if (DocumentActions.IsBusy() || HierarchyPanel.IsRenaming()) return;
        if (Session.IsPlaying())
        {
            ReturnToEdit();
            return;
        }
        if (!Session.StartPlay())
        {
            SetDocumentStatus("Cannot play. Check the active camera and Console.", true);
            return;
        }
        ResetViewportInput();
        ComponentPanel.Reset();
        HierarchyPanel.Reset();
        bPendingUndo = bPendingRedo = bPendingShaderPreview = false;
        bShowViewportPanel = true;
        ImGui::SetWindowFocus("Viewport");
        StatusBanner.Clear();
    }

    void RequestDocument(EEditorDocumentAction Action) noexcept
    {
        if (Session.IsPlaying())
        {
            if (Action != EEditorDocumentAction::Exit) return;
            ReturnToEdit();
        }
        if ((Action == EEditorDocumentAction::Reload && !Session.CanReload()) ||
            (Action == EEditorDocumentAction::Refresh && !Session.CanRefresh()) ||
            !DocumentActions.Request(Action, Session.IsSceneDirty()))
        {
            return;
        }
        Session.FinishEdit();
        ResetViewportInput();
    }

    const char* DocumentName() const noexcept
    {
        if (Session.GetDocumentKind() == EEditorDocumentKind::Sample)
        {
            return GetEditorSampleDisplayName(Session.GetActiveSample());
        }
        const StringView Path = Session.GetActiveScenePath();
        if (Path.IsEmpty())
        {
            return "Untitled";
        }
        std::size_t Start = Path.Size();
        while (Start && Path[Start - 1] != '/' && Path[Start - 1] != '\\')
        {
            --Start;
        }
        return Path.Data() + Start;
    }

    void SetDocumentStatus(StringView Message, bool bError = false) noexcept
    {
        static_cast<void>(StatusBanner.TryAssign(Message));
        bStatusBannerError = bError;
    }

    bool PickSceneFile(EPlatformFileDialog Mode, String& Path) noexcept
    {
        const auto Result = Window->ChooseJsonFile(Mode, Path);
        ImGuiBridge.ResetModifiersAndButtons();
        Input.ResetKeysAndMotion();
        if (Result == EPlatformFileDialogResult::Failed)
        {
            SetDocumentStatus("Could not open the file dialog.", true);
            LE_LOG(LogEditorView, Error, "Scene file dialog failed.");
        }
        else if (Result == EPlatformFileDialogResult::Cancelled)
        {
            SetDocumentStatus("File selection cancelled.");
        }
        return Result == EPlatformFileDialogResult::Selected;
    }

    bool SaveDocument() noexcept
    {
        const bool bChoosePath = Session.RequiresSaveAs() || DocumentActions.GetPending() == EEditorDocumentAction::SaveAs;
        String Path;
        if (bChoosePath && !PickSceneFile(EPlatformFileDialog::Save, Path))
        {
            return false;
        }
        const FEditorSaveResult Result = bChoosePath ? Session.SaveSceneAs(Path.View()) : Session.SaveActiveScene();
        SetDocumentStatus(Result.Message.View(), !Result.bSuccess);
        return Result.bSuccess;
    }

    // Execute document changes outside ImGui traversal, before ticking the world.
    void ProcessDocumentActions() noexcept
    {
        if (DocumentActions.NeedsSave())
        {
            DocumentActions.CompleteSave(SaveDocument());
        }
        bool bLoaded = false;
        switch (DocumentActions.TakeReadyAction())
        {
        case EEditorDocumentAction::NewScene:
            bLoaded = Session.NewScene(FrameScheduler, Renderer);
            break;
        case EEditorDocumentAction::OpenScene:
        {
            String Path;
            if (!PickSceneFile(EPlatformFileDialog::Open, Path))
            {
                return;
            }
            bLoaded = Session.OpenScene(Path.View(), FrameScheduler, Renderer);
            break;
        }
        case EEditorDocumentAction::OpenSample:
            bLoaded = Session.OpenSample(PendingSample, FrameScheduler, Renderer);
            break;
        case EEditorDocumentAction::Reload:
            bLoaded = Session.ReloadActiveScene(FrameScheduler, Renderer);
            break;
        case EEditorDocumentAction::Refresh:
            if (!Session.RefreshPublishedGeneration(FrameScheduler, Renderer))
            {
                SetDocumentStatus("No generation change. See Console for details.");
                return;
            }
            bLoaded = true;
            break;
        case EEditorDocumentAction::Exit:
            bExitRequested = true;
            return;
        default:
            return;
        }
        if (bLoaded)
        {
            ComponentPanel.Reset();
            HierarchyPanel.Reset();
            AssetPanel.Reset();
            InspectorPanel.ClearFilter();
            Input.ResetKeysAndMotion();
            SetDocumentStatus("Scene ready.");
        }
        else
        {
            SetDocumentStatus("Scene unchanged. See Console for details.", true);
        }
    }

    void BuildUnsavedDialog() noexcept
    {
        if (!DocumentActions.NeedsConfirmation())
        {
            return;
        }
        constexpr const char* Title = "Unsaved Changes";
        if (!ImGui::IsPopupOpen(Title))
        {
            ImGui::OpenPopup(Title);
        }
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(396.0f, 0.0f));
        if (!ImGui::BeginPopupModal(Title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
        {
            return;
        }
        const char* Intent = "continuing";
        switch (DocumentActions.GetPending())
        {
        case EEditorDocumentAction::NewScene: Intent = "creating a new scene"; break;
        case EEditorDocumentAction::OpenScene: Intent = "opening another scene"; break;
        case EEditorDocumentAction::OpenSample: Intent = "switching samples"; break;
        case EEditorDocumentAction::Reload: Intent = "reloading from disk"; break;
        case EEditorDocumentAction::Refresh: Intent = "refreshing content"; break;
        case EEditorDocumentAction::Exit: Intent = "closing the editor"; break;
        default: break;
        }
        ImGui::TextWrapped("Save changes to %s before %s?", DocumentName(), Intent);
        ImGui::Spacing();
        ImGui::TextDisabled("Discard loses unsaved scene edits.");
        ImGui::Spacing();
        const ImVec2 Size(121.0f, 28.0f);
        if (ImGui::Button(Session.RequiresSaveAs() ? "Save As..." : "Save", Size))
        {
            DocumentActions.Decide(EEditorSaveChoice::Save);
        }
        ImGui::SameLine();
        if (ImGui::Button("Discard", Size))
        {
            DocumentActions.Decide(EEditorSaveChoice::Discard);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", Size) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            DocumentActions.Decide(EEditorSaveChoice::Cancel);
        }
        ImGui::SetItemDefaultFocus();
        if (!DocumentActions.NeedsConfirmation())
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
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
                Session.FinishEdit();
                bPendingViewportPick = false;
            }
        }
        if (Window->IsCloseRequested())
        {
            if (!Window->CancelCloseRequest())
            {
                return EApplicationTickResult::Exit;
            }
            RequestDocument(EEditorDocumentAction::Exit);
        }
        return EApplicationTickResult::Continue;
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
        if (!DocumentActions.IsBusy() && ImGuiBridge.WasRightMousePressed() && bViewportHovered)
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
        if (!Session.IsPlaying() && !DocumentActions.IsBusy() && !HierarchyPanel.IsRenaming())
        {
            if (ImGuiBridge.WasCtrlNPressed()) RequestDocument(EEditorDocumentAction::NewScene);
            else if (ImGuiBridge.WasCtrlOPressed()) RequestDocument(EEditorDocumentAction::OpenScene);
            else if (ImGuiBridge.WasCtrlShiftSPressed()) RequestDocument(EEditorDocumentAction::SaveAs);
            else if (ImGuiBridge.WasCtrlSPressed()) RequestDocument(EEditorDocumentAction::Save);
            else if (Input.GetFrame().WasKeyPressed(EPlatformKey::F5)) RequestDocument(EEditorDocumentAction::Reload);
            else if (Input.GetFrame().WasKeyPressed(EPlatformKey::F6)) RequestDocument(EEditorDocumentAction::Refresh);
        }
        const bool bDocumentBusy = Session.IsPlaying() || DocumentActions.IsBusy() || HierarchyPanel.IsRenaming();
        ProcessDocumentActions();
        if (bExitRequested)
        {
            return EApplicationTickResult::Exit;
        }
        const bool bShaderShortcut = !bDocumentBusy && Input.GetFrame().WasKeyPressed(EPlatformKey::F7);
        const bool bUndoShortcut = !IO.WantTextInput && ImGuiBridge.WasCtrlZPressed();
        const bool bRedoShortcut = !IO.WantTextInput && ImGuiBridge.WasCtrlYPressed();
        if (bDocumentBusy)
        {
            bPendingUndo = bPendingRedo = bPendingShaderPreview = false;
        }

        if (!bDocumentBusy && !IO.WantTextInput && !bViewportNavigating && !ImGuiBridge.IsCtrlDown() && !ImGuiBridge.IsAltDown())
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

        if (!bDocumentBusy && (bPendingUndo || bUndoShortcut))
        {
            bPendingUndo = false;
            Session.GetViewportInteraction().CancelDrag();
            bPendingViewportPick = false;
            Session.FinishEdit();
            const StringView UndoDesc = Session.GetUndoDescription();
            String DescCopy;
            static_cast<void>(DescCopy.TryAssign(UndoDesc));
            if (Session.Undo(&FrameScheduler))
            {
                ComponentPanel.Reset();
                char Banner[160];
                std::snprintf(Banner, sizeof(Banner), "Undo: %s", DescCopy.IsEmpty() ? "Edit" : DescCopy.Data());
                static_cast<void>(StatusBanner.TryAssign(Banner));
                bStatusBannerError = false;
            }
        }
        if (!bDocumentBusy && (bPendingRedo || bRedoShortcut))
        {
            bPendingRedo = false;
            Session.GetViewportInteraction().CancelDrag();
            bPendingViewportPick = false;
            Session.FinishEdit();
            const StringView RedoDesc = Session.GetRedoDescription();
            String DescCopy;
            static_cast<void>(DescCopy.TryAssign(RedoDesc));
            if (Session.Redo(&FrameScheduler))
            {
                ComponentPanel.Reset();
                char Banner[160];
                std::snprintf(Banner, sizeof(Banner), "Redo: %s", DescCopy.IsEmpty() ? "Edit" : DescCopy.Data());
                static_cast<void>(StatusBanner.TryAssign(Banner));
                bStatusBannerError = false;
            }
        }
        const bool bTriggerShaderPreview = bPendingShaderPreview || bShaderShortcut;
        bPendingShaderPreview = false;
        Session.UpdateShaderPreview(bTriggerShaderPreview, ShaderBundle.GetBaselineBasePassPixelBytes(), FrameScheduler, Renderer);

        const FWorldTickContext WorldCtx{Context.FrameIndex, Context.DeltaSeconds, Context.ElapsedSeconds};
        if (Session.IsPlaying() && !Session.TickWorld(WorldCtx))
        {
            ReturnToEdit(true);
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
        const bool bShortcutAvailable = !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
                                         !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
        if ((Session.IsPlaying() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ||
            (bShortcutAvailable && ImGui::IsKeyPressed(ImGuiKey_F8, false)))
        {
            TogglePlay();
        }
        ImGui::BeginDisabled(DocumentActions.NeedsConfirmation());
        BuildDockspaceAndMenuBar();
        if (bShowViewportPanel) BuildViewportPanel();
        HierarchyPanel.Draw(Session, bShowOutlinerPanel, !Session.IsPlaying() && !DocumentActions.IsBusy() && !bViewportNavigating);
        if (bShowInspectorPanel) BuildInspectorPanel();
        if (HierarchyPanel.Message)
        {
            SetDocumentStatus(HierarchyPanel.Message, HierarchyPanel.bError);
            HierarchyPanel.Message = nullptr;
        }
        if (bShowContentPanel) BuildContentPanel();
        if (AssetPanel.Message) SetDocumentStatus(AssetPanel.Message, AssetPanel.bError);
        AssetPanel.EndFrame();
        if (bShowConsolePanel) BuildConsolePanel();
        ImGui::EndDisabled();
        BuildUnsavedDialog();
        // Close gestures even when their control is hidden or the drag was cancelled.
        if (!ImGui::IsAnyItemActive() && !Session.GetViewportInteraction().IsDragging())
        {
            Session.FinishEdit();
        }
        ImGui::Render();
        CanvasTranslator.Translate(ImGui::GetDrawData(), CanvasDrawList);
    }

    void DrawPlayControls() noexcept
    {
        const bool bPlaying = Session.IsPlaying();
        const ImVec4 Accent = bPlaying ? ImVec4(0.69f, 0.22f, 0.19f, 1.0f) : ImVec4(0.10f, 0.42f, 0.30f, 1.0f);
        ImGui::BeginDisabled(DocumentActions.IsBusy() || HierarchyPanel.IsRenaming());
        ImGui::PushStyleColor(ImGuiCol_Button, Accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(Accent.x + 0.12f, Accent.y + 0.12f, Accent.z + 0.12f, 1.0f));
        const bool bToggle = ImGui::SmallButton(bPlaying ? " Stop (Esc) " : " Play (F8) ");
        ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", bPlaying ? "Discard runtime changes and return to editing" : "Run a copy including unsaved changes");
        ImGui::EndDisabled();
        if (bToggle) TogglePlay();
        if (Session.IsPlaying())
        {
            ImGui::TextColored(ImVec4(0.38f, 0.92f, 0.70f, 1.0f), "PLAYING  %.1fs  |  %llu frames",
                               Session.GetPlayElapsedSeconds(), Session.GetPlayFrameCount());
        }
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
                ImGui::BeginDisabled(Session.IsPlaying());
                if (ImGui::MenuItem("New Scene", "Ctrl+N")) RequestDocument(EEditorDocumentAction::NewScene);
                if (ImGui::MenuItem("Open Scene...", "Ctrl+O")) RequestDocument(EEditorDocumentAction::OpenScene);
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
                        const bool bCurrent = Session.GetDocumentKind() == EEditorDocumentKind::Sample && Session.GetActiveSample() == Sample;
                        if (ImGui::MenuItem(GetEditorSampleDisplayName(Sample), nullptr, bCurrent))
                        {
                            PendingSample = Sample;
                            RequestDocument(EEditorDocumentAction::OpenSample);
                        }
                    }
                    ImGui::EndMenu();
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Save Scene", "Ctrl+S")) RequestDocument(EEditorDocumentAction::Save);
                if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S")) RequestDocument(EEditorDocumentAction::SaveAs);
                ImGui::Separator();
                ImGui::EndDisabled();
                if (ImGui::MenuItem("Exit", "Alt+F4")) RequestDocument(EEditorDocumentAction::Exit);
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Edit", !Session.IsPlaying()))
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
                if (ImGui::MenuItem("Duplicate Subtree", "Ctrl+D", false, Session.GetSelectedEntity().IsValid()))
                {
                    HierarchyPanel.Duplicate(Session);
                }
                if (ImGui::MenuItem("Delete Selected", nullptr, false, Session.GetSelectedEntity().IsValid()))
                {
                    static_cast<void>(Session.DeleteSelectedEntity());
                }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("Tools", !Session.IsPlaying()))
            {
                if (ImGui::MenuItem("Reload Scene", "F5", false, Session.CanReload()))
                {
                    RequestDocument(EEditorDocumentAction::Reload);
                }
                if (ImGui::MenuItem("Refresh Published Content", "F6", false, Session.CanRefresh()))
                {
                    RequestDocument(EEditorDocumentAction::Refresh);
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
            DrawPlayControls();
            ImGui::Separator();
            const char* const DirtyMark = Session.IsSceneDirty() ? "*" : "";
            const bool bSample = Session.GetDocumentKind() == EEditorDocumentKind::Sample;
            ImGui::TextDisabled("%s%s%s", bSample ? "Sample: " : "", DocumentName(), DirtyMark);
            if (ImGui::IsItemHovered() && !Session.GetActiveScenePath().IsEmpty())
            {
                ImGui::SetTooltip("%s", Session.GetActiveScenePath().Data());
            }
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
            bool bAssetDrop = false;
            if (ViewportView != nullptr && Avail.x > 1.0f && Avail.y > 1.0f)
            {
                const ImTextureID TexId = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(ViewportView));
                ImGui::Image(TexId, Avail);
                bAssetDrop = !Session.IsPlaying() && AssetPanel.AcceptOnImage();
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

            if (Session.IsPlaying())
            {
                ImGui::End();
                return;
            }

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
                // Use the same queued input as the widgets. A short drag may start and end in one platform tick.
                const ImVec2 Mouse = ImGui::GetMousePos();
                const float MouseX = Mouse.x;
                const float MouseY = Mouse.y;
                const float ScaleX = static_cast<float>(VpDesc.Width) / Avail.x;
                const float ScaleY = static_cast<float>(VpDesc.Height) / Avail.y;
                const float LocalX = (MouseX - ImageTopLeft.x) * ScaleX;
                const float LocalY = (MouseY - ImageTopLeft.y) * ScaleY;
                const bool bInImage = MouseX >= ImageTopLeft.x && MouseX < ImageTopLeft.x + Avail.x &&
                                      MouseY >= ImageTopLeft.y && MouseY < ImageTopLeft.y + Avail.y &&
                                      !bToolbarHovered;
                if (bAssetDrop && bInImage && bViewportHovered && !bViewportNavigating && !DocumentActions.IsBusy() && !Interaction.IsDragging())
                {
                    bPendingViewportPick = false;
                    AssetPanel.Drop(Session, FrameScheduler, CamState, LocalX, LocalY);
                }
                const FSceneEntityId SelectedId = Session.GetSelectedEntity();

                if (Interaction.IsDragging())
                {
                    FTransform UpdatedLocal;
                    if (Interaction.UpdateDrag(*Scene, SelectedId, CamState, LocalX, LocalY, UpdatedLocal))
                    {
                        if (!Session.SetEntityTransform(SelectedId, UpdatedLocal, EEditorEditMode::Continuous))
                        {
                            SetDocumentStatus("Invalid transform. Check camera scale and mesh bounds.", true);
                        }
                    }
                    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
                    {
                        FSceneEntityId DragId;
                        FTransform BeforeT, AfterT;
                        static_cast<void>(Interaction.EndDrag(DragId, BeforeT, AfterT));
                        Session.FinishEdit();
                    }
                }
                else if (bPendingViewportPick)
                {
                    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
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
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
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

    void BuildInspectorPanel() noexcept
    {
        if (ImGui::Begin("Inspector", &bShowInspectorPanel))
        {
            const FScene* const Scene = Session.GetScene();
            const FSceneEntityId SelectedId = Session.GetSelectedEntity();
            FEntity Entity;
            if (Scene == nullptr || !SelectedId.IsValid() || !Scene->TryFindEntity(SelectedId, Entity) || !Scene->GetWorld().IsAlive(Entity))
            {
                ComponentPanel.Reset();
                ImGui::TextDisabled("Select an entity in the Scene Outliner.");
                ImGui::End();
                return;
            }

            if (Session.IsPlaying())
            {
                ImGui::TextColored(ImVec4(0.38f, 0.92f, 0.70f, 1.0f), "Runtime properties  /  Read only");
                ImGui::TextDisabled("%s", SelectedId.ToString().Data());
                ImGui::Separator();
                static_cast<void>(InspectorPanel.Draw(Session, SelectedId, FrameScheduler));
                ImGui::End();
                return;
            }
            const String IdStr = SelectedId.ToString();
            HierarchyPanel.DrawInspector(Session, Entity);
            ImGui::TextDisabled("%s", IdStr.Data());
            const auto Feedback = ComponentPanel.Draw(Session, FrameScheduler, SelectedId, Entity);
            if (Feedback.Message)
            {
                SetDocumentStatus(Feedback.Message, Feedback.bError);
            }
            ImGui::Separator();

            if (const char* Error = InspectorPanel.Draw(Session, SelectedId, FrameScheduler))
            {
                SetDocumentStatus(Error, true);
            }
        }
        ImGui::End();
    }

    void BuildContentPanel() noexcept
    {
        if (ImGui::Begin("Content / Assets", &bShowContentPanel))
        {
            if (Session.IsPlaying())
            {
                ImGui::TextUnformatted("Asset editing is unavailable during Play.");
                ImGui::TextDisabled("Stop (Esc) to place assets or change the scene.");
                ImGui::End();
                return;
            }
            ImGui::Text("Assets: %s", GetEditorSampleDisplayName(Session.GetActiveSample()));
            ImGui::SameLine();
            ImGui::BeginDisabled(!Session.CanReload());
            if (ImGui::Button("Reload Scene (F5)")) RequestDocument(EEditorDocumentAction::Reload);
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!Session.CanRefresh());
            if (ImGui::Button("Refresh Generation (F6)")) RequestDocument(EEditorDocumentAction::Refresh);
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Preview Shader (F7)")) bPendingShaderPreview = true;

            ImGui::SameLine();
            if (ImGui::SmallButton("Details")) ImGui::OpenPopup("AssetDetails");
            if (ImGui::BeginPopup("AssetDetails"))
            {
                ImGui::Text("Scene: %s", Session.CanReload() ? Session.GetActiveScenePath().Data() : "Untitled");
                if (Session.GetActiveGeneration().IsValid())
                    ImGui::Text("Generation: %s", Session.GetActiveGeneration().ToString().Data());
                ImGui::Text("GPU Texture Uploads: %zu", Session.GetTextureUploadCount());
                ImGui::EndPopup();
            }
            AssetPanel.Draw(Session, FrameScheduler);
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
            const bool bWasPlaying = Session.IsPlaying();
            const auto BuildSnapshot = [&]() {
                return Session.BuildRenderSnapshot(ScheduledFrame.GetFrameIndex(), VpDesc.Width, VpDesc.Height, RenderSnapshot, &SnapshotReport);
            };
            if (BuildSnapshot() != EWorldRenderSnapshotBuildResult::Success)
            {
                LE_LOG(LogEditorView, Error, "World snapshot build failed: Result={} MeshIndex={}.",
                       static_cast<uint32>(SnapshotReport.Result), SnapshotReport.MeshIndex);
                if (!bWasPlaying) return ERenderFrameRecordResult::Error;
                ReturnToEdit(true);
                if (BuildSnapshot() != EWorldRenderSnapshotBuildResult::Success) return ERenderFrameRecordResult::Error;
            }

            OverlayDrawList.Clear();
            FEditorViewportCameraState CamState;
            if (const FScene* const Scene = Session.GetScene();
                !Session.IsPlaying() && Scene != nullptr && Session.BuildViewportCameraState(VpDesc.Width, VpDesc.Height, CamState))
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

    FEditorComponentPanel ComponentPanel;
    FEditorInspectorPanel InspectorPanel;
    FEditorHierarchyPanel HierarchyPanel;
    FEditorAssetPanel AssetPanel;
    Array<FEditorLogRecord> CachedLogRecords;
    uint64 CachedLogRevision = 0;
    String StatusBanner;
    bool bStatusBannerError = false;

    EEditorSampleKind PendingSample = EEditorSampleKind::Lantern;
    FEditorDocumentActions DocumentActions;
    bool bPendingShaderPreview = false;
    bool bPendingUndo = false;
    bool bPendingRedo = false;
    bool bPendingViewportPick = false;
    float PickPressMouseX = 0.0f;
    float PickPressMouseY = 0.0f;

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
