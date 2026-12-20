#include "World/DirectionalLight.h"

#include "Math/MathUtility.h"

namespace LE
{

EDirectionalLightParameterError ValidateDirectionalLightParameters(const Math::Vector3f& Direction, const Math::Vector3f& Color, const float Intensity) noexcept
{
    if (!Math::IsFinite(Direction[0]) || !Math::IsFinite(Direction[1]) || !Math::IsFinite(Direction[2]) || (Direction[0] == 0.0f && Direction[1] == 0.0f && Direction[2] == 0.0f))
    {
        return EDirectionalLightParameterError::Direction;
    }
    for (const float Channel : Color.Values)
    {
        if (!Math::IsFinite(Channel) || Channel < 0.0f || Channel > 1.0f)
        {
            return EDirectionalLightParameterError::Color;
        }
    }
    if (!Math::IsFinite(Intensity) || Intensity < 0.0f || Intensity > MaxDirectionalLightIntensity)
    {
        return EDirectionalLightParameterError::Intensity;
    }
    return EDirectionalLightParameterError::None;
}

} // namespace LE
