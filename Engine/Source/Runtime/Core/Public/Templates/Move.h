#pragma once

#include <utility>

namespace LE
{

// Give up ownership of a named value at an engine API boundary.
template <typename T> constexpr T&& Move(T& Value) noexcept
{
    return std::move(Value);
}

} // namespace LE
