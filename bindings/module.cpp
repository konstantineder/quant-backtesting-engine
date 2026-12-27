#include "api.hpp"
#include "python_strategy.hpp"
#include "batch.hpp"

PYBIND11_MODULE(_backtesting, module) {
    module.doc() = "Native symbolic strategy construction and C++ backtesting";
    python_api::bindIndicators(module);
    python_api::bindStrategy(module);
    python_api::bindResults(module);
    python_api::bindExecution(module);
    python_api::bindPythonStrategy(module);
    python_api::bindEngine(module);
    python_api::bindBatch(module);
}
