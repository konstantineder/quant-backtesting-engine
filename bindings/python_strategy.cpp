#include "python_strategy.hpp"
#include "execution/commission/proportional_commission.hpp"
#include "execution/slippage/fixed_bps_slippage.hpp"
#include <pybind11/stl.h>
#include <stdexcept>
#include <utility>

namespace python_api {

PythonStrategyContext::PythonStrategyContext(
    std::shared_ptr<const HistoricalMarketData> data, std::size_t bar
) : data_(std::move(data)), context_(*data_, bar) {}

const StrategyContext& PythonStrategyContext::context() const noexcept { return context_; }

py::array_t<double> PythonStrategyContext::closeHistory(
    std::size_t instrument, std::size_t window, std::size_t lookback
) const {
    if (window == 0) throw std::invalid_argument("History window must be positive");
    if (instrument >= context_.numInstruments()) throw std::out_of_range("Instrument index out of range");
    if (lookback > context_.currentIndex() || window - 1 > context_.currentIndex() - lookback)
        throw std::out_of_range("History window exceeds available history");
    py::array_t<double> result(window);
    auto values = result.mutable_unchecked<1>();
    for (std::size_t i = 0; i < window; ++i)
        values(i) = context_.close(instrument, lookback + window - 1 - i);
    return result;
}

PythonStrategyAdapter::PythonStrategyAdapter(
    const py::object& strategy, std::shared_ptr<const HistoricalMarketData> data
) : data_(std::move(data)) {
    if (!data_) throw std::invalid_argument("Market data must not be null");
    if (!py::hasattr(strategy, "on_bar"))
        throw py::type_error("Strategy requires an object with callable on_bar(context)");
    callback_ = strategy.attr("on_bar");
    if (!PyCallable_Check(callback_.ptr()))
        throw py::type_error("Strategy requires an object with callable on_bar(context)");
}

StrategyDecision PythonStrategyAdapter::onBar(const StrategyContext& context) {
    py::gil_scoped_acquire acquire;
    const PythonStrategyContext python_context{data_, context.currentIndex()};
    const py::object result = callback_(py::cast(python_context, py::return_value_policy::copy));
    if (result.is_none()) return std::nullopt;
    if (py::isinstance<TargetWeights>(result)) return PortfolioTarget{result.cast<TargetWeights>()};
    if (py::isinstance<TargetQuantities>(result)) return PortfolioTarget{result.cast<TargetQuantities>()};
    throw py::type_error("on_bar must return None, TargetWeights, or TargetQuantities");
}

static_assert(StrategyPolicy<PythonStrategyAdapter>);

namespace {
template<typename Target>
void bindTarget(py::module_& module, const char* name) {
    py::class_<Target>(module, name)
        .def(py::init<std::vector<double>>(), py::arg("values"))
        .def_property_readonly("values", [](const Target& target) {
            std::vector<double> values;
            values.reserve(target.size());
            for (std::size_t i = 0; i < target.size(); ++i) values.push_back(target[i]);
            return values;
        })
        .def("__len__", &Target::size)
        .def("__getitem__", [](const Target& target, py::ssize_t index) {
            if (index < 0) index += static_cast<py::ssize_t>(target.size());
            if (index < 0 || static_cast<std::size_t>(index) >= target.size()) throw py::index_error();
            return target[static_cast<std::size_t>(index)];
        }, py::arg("index"));
}
} // namespace

void bindPythonStrategy(py::module_& module) {
    bindTarget<TargetWeights>(module, "TargetWeights");
    bindTarget<TargetQuantities>(module, "TargetQuantities");
    py::class_<Bar>(module, "Bar")
        .def_readonly("open", &Bar::open).def_readonly("high", &Bar::high)
        .def_readonly("low", &Bar::low).def_readonly("close", &Bar::close)
        .def_readonly("volume", &Bar::volume);
    py::class_<PythonStrategyContext>(module, "StrategyContext")
        .def_property_readonly("bar_index", [](const PythonStrategyContext& value) { return value.context().currentIndex(); })
        .def_property_readonly("date", [](const PythonStrategyContext& value) { return formatDate(value.context().currentDate()); })
        .def_property_readonly("num_instruments", [](const PythonStrategyContext& value) { return value.context().numInstruments(); })
        .def_property_readonly("instruments", [](const PythonStrategyContext& value) { return value.context().instrumentIds(); })
        .def("instrument_index", [](const PythonStrategyContext& value, const std::string& id) {
            return value.context().instrumentIndex(id);
        }, py::arg("instrument"))
        .def("close", [](const PythonStrategyContext& value, std::size_t instrument, std::size_t lookback) {
            return value.context().close(instrument, lookback);
        }, py::arg("instrument"), py::arg("lookback") = 0)
        .def("close", [](const PythonStrategyContext& value, const std::string& instrument, std::size_t lookback) {
            return value.context().close(value.context().instrumentIndex(instrument), lookback);
        }, py::arg("instrument"), py::arg("lookback") = 0)
        .def("bar", [](const PythonStrategyContext& value, std::size_t instrument, std::size_t lookback) {
            return value.context().bar(instrument, lookback);
        }, py::arg("instrument"), py::arg("lookback") = 0)
        .def("bar", [](const PythonStrategyContext& value, const std::string& instrument, std::size_t lookback) {
            return value.context().bar(instrument, lookback);
        }, py::arg("instrument"), py::arg("lookback") = 0)
        .def("close_history", &PythonStrategyContext::closeHistory,
             py::arg("instrument"), py::arg("window"), py::arg("lookback") = 0)
        .def("close_history", [](const PythonStrategyContext& value, const std::string& instrument,
                                 std::size_t window, std::size_t lookback) {
            return value.closeHistory(value.context().instrumentIndex(instrument), window, lookback);
        }, py::arg("instrument"), py::arg("window"), py::arg("lookback") = 0);
}

void bindPythonStrategyRun(py::class_<BacktestEngine>& engine) {
    using Model = ExecutionModel<FixedBpsSlippage, ProportionalCommission>;
    // Generic Python fallback must be registered after the native policy overloads.
    engine.def("run", [](const BacktestEngine& engine, const py::object& strategy,
                         const InstrumentUniverse& universe, std::shared_ptr<HistoricalMarketData> data,
                         const Model& execution_model) {
        PythonStrategyAdapter adapter{strategy, data};
        // Release around the native loop; the adapter acquires only for callbacks.
        // This scope reacquires before argument/exception cleanup touches Python.
        py::gil_scoped_release release;
        return engine.run(adapter, universe, *data, execution_model);
    }, py::arg("strategy"), py::arg("universe"), py::arg("data").none(false),
       py::arg("execution_model") = Model{FixedBpsSlippage{0}, ProportionalCommission{0}});
}

} // namespace python_api
