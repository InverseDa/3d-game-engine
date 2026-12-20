#include "EditorHierarchyPanel.h"

#include <imgui.h>

namespace LE
{
namespace
{

constexpr const char* EntityPayload = "LE_SCENE_ENTITY";

String LabelFor(const FScene& Scene, FEntity Entity, FSceneEntityId Id, bool bIncludeId = false)
{
    const auto& World = Scene.GetWorld();
    const auto* Mesh = World.GetComponent(*World.GetMeshComponents(), Entity);
    const auto* Camera = World.GetComponent(*World.GetCameraComponents(), Entity);
    const char* Tag = "Entity";
    if (Mesh) Tag = "Mesh";
    else if (Camera) Tag = "Camera";
    else if (World.GetComponent(*World.GetDirectionalLightComponents(), Entity)) Tag = "DirectionalLight";
    else if (World.GetComponent(*World.GetSkyAtmosphereComponents(), Entity)) Tag = "SkyAtmosphere";
    else if (World.GetComponent(*World.GetSkyLightComponents(), Entity)) Tag = "SkyLight";

    auto Label = Scene.GetEntityName(Entity);
    if (Label.IsEmpty() && Mesh) Label = Mesh->DebugName.View();
    if (Label.IsEmpty() && Camera) Label = Camera->DebugName.View();
    String Text("[");
    Text.Append(Tag);
    Text.Append("] ");
    if (!Label.IsEmpty()) Text.Append(Label);
    if (Label.IsEmpty() || bIncludeId)
    {
        if (!Label.IsEmpty()) Text.Append("  ");
        Text.Append(Id.ToString().View().Substr(0, 8));
    }
    return Text;
}

FSceneEntityId AcceptEntity(FSceneEntityId PressedRow)
{
    // A press and a move+release can be processed on adjacent frames, with
    // no frame of held movement in which BeginDragDropSource could start.
    if (PressedRow.IsValid() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
        !ImGui::GetDragDropPayload() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
    {
        const auto Delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0f);
        const float Threshold = ImGui::GetIO().MouseDragThreshold;
        if (Delta.x * Delta.x + Delta.y * Delta.y >= Threshold * Threshold) return PressedRow;
    }

    FSceneEntityId Id;
    if (ImGui::BeginDragDropTarget())
    {
        // A fast drop can enter this row and release in the same frame.
        const auto* Payload = ImGui::AcceptDragDropPayload(EntityPayload, ImGuiDragDropFlags_AcceptBeforeDelivery);
        if (Payload && (Payload->IsDelivery() || ImGui::IsMouseReleased(ImGuiMouseButton_Left)) &&
            Payload->DataSize == sizeof(Id))
        {
            Id = *static_cast<const FSceneEntityId*>(Payload->Data);
        }
        ImGui::EndDragDropTarget();
    }
    return Id;
}

} // namespace

void FEditorHierarchyPanel::Notify(const char* Text, bool bFailed) noexcept
{
    Message = Text;
    bError = bFailed;
}

void FEditorHierarchyPanel::Reset() noexcept
{
    PressedRow = {};
    RenameTarget = {};
    Reveal = {};
    bOpenRename = false;
    Message = nullptr;
}

void FEditorHierarchyPanel::Duplicate(FEditorSession& Session)
{
    if (!Session.DuplicateSubtree(Session.GetSelectedEntity()))
    {
        Notify("Duplicate failed. Check the scene size and components.", true);
        return;
    }
    Reveal = Session.GetSelectedEntity();
    Notify("Copied in place. Move the selection to separate it from the original.");
}

void FEditorHierarchyPanel::Reparent(FEditorSession& Session, FSceneEntityId Id, FSceneEntityId Parent)
{
    if (!Session.ReparentEntity(Id, Parent, bKeepWorld))
    {
        Notify(bKeepWorld ? "Cannot parent here. Check cycles and scale, or turn off Keep world."
                          : "Cannot parent here. Check for cycles or invalid camera and mesh transforms.", true);
        return;
    }
    Session.SelectEntity(Id);
    Reveal = Id;
    Notify(Parent.IsValid() ? "Parent assigned." : "Moved to scene root.");
}

void FEditorHierarchyPanel::DrawTree(FEditorSession& Session)
{
    const auto& Scene = *Session.GetScene();
    if (!Tree.Build(Scene))
    {
        ImGui::TextDisabled("Could not build the hierarchy.");
        return;
    }
    const auto Ids = Scene.GetEntityIds();
    const auto Entities = Scene.GetEntities();
    constexpr auto None = FEditorHierarchy::None;
    Array<uint32> Ancestors;
    if (Reveal.IsValid())
    {
        for (uint32 I = 0; I < Ids.Size(); ++I)
        {
            if (Ids[I] != Reveal) continue;
            for (auto P = Tree.Nodes[I].Parent; P != None; P = Tree.Nodes[P].Parent)
            {
                Ancestors.PushBack(P);
            }
            break;
        }
    }
    FSceneEntityId Dropped, Destination;
    // Defer mutations until the traversal has released its scene spans.
    for (uint32 I = Tree.FirstRoot; I != None;)
    {
        const auto Id = Ids[I];
        const auto Label = LabelFor(Scene, Entities[I], Id);
        const bool bLeaf = Tree.Nodes[I].FirstChild == None;
        auto Flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
        if (bLeaf) Flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (Session.GetSelectedEntity() == Id) Flags |= ImGuiTreeNodeFlags_Selected;
        if (!Ancestors.IsEmpty() && Ancestors[Ancestors.Size() - 1] == I)
        {
            ImGui::SetNextItemOpen(true);
            Ancestors.PopBack();
        }
        const String Key = Id.ToString();
        const bool bOpen = ImGui::TreeNodeEx(Key.Data(), Flags, "%s", Label.Data());
        if (ImGui::IsItemClicked())
        {
            PressedRow = Id;
            Session.SelectEntity(Id);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("%s\n%s%s", Label.Data(), Key.Data(), Session.IsPlaying() ? "" : "\nDrag onto a parent or To Root.");
        if (Id == Reveal) ImGui::SetScrollHereY();
        if (!Session.IsPlaying() && ImGui::BeginDragDropSource())
        {
            ImGui::SetDragDropPayload(EntityPayload, &Id, sizeof(Id));
            ImGui::TextUnformatted(Label.Data());
            ImGui::EndDragDropSource();
        }
        const auto Source = Session.IsPlaying() ? FSceneEntityId{} : AcceptEntity(PressedRow);
        if (Source.IsValid() && Source != Id)
        {
            Dropped = Source;
            Destination = Id;
        }
        if (!bLeaf && bOpen)
        {
            I = Tree.Nodes[I].FirstChild;
            continue;
        }
        while (I != None && Tree.Nodes[I].NextSibling == None)
        {
            I = Tree.Nodes[I].Parent;
            if (I != None) ImGui::TreePop();
        }
        if (I != None) I = Tree.Nodes[I].NextSibling;
    }
    Reveal = {};
    if (Dropped.IsValid()) Reparent(Session, Dropped, Destination);
}

void FEditorHierarchyPanel::DrawRename(FEditorSession& Session)
{
    constexpr const char* Title = "Rename Entity";
    if (bOpenRename)
    {
        bOpenRename = false;
        FEntity Entity;
        RenameTarget = Session.GetSelectedEntity();
        if (!Session.GetScene()->TryFindEntity(RenameTarget, Entity))
        {
            RenameTarget = {};
            return;
        }
        const auto Current = Session.GetScene()->GetEntityName(Entity);
        for (StringView::SizeType I = 0; I < Current.Size(); ++I) Name[I] = Current[I];
        Name[Current.Size()] = 0;
        ImGui::OpenPopup(Title);
    }
    if (ImGui::BeginPopupModal(Title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted("Name");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(320.0f);
        const bool bEnter = ImGui::InputText("##name", Name, sizeof(Name),
                                            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        ImGui::TextDisabled("Leave empty to use the default label.");
        const bool bApply = ImGui::Button("Apply", ImVec2(100, 0)) || bEnter;
        ImGui::SameLine();
        const bool bCancel = ImGui::Button("Cancel", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (bCancel || (bApply && Session.RenameEntity(RenameTarget, Name)))
        {
            if (!bCancel) Notify(Name[0] ? "Entity renamed." : "Default label restored.");
            ImGui::CloseCurrentPopup();
            RenameTarget = {};
        }
        else if (bApply)
        {
            Notify("Name rejected. Use a single line of UTF-8 text.", true);
        }
        ImGui::EndPopup();
    }
}

void FEditorHierarchyPanel::Draw(FEditorSession& Session, bool& bShowOutliner, bool bAllowShortcuts)
{
    const auto Selected = Session.GetSelectedEntity();
    const bool bSelected = Selected.IsValid();
    const auto& IO = ImGui::GetIO();
    if (bSelected && bAllowShortcuts && !IO.WantTextInput && !ImGui::IsAnyItemActive() && !IsRenaming() &&
        !IO.KeyAlt && !IO.KeyShift && !Session.GetViewportInteraction().IsDragging())
    {
        if (!IO.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F2, false)) bOpenRename = true;
        if (IO.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) Duplicate(Session);
    }

    if (bShowOutliner)
    {
        if (ImGui::Begin("Scene Outliner", &bShowOutliner))
        {
            if (Session.IsPlaying())
            {
                ImGui::TextColored(ImVec4(0.38f, 0.92f, 0.70f, 1.0f), "Runtime world  /  %zu entities", Session.GetScene()->GetWorld().GetEntityCount());
                ImGui::TextDisabled("Select an entity to inspect it.");
                ImGui::Separator();
                ImGui::PushID("Runtime");
                DrawTree(Session);
                ImGui::PopID();
                PressedRow = {};
                ImGui::End();
                return;
            }
            if (ImGui::Button("+ Create Empty"))
            {
                if (Session.CreateEmptyEntity()) Reveal = Session.GetSelectedEntity();
                else Notify("Could not create entity.", true);
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!bSelected);
            if (ImGui::Button("Duplicate")) Duplicate(Session);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copy selection and children in place (Ctrl+D)");
            if (ImGui::Button("Rename")) bOpenRename = true;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Rename selection (F2)");
            ImGui::SameLine();
            if (ImGui::Button("Delete") && !Session.DeleteSelectedEntity())
                Notify("Cannot delete selection. Check the active camera.", true);
            ImGui::EndDisabled();
            ImGui::SameLine();
            const bool bRoot = ImGui::Button("To Root");
            const auto Dropped = AcceptEntity(PressedRow);
            if (Dropped.IsValid()) Reparent(Session, Dropped, {});
            else if (bRoot && bSelected) Reparent(Session, Selected, {});
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click or drop an entity here to remove its parent.");
            ImGui::Separator();
            if (Session.GetScene()) DrawTree(Session);
            else ImGui::TextDisabled("No active scene.");
        }
        ImGui::End();
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) PressedRow = {};
    DrawRename(Session);
}

void FEditorHierarchyPanel::DrawInspector(FEditorSession& Session, FEntity Entity)
{
    const auto& Scene = *Session.GetScene();
    const auto Id = Session.GetSelectedEntity();
    const auto Label = LabelFor(Scene, Entity, Id);
    if (ImGui::Button("Rename")) bOpenRename = true;
    ImGui::SameLine();
    ImGui::TextWrapped("%s", Label.Data());
    const auto& World = Scene.GetWorld();
    FEntity Current;
    FSceneEntityId Parent;
    if (World.TryGetTransformParent(Entity, Current) && Current.IsValid()) Scene.TryGetEntityId(Current, Parent);
    const auto Preview = Parent.IsValid() ? LabelFor(Scene, Current, Parent) : String("Scene root");
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize("Parent  ").x);
    if (ImGui::BeginCombo("Parent", Preview.Data()))
    {
        if (ImGui::Selectable("Scene root", !Parent.IsValid())) Reparent(Session, Id, {});
        const auto Entities = Scene.GetEntities();
        const auto Ids = Scene.GetEntityIds();
        for (uint32 I = 0; I < Entities.Size(); ++I)
        {
            if (Entities[I] == Entity) continue;
            ImGui::PushID(static_cast<int>(I));
            const auto Candidate = LabelFor(Scene, Entities[I], Ids[I], true);
            if (ImGui::Selectable(Candidate.Data(), Ids[I] == Parent)) Reparent(Session, Id, Ids[I]);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s", Candidate.Data(), Ids[I].ToString().Data());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::Checkbox("Keep world transform", &bKeepWorld);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Applies to Parent and tree drops. Uncheck to keep local values.");
    ImGui::Separator();
}

} // namespace LE
