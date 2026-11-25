#pragma once

#include "Types/EngineTypes.h"

namespace LE
{

enum class ESkyLightSourceMode : uint8
{
    CaptureAtmosphere = 0,
    SpecifiedColor = 1,
};

enum class ESkyLightParameterError : uint8
{
    None = 0,
    SourceMode,
    TintColor,
    Intensity,
    LowerHemisphereLuminance,
};

WORLD_API ESkyLightParameterError ValidateSkyLightParameters(
    ESkyLightSourceMode SourceMode,
    const Math::Vector3f& TintColor,
    float Intensity,
    float LowerHemisphereLuminance) noexcept;

} // namespace LE
