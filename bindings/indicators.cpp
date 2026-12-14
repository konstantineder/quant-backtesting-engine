#include "api.hpp"
#include "strategy/indicators/lag.hpp"
#include "strategy/indicators/sma.hpp"
#include "strategy/indicators/ema.hpp"
#include "strategy/indicators/rolling_std.hpp"
#include <pybind11/stl.h>

namespace python_api {
namespace {
template<typename Indicator>
py::class_<Indicator> bindIndicator(py::module_& module, const char* name) {
    return py::class_<Indicator>(module, name)
        .def("update", &Indicator::update, py::arg("input"))
        .def("reset", &Indicator::reset)
        .def_property_readonly("value", &Indicator::value)
        .def_property_readonly("ready", &Indicator::ready);
}
}
void bindIndicators(py::module_& module) {
    using namespace indicators;
    bindIndicator<SMA>(module, "SMA")
        .def(py::init<std::size_t>(), py::arg("window"))
        .def_property_readonly("window", &SMA::window)
        .def_static("calculate", [](const std::vector<Observation>& values) {
            return SMA::calculate(values);
        }, py::arg("values"), py::call_guard<py::gil_scoped_release>())
        .def_static("batch", [](const std::vector<Observation>& values, std::size_t window) {
            return SMA::batch(values, window);
        }, py::arg("values"), py::arg("window"), py::call_guard<py::gil_scoped_release>());
    bindIndicator<EMA>(module, "EMA")
        .def(py::init<std::size_t, double>(), py::arg("period"), py::arg("smoothing_factor"))
        .def_property_readonly("period", &EMA::period)
        .def_static("calculate", [](const std::vector<Observation>& values, double smoothing_factor, std::size_t period) {
            return EMA::calculate(values, smoothing_factor, period);
        }, py::arg("values"), py::arg("smoothing_factor"), py::arg("period"), py::call_guard<py::gil_scoped_release>())
        .def_static("batch", [](const std::vector<Observation>& values,double smoothing_factor , std::size_t period) {
            return EMA::batch(values, smoothing_factor, period);
        }, py::arg("values"), py::arg("smoothing_factor"), py::arg("period"), py::call_guard<py::gil_scoped_release>());
    bindIndicator<RollingStd>(module, "RollingStd")
        .def(py::init<std::size_t, std::size_t>(), py::arg("window"), py::arg("ddof") = 0)
        .def_property_readonly("window", &RollingStd::window)
        .def_property_readonly("ddof", &RollingStd::ddof)
        .def_static("calculate", [](const std::vector<Observation>& values, std::size_t ddof) {
            return RollingStd::calculate(values, ddof);
        }, py::arg("values"), py::arg("ddof") = 0, py::call_guard<py::gil_scoped_release>())
        .def_static("batch", [](const std::vector<Observation>& values, std::size_t window, std::size_t ddof) {
            return RollingStd::batch(values, window, ddof);
        }, py::arg("values"), py::arg("window"), py::arg("ddof") = 0, py::call_guard<py::gil_scoped_release>());
    bindIndicator<Lag>(module, "Lag")
        .def(py::init<std::size_t>(), py::arg("periods") = 1)
        .def_property_readonly("periods", &Lag::periods)
        .def_static("calculate", [](const std::vector<Observation>& values, std::size_t periods) {
            return Lag::calculate(values, periods);
        }, py::arg("values"), py::arg("periods") = 1, py::call_guard<py::gil_scoped_release>())
        .def_static("batch", [](const std::vector<Observation>& values, std::size_t periods) {
            return Lag::batch(values, periods);
        }, py::arg("values"), py::arg("periods") = 1, py::call_guard<py::gil_scoped_release>());
}
} // namespace python_api
