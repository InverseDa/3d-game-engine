#include "EditorComponentPanel.h"

#include <imgui.h>

namespace LE
{

void FEditorComponentPanel::Reset() noexcept
{
    Target = {};
    Mesh = {};
    Material = {};
    Items.Clear();
}

void FEditorComponentPanel::BeginBinding(FEditorSession& Session, FSceneEntityId Id)
{
    Reset();
    Target = Id;
    Session.CollectCatalogItems(Items);
    FEditorMaterialView Current;
    if (Session.TryGetEntityMaterialView(Id, Current))
    {
        Mesh = Current.MeshId;
        Material = Current.MaterialId;
    }
    for (const auto& Item : Items)
    {
        if (!Mesh.IsValid() && Item.Type == GetAssetTypeId<FMeshAsset>()) Mesh = Item.Id;
        if (!Material.IsValid() && Item.Type == GetAssetTypeId<FMaterialAsset>()) Material = Item.Id;
    }
}

void FEditorComponentPanel::DrawAssetChoice(const char* Label, FAssetTypeId Type, FAssetId& Choice) const
{
    const char* Preview = "None available";
    for (const auto& Item : Items)
    {
        if (Item.Id == Choice)
        {
            Preview = Item.Path.Data();
            break;
        }
    }
    ImGui::TextUnformatted(Label);
    ImGui::PushID(Label);
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##asset", Preview))
    {
        for (const auto& Item : Items)
        {
            if (Item.Type != Type) continue;
            const bool bSelected = Item.Id == Choice;
            if (ImGui::Selectable(Item.Path.Data(), bSelected))
            {
                Choice = Item.Id;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s", Item.Path.Data(), Item.Id.ToString().Data());
            if (bSelected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

FComponentFeedback FEditorComponentPanel::Draw(FEditorSession& Session, FRenderFrameScheduler& Scheduler,
                                               FSceneEntityId Id, FEntity Entity)
{
    using Kind = EEditorComponentKind;
    if (Target.IsValid() && Target != Id)
    {
        Reset();
    }
    const FWorld& World = Session.GetScene()->GetWorld();
    struct FOption
    {
        const char* Label;
        Kind Type;
        bool bPresent;
    };
    const bool bHasMesh = World.GetComponent(*World.GetMeshComponents(), Entity) != nullptr;
    const FOption Options[] = {
        {"Mesh & Material...", Kind::Mesh, bHasMesh},
        {"Camera", Kind::Camera, World.GetComponent(*World.GetCameraComponents(), Entity) != nullptr},
        {"Directional Light", Kind::DirectionalLight, World.GetComponent(*World.GetDirectionalLightComponents(), Entity) != nullptr},
        {"Sky Atmosphere", Kind::SkyAtmosphere, World.GetComponent(*World.GetSkyAtmosphereComponents(), Entity) != nullptr},
        {"Sky Light", Kind::SkyLight, World.GetComponent(*World.GetSkyLightComponents(), Entity) != nullptr},
    };
    bool bHasComponents = false;
    for (const auto& Option : Options) bHasComponents |= Option.bPresent;
    if (ImGui::Button("+ Add Component")) ImGui::OpenPopup("AddComponent");
    ImGui::SameLine();
    ImGui::BeginDisabled(!bHasComponents);
    if (ImGui::Button("Remove")) ImGui::OpenPopup("RemoveComponent");
    ImGui::EndDisabled();
    if (bHasMesh && !Target.IsValid())
    {
        ImGui::SameLine();
        if (ImGui::Button("Edit Mesh")) BeginBinding(Session, Id);
    }
    const FOption* Add = nullptr;
    const FOption* Remove = nullptr;
    if (ImGui::BeginPopup("AddComponent"))
    {
        for (const auto& Option : Options)
        {
            if (ImGui::MenuItem(Option.Label, nullptr, Option.bPresent, !Option.bPresent)) Add = &Option;
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("RemoveComponent"))
    {
        for (const auto& Option : Options)
        {
            if (!Option.bPresent) continue;
            const bool bProtected = Option.Type == Kind::Camera && Session.IsLastActiveCamera(Entity);
            if (ImGui::MenuItem(Option.Type == Kind::Mesh ? "Mesh" : Option.Label, nullptr, false, !bProtected)) Remove = &Option;
            if (bProtected) ImGui::TextDisabled("Activate another camera first.");
        }
        ImGui::EndPopup();
    }
    if (Remove)
    {
        Reset();
        if (!Session.RemoveComponent(Id, Remove->Type)) return {"Could not remove component. See Console.", true};
        return {"Component removed. Ctrl+Z to restore."};
    }
    if (Add && Add->Type != Kind::Mesh)
    {
        Reset();
        if (!Session.AddComponent(Id, Add->Type)) return {"Could not add component. See Console.", true};
        const auto IsInactive = [&](const auto* Storage) {
            const auto* Component = World.GetComponent(*Storage, Entity);
            return Component && !Component->bActive;
        };
        switch (Add->Type)
        {
        case Kind::Camera: if (IsInactive(World.GetCameraComponents())) return {"Camera added. Enable Active and adjust Priority to switch."}; break;
        case Kind::DirectionalLight: if (IsInactive(World.GetDirectionalLightComponents())) return {"Light added inactive. Disable the current directional light first."}; break;
        case Kind::SkyAtmosphere: if (IsInactive(World.GetSkyAtmosphereComponents())) return {"Atmosphere added inactive. Disable the current atmosphere first."}; break;
        case Kind::SkyLight: if (IsInactive(World.GetSkyLightComponents())) return {"Sky light added inactive. Disable the current sky light first."}; break;
        case Kind::Mesh: break;
        }
        return {"Component added."};
    }
    if (Add) BeginBinding(Session, Id);
    if (!Target.IsValid()) return {};

    ImGui::Separator();
    DrawAssetChoice("Mesh", GetAssetTypeId<FMeshAsset>(), Mesh);
    DrawAssetChoice("Material", GetAssetTypeId<FMaterialAsset>(), Material);
    const bool bIncomplete = !Mesh.IsValid() || !Material.IsValid();
    if (bIncomplete) ImGui::TextWrapped("This catalog needs both a mesh and a material. Choose a sample with assets.");
    ImGui::BeginDisabled(bIncomplete);
    const bool bApply = ImGui::Button(bHasMesh ? "Apply Binding" : "Add Mesh");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) Reset();
    if (bApply)
    {
        if (!Session.SetMeshBinding(Id, Mesh, Material, Scheduler)) return {"Mesh unchanged. Check asset compatibility in Console.", true};
        Reset();
        return {"Mesh ready. F focuses the selection."};
    }
    return {};
}

} // namespace LE
