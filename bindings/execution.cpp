#include "api.hpp"
#include "strategy/graph/graph_evaluator.hpp"
#include "strategy/graph_strategy.hpp"
#include "strategy/mean_reversion_strategy.hpp"
#include "strategy/sma_crossover_strategy.hpp"
#include "strategy/strategy_policy.hpp"
#include <pybind11/numpy.h>
#include <pybind11/stl.h>
#include <charconv>
#include <cstdio>

namespace python_api {

Date parseDate(const std::string& value) {
    if (value.size() != 10 || value[4] != '-' || value[7] != '-')
        throw std::invalid_argument("Dates must have YYYY-MM-DD format");
    const auto number = [&](std::size_t offset, std::size_t count) {
        int result = 0;
        const auto [end, error] = std::from_chars(value.data() + offset, value.data() + offset + count, result);
        if (error != std::errc{} || end != value.data() + offset + count)
            throw std::invalid_argument("Invalid date component");
        return result;
    };
    const std::chrono::year_month_day date{std::chrono::year{number(0, 4)},
        std::chrono::month{static_cast<unsigned>(number(5, 2))},
        std::chrono::day{static_cast<unsigned>(number(8, 2))}};
    if (!date.ok()) throw std::invalid_argument("Invalid calendar date");
    return std::chrono::sys_days{date};
}

std::string formatDate(Date value) {
    const std::chrono::year_month_day date{value};
    char text[32];
    std::snprintf(text, sizeof(text), "%04d-%02u-%02u", int(date.year()), unsigned(date.month()), unsigned(date.day()));
    return text;
}

namespace {
using Array = py::array_t<double, py::array::c_style | py::array::forcecast>;
MarketMatrix matrix(const Array& array, std::size_t rows, std::size_t columns) {
    if (!((array.ndim() == 1 && columns == 1 && std::size_t(array.shape(0)) == rows) ||
          (array.ndim() == 2 && std::size_t(array.shape(0)) == rows && std::size_t(array.shape(1)) == columns)))
        throw std::invalid_argument("OHLCV arrays must have shape (dates, instruments); 1D is allowed for one instrument");
    MarketMatrix result(rows, columns);
    for (std::size_t i = 0; i < rows; ++i)
        for (std::size_t j = 0; j < columns; ++j) result(i, j) = array.data()[i * columns + j];
    return result;
}

template<StrategyPolicy S>
py::class_<S> bindNativeStrategy(py::module_& module, const char* name) {
    py::class_<S> strategy(module, name);
    strategy.def("fresh_instance", &S::freshInstance)
        .def_property_readonly("instrument_index", &S::instrumentIndex);

    return strategy;
}
} // namespace

void bindExecution(py::module_& module) {
    py::enum_<TradingConstraintMode>(module, "TradingConstraintMode")
        .value("UNRESTRICTED", TradingConstraintMode::UNRESTRICTED).value("CASH_ONLY", TradingConstraintMode::CASH_ONLY);
    py::class_<HistoricalMarketData, std::shared_ptr<HistoricalMarketData>>(module, "HistoricalMarketData")
        .def(py::init([](const std::vector<std::string>& dates, const std::vector<std::string>& ids,
                         const Array& open, const Array& high, const Array& low, const Array& close, const Array& volume) {
            std::vector<Date> parsed;
            for (const auto& date : dates) parsed.push_back(parseDate(date));
            OHLCVData bars{matrix(open, dates.size(), ids.size()), matrix(high, dates.size(), ids.size()),
                          matrix(low, dates.size(), ids.size()), matrix(close, dates.size(), ids.size()),
                          matrix(volume, dates.size(), ids.size())};
            return HistoricalMarketData{std::move(parsed), ids, std::move(bars)};
        }), py::arg("dates"), py::arg("instruments"), py::arg("open"), py::arg("high"),
            py::arg("low"), py::arg("close"), py::arg("volume"))
        .def("slice", [](const HistoricalMarketData& data, const py::object& start, const py::object& stop) {
            const auto boundary = [](const py::object& value) {
                if (!PyLong_Check(value.ptr()) || PyBool_Check(value.ptr()))
                    throw py::type_error("Slice boundaries must be integers, not bools");
                const auto index = PyLong_AsSize_t(value.ptr());
                if (PyErr_Occurred()) throw py::error_already_set();
                return index;
            };
            return data.slice(boundary(start), boundary(stop));
        }, py::arg("start"), py::arg("stop"))
        .def_property_readonly("num_bars", &HistoricalMarketData::numDates)
        .def_property_readonly("dates", [](const HistoricalMarketData& data) {
            std::vector<std::string> dates;
            for (std::size_t bar = 0; bar < data.numDates(); ++bar) dates.push_back(formatDate(data.date(bar)));
            return dates;
        })
        .def("ohlcv", [](const HistoricalMarketData& data, const py::object& instrument) {
            const auto slot = py::isinstance<py::str>(instrument)
                ? data.instrumentIndex(instrument.cast<std::string>()) : instrument.cast<std::size_t>();
            if (slot >= data.numInstruments()) throw py::index_error("Instrument index out of range");
            py::array_t<double> result({static_cast<py::ssize_t>(data.numDates()), py::ssize_t{5}});
            auto values = result.mutable_unchecked<2>();
            for (std::size_t i = 0; i < data.numDates(); ++i) {
                const auto bar = data.bar(i, slot);
                values(i, 0) = bar.open; values(i, 1) = bar.high; values(i, 2) = bar.low;
                values(i, 3) = bar.close; values(i, 4) = bar.volume;
            }
            return result;
        }, py::arg("instrument"))
        .def_property_readonly("instruments", &HistoricalMarketData::instrumentIds);
    bindNativeStrategy<MeanReversionStrategy>(module, "MeanReversionStrategy")
        .def(py::init<std::size_t, std::size_t, double, double>(),
             py::arg("instrument_index") = 0, py::arg("window") = 20,
             py::arg("entry") = 2.0, py::arg("exit") = 0.5)
        .def_property_readonly("window", &MeanReversionStrategy::window)
        .def_property_readonly("entry", &MeanReversionStrategy::entry)
        .def_property_readonly("exit", &MeanReversionStrategy::exit);
    bindNativeStrategy<SmaCrossoverStrategy>(module, "SmaCrossoverStrategy")
        .def(py::init<std::size_t, std::size_t, std::size_t>(),
             py::arg("instrument_index"), py::arg("short_window"), py::arg("long_window"))
        .def_property_readonly("short_window", &SmaCrossoverStrategy::shortWindow)
        .def_property_readonly("long_window", &SmaCrossoverStrategy::longWindow);

    module.attr("StatelessSmaCrossoverStrategy") = module.attr("SmaCrossoverStrategy");
    bindNativeStrategy<StatefulSmaCrossoverStrategy>(module, "StatefulSmaCrossoverStrategy")
        .def(py::init<std::size_t, std::size_t, std::size_t>(),
             py::arg("instrument_index"), py::arg("short_window"), py::arg("long_window"))
        .def_property_readonly("short_window", &StatefulSmaCrossoverStrategy::shortWindow)
        .def_property_readonly("long_window", &StatefulSmaCrossoverStrategy::longWindow);

    py::class_<GraphStrategy>(module, "GraphStrategy")
        .def("fresh_instance", &GraphStrategy::freshInstance)
        .def(py::init([](const CompiledStrategy& compiled, const py::dict& values) {
            const auto parameters = overrides(values);
            return GraphStrategy{compiled.plan, parameters};
        }), py::arg("compiled"), py::arg("overrides") = py::dict());

    py::class_<CompiledStrategy>(module, "CompiledStrategy")
        .def_property_readonly("required_history", [](const CompiledStrategy& s) { return s.plan->outputRequiredHistory(); })
        .def_property_readonly("num_nodes", [](const CompiledStrategy& s) { return s.plan->nodes().size(); })
        .def("evaluate", [](const CompiledStrategy& strategy, const HistoricalMarketData& data, const py::dict& values) {
            const auto parameters = overrides(values);
            std::vector<std::vector<std::optional<ScalarValue>>> result;
            {
                py::gil_scoped_release release;
                GraphRuntimeState runtime{strategy.plan, parameters};
                const GraphEvaluator evaluator;
                for (std::size_t bar = 0; bar < data.numDates(); ++bar) {
                    const auto evaluated = evaluator.evaluate(StrategyContext{data, bar}, runtime);
                    std::vector<std::optional<ScalarValue>> row;
                    for (std::size_t node = 0; node < evaluated.size(); ++node)
                        row.push_back(runtime.isValid(NodeId{node}) ? std::optional{evaluated[node]} : std::nullopt);
                    result.push_back(std::move(row));
                }
            }
            return result;
        }, py::arg("data"), py::arg("overrides") = py::dict());

}
} // namespace python_api
