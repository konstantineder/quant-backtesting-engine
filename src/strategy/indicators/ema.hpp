#pragma once

#include "strategy/observation.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace indicators {

class EMA {
public:
    // Seed with the first period valid samples; alpha weights the new sample.
    // Missing samples are skipped and retain the previous value once ready.
    explicit EMA(std::size_t period, double smoothing_factor);

    // Stateless API
    [[nodiscard]] static Observation calculate(
        std::span<const Observation> values,
        double smoothing_factor,
        std::size_t period
    );

    [[nodiscard]] static std::vector<Observation> batch(
        std::span<const Observation> values,
        double smoothing_factor,
        std::size_t period
    );

    [[nodiscard]] static Observation calculate(
        std::span<const double> values,
        double smoothing_factor,
        std::size_t period
    );

    // Stateful API
    [[nodiscard]] Observation update(Observation input);
    [[nodiscard]] Observation value() const;

    [[nodiscard]] std::size_t period() const noexcept;
    [[nodiscard]] bool ready() const noexcept;

    void reset() noexcept;

private:
    struct Statistics {
        long double ema = 0;
        long double initial_sum = 0;
        long double initial_correction = 0;
        std::size_t valid_count = 0;
    };

    template<typename Range>
    static Statistics accumulate(const Range& values, double smoothing_factor, std::size_t period);

    static void validateConfiguration(std::size_t period, double smoothing_factor);
    static void advance(Statistics& statistics, Observation input,
                        std::size_t period, double smoothing_factor);

    static Observation finalize(
        const Statistics& statistics,
        std::size_t period
    );
    std::size_t period_;
    double smoothing_factor_;
    Statistics statistics_;
};

} // namespace indicators
