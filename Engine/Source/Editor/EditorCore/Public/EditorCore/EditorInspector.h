#pragma once

#include "EditorCore/EditorCommandHistory.h"
#include "Reflection/ReflectionRegistry.h"

namespace LE
{

class FEditorSession;
class FRenderFrameScheduler;

enum class EEditorWidget : uint8
{
    Toggle, Integer, Drag, Slider, Vector, Color, RotationDegrees, AngleDegrees, Choice
};

struct FEditorPropertyKey
{
    FTypeId Owner;
    FPropertyId Property;
};

// Values use native units. Type is checked before accessing the corresponding slot.
struct FEditorPropertyValue
{
    FTypeId Type;
    bool Boolean = false;
    int32 Integer = 0;
    float Scalar = 0;
    Math::Vector3f Vector{};
    Math::Quaternionf Rotation = Math::Quaternionf::Identity();
    uint64 Choice = 0;
};

struct FEditorProperty
{
    FEditorPropertyKey Key;
    const char* Label = nullptr;
    EEditorWidget Widget{};
    float Min = 0;
    float Max = 0;
    float Step = 0;
    const FPropertyInfo* Info = nullptr;
    const FEnumInfo* Enum = nullptr;
    uint8 MaterialField = 0;
};

struct FEditorPropertyGroup
{
    FTypeId Type;
    EEditorCommandKind Kind{};
    const char* Label = nullptr;
    const char* Error = nullptr;
    Array<FEditorProperty> Fields;
};

// Only the immutable descriptions borrow from the session. No World pointers escape.
struct FEditorPropertyRow
{
    const FEditorPropertyGroup* Group = nullptr;
    const FEditorProperty* Field = nullptr;
    FEditorPropertyValue Value;
    bool bOverridden = false;
};

struct FEditorInspection
{
    Array<FEditorPropertyRow> Rows;
    FAssetId MeshId;
    FAssetId MaterialId;
    bool bHasMaterialOverrides = false;
};

class EDITORCORE_API FEditorInspector final : public FNonCopyable
{
public:
    FEditorInspector() noexcept;
    ~FEditorInspector() noexcept;

    Span<const FEditorPropertyGroup> GetGroups() const noexcept { return {Groups.Data(), Groups.Size()}; }
    const FReflectionRegistry& GetRegistry() const noexcept { return Registry; }
    bool Read(const FEditorSession& Session, FSceneEntityId Id, FEditorInspection& Out) const noexcept;
    bool Apply(FEditorSession& Session, FSceneEntityId Id, FEditorPropertyKey Key, const FEditorPropertyValue& Value,
               EEditorEditMode Mode = EEditorEditMode::Single, FRenderFrameScheduler* Scheduler = nullptr) const noexcept;
    bool Reset(FEditorSession& Session, FSceneEntityId Id, FEditorPropertyKey Key,
               FRenderFrameScheduler* Scheduler = nullptr) const noexcept;

private:
    bool Register() noexcept;
    bool Write(FEditorSession& Session, FSceneEntityId Id, FEditorPropertyKey Key, const FEditorPropertyValue* Value,
               EEditorEditMode Mode, FRenderFrameScheduler* Scheduler) const noexcept;

    FReflectionRegistry Registry;
    FReflectionModuleHandle Handle;
    Array<FEditorPropertyGroup> Groups;
};

} // namespace LE
