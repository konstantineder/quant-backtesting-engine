#pragma once

#include "strategy/dsl/expression.hpp"

#include <cstddef>

namespace strategy::dsl {

// Symbolic construction only. Configuration validation uses StrategyGraph;
// compilation, numerical evaluation and warm-up retain their existing semantics.
[[nodiscard]] Expression lag(const Expression& input, std::size_t periods = 1);
[[nodiscard]] Expression sma(const Expression& input, std::size_t window);
[[nodiscard]] Expression ema(const Expression& input, double smoothing_factor, std::size_t period);
[[nodiscard]] Expression rollingStd(
    const Expression& input, std::size_t window, std::size_t ddof = 0
);

// Relative return: input / lag(input, periods) - 1.0. No extra node type.
// A valid historical zero divisor still throws during evaluation.
[[nodiscard]] Expression returns(const Expression& input, std::size_t periods = 1);

} // namespace strategy::dsl
