#pragma once

#include <algorithm>
#include <cmath>

namespace LE::Math
{

template <typename T> constexpr const T& Min(const T& A, const T& B) noexcept
{
    return (std::min)(A, B);
}

template <typename T> constexpr const T& Max(const T& A, const T& B) noexcept
{
    return (std::max)(A, B);
}

template <typename T> constexpr const T& Clamp(const T& Value, const T& Low, const T& High) noexcept
{
    return Min(Max(Value, Low), High);
}

inline bool IsFinite(float Value) noexcept
{
    return std::isfinite(Value);
}

inline bool IsFinite(double Value) noexcept
{
    return std::isfinite(Value);
}

inline float Pow(float Base, float Exponent) noexcept
{
    return std::pow(Base, Exponent);
}

inline float Round(float Value) noexcept
{
    return std::round(Value);
}

} // namespace LE::Math
