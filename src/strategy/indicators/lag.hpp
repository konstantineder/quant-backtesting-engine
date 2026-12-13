#pragma once
#include "strategy/observation.hpp"
#include "strategy/ring_buffer.hpp"
#include <span>
#include <vector>

namespace indicators {
class Lag {
public:
    explicit Lag(std::size_t periods = 1);
    [[nodiscard]] static Observation calculate(std::span<const Observation> values, std::size_t periods = 1);
    [[nodiscard]] static std::vector<Observation> batch(std::span<const Observation> values, std::size_t periods = 1);
    [[nodiscard]] Observation update(Observation input);
    [[nodiscard]] Observation value() const noexcept;
    [[nodiscard]] bool ready() const noexcept;
    [[nodiscard]] std::size_t periods() const noexcept;
    void reset() noexcept;
private:
    RingBuffer<Observation> buffer_;
    Observation value_;
};
} // namespace indicators
