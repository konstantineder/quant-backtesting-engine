#pragma once

#include "strategy/observation.hpp"
#include "strategy/ring_buffer.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace indicators {

class SMA {
public:
    explicit SMA(std::size_t window);

    // Stateless API
    [[nodiscard]] static Observation calculate(
        std::span<const Observation> values
    );

    [[nodiscard]] static std::vector<Observation> batch(
        std::span<const Observation> values,
        std::size_t window
    );

    [[nodiscard]] static Observation calculate(std::span<const double> values);

    // Stateful API
    [[nodiscard]] Observation update(Observation input);
    [[nodiscard]] Observation value() const;

    [[nodiscard]] std::size_t window() const noexcept;
    [[nodiscard]] bool ready() const noexcept;

    void reset() noexcept;

private:
    struct Statistics {
        long double sum = 0;
        std::size_t valid_count = 0;
    };

    template<typename Range>
    static Statistics accumulate(const Range& values);

    static Observation finalize(
        const Statistics& statistics,
        std::size_t window
    );

    void rebuild();

    RingBuffer<Observation> buffer_;
    Statistics statistics_;
    std::size_t updates_since_rebuild_ = 0;
};

} // namespace indicators
