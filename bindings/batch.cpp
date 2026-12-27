#include "batch.hpp"
#include "backtesting/batch/native_batch_runner.hpp"

#include <pybind11/stl.h>
#include <cstdint>
#include <limits>
#include <utility>

namespace python_api {
namespace {
using Model = BatchExecutionModel;

Model defaultModel() { return Model{FixedBpsSlippage{0.}, ProportionalCommission{0.}}; }

ScalarValue integer(std::size_t value) {
    if (value > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max()))
        throw std::invalid_argument("Job integer parameter exceeds int64 metadata range");
    return static_cast<std::int64_t>(value);
}

py::dict parameters(std::span<const ParameterOverride> values) {
    py::dict result;
    for (const auto& value : values)
        result[py::str(value.name)] = std::visit([](auto item) { return py::cast(item); }, value.value);
    return result;
}

template<typename Job>
void bindMetadata(py::class_<Job>& type) {
    type.def_property_readonly("candidate_id", [](const Job& job) { return job.id.value(); })
        .def_property_readonly("parameters", [](const Job& job) { return parameters(job.parameters); })
        .def_property_readonly("config", [](const Job& job) { return job.config; })
        .def_property_readonly("execution_model", [](const Job& job) { return job.execution_model; });
}

template<typename Job>
std::vector<CandidateResult> runJobs(const NativeBatchRunner& runner, const py::sequence& source, const InstrumentUniverse& universe,
                                     const std::shared_ptr<HistoricalMarketData>& data, BatchConfig config) {
    std::vector<Job> jobs;
    jobs.reserve(source.size());
    for (const auto item : source) {
        if (!py::isinstance<Job>(item))
            throw py::type_error("Native batches require one homogeneous job type; Python callbacks and mixed job types are unsupported");
        jobs.push_back(item.cast<const Job&>());
    }
    const BatchContext context{std::cref(*data), std::cref(universe)};
    std::vector<CandidateResult> results;
    {
        py::gil_scoped_release release;
        results = runner.run(std::span<const Job>{jobs}, context, config);
    }
    return results;
}

template<typename Job>
void bindSmaJob(py::module_& module, const char* name) {
    py::class_<Job> type(module, name);
    type.def(py::init([](std::string id, std::size_t instrument, std::size_t short_window,
                         std::size_t long_window, BacktestConfig config, Model execution) {
        return Job{CandidateId{std::move(id)}, {instrument, short_window, long_window},
                   {{"instrument_index", integer(instrument)}, {"short_window", integer(short_window)},
                    {"long_window", integer(long_window)}}, std::move(config), std::move(execution)};
    }), py::arg("candidate_id"), py::arg("instrument_index"), py::arg("short_window"), py::arg("long_window"),
        py::arg("config") = BacktestConfig{}, py::arg("execution_model") = defaultModel())
        .def_property_readonly("instrument_index", [](const Job& job) { return job.factory.instrument_index; })
        .def_property_readonly("short_window", [](const Job& job) { return job.factory.short_window; })
        .def_property_readonly("long_window", [](const Job& job) { return job.factory.long_window; });
    bindMetadata(type);
}
} // namespace

void bindBatch(py::module_& module) {
    py::enum_<BatchBackend>(module, "BatchBackend")
        .value("AUTO", BatchBackend::AUTO).value("NATIVE", BatchBackend::NATIVE).value("PROCESS", BatchBackend::PROCESS);
    py::enum_<BacktestStatus>(module, "BacktestStatus")
        .value("SUCCESS", BacktestStatus::SUCCESS).value("FAILED", BacktestStatus::FAILED);
    py::enum_<BacktestErrorPhase>(module, "BacktestErrorPhase")
        .value("INITIALIZATION", BacktestErrorPhase::INITIALIZATION)
        .value("EXECUTION", BacktestErrorPhase::EXECUTION).value("METRICS", BacktestErrorPhase::METRICS);
    py::class_<BatchConfig>(module, "BatchConfig")
        .def(py::init([](BatchBackend backend, std::optional<std::size_t> max_workers) {
            BatchConfig config{backend, max_workers};
            (void)resolveWorkerCount(config, 0, 0);
            return config;
        }), py::arg("backend") = BatchBackend::AUTO, py::arg("max_workers") = py::none())
        .def_readwrite("backend", &BatchConfig::backend).def_readwrite("max_workers", &BatchConfig::max_workers);
    py::class_<BacktestError>(module, "BacktestError")
        .def_property_readonly("phase", [](const BacktestError& error) { return error.phase; })
        .def_property_readonly("message", [](const BacktestError& error) { return error.message; });
    py::class_<CandidateResult>(module, "CandidateResult")
        .def_property_readonly("candidate_id", [](const CandidateResult& result) { return result.id().value(); })
        .def_property_readonly("parameters", [](const CandidateResult& result) { return parameters(result.parameters()); })
        .def_property_readonly("status", &CandidateResult::status)
        .def_property_readonly("metrics", [](const CandidateResult& result) -> std::optional<PerformanceMetrics> {
            if (const auto* metrics = result.metrics()) return *metrics;
            return std::nullopt;
        })
        .def_property_readonly("error", [](const CandidateResult& result) -> std::optional<BacktestError> {
            if (const auto* error = result.error()) return *error;
            return std::nullopt;
        });

    py::class_<GraphBacktestJob> graph(module, "GraphJob");
    graph.def(py::init([](std::string id, const py::object& compiled, const py::dict& values,
                          BacktestConfig config, Model execution) {
        if (!py::isinstance<CompiledStrategy>(compiled))
            throw py::type_error("GraphJob requires a CompiledStrategy from GraphBuilder.compile_plan(universe), not a GraphStrategy");
        return GraphBacktestJob{CandidateId{std::move(id)}, compiled.cast<const CompiledStrategy&>().plan,
                                overrides(values), std::move(config), std::move(execution)};
    }), py::arg("candidate_id"), py::arg("compiled"), py::arg("overrides") = py::dict(),
        py::arg("config") = BacktestConfig{}, py::arg("execution_model") = defaultModel())
        .def_property_readonly("compiled", [](const GraphBacktestJob& job) { return CompiledStrategy{job.graph}; })
        .def_property_readonly("overrides", [](const GraphBacktestJob& job) { return parameters(job.parameters); });
    bindMetadata(graph);

    py::class_<MeanReversionJob> mean(module, "MeanReversionJob");
    mean.def(py::init([](std::string id, std::size_t instrument, std::size_t window, double entry,
                         double exit, BacktestConfig config, Model execution) {
        return MeanReversionJob{CandidateId{std::move(id)}, {instrument, window, entry, exit},
            {{"instrument_index", integer(instrument)}, {"window", integer(window)}, {"entry", entry}, {"exit", exit}},
            std::move(config), std::move(execution)};
    }), py::arg("candidate_id"), py::arg("instrument_index") = 0, py::arg("window") = 20,
        py::arg("entry") = 2., py::arg("exit") = .5, py::arg("config") = BacktestConfig{},
        py::arg("execution_model") = defaultModel())
        .def_property_readonly("instrument_index", [](const MeanReversionJob& job) { return job.factory.instrument_index; })
        .def_property_readonly("window", [](const MeanReversionJob& job) { return job.factory.window; })
        .def_property_readonly("entry", [](const MeanReversionJob& job) { return job.factory.entry; })
        .def_property_readonly("exit", [](const MeanReversionJob& job) { return job.factory.exit; });
    bindMetadata(mean);
    bindSmaJob<SmaCrossoverJob>(module, "SmaCrossoverJob");
    bindSmaJob<StatefulSmaCrossoverJob>(module, "StatefulSmaCrossoverJob");

    py::class_<NativeBatchRunner>(module, "NativeBatchRunner")
        .def(py::init<>())
        .def("run", [](const NativeBatchRunner& runner, const py::sequence& jobs, const py::object& universe_owner,
                       std::shared_ptr<HistoricalMarketData> data, BatchConfig config) {
            // universe_owner stays alive (including registry keep_alive) until after
            // GIL reacquisition. Workers only see the const native reference.
            if (PyUnicode_Check(jobs.ptr()) || PyBytes_Check(jobs.ptr()) || PyByteArray_Check(jobs.ptr()))
                throw py::type_error("jobs must be a sequence of native job descriptions, not text or bytes");
            if (!py::isinstance<InstrumentUniverse>(universe_owner)) throw py::type_error("universe must be an InstrumentUniverse");
            const auto& universe = universe_owner.cast<const InstrumentUniverse&>();
            if (jobs.size() == 0 || py::isinstance<GraphBacktestJob>(jobs[0])) return runJobs<GraphBacktestJob>(runner, jobs, universe, data, config);
            if (py::isinstance<MeanReversionJob>(jobs[0])) return runJobs<MeanReversionJob>(runner, jobs, universe, data, config);
            if (py::isinstance<SmaCrossoverJob>(jobs[0])) return runJobs<SmaCrossoverJob>(runner, jobs, universe, data, config);
            if (py::isinstance<StatefulSmaCrossoverJob>(jobs[0])) return runJobs<StatefulSmaCrossoverJob>(runner, jobs, universe, data, config);
            throw py::type_error("NativeBatchRunner accepts GraphJob or native strategy jobs; Python callbacks/factories are unsupported");
        }, py::arg("jobs"), py::arg("universe"), py::arg("data").none(false), py::arg("config") = BatchConfig{});
}
} // namespace python_api
