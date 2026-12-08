#pragma once
#include <cstddef>
#include <variant>

struct LagConfig { std::size_t periods; };
struct SMAConfig { std::size_t window; };
struct RollingStdConfig { std::size_t window; std::size_t ddof = 0; };
using TimeSeriesConfig = std::variant<LagConfig, SMAConfig, RollingStdConfig>;

void validate(const LagConfig& config);
void validate(const SMAConfig& config);
void validate(const RollingStdConfig& config);
