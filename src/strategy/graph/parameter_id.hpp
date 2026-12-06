#pragma once

#include <cstddef>
#include <compare>

class ParameterId {
public:
    constexpr explicit ParameterId(std::size_t value) noexcept
        : value_(value) {}

    constexpr std::size_t value() const noexcept { return value_; }

    friend constexpr bool operator==(ParameterId, ParameterId) noexcept = default;
    friend constexpr auto operator<=>(ParameterId, ParameterId) noexcept = default;

private:
    std::size_t value_;
};
