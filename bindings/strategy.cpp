#include "api.hpp"
#include "strategy/dsl/time_series.hpp"
#include "strategy/dsl/expression_access.hpp"
#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph_strategy.hpp"
#include <pybind11/stl.h>

namespace python_api {
using namespace strategy::dsl;

ScalarValue scalar(const py::handle& value) {
    if (PyBool_Check(value.ptr())) return value.cast<bool>();
    if (PyLong_Check(value.ptr())) {
        const auto integer = PyLong_AsLongLong(value.ptr());
        if (PyErr_Occurred()) throw py::error_already_set();
        return static_cast<std::int64_t>(integer);
    }
    if (PyFloat_Check(value.ptr())) return value.cast<double>();
    throw py::type_error("Expected a bool, signed 64-bit integer, float, or Expression operand");
}

std::vector<ParameterOverride> overrides(const py::dict& values) {
    std::vector<ParameterOverride> result;
    for (const auto& [key, value] : values) result.push_back({key.cast<std::string>(), scalar(value)});
    return result;
}

std::shared_ptr<const CompiledStrategyGraph> compile(
    const StrategyGraph& graph, const std::vector<std::string>& instruments
) {
    InstrumentRegistry registry;
    for (const auto& id : instruments) registry.registerInstrument(Equity{id, id});
    const auto universe = InstrumentUniverse::fromInstrumentIds(instruments, registry);
    return std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph, universe));
}

namespace {
Expression operand(const Expression& anchor, const py::handle& value) {
    if (py::isinstance<Expression>(value)) return value.cast<Expression>();
    // Avoid exposing internal ScalarLiteral adapters to Python.
    return std::visit([&](auto number) {
        return strategy::dsl::detail::ExpressionAccess::constant(anchor, number);
    }, scalar(value));
}

Expression makeWhere(const Expression& condition, const py::object& yes, const py::object& no) {
    // Validate all branch ownership and literal types before inserting nodes.
    for (const auto& branch : {yes, no}) {
        if (py::isinstance<Expression>(branch))
            detail::ExpressionAccess::requireSameGraph(condition, branch.cast<Expression>());
        else (void)scalar(branch);
    }
    return where(condition, operand(condition, yes), operand(condition, no));
}

template<typename Function, typename... Args>
void bindSeries(py::module_& module, py::class_<Expression>& expression,
                const char* name, Function function, const Args&... args) {
    module.def(name, function, py::arg("input"), args...);
    expression.def(name, function, args...);
}
} // namespace

void bindStrategy(py::module_& module) {
    py::enum_<TargetKind>(module, "TargetKind")
        .value("WEIGHTS", TargetKind::WEIGHTS).value("QUANTITIES", TargetKind::QUANTITIES);
    py::enum_<EmissionMode>(module, "EmissionMode")
        .value("ON_CHANGE", EmissionMode::ON_CHANGE).value("EVERY_BAR", EmissionMode::EVERY_BAR);
    py::class_<Expression> expression(module, "Expression");
    expression.def_property_readonly("node_id", [](const Expression& value) { return value.nodeId().value(); })
        .def("__bool__", [](const Expression&) -> bool {
            throw py::type_error("A symbolic Expression has no truth value; use &, | and ~ instead of and, or and not");
        })
        .def("__invert__", [](const Expression& value) { return !value; }, py::is_operator())
        .def("__neg__", [](const Expression& value) { return value * std::int64_t{-1}; }, py::is_operator());
    expression.def("__add__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left + right.cast<Expression>();
        return std::visit([&](auto value) { return left + value; }, scalar(right));
    }, py::is_operator());
    expression.def("__radd__", [](const Expression& right, const py::object& left) {
        if (py::isinstance<Expression>(left)) return left.cast<Expression>() + right;
        return std::visit([&](auto value) { return value + right; }, scalar(left));
    }, py::is_operator());
    expression.def("__sub__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left - right.cast<Expression>();
        return std::visit([&](auto value) { return left - value; }, scalar(right));
    }, py::is_operator());
    expression.def("__rsub__", [](const Expression& right, const py::object& left) {
        if (py::isinstance<Expression>(left)) return left.cast<Expression>() - right;
        return std::visit([&](auto value) { return value - right; }, scalar(left));
    }, py::is_operator());
    expression.def("__mul__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left * right.cast<Expression>();
        return std::visit([&](auto value) { return left * value; }, scalar(right));
    }, py::is_operator());
    expression.def("__rmul__", [](const Expression& right, const py::object& left) {
        if (py::isinstance<Expression>(left)) return left.cast<Expression>() * right;
        return std::visit([&](auto value) { return value * right; }, scalar(left));
    }, py::is_operator());
    expression.def("__truediv__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left / right.cast<Expression>();
        return std::visit([&](auto value) { return left / value; }, scalar(right));
    }, py::is_operator());
    expression.def("__rtruediv__", [](const Expression& right, const py::object& left) {
        if (py::isinstance<Expression>(left)) return left.cast<Expression>() / right;
        return std::visit([&](auto value) { return value / right; }, scalar(left));
    }, py::is_operator());
    expression.def("__eq__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left == right.cast<Expression>();
        return std::visit([&](auto value) { return left == value; }, scalar(right));
    }, py::is_operator());
    expression.def("__ne__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left != right.cast<Expression>();
        return std::visit([&](auto value) { return left != value; }, scalar(right));
    }, py::is_operator());
    expression.def("__lt__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left < right.cast<Expression>();
        return std::visit([&](auto value) { return left < value; }, scalar(right));
    }, py::is_operator());
    expression.def("__le__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left <= right.cast<Expression>();
        return std::visit([&](auto value) { return left <= value; }, scalar(right));
    }, py::is_operator());
    expression.def("__gt__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left > right.cast<Expression>();
        return std::visit([&](auto value) { return left > value; }, scalar(right));
    }, py::is_operator());
    expression.def("__ge__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left >= right.cast<Expression>();
        return std::visit([&](auto value) { return left >= value; }, scalar(right));
    }, py::is_operator());
    expression.def("__and__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left & right.cast<Expression>();
        return std::visit([&](auto value) { return left & value; }, scalar(right));
    }, py::is_operator());
    expression.def("__rand__", [](const Expression& right, const py::object& left) {
        if (py::isinstance<Expression>(left)) return left.cast<Expression>() & right;
        return std::visit([&](auto value) { return value & right; }, scalar(left));
    }, py::is_operator());
    expression.def("__or__", [](const Expression& left, const py::object& right) {
        if (py::isinstance<Expression>(right)) return left | right.cast<Expression>();
        return std::visit([&](auto value) { return left | value; }, scalar(right));
    }, py::is_operator());
    expression.def("__ror__", [](const Expression& right, const py::object& left) {
        if (py::isinstance<Expression>(left)) return left.cast<Expression>() | right;
        return std::visit([&](auto value) { return value | right; }, scalar(left));
    }, py::is_operator());
    bindSeries(module, expression, "lag", &lag, py::arg("periods") = 1);
    bindSeries(module, expression, "sma", &sma, py::arg("window"));
    bindSeries(module, expression, "ema", &ema, py::arg("smoothing_factor"), py::arg("period"));
    bindSeries(module, expression, "rolling_std", &rollingStd, py::arg("window"), py::arg("ddof") = 0);
    bindSeries(module, expression, "returns", &returns, py::arg("periods") = 1);
    module.def("where", &makeWhere, py::arg("condition"), py::arg("when_true"), py::arg("when_false"));
    expression.def("where", &makeWhere, py::arg("when_true"), py::arg("when_false"));

    py::class_<GraphBuilder>(module, "GraphBuilder")
        .def(py::init<>())
        .def("constant", [](GraphBuilder& builder, const py::object& value) { return builder.constant(scalar(value)); }, py::arg("value"))
        .def("parameter", [](GraphBuilder& builder, std::string name, const py::object& value) {
            return builder.parameter({std::move(name), scalar(value)});
        }, py::arg("name"), py::arg("default"))
        .def("close", [](GraphBuilder& builder, std::string id) { return builder.close(InstrumentId{std::move(id)}); }, py::arg("instrument"))
        .def_property_readonly("num_nodes", [](const GraphBuilder& builder) { return builder.graph().size(); })
        .def("set_output", [](GraphBuilder& builder, const py::dict& targets,
                              std::optional<Expression> guard, TargetKind kind, EmissionMode mode) {
            std::vector<std::pair<InstrumentId, Expression>> entries;
            for (const auto& [key, value] : targets) entries.emplace_back(InstrumentId{key.cast<std::string>()}, value.cast<Expression>());
            builder.setOutput(std::move(entries), guard, kind, mode);
        }, py::arg("targets"), py::arg("emit_when") = py::none(),
           py::arg("target_kind") = TargetKind::WEIGHTS, py::arg("emission_mode") = EmissionMode::ON_CHANGE)
        .def("compile_plan", [](const GraphBuilder& builder, const InstrumentUniverse& universe) {
            return CompiledStrategy{
                std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(builder.graph(), universe))};
        }, py::arg("universe"))
        .def("compile", [](const GraphBuilder& builder, const InstrumentUniverse& universe) {
            return GraphStrategy{
                std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(builder.graph(), universe))};
        }, py::arg("universe"));
}
} // namespace python_api
