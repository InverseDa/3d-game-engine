#include "EditorInspectorPanel.h"

#include "EditorCore/EditorSession.h"
#include "Math/MathUtility.h"

#include <imgui.h>
#include <imgui_internal.h>

namespace LE
{
namespace
{

static constexpr float Pi = 3.14159265358979323846f;
static constexpr float DegToRad = Pi / 180.0f;
static constexpr float RadToDeg = 180.0f / Pi;

Math::Vector3f QuaternionToEulerDegrees(const Math::Quaternionf& Q) noexcept
{
    const float SinrCosp = 2.0f * (Q.w * Q.x + Q.y * Q.z);
    const float CosrCosp = 1.0f - 2.0f * (Q.x * Q.x + Q.y * Q.y);
    const float Roll = Math::Atan2(SinrCosp, CosrCosp);

    const float Sinp = Math::Clamp(2.0f * (Q.w * Q.y - Q.z * Q.x), -1.0f, 1.0f);
    const float Pitch = Math::Asin(Sinp);

    const float SinyCosp = 2.0f * (Q.w * Q.z + Q.x * Q.y);
    const float CosyCosp = 1.0f - 2.0f * (Q.y * Q.y + Q.z * Q.z);
    const float Yaw = Math::Atan2(SinyCosp, CosyCosp);

    return Math::Vector3f(Roll * RadToDeg, Pitch * RadToDeg, Yaw * RadToDeg);
}

Math::Quaternionf EulerDegreesToQuaternion(const Math::Vector3f& Degrees) noexcept
{
    const float HalfX = Degrees.Values[0] * DegToRad * 0.5f;
    const float HalfY = Degrees.Values[1] * DegToRad * 0.5f;
    const float HalfZ = Degrees.Values[2] * DegToRad * 0.5f;

    const float Cx = Math::Cos(HalfX);
    const float Sx = Math::Sin(HalfX);
    const float Cy = Math::Cos(HalfY);
    const float Sy = Math::Sin(HalfY);
    const float Cz = Math::Cos(HalfZ);
    const float Sz = Math::Sin(HalfZ);

    Math::Quaternionf Result;
    Result.w = Cx * Cy * Cz + Sx * Sy * Sz;
    Result.x = Sx * Cy * Cz - Cx * Sy * Sz;
    Result.y = Cx * Sy * Cz + Sx * Cy * Sz;
    Result.z = Cx * Cy * Sz - Sx * Sy * Cz;
    return Result;
}

bool Matches(StringView Text, const char* Filter)
{
    return ImStristr(Text.Data(), Text.Data() + Text.Size(), Filter, nullptr) != nullptr;
}

bool DrawChoice(const FEnumInfo& Enum, uint64& Bits)
{
    const auto* Choice = Enum.FindValueByBits(Bits);
    bool bChanged = false;
    if (ImGui::BeginCombo("##value", Choice ? Choice->Name.Data() : "Unknown"))
    {
        for (const auto& Option : Enum.Values)
        {
            const bool bCurrent = Option.ValueBits == Bits;
            if (ImGui::Selectable(Option.Name.Data(), bCurrent) && !bCurrent)
            {
                Bits = Option.ValueBits;
                bChanged = true;
            }
            if (bCurrent) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return bChanged;
}

bool DrawControl(const FEditorProperty& Field, FEditorPropertyValue& Value)
{
    using W = EEditorWidget;
    const float Min = Field.Min;
    const float Max = Field.Max;
    const auto Clamp = Min < Max ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
    switch (Field.Widget)
    {
    case W::Toggle: return ImGui::Checkbox("##value", &Value.Boolean);
    case W::Integer: return ImGui::InputInt("##value", &Value.Integer);
    case W::Drag: return ImGui::DragFloat("##value", &Value.Scalar, Field.Step, Min, Max, "%.3f", Clamp);
    case W::Slider: return ImGui::SliderFloat("##value", &Value.Scalar, Min, Max, "%.3f", Clamp);
    case W::Color: return ImGui::ColorEdit3("##value", Value.Vector.Values);
    case W::Vector:
        return ImGui::DragFloat3("##value", Value.Vector.Values, Field.Step, Min, Max,
                                 Field.Step < 0.001f ? "%.5f" : "%.3f", Clamp);
    case W::RotationDegrees:
    {
        auto Euler = QuaternionToEulerDegrees(Value.Rotation);
        if (!ImGui::DragFloat3("##value", Euler.Values, Field.Step)) return false;
        Value.Rotation = EulerDegreesToQuaternion(Euler);
        return true;
    }
    case W::AngleDegrees:
    {
        float Degrees = Value.Scalar * RadToDeg;
        if (!ImGui::SliderFloat("##value", &Degrees, Min, Max, "%.2f", Clamp)) return false;
        Value.Scalar = Degrees * DegToRad;
        return true;
    }
    case W::Choice: return DrawChoice(*Field.Enum, Value.Choice);
    }
    return false;
}

bool DrawRow(FEditorSession& Session, FSceneEntityId Id, FRenderFrameScheduler& Scheduler, FEditorPropertyRow& Row)
{
    const auto& Field = *Row.Field;
    const auto& Inspector = Session.GetInspector();
    const auto& Style = ImGui::GetStyle();
    const float Width = ImGui::GetContentRegionAvail().x;
    const float Button = ImGui::CalcTextSize("Reset").x + Style.FramePadding.x * 2;
    const float LabelWidth = Width * 0.32f;
    const float Start = ImGui::GetCursorPosX();
    const bool bInline = Width >= ImGui::GetFontSize() * 22 && ImGui::CalcTextSize(Field.Label).x < LabelWidth;
    if (bInline) ImGui::AlignTextToFramePadding();
    if (Row.bOverridden) ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "%s", Field.Label);
    else ImGui::TextUnformatted(Field.Label);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s", Row.bOverridden ? "Overridden on this mesh. Reset to inherit." : Field.Info->Name.Data());
    if (bInline) ImGui::SameLine(Start + LabelWidth);

    ImGui::PushID(&Field);
    ImGui::PushItemWidth(-Button - Style.ItemSpacing.x);
    const bool bChanged = DrawControl(Field, Row.Value);
    ImGui::PopItemWidth();
    if (ImGui::IsItemActivated()) Session.FinishEdit();
    bool bOk = true;
    if (bChanged)
    {
        const bool bDiscrete = Field.Widget == EEditorWidget::Toggle || Field.Widget == EEditorWidget::Choice;
        bOk = Inspector.Apply(Session, Id, Field.Key, Row.Value,
                              bDiscrete ? EEditorEditMode::Single : EEditorEditMode::Continuous, &Scheduler);
    }
    ImGui::SameLine(Start + Width - Button);
    if (ImGui::Button("Reset")) bOk = Inspector.Reset(Session, Id, Field.Key, &Scheduler);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Reset %s to default", Field.Label);
    ImGui::PopID();
    return bOk;
}

} // namespace

const char* FEditorInspectorPanel::Draw(FEditorSession& Session, FSceneEntityId Id, FRenderFrameScheduler& Scheduler)
{
    if (!Session.GetInspector().Read(Session, Id, View)) return "Could not read the selected properties.";
    const auto& Style = ImGui::GetStyle();
    const float ClearWidth = ImGui::CalcTextSize("Clear").x + Style.FramePadding.x * 2;
    ImGui::SetNextItemWidth(-ClearWidth - Style.ItemSpacing.x);
    ImGui::InputTextWithHint("##propertyFilter", "Filter properties...", Filter, sizeof(Filter),
                             ImGuiInputTextFlags_EscapeClearsAll);
    ImGui::SameLine();
    ImGui::BeginDisabled(!Filter[0]);
    if (ImGui::Button("Clear")) ClearFilter();
    ImGui::EndDisabled();

    const char* Error = nullptr;
    const FEditorPropertyGroup* Previous = nullptr;
    bool bOpen = false;
    ImGui::PushID(Id.ToString().Data());
    for (auto& Row : View.Rows)
    {
        const auto& Group = *Row.Group;
        if (Filter[0] && !Matches(Group.Label, Filter) && !Matches(Row.Field->Label, Filter) &&
            !Matches(Row.Field->Info->Name, Filter)) continue;

        if (Previous != &Group)
        {
            Previous = &Group;
            if (Filter[0])
            {
                ImGui::SeparatorText(Group.Label);
                bOpen = true;
            }
            else bOpen = ImGui::CollapsingHeader(Group.Label, ImGuiTreeNodeFlags_DefaultOpen);
            if (bOpen && Group.Kind == EEditorCommandKind::MaterialPBR)
            {
                ImGui::TextDisabled("Mesh     %s", View.MeshId.ToString().Data());
                ImGui::TextDisabled("Material %s", View.MaterialId.ToString().Data());
                ImGui::TextWrapped("%s", View.bHasMaterialOverrides ? "Blue fields override the base material." : "Inherits the base material.");
                if (!Session.IsPlaying() && ImGui::Button("Reset to Asset Defaults") && !Session.ResetEntityMaterialPBRFactors(Id, &Scheduler))
                    Error = Group.Error;
            }
        }
        if (bOpen)
        {
            ImGui::BeginDisabled(Session.IsPlaying());
            if (!DrawRow(Session, Id, Scheduler, Row)) Error = Group.Error;
            ImGui::EndDisabled();
        }
    }
    ImGui::PopID();
    if (!Previous) ImGui::TextDisabled(Filter[0] ? "No matching properties." : "No editable properties.");
    return Error;
}

} // namespace LE
