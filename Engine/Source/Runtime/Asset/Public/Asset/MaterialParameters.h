#pragma once

#include "Math/MathUtility.h"
#include "Types/EngineTypes.h"

namespace LE
{

struct FMaterialPBRFactors
{
    Math::Vector3f BaseColor{1.0f, 1.0f, 1.0f};
    float MetallicFactor = 0.0f;
    float RoughnessFactor = 1.0f;
    float NormalScale = 1.0f;
    float OcclusionStrength = 1.0f;
    Math::Vector3f EmissiveFactor{0.0f, 0.0f, 0.0f};

    bool IsValid() const noexcept
    {
        for (uint32 I = 0; I < 3; ++I)
        {
            if (!Math::IsFinite(BaseColor[I]) || BaseColor[I] < 0 ||
                !Math::IsFinite(EmissiveFactor[I]) || EmissiveFactor[I] < 0) return false;
        }
        const auto Unit = [](float V) { return Math::IsFinite(V) && V >= 0 && V <= 1; };
        return Unit(MetallicFactor) && Unit(RoughnessFactor) && Unit(OcclusionStrength) &&
               Math::IsFinite(NormalScale) && NormalScale >= 0;
    }

    friend bool operator==(const FMaterialPBRFactors& A, const FMaterialPBRFactors& B) noexcept
    {
        return A.BaseColor == B.BaseColor && A.MetallicFactor == B.MetallicFactor &&
               A.RoughnessFactor == B.RoughnessFactor && A.NormalScale == B.NormalScale &&
               A.OcclusionStrength == B.OcclusionStrength && A.EmissiveFactor == B.EmissiveFactor;
    }
};

// Stored by value on the mesh. Only authored fields participate in inheritance and persistence.
struct FMaterialOverrides
{
    enum : uint8
    {
        BaseColor = 1u << 0,
        MetallicFactor = 1u << 1,
        RoughnessFactor = 1u << 2,
        NormalScale = 1u << 3,
        OcclusionStrength = 1u << 4,
        EmissiveFactor = 1u << 5,
        All = (1u << 6) - 1
    };

    uint8 Mask = 0;
    FMaterialPBRFactors Values;

    bool IsEmpty() const noexcept { return Mask == 0; }
    bool IsValid() const noexcept { return (Mask & ~All) == 0 && Resolve({}).IsValid(); }

    FMaterialPBRFactors Resolve(FMaterialPBRFactors Base) const noexcept
    {
        if (Mask & BaseColor) Base.BaseColor = Values.BaseColor;
        if (Mask & MetallicFactor) Base.MetallicFactor = Values.MetallicFactor;
        if (Mask & RoughnessFactor) Base.RoughnessFactor = Values.RoughnessFactor;
        if (Mask & NormalScale) Base.NormalScale = Values.NormalScale;
        if (Mask & OcclusionStrength) Base.OcclusionStrength = Values.OcclusionStrength;
        if (Mask & EmissiveFactor) Base.EmissiveFactor = Values.EmissiveFactor;
        return Base;
    }

    static FMaterialOverrides Difference(const FMaterialPBRFactors& Base, const FMaterialPBRFactors& Edited) noexcept
    {
        FMaterialOverrides Result;
        Result.Values = Edited;
        if (!(Base.BaseColor == Edited.BaseColor)) Result.Mask |= BaseColor;
        if (!(Base.MetallicFactor == Edited.MetallicFactor)) Result.Mask |= MetallicFactor;
        if (!(Base.RoughnessFactor == Edited.RoughnessFactor)) Result.Mask |= RoughnessFactor;
        if (!(Base.NormalScale == Edited.NormalScale)) Result.Mask |= NormalScale;
        if (!(Base.OcclusionStrength == Edited.OcclusionStrength)) Result.Mask |= OcclusionStrength;
        if (!(Base.EmissiveFactor == Edited.EmissiveFactor)) Result.Mask |= EmissiveFactor;
        return Result;
    }

    friend bool operator==(const FMaterialOverrides& A, const FMaterialOverrides& B) noexcept
    {
        return A.Mask == B.Mask && A.Resolve({}) == B.Resolve({});
    }
};

} // namespace LE
