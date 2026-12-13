#pragma once
#include "strategy/observation.hpp"
#include "strategy/ring_buffer.hpp"
#include <span>
#include <vector>

namespace indicators {
class RollingStd {
public:
    explicit RollingStd(std::size_t window, std::size_t ddof = 0);
    [[nodiscard]] static Observation calculate(std::span<const Observation> values, std::size_t ddof = 0);
    [[nodiscard]] static std::vector<Observation> batch(std::span<const Observation> values, std::size_t window, std::size_t ddof = 0);
    [[nodiscard]] Observation update(Observation input);
    [[nodiscard]] Observation value() const;
    [[nodiscard]] std::size_t window() const noexcept;
    [[nodiscard]] std::size_t ddof() const noexcept;
    [[nodiscard]] bool ready() const noexcept;
    void reset() noexcept;
private:
    struct Statistics {
        long double origin = 0;
        long double mean = 0;
        long double m2 = 0;
        std::size_t valid_count = 0;
    };
    template<typename Range> static Statistics accumulate(const Range& values);
    static Observation finalize(const Statistics& statistics, std::size_t window, std::size_t ddof);
    void rebuild();
    RingBuffer<Observation> buffer_;
    std::size_t ddof_;
    Statistics statistics_;
    std::size_t updates_since_rebuild_ = 0;
};
} // namespace indicators
