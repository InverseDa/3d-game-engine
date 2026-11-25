#pragma once

#include "Types/EngineTypes.h"

namespace LE
{

enum class ESkyAtmosphereParameterError : uint8
{
    None = 0,
    RayleighScattering,
    MieScattering,
    GroundAlbedo,
    MieAnisotropy,
    AtmosphereHeightKm,
    SunDiscIntensity,
    SkyLuminanceFactor,
};

WORLD_API ESkyAtmosphereParameterError ValidateSkyAtmosphereParameters(
    const Math::Vector3f& RayleighScattering,
    const Math::Vector3f& MieScattering,
    const Math::Vector3f& GroundAlbedo,
    float MieAnisotropy,
    float AtmosphereHeightKm,
    float SunDiscIntensity,
    float SkyLuminanceFactor) noexcept;

} // namespace LE
