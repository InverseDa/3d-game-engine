#include "EditorAssetPanel.h"

#include "Math/MathUtility.h"

#include <imgui.h>

namespace LE
{
namespace
{
constexpr const char* AssetPayload = "LE_CATALOG_ASSET";
}

void FEditorAssetPanel::Reset() noexcept
{
    PlacementMaterial = {};
    Pressed = {};
    Items.Clear();
    Message = nullptr;
}

void FEditorAssetPanel::EndFrame() noexcept
{
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) Pressed = {};
    Message = nullptr;
}

bool FEditorAssetPanel::AcceptOnImage() const
{
    if (!Pressed.IsValid()) return false;
    const bool bReleased = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    // Fast motion and release can arrive together, before a drag source frame.
    if (bReleased && !ImGui::GetDragDropPayload() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
    {
        const auto Delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0f);
        const float Threshold = ImGui::GetIO().MouseDragThreshold;
        return Delta.x * Delta.x + Delta.y * Delta.y >= Threshold * Threshold;
    }
    bool bDelivered = false;
    if (ImGui::BeginDragDropTarget())
    {
        const auto* Payload = ImGui::AcceptDragDropPayload(AssetPayload, ImGuiDragDropFlags_AcceptBeforeDelivery);
        bDelivered = Payload && (Payload->IsDelivery() || bReleased) && Payload->DataSize == sizeof(Pressed) &&
                     Pressed == *static_cast<const FAssetId*>(Payload->Data);
        ImGui::EndDragDropTarget();
    }
    return bDelivered;
}

void FEditorAssetPanel::Drop(FEditorSession& Session, FRenderFrameScheduler& Scheduler,
                            const FEditorViewportCameraState& Camera, float X, float Y)
{
    FSceneEntityId Target;
    Math::Vector3f Position{};
    if (bPressedMesh)
    {
        if (!FEditorViewportInteraction::TryPlacementPoint(Camera, X, Y, Position))
        {
            Message = "Cannot place a mesh at this position.";
            bError = true;
            return;
        }
    }
    else if (Session.GetScene())
    {
        FEditorViewportInteraction::TryPickEntity(*Session.GetScene(), Session.GetAssetRegistry(), Camera, X, Y, Target);
    }
    Execute(Session, Scheduler, Pressed, bPressedMesh, Target, Position);
}

void FEditorAssetPanel::Execute(FEditorSession& Session, FRenderFrameScheduler& Scheduler, FAssetId Id, bool bMesh,
                               FSceneEntityId Target, const Math::Vector3f& Position)
{
    if (bMesh)
    {
        bError = !Session.PlaceMesh(Id, PlacementMaterial, Position, Scheduler);
        Message = bError ? "Cannot place mesh. Choose a compatible placement material and check Console." : "Mesh placed. Ctrl+Z to undo.";
    }
    else
    {
        FEditorMaterialView View;
        if (!Session.TryGetEntityMaterialView(Target, View))
        {
            Message = "Drop the material on a mesh or select a mesh before applying.";
            bError = true;
            return;
        }
        bError = !Session.ApplyMaterial(Target, Id, Scheduler);
        Message = bError ? "Material is incompatible with this mesh. Check Console." : "Material applied to the selected mesh.";
    }
}

void FEditorAssetPanel::Draw(FEditorSession& Session, FRenderFrameScheduler& Scheduler)
{
    Session.CollectCatalogItems(Items);
    const auto MeshType = GetAssetTypeId<FMeshAsset>();
    const auto MaterialType = GetAssetTypeId<FMaterialAsset>();
    const FEditorCatalogItem* Selected = nullptr;
    for (const auto& Item : Items)
    {
        if (Item.Type == MaterialType && (!Selected || Item.Id == PlacementMaterial)) Selected = &Item;
    }
    PlacementMaterial = Selected ? Selected->Id : FAssetId{};
    ImGui::TextUnformatted("Placement material");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(Math::Min(360.0f, ImGui::GetContentRegionAvail().x));
    if (ImGui::BeginCombo("##placement", Selected ? Selected->Path.Data() : "None available"))
    {
        for (const auto& Item : Items)
        {
            if (Item.Type != MaterialType) continue;
            if (ImGui::Selectable(Item.Path.Data(), Item.Id == PlacementMaterial)) PlacementMaterial = Item.Id;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Item.Id.ToString().Data());
        }
        ImGui::EndCombo();
    }
    if (ImGui::GetContentRegionAvail().x > 900)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("Drag a mesh into the viewport or a material onto a mesh.");
    }
    if (Items.IsEmpty())
    {
        ImGui::TextDisabled("No catalog entries. Open a sample with assets.");
        return;
    }

    if (!ImGui::BeginTable("CatalogTools", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) return;
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 84.0f);
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 74.0f);
    ImGui::TableSetupColumn("Asset Path", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("UUID", ImGuiTableColumnFlags_WidthFixed, 290.0f);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();
    // Keep actionable entries above the often much longer list of textures.
    for (int Section = 0; Section < 3; ++Section)
    {
        for (const auto& Item : Items)
        {
            const bool bMesh = Item.Type == MeshType;
            const bool bMaterial = Item.Type == MaterialType;
            if (Section != (bMesh ? 0 : bMaterial ? 1 : 2)) continue;
            const auto Id = Item.Id.ToString();
            ImGui::PushID(Id.Data());
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(bMesh ? "Mesh" : bMaterial ? "Material" : Item.Type == GetAssetTypeId<FCpuTextureAsset>() ? "Texture" : "Asset");
            ImGui::TableSetColumnIndex(1);
            if (bMesh || bMaterial)
            {
                if (ImGui::SmallButton(bMesh ? "Place" : "Apply"))
                    Execute(Session, Scheduler, Item.Id, bMesh, Session.GetSelectedEntity(), {});
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", bMesh ? "Place at world origin" : "Apply to selected mesh");
            }
            ImGui::TableSetColumnIndex(2);
            if (bMesh || bMaterial)
            {
                ImGui::Selectable(Item.Path.Data(), bMaterial && Item.Id == PlacementMaterial);
                if (ImGui::IsItemClicked())
                {
                    Pressed = Item.Id;
                    bPressedMesh = bMesh;
                }
                if (ImGui::BeginDragDropSource())
                {
                    ImGui::SetDragDropPayload(AssetPayload, &Item.Id, sizeof(Item.Id));
                    ImGui::TextUnformatted(bMesh ? "Place in viewport" : "Apply to mesh");
                    ImGui::TextUnformatted(Item.Path.Data());
                    ImGui::EndDragDropSource();
                }
                else if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", bMesh ? "Drag into the viewport" : "Drag onto a mesh");
            }
            else ImGui::TextDisabled("%s", Item.Path.Data());
            ImGui::TableSetColumnIndex(3);
            ImGui::TextDisabled("%s", Id.Data());
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}
} // namespace LE
