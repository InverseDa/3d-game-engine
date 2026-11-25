#include "World/SkyAtmosphere.h"

#include "Math/MathUtility.h"

namespace LE
{
namespace
{

bool IsFiniteInRange(const float Value, const float MinValue, const float MaxValue) noexcept
{
    return Math::IsFinite(Value) && Value >= MinValue && Value <= MaxValue;
}

bool IsFiniteVecInRange(const Math::Vector3f& Vector, const float MinValue, const float MaxValue) noexcept
{
    return IsFiniteInRange(Vector[0], MinValue, MaxValue) &&
           IsFiniteInRange(Vector[1], MinValue, MaxValue) &&
           IsFiniteInRange(Vector[2], MinValue, MaxValue);
}

} // namespace

ESkyAtmosphereParameterError ValidateSkyAtmosphereParameters(
    const Math::Vector3f& RayleighScattering,
    const Math::Vector3f& MieScattering,
    const Math::Vector3f& GroundAlbedo,
    const float MieAnisotropy,
    const float AtmosphereHeightKm,
    const float SunDiscIntensity,
    const float SkyLuminanceFactor) noexcept
{
    if (!IsFiniteVecInRange(RayleighScattering, 0.0f, 1.0f))
    {
        return ESkyAtmosphereParameterError::RayleighScattering;
    }
    if (!IsFiniteVecInRange(MieScattering, 0.0f, 1.0f))
    {
        return ESkyAtmosphereParameterError::MieScattering;
    }
    if (!IsFiniteVecInRange(GroundAlbedo, 0.0f, 1.0f))
    {
        return ESkyAtmosphereParameterError::GroundAlbedo;
    }
    if (!IsFiniteInRange(MieAnisotropy, -0.99f, 0.99f))
    {
        return ESkyAtmosphereParameterError::MieAnisotropy;
    }
    if (!IsFiniteInRange(AtmosphereHeightKm, 1.0f, 200.0f))
    {
        return ESkyAtmosphereParameterError::AtmosphereHeightKm;
    }
    if (!IsFiniteInRange(SunDiscIntensity, 0.0f, 1000.0f))
    {
        return ESkyAtmosphereParameterError::SunDiscIntensity;
    }
    if (!IsFiniteInRange(SkyLuminanceFactor, 0.0f, 32.0f))
    {
        return ESkyAtmosphereParameterError::SkyLuminanceFactor;
    }
    return ESkyAtmosphereParameterError::None;
}

} // namespace LE
