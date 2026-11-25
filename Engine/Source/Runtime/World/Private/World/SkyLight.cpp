#include "World/SkyLight.h"

#include "Math/MathUtility.h"

namespace LE
{
namespace
{

bool IsFiniteInRange(const float Value, const float MinValue, const float MaxValue) noexcept
{
    return Math::IsFinite(Value) && Value >= MinValue && Value <= MaxValue;
}

} // namespace

ESkyLightParameterError ValidateSkyLightParameters(
    const ESkyLightSourceMode SourceMode,
    const Math::Vector3f& TintColor,
    const float Intensity,
    const float LowerHemisphereLuminance) noexcept
{
    if (SourceMode != ESkyLightSourceMode::CaptureAtmosphere && SourceMode != ESkyLightSourceMode::SpecifiedColor)
    {
        return ESkyLightParameterError::SourceMode;
    }
    if (!IsFiniteInRange(TintColor[0], 0.0f, 1.0f) ||
        !IsFiniteInRange(TintColor[1], 0.0f, 1.0f) ||
        !IsFiniteInRange(TintColor[2], 0.0f, 1.0f))
    {
        return ESkyLightParameterError::TintColor;
    }
    if (!IsFiniteInRange(Intensity, 0.0f, 32.0f))
    {
        return ESkyLightParameterError::Intensity;
    }
    if (!IsFiniteInRange(LowerHemisphereLuminance, 0.0f, 4.0f))
    {
        return ESkyLightParameterError::LowerHemisphereLuminance;
    }
    return ESkyLightParameterError::None;
}

} // namespace LE
