#include "strategy/graph/strategy_graph.hpp"
#include "strategy/graph/time_series/compilation.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <type_traits>
#include <utility>

NodeId StrategyGraph::timeSeries(std::vector<NodeId> inputs, TimeSeriesConfig config) {
    return add(TimeSeriesNode{std::move(inputs), std::move(config)});
}
NodeId StrategyGraph::lag(NodeId input, std::size_t periods) {
    return timeSeries({input}, LagConfig{periods});
}
NodeId StrategyGraph::sma(NodeId input, std::size_t window) {
    return timeSeries({input}, SMAConfig{window});
}
NodeId StrategyGraph::rollingStd(NodeId input, std::size_t window, std::size_t ddof) {
    return timeSeries({input}, RollingStdConfig{window, ddof});
}

NodeId StrategyGraph::add(Node node) {
    const auto validate_dependency = [this](NodeId id) {
        if (id.value() >= nodes_.size()) {
            throw std::out_of_range("Node dependency must already exist in graph");
        }
    };
    std::visit([&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, ConstantNode>) {
            if (std::holds_alternative<double>(value.value)) {
                if (!std::isfinite(std::get<double>(value.value))) {
                    throw std::invalid_argument("Graph constant must be finite");
                }
            }
        } else if constexpr (std::is_same_v<T, NotNode>) {
            validate_dependency(value.input);
        } else if constexpr (std::is_same_v<T, TimeSeriesNode>) {
            validateTimeSeriesDefinition(value);
            for (const auto input : value.inputs) validate_dependency(input);
        } else if constexpr (std::is_same_v<T, WhereNode>) {
            validate_dependency(value.condition);
            validate_dependency(value.when_true);
            validate_dependency(value.when_false);
        } else if constexpr (std::is_same_v<T, MarketDataNode>) {
            switch (value.field) {
                case MarketDataField::OPEN:
                case MarketDataField::HIGH:
                case MarketDataField::LOW:
                case MarketDataField::CLOSE:
                case MarketDataField::VOLUME:
                    break;
                default:
                    throw std::invalid_argument("Unknown market data field");
            }
        } else if constexpr (std::is_same_v<T, ParameterNode>) {
            if (value.parameter.value() >= parameters_.size()) {
                throw std::out_of_range("Parameter node must reference an existing parameter");
            }
        } else {
            // Every remaining alternative is a concrete binary node, not a
            // nested variant. Operand type checking belongs to the compiler.
            if constexpr (std::is_same_v<T, CompareNode>) {
                switch (value.operation) {
                    case ComparisonOperator::EQUAL:
                    case ComparisonOperator::NOT_EQUAL:
                    case ComparisonOperator::GREATER:
                    case ComparisonOperator::GREATER_EQUAL:
                    case ComparisonOperator::LESS:
                    case ComparisonOperator::LESS_EQUAL:
                        break;
                    default:
                        throw std::invalid_argument("Unknown comparison operator");
                }
            }
            validate_dependency(value.left);
            validate_dependency(value.right);
        }
    }, node);

    // Validate before mutation. The vector's noexcept-movable Node values
    // preserve its state even if storage allocation fails.
    const NodeId id{nodes_.size()};
    nodes_.push_back(std::move(node));
    return id;
}

void StrategyGraph::setOutputDefinition(GraphOutputDefinition definition) {
    switch (definition.target_kind) {
        case TargetKind::WEIGHTS:
        case TargetKind::QUANTITIES:
            break;
        default:
            throw std::invalid_argument("Unknown graph target kind");
    }
    switch (definition.emission_mode) {
        case EmissionMode::EVERY_BAR:
        case EmissionMode::ON_CHANGE:
            break;
        default:
            throw std::invalid_argument("Unknown graph emission mode");
    }
    if (definition.targets.empty()) {
        throw std::invalid_argument("Output definition must have at least one target");
    }
    if (definition.emit_when && definition.emit_when->value() >= nodes_.size()) {
        throw std::out_of_range("Emission condition node must already exist in graph");
    }
    std::vector<InstrumentId> seen_instruments;
    seen_instruments.reserve(definition.targets.size());
    for (const auto& target : definition.targets) {
        if (target.value.value() >= nodes_.size()) {
            throw std::out_of_range("Output target node must already exist in graph");
        }
        if (std::find(seen_instruments.begin(), seen_instruments.end(), target.instrument) != seen_instruments.end()) {
            throw std::invalid_argument("Output definition must not have duplicate instruments");
        }
        seen_instruments.push_back(target.instrument);
    }
    output_definition_ = std::move(definition);
}

const std::optional<GraphOutputDefinition>& StrategyGraph::outputDefinition() const noexcept {
    return output_definition_;
}

ParameterId StrategyGraph::addParameter(ParameterDefinition definition) {
    if (definition.name.empty()) {
        throw std::invalid_argument("Parameter name must not be empty");
    }
    if (std::find_if(parameters_.begin(), parameters_.end(),
                     [&](const ParameterDefinition& p) { return p.name == definition.name; }) != parameters_.end()) {
        throw std::invalid_argument("Parameter name must be unique");
    }
    if (std::holds_alternative<double>(definition.default_value) &&
        !std::isfinite(std::get<double>(definition.default_value))) {
        throw std::invalid_argument("Floating-point parameter default must be finite");
    }
    const ParameterId id{parameters_.size()};
    parameters_.push_back(std::move(definition));
    return id;
}

const ParameterDefinition& StrategyGraph::parameter(ParameterId id) const {
    if (id.value() >= parameters_.size()) {
        throw std::out_of_range("ParameterId out of range");
    }
    return parameters_[id.value()];
}

std::span<const ParameterDefinition> StrategyGraph::parameters() const noexcept {
    return std::span<const ParameterDefinition>(parameters_);
}

const Node& StrategyGraph::node(NodeId id) const {
    if (id.value() >= nodes_.size()) {
        throw std::out_of_range("NodeId out of range");
    }
    return nodes_[id.value()];
}

std::span<const Node> StrategyGraph::nodes() const noexcept {
    return std::span<const Node>(nodes_);
}

std::size_t StrategyGraph::size() const noexcept {
    return nodes_.size();
}
