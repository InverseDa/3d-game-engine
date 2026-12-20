#include "Renderer/MaterialInstanceBindings.h"

#include "Renderer/BasePass.h"
#include "Renderer/RenderAssetProvider.h"
#include "Renderer/RenderResourceOwnership.h"
#include "Templates/Move.h"

namespace LE
{
bool FMaterialInstanceBindings::Prepare(FRHIDevice& Device, const FRenderScene& Scene, FBasePassResources& Out) noexcept
{
    Out.Materials = {};
    Array<FEntry>::SizeType Count = 0;
    for (const auto& Primitive : Scene.Meshes)
    {
        if (!Primitive.MaterialOverrides.IsEmpty()) ++Count;
    }
    if (!Entries.TryResize(Count) || !Resolved.TryResize(Count ? Scene.Meshes.Size() : 0)) return false;
    if (!Count) return true;

    Array<FEntry>::SizeType Next = 0;
    for (Array<FEntry>::SizeType Index = 0; Index < Scene.Meshes.Size(); ++Index)
    {
        const auto& Primitive = Scene.Meshes[Index];
        Resolved[Index] = Primitive.Material;
        if (Primitive.MaterialOverrides.IsEmpty()) continue;
        if (!Primitive.Material || !Primitive.MaterialOverrides.IsValid()) return false;

        const FMaterialAsset& Base = *Primitive.Material;
        FEntry& Entry = Entries[Next++];
        const auto Factors = Primitive.MaterialOverrides.Resolve(Base.PBRFactors);
        if (!Entry.Binding || !Primitive.MaterialHandle.IsValid() || !(Entry.Source == Primitive.MaterialHandle))
        {
            if (!Base.MaterialBindGroup || !Base.MaterialUniformBuffer) return false;
            const auto& Template = Base.MaterialBindGroup->GetDesc();
            if (Template.Items.Size() != 7 || Template.Items[0].Buffer != Base.MaterialUniformBuffer) return false;
            auto Buffer = OwnRHI(Device.CreateBuffer(Base.MaterialUniformBuffer->GetDesc()));
            if (!Buffer) return false;
            FRHIBindGroupDesc Desc;
            Desc.Layout = Template.Layout;
            if (!Desc.Name.TryAssign("InstanceMaterial") || !Desc.Items.TryReserve(Template.Items.Size())) return false;
            for (const auto& Item : Template.Items) Desc.Items.PushBack(Item);
            Desc.Items[0].Buffer = Buffer.Get();
            auto Binding = OwnRHI(Device.CreateBindGroup(Desc));
            if (!Binding) return false;

            FMaterialAsset Instance = Base;
            Instance.MaterialUniformBuffer = Buffer.Get();
            Instance.MaterialBindGroup = Binding.Get();
            if (!FRenderAssetProvider::UpdateMaterialPBRFactors(Instance, Factors)) return false;
            Entry.Binding = Move(Binding);
            Entry.Buffer = Move(Buffer);
            Entry.Source = Primitive.MaterialHandle;
            Entry.Material = Instance;
        }
        else if (!(Factors == Entry.Material.PBRFactors) && !FRenderAssetProvider::UpdateMaterialPBRFactors(Entry.Material, Factors))
        {
            return false;
        }
        Resolved[Index] = &Entry.Material;
    }
    Out.Materials = Resolved.AsSpan();
    return true;
}
} // namespace LE
