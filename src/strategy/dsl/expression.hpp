#pragma once

#include "strategy/graph/node_id.hpp"
#include "strategy/graph/scalar_value.hpp"

#include <concepts>
#include <memory>
#include <type_traits>

namespace strategy::dsl {

class GraphBuilder;
namespace detail {
struct GraphBuildState;
struct ExpressionAccess;

// Only the documented literal types participate in implicit DSL conversion.
template<typename T>
concept ScalarLiteralType = std::same_as<T, bool> ||
    (std::signed_integral<T> && sizeof(T) <= sizeof(std::int64_t)) ||
    std::same_as<T, float> || std::same_as<T, double>;

class ScalarLiteral {
public:
    template<ScalarLiteralType T>
    ScalarLiteral(T value) {
        if constexpr (std::same_as<T, bool>) value_ = value;
        else if constexpr (std::signed_integral<T>) value_ = static_cast<std::int64_t>(value);
        else value_ = static_cast<double>(value);
    }

    [[nodiscard]] ScalarValue value() const;

private:
    ScalarValue value_;
};
} // namespace detail

// A symbolic graph-local handle, not an evaluated value. Copies share storage.
// Expressions keep the graph alive independently of the original builder.
class Expression {
public:
    [[nodiscard]] NodeId nodeId() const noexcept;

private:
    friend class GraphBuilder;
    friend struct detail::ExpressionAccess;
    Expression(std::shared_ptr<detail::GraphBuildState> state, NodeId node);

    std::shared_ptr<detail::GraphBuildState> state_;
    NodeId node_;
};

// These operators construct nodes; type checking is deferred to GraphCompiler.
// & and | are eager graph operations, with no C++ short-circuit semantics.
[[nodiscard]] Expression operator+(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator+(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator+(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator-(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator-(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator-(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator*(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator*(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator*(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator/(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator/(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator/(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator==(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator==(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator==(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator!=(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator!=(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator!=(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator<(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator<(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator<(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator<=(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator<=(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator<=(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator>(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator>(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator>(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator>=(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator>=(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator>=(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator&(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator&(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator&(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator|(const Expression& left, const Expression& right);
[[nodiscard]] Expression operator|(const Expression& left, detail::ScalarLiteral right);
[[nodiscard]] Expression operator|(detail::ScalarLiteral left, const Expression& right);

[[nodiscard]] Expression operator!(const Expression& input);

[[nodiscard]] Expression where(const Expression& condition,
                               const Expression& when_true, const Expression& when_false);
[[nodiscard]] Expression where(const Expression& condition,
                               const Expression& when_true, detail::ScalarLiteral when_false);
[[nodiscard]] Expression where(const Expression& condition,
                               detail::ScalarLiteral when_true, const Expression& when_false);
[[nodiscard]] Expression where(const Expression& condition,
                               detail::ScalarLiteral when_true, detail::ScalarLiteral when_false);

} // namespace strategy::dsl
