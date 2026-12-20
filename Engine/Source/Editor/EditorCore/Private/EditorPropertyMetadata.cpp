#include "EditorCore/EditorInspector.h"

#include "Reflection/PropertyValue.h"
#include "Templates/Move.h"

namespace LE
{
namespace
{

using W = EEditorWidget;

FTypeId TypeId(StringView Text) noexcept
{
    FTypeId Id;
    FTypeId::TryParse(Text, Id);
    return Id;
}

FTypeId VectorId() noexcept { return TypeId("a2500000-0000-4000-8000-000000000007"); }
FTypeId RotationId() noexcept { return TypeId("a2500000-0000-4000-8000-000000000008"); }
FTypeId SourceModeId() noexcept { return TypeId("a2500000-0000-4000-8000-000000000009"); }

// Only allow a widget to read the native type it understands.
FTypeId ValueType(bool*, W Widget) noexcept
{
    return Widget == W::Toggle ? GetBuiltinPropertyTypeId(EPropertyBuiltinType::Bool) : FTypeId{};
}

FTypeId ValueType(int32*, W Widget) noexcept
{
    return Widget == W::Integer ? GetBuiltinPropertyTypeId(EPropertyBuiltinType::Int32) : FTypeId{};
}

FTypeId ValueType(float*, W Widget) noexcept
{
    return Widget == W::Drag || Widget == W::Slider || Widget == W::AngleDegrees
        ? GetBuiltinPropertyTypeId(EPropertyBuiltinType::Float32) : FTypeId{};
}

FTypeId ValueType(Math::Vector3f*, W Widget) noexcept
{
    return Widget == W::Vector || Widget == W::Color ? VectorId() : FTypeId{};
}

FTypeId ValueType(Math::Quaternionf*, W Widget) noexcept
{
    return Widget == W::RotationDegrees ? RotationId() : FTypeId{};
}

FTypeId ValueType(ESkyLightSourceMode*, W Widget) noexcept
{
    return Widget == W::Choice ? SourceModeId() : FTypeId{};
}

template <typename T> FTypeDescriptor DescribeType(FTypeId Id, StringView Name) noexcept
{
    return {Id, Name, EReflectedTypeKind::Struct, sizeof(T), alignof(T), {},
            &TDefaultReflectionThunks<T>::Construct, &TDefaultReflectionThunks<T>::Destruct};
}

template <typename Owner> struct TField
{
    FPropertyDescriptor Descriptor;
    FEditorProperty Presentation;
};

template <auto Member, typename Owner, typename Value>
TField<Owner> Field(StringView Id, StringView Name, const char* Label, W Widget, float Min, float Max, float Step,
                    Value Owner::*) noexcept
{
    using Access = TMemberReflectionThunks<Member>;
    FPropertyId Key;
    FPropertyId::TryParse(Id, Key);
    return {{Key, Name, ValueType(static_cast<Value*>(nullptr), Widget), &Access::Get, &Access::Set},
            {{{}, Key}, Label, Widget, Min, Max, Step}};
}

template <auto Member>
auto Field(StringView Id, StringView Name, const char* Label, W Widget, float Min = 0, float Max = 0, float Step = 0) noexcept
{
    return Field<Member>(Id, Name, Label, Widget, Min, Max, Step, Member);
}

template <auto Member>
TField<FMaterialPBRFactors> MaterialField(uint8 Mask, StringView Id, StringView Name, const char* Label,
                                          W Widget, float Min = 0, float Max = 0, float Step = 0) noexcept
{
    auto Result = Field<Member>(Id, Name, Label, Widget, Min, Max, Step);
    Result.Presentation.MaterialField = Mask;
    return Result;
}

// Own descriptor storage until RegisterModule has copied all spans.
struct FSchema
{
    Array<FEditorPropertyGroup>& Groups;
    Array<FTypeDescriptor> Types;
    Array<Array<FPropertyDescriptor>> Properties;

    template <typename T>
    bool Add(StringView Id, StringView Name, EEditorCommandKind Kind, const char* Label, const char* Error,
             Span<const TField<T>> Fields) noexcept
    {
        auto Type = DescribeType<T>(TypeId(Id), Name);
        FEditorPropertyGroup Group{Type.Id, Kind, Label, Error, {}};
        if (!Properties.TryEmplaceBack()) return false;
        auto& Descriptors = Properties.Back();
        for (const auto& Field : Fields)
        {
            auto Presentation = Field.Presentation;
            Presentation.Key.Owner = Type.Id;
            if (!Field.Descriptor.ValueTypeId.IsValid() || !Descriptors.TryPushBack(Field.Descriptor) ||
                !Group.Fields.TryPushBack(Presentation)) return false;
        }
        Type.Properties = Descriptors.AsSpan();
        return Types.TryPushBack(Type) && Groups.TryPushBack(Move(Group));
    }
};

} // namespace

FEditorInspector::FEditorInspector() noexcept
{
    if (!Register()) Groups.Clear();
}

FEditorInspector::~FEditorInspector() noexcept
{
    if (Handle.IsValid()) Registry.UnregisterModule(Handle);
}

bool FEditorInspector::Register() noexcept
{
    FSchema Schema{Groups, {}, {}};
    {
        using T = FTransform;
        const TField<T> Fields[] = {
            Field<&T::Translation>("a2500001-0000-4000-8000-000000000001", "Translation", "Translation",
                       W::Vector, 0, 0, 0.05f),
            Field<&T::Rotation>("a2500001-0000-4000-8000-000000000002", "Rotation", "Rotation (deg)",
                       W::RotationDegrees, 0, 0, 0.5f),
            Field<&T::Scale>("a2500001-0000-4000-8000-000000000003", "Scale", "Scale",
                       W::Vector, 0, 0, 0.02f),
        };
        if (!Schema.Add<T>("a2500000-0000-4000-8000-000000000001", "LE::FTransform", EEditorCommandKind::Transform,
                           "Transform", "Check the camera scale and mesh bounds.", Fields)) return false;
    }
    {
        using T = FWorldDirectionalLightComponent;
        const TField<T> Fields[] = {
            Field<&T::bActive>("a2500002-0000-4000-8000-000000000001", "bActive", "Active",
                       W::Toggle),
            Field<&T::Direction>("a2500002-0000-4000-8000-000000000002", "Direction", "Direction",
                       W::Vector, 0, 0, 0.02f),
            Field<&T::Color>("a2500002-0000-4000-8000-000000000003", "Color", "Color",
                       W::Color),
            Field<&T::Intensity>("a2500002-0000-4000-8000-000000000004", "Intensity", "Intensity",
                       W::Slider, 0, MaxDirectionalLightIntensity),
        };
        if (!Schema.Add<T>("a2500000-0000-4000-8000-000000000002", "LE::FWorldDirectionalLightComponent", EEditorCommandKind::DirectionalLight,
                           "Directional Light", "Use a nonzero direction and only one active directional light.", Fields)) return false;
    }
    {
        using T = FWorldSkyAtmosphereComponent;
        const TField<T> Fields[] = {
            Field<&T::bActive>("a2500003-0000-4000-8000-000000000001", "bActive", "Active",
                       W::Toggle),
            Field<&T::SkyLuminanceFactor>("a2500003-0000-4000-8000-000000000002", "SkyLuminanceFactor", "Sky Luminance",
                       W::Slider, 0, 32),
            Field<&T::SunDiscIntensity>("a2500003-0000-4000-8000-000000000003", "SunDiscIntensity", "Sun Disc Intensity",
                       W::Slider, 0, 1000),
            Field<&T::MieAnisotropy>("a2500003-0000-4000-8000-000000000004", "MieAnisotropy", "Mie Anisotropy",
                       W::Slider, -0.99f, 0.99f),
            Field<&T::AtmosphereHeightKm>("a2500003-0000-4000-8000-000000000005", "AtmosphereHeightKm", "Atmosphere Height (km)",
                       W::Drag, 1, 200, 1),
            Field<&T::RayleighScattering>("a2500003-0000-4000-8000-000000000006", "RayleighScattering", "Rayleigh Scattering",
                       W::Vector, 0, 1, 0.0005f),
            Field<&T::MieScattering>("a2500003-0000-4000-8000-000000000007", "MieScattering", "Mie Scattering",
                       W::Vector, 0, 1, 0.0005f),
            Field<&T::GroundAlbedo>("a2500003-0000-4000-8000-000000000008", "GroundAlbedo", "Ground Albedo",
                       W::Color),
        };
        if (!Schema.Add<T>("a2500000-0000-4000-8000-000000000003", "LE::FWorldSkyAtmosphereComponent", EEditorCommandKind::SkyAtmosphere,
                           "Sky Atmosphere", "Check the atmosphere values and active atmosphere.", Fields)) return false;
    }
    {
        using T = FWorldSkyLightComponent;
        const TField<T> Fields[] = {
            Field<&T::bActive>("a2500004-0000-4000-8000-000000000001", "bActive", "Active",
                       W::Toggle),
            Field<&T::SourceMode>("a2500004-0000-4000-8000-000000000002", "SourceMode", "Source Mode",
                       W::Choice),
            Field<&T::TintColor>("a2500004-0000-4000-8000-000000000003", "TintColor", "Tint Color",
                       W::Color),
            Field<&T::Intensity>("a2500004-0000-4000-8000-000000000004", "Intensity", "Intensity",
                       W::Slider, 0, 32),
            Field<&T::LowerHemisphereLuminance>("a2500004-0000-4000-8000-000000000005", "LowerHemisphereLuminance", "Lower Hemisphere",
                       W::Slider, 0, 4),
        };
        if (!Schema.Add<T>("a2500000-0000-4000-8000-000000000004", "LE::FWorldSkyLightComponent", EEditorCommandKind::SkyLight,
                           "Sky Light (IBL)", "Check the source mode, tint and active sky light.", Fields)) return false;
    }
    {
        using T = FWorldCameraComponent;
        const TField<T> Fields[] = {
            Field<&T::bActive>("a2500005-0000-4000-8000-000000000001", "bActive", "Active",
                       W::Toggle),
            Field<&T::VerticalFieldOfViewRadians>("a2500005-0000-4000-8000-000000000002", "VerticalFieldOfViewRadians", "Vertical FOV (deg)",
                       W::AngleDegrees, 15, 120),
            Field<&T::NearPlane>("a2500005-0000-4000-8000-000000000003", "NearPlane", "Near Plane",
                       W::Drag, 0.001f, 100, 0.01f),
            Field<&T::FarPlane>("a2500005-0000-4000-8000-000000000004", "FarPlane", "Far Plane",
                       W::Drag, 0.001f, 100000, 1),
            Field<&T::Priority>("a2500005-0000-4000-8000-000000000005", "Priority", "Priority",
                       W::Integer),
        };
        if (!Schema.Add<T>("a2500000-0000-4000-8000-000000000005", "LE::FWorldCameraComponent", EEditorCommandKind::Camera,
                           "Camera", "Keep an active camera with unit scale and a far plane beyond the near plane.", Fields)) return false;
    }
    {
        using T = FMaterialPBRFactors;
        const TField<T> Fields[] = {
            MaterialField<&T::BaseColor>(FMaterialOverrides::BaseColor, "a2500006-0000-4000-8000-000000000001", "BaseColor", "Base Color",
                       W::Color),
            MaterialField<&T::MetallicFactor>(FMaterialOverrides::MetallicFactor, "a2500006-0000-4000-8000-000000000002", "MetallicFactor", "Metallic",
                       W::Slider, 0, 1),
            MaterialField<&T::RoughnessFactor>(FMaterialOverrides::RoughnessFactor, "a2500006-0000-4000-8000-000000000003", "RoughnessFactor", "Roughness",
                       W::Slider, 0, 1),
            MaterialField<&T::NormalScale>(FMaterialOverrides::NormalScale, "a2500006-0000-4000-8000-000000000004", "NormalScale", "Normal Scale",
                       W::Slider, 0, 4),
            MaterialField<&T::OcclusionStrength>(FMaterialOverrides::OcclusionStrength, "a2500006-0000-4000-8000-000000000005", "OcclusionStrength", "Occlusion",
                       W::Slider, 0, 1),
            MaterialField<&T::EmissiveFactor>(FMaterialOverrides::EmissiveFactor, "a2500006-0000-4000-8000-000000000006", "EmissiveFactor", "Emissive",
                       W::Vector, 0, 50, 0.05f),
        };
        if (!Schema.Add<T>("a2500000-0000-4000-8000-000000000006", "LE::FMaterialPBRFactors", EEditorCommandKind::MaterialPBR,
                           "Mesh & PBR Material", "Check material values and the active asset binding.", Fields)) return false;
    }
    if (!Schema.Types.TryPushBack(DescribeType<Math::Vector3f>(VectorId(), "LE::Math::Vector3f")) ||
        !Schema.Types.TryPushBack(DescribeType<Math::Quaternionf>(RotationId(), "LE::Math::Quaternionf"))) return false;
    const FEnumValueDescriptor Choices[] = {
        {"Capture Atmosphere", static_cast<uint64>(ESkyLightSourceMode::CaptureAtmosphere)},
        {"Specified Color", static_cast<uint64>(ESkyLightSourceMode::SpecifiedColor)},
    };
    const FEnumDescriptor Enums[] = {
        {SourceModeId(), "LE::ESkyLightSourceMode", EEnumUnderlyingType::UInt8, Choices},
    };
    if (Registry.RegisterModule({"EditorProperties", Schema.Types.AsSpan(), Enums}, Handle) !=
        EReflectionRegisterResult::Success) return false;

    // Freeze the registry before borrowing any descriptions.
    for (auto& Group : Groups)
    {
        const auto* Type = Registry.FindType(Group.Type);
        if (!Type) return false;
        for (auto& Prop : Group.Fields)
        {
            Prop.Info = Type->FindProperty(Prop.Key.Property);
            if (!Prop.Info || !Prop.Info->Getter || Prop.Info->IsReadOnly()) return false;
            if (Prop.Widget == W::Choice)
            {
                Prop.Enum = Registry.FindEnum(Prop.Info->ValueTypeId);
                if (!Prop.Enum) return false;
            }
        }
    }
    return true;
}

} // namespace LE
