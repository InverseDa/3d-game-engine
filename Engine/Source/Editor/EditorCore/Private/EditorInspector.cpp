#include "EditorCore/EditorInspector.h"
#include "EditorCore/EditorSession.h"

namespace LE
{
namespace
{

using W = EEditorWidget;

bool ReadField(const FEditorProperty& Field, const void* Object, FEditorPropertyValue& Out) noexcept
{
    const void* Data = Field.Info->Getter(Object);
    if (!Data) return false;
    Out.Type = Field.Info->ValueTypeId;
    switch (Field.Widget)
    {
    case W::Toggle: Out.Boolean = *static_cast<const bool*>(Data); break;
    case W::Integer: Out.Integer = *static_cast<const int32*>(Data); break;
    case W::Drag:
    case W::AngleDegrees:
    case W::Slider: Out.Scalar = *static_cast<const float*>(Data); break;
    case W::Vector:
    case W::Color: Out.Vector = *static_cast<const Math::Vector3f*>(Data); break;
    case W::RotationDegrees: Out.Rotation = *static_cast<const Math::Quaternionf*>(Data); break;
    case W::Choice:
        Out.Choice = static_cast<uint64>(*static_cast<const ESkyLightSourceMode*>(Data));
        return Field.Enum->FindValueByBits(Out.Choice) != nullptr;
    }
    return true;
}

bool SetField(const FEditorProperty& Field, void* Candidate, const void* Defaults,
              const FEditorPropertyValue* Value) noexcept
{
    const auto& Info = *Field.Info;
    if (!Info.Setter) return false;
    if (!Value) return Info.Setter(Candidate, Info.Getter(Defaults));
    if (Value->Type != Info.ValueTypeId) return false;

    switch (Field.Widget)
    {
    case W::Toggle: return Info.Setter(Candidate, &Value->Boolean);
    case W::Integer: return Info.Setter(Candidate, &Value->Integer);
    case W::Drag:
    case W::AngleDegrees:
    case W::Slider: return Info.Setter(Candidate, &Value->Scalar);
    case W::Vector:
    case W::Color: return Info.Setter(Candidate, &Value->Vector);
    case W::RotationDegrees: return Info.Setter(Candidate, &Value->Rotation);
    case W::Choice:
    {
        if (!Field.Enum->FindValueByBits(Value->Choice)) return false;
        const auto Mode = static_cast<ESkyLightSourceMode>(Value->Choice);
        return Info.Setter(Candidate, &Mode);
    }
    }
    return false;
}

// Resolve the live object for each request. Transform and material require copies.
// The caller only borrows these values for the duration of the callback.
template <typename Visitor>
bool Visit(const FEditorSession& Session, FSceneEntityId Id, FEntity Entity, EEditorCommandKind Kind,
           FEditorMaterialView& Material, Visitor&& Callback) noexcept
{
    const auto& World = Session.GetScene()->GetWorld();
    switch (Kind)
    {
    case EEditorCommandKind::Transform:
    {
        FTransform Local;
        return Callback(World.TryGetLocalTransform(Entity, Local) ? &Local : nullptr, &FEditorSession::SetEntityTransform);
    }
    case EEditorCommandKind::DirectionalLight:
        return Callback(World.GetComponent(*World.GetDirectionalLightComponents(), Entity), &FEditorSession::SetEntityDirectionalLight);
    case EEditorCommandKind::SkyAtmosphere:
        return Callback(World.GetComponent(*World.GetSkyAtmosphereComponents(), Entity), &FEditorSession::SetEntitySkyAtmosphere);
    case EEditorCommandKind::SkyLight:
        return Callback(World.GetComponent(*World.GetSkyLightComponents(), Entity), &FEditorSession::SetEntitySkyLight);
    case EEditorCommandKind::Camera:
        return Callback(World.GetComponent(*World.GetCameraComponents(), Entity), &FEditorSession::SetEntityCamera);
    case EEditorCommandKind::MaterialPBR:
        return Callback(Session.TryGetEntityMaterialView(Id, Material) && Material.bValid ? &Material.CurrentFactors : nullptr,
                        &FEditorSession::UpdateEntityMaterialPBRFactors);
    default: return false;
    }
}

template <typename T>
bool Commit(FEditorSession& Session, FSceneEntityId Id, const FEditorProperty& Field, const T& Current,
            bool (FEditorSession::*Setter)(FSceneEntityId, const T&, FEditorEdit) noexcept,
            const FEditorPropertyValue* Value, FEditorEdit Edit, const FEditorMaterialView&, FRenderFrameScheduler*) noexcept
{
    const T Defaults{};
    T Candidate = Current;
    return SetField(Field, &Candidate, &Defaults, Value) && (Session.*Setter)(Id, Candidate, Edit);
}

bool Commit(FEditorSession& Session, FSceneEntityId Id, const FEditorProperty& Field, const FMaterialPBRFactors& Current,
            decltype(&FEditorSession::UpdateEntityMaterialPBRFactors) Setter, const FEditorPropertyValue* Value,
            FEditorEdit Edit, const FEditorMaterialView& Material, FRenderFrameScheduler* Scheduler) noexcept
{
    auto Candidate = Current;
    return SetField(Field, &Candidate, &Material.DefaultFactors, Value) && (Session.*Setter)(Id, Candidate, Scheduler, Edit, Field.MaterialField);
}

} // namespace

bool FEditorInspector::Read(const FEditorSession& Session, FSceneEntityId Id, FEditorInspection& Out) const noexcept
{
    Out.Rows.Clear();
    Out.MeshId = {};
    Out.MaterialId = {};
    Out.bHasMaterialOverrides = false;
    FEntity Entity;
    if (Groups.IsEmpty() || !Session.GetScene() || !Session.GetScene()->TryFindEntity(Id, Entity)) return false;
    FEditorMaterialView Material;
    for (const auto& Group : Groups)
    {
        const auto Collect = [&](const auto* Current, auto) {
            if (!Current) return true;
            for (const auto& Field : Group.Fields)
            {
                FEditorPropertyRow Row{&Group, &Field, {}};
                Row.bOverridden = (Field.MaterialField & Material.Overrides.Mask) != 0;
                if (!ReadField(Field, Current, Row.Value) || !Out.Rows.TryPushBack(Row)) return false;
            }
            return true;
        };
        if (!Visit(Session, Id, Entity, Group.Kind, Material, Collect))
        {
            Out.Rows.Clear();
            return false;
        }
    }
    Out.MeshId = Material.MeshId;
    Out.MaterialId = Material.MaterialId;
    Out.bHasMaterialOverrides = !Material.Overrides.IsEmpty();
    return true;
}

bool FEditorInspector::Apply(FEditorSession& Session, FSceneEntityId Id, FEditorPropertyKey Key,
                             const FEditorPropertyValue& Value, EEditorEditMode Mode, FRenderFrameScheduler* Scheduler) const noexcept
{
    return Write(Session, Id, Key, &Value, Mode, Scheduler);
}

bool FEditorInspector::Reset(FEditorSession& Session, FSceneEntityId Id, FEditorPropertyKey Key,
                             FRenderFrameScheduler* Scheduler) const noexcept
{
    return Write(Session, Id, Key, nullptr, EEditorEditMode::Single, Scheduler);
}

bool FEditorInspector::Write(FEditorSession& Session, FSceneEntityId Id, FEditorPropertyKey Key,
                             const FEditorPropertyValue* Value, EEditorEditMode Mode, FRenderFrameScheduler* Scheduler) const noexcept
{
    FEntity Entity;
    if (!Session.GetScene() || !Session.GetScene()->TryFindEntity(Id, Entity)) return false;
    for (const auto& Group : Groups)
    {
        if (Group.Type != Key.Owner) continue;
        for (const auto& Field : Group.Fields)
        {
            if (Field.Key.Property != Key.Property) continue;
            FEditorMaterialView Material;
            const FEditorEdit Edit(Mode, Key.Property, Field.Label);
            const auto Update = [&](const auto* Current, auto Setter) {
                return Current && Commit(Session, Id, Field, *Current, Setter, Value, Edit, Material, Scheduler);
            };
            return Visit(Session, Id, Entity, Group.Kind, Material, Update);
        }
        break;
    }
    return false;
}

} // namespace LE
