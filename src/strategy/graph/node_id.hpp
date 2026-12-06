#pragma once

#include <cstddef>
#include <compare>

class NodeId {
public:
    constexpr explicit NodeId(std::size_t value) noexcept
        : value_(value) {}

    constexpr std::size_t value() const noexcept { return value_; }

    friend constexpr bool operator==(
        NodeId,
        NodeId
    ) noexcept = default;

    friend constexpr auto operator<=>(
        NodeId,
        NodeId
    ) noexcept = default;

private:
    std::size_t value_;
};
