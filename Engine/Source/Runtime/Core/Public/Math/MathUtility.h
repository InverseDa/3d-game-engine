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

inline float Sin(float Radians) noexcept
{
    return std::sin(Radians);
}

inline float Cos(float Radians) noexcept
{
    return std::cos(Radians);
}

inline float Asin(float Value) noexcept
{
    return std::asin(Value);
}

inline float Atan2(float Y, float X) noexcept
{
    return std::atan2(Y, X);
}

inline float Pow(float Base, float Exponent) noexcept
{
    return std::pow(Base, Exponent);
}

inline float Round(float Value) noexcept
{
    return std::round(Value);
}

inline float Abs(float Value) noexcept
{
    return std::fabs(Value);
}

inline double Abs(double Value) noexcept
{
    return std::fabs(Value);
}

inline float Sqrt(float Value) noexcept
{
    return std::sqrt(Value);
}

inline double Sqrt(double Value) noexcept
{
    return std::sqrt(Value);
}

} // namespace LE::Math
