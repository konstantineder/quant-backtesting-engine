#include "strategy/graph/scalar_value.hpp"

#include <type_traits>

ScalarType scalarTypeOf(const ScalarValue& value) {
    return std::visit([](const auto& v) -> ScalarType {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, double>) {
            return ScalarType::DOUBLE;
        } else if constexpr (std::is_same_v<T, std::int64_t>) {
            return ScalarType::INT64;
        } else {
            static_assert(std::is_same_v<T, bool>, "Unhandled ScalarValue type");
            return ScalarType::BOOL;
        }
    }, value);
}
