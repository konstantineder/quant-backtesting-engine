cmake_minimum_required(VERSION 3.20)
project(trader VERSION 1.0 LANGUAGES CXX)

# Written to the build directory so the editor's IntelliSense picks up the
# real compiler flags -- above all -std=c++20 -- instead of guessing.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)
find_package(Threads REQUIRED)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

add_library(trader STATIC
    src/strategy/dsl/expression.cpp
    src/strategy/dsl/graph_builder.cpp
    src/strategy/dsl/time_series.cpp
    src/strategy/mean_reversion_strategy.cpp
    src/market_data/market_data.cpp
    src/instrument/instrument_registry.cpp
    src/pricing_engine/pricer.cpp
    src/pricing_engine/black_scholes_pricer.cpp
    src/market_data/historical_market_data.cpp
    src/strategy/strategy_context.cpp
    src/strategy/sma_crossover_strategy.cpp
    src/strategy/graph/strategy_graph.cpp
    src/strategy/graph/scalar_value.cpp
    src/instrument/instrument_universe.cpp
    src/position/position_state.cpp
    src/instrument/instrument_trading_spec.cpp
    src/account/account.cpp
    src/analytics/account_valuator.cpp
    src/analytics/performance_metrics.cpp
    src/backtesting/backtest_engine.cpp
    src/analytics/performance_risk.cpp
    src/analytics/trading_activity.cpp
    src/strategy/graph/graph_compiler.cpp
    src/strategy/graph/compiled_strategy_graph.cpp
    src/strategy/graph/compiled_nodes.cpp
    src/strategy/graph/parameter_set.cpp
    src/strategy/graph/graph_evaluator.cpp
    src/strategy/graph/graph_runtime_state.cpp
    src/strategy/indicators/lag.cpp
    src/strategy/indicators/sma.cpp
    src/strategy/indicators/rolling_std.cpp
    src/strategy/graph/time_series/compilation.cpp
    src/strategy/graph_strategy.cpp
    src/strategy/indicators/ema.cpp
    src/backtesting/batch/candidate_result.cpp
    src/backtesting/batch/batch_config.cpp
    # pair_trading_strategy.cpp is a draft; add it once its own definitions exist.
)

target_include_directories(trader PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_features(trader PUBLIC cxx_std_20)

FetchContent_Declare(
    magic_enum
    URL https://github.com/Neargye/magic_enum/archive/refs/tags/v0.9.8.zip
    URL_HASH SHA256=16475c3b22250fce2e3a1b344fbc13a549b1259120e86ff60d09917c5ed35394
)
FetchContent_MakeAvailable(magic_enum)
target_link_libraries(trader PRIVATE magic_enum::magic_enum)
target_link_libraries(trader PUBLIC Threads::Threads)

set(EIGEN_BUILD_DOC OFF CACHE BOOL "" FORCE)
option(BUILD_TESTING "Enable creation of trader tests" ON)
set(QBE_BUILD_TESTING "${BUILD_TESTING}")
# Keep dependency tests disabled without overwriting the caller's cache option.
set(BUILD_TESTING OFF)
FetchContent_Declare(
    eigen
    GIT_REPOSITORY https://gitlab.com/libeigen/eigen.git
    GIT_TAG 3.4.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(eigen)
target_link_libraries(trader PUBLIC Eigen3::Eigen)

set(BUILD_TESTING "${QBE_BUILD_TESTING}")
include(CTest)

if(BUILD_TESTING)
    FetchContent_Declare(
        googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.zip
        URL_HASH SHA256=40d4ec942217dcc84a9ebe2a68584ada7d4a33a8ee958755763278ea1c5e18ff
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    add_executable(portfolio_tests
        test/strategy/dsl/test_expression.cpp
        test/strategy/dsl/test_graph_builder.cpp
        test/strategy/dsl/test_time_series.cpp
        test/strategy/graph/test_strategy_graph.cpp
        test/strategy/graph/test_graph_compiler.cpp
        test/strategy/graph/test_compiled_strategy_graph.cpp
        test/strategy/graph/test_parameter_set.cpp
        test/strategy/graph/test_graph_evaluator.cpp
        test/strategy/graph/test_graph_runtime_state.cpp
        test/strategy/graph/test_stateful_time_series.cpp
        test/strategy/graph/time_series/test_ring_buffer.cpp
        test/strategy/graph/time_series/test_kernels.cpp
        test/strategy/indicators/test_indicators.cpp
        test/strategy/indicators/test_ema.cpp
        test/strategy/graph/test_graph_strategy.cpp
        test/analytics/test_performance_risk.cpp
        test/analytics/test_trading_activity.cpp
        test/market_data/test_market_data.cpp
        test/market_data/test_market_context.cpp
        test/market_data/test_volatility_surface.cpp
        test/pricing/test_pricing_engine.cpp
        test/models/test_black_scholes.cpp
        test/instruments/test_instrument.cpp
        test/instruments/test_instrument_registry.cpp
        test/backtesting/batch/test_candidate_id.cpp
        test/backtesting/batch/test_batch_config.cpp
        test/backtesting/batch/test_batch_backend.cpp
        test/backtesting/batch/test_candidate_result.cpp
        test/backtesting/batch/test_batch_context.cpp
        test/backtesting/batch/test_backtest_job.cpp
        test/backtesting/batch/test_batch_validation.cpp
        test/backtesting/batch/test_native_batch_runner.cpp
        test/backtesting/test_historical_market_data.cpp
        test/backtesting/test_backtest_context.cpp
        test/backtesting/test_sma_crossover_strategy.cpp
        test/backtesting/test_strategy_policy.cpp
        test/trading/test_instrument_universe.cpp
        test/trading/test_trading_domain.cpp
        test/trading/test_order_state.cpp
        test/trading/test_pending_order_book.cpp
        test/trading/test_order_generator.cpp
        test/trading/test_instrument_trading_spec.cpp
        test/execution/test_execution_model.cpp
        test/execution/test_execution_model_policies.cpp
        test/execution/slippage/test_slippage_policy.cpp
        test/execution/commission/test_commission_policy.cpp
        test/backtesting/account/test_account.cpp
        test/valuation/test_account_valuation.cpp
        test/backtesting/engine/test_performance_metrics.cpp
        test/backtesting/engine/test_backtest_integration.cpp
        test/backtesting/engine/test_backtest_engine.cpp
        test/backtesting/test_trading_cost_integration.cpp
        test/execution/test_trading_constraints.cpp
        test/backtesting/test_trading_constraint_integration.cpp
        test/backtesting/test_liquidity_and_financing.cpp
        test/backtesting/test_risk_history.cpp
        test/backtesting/test_trading_activity_history.cpp
    )
    target_link_libraries(portfolio_tests PRIVATE trader GTest::gtest_main)

    add_executable(time_series_allocation_check test/strategy/graph/time_series/allocation_check.cpp)
    target_link_libraries(time_series_allocation_check PRIVATE trader)
    add_test(NAME TimeSeriesAllocationCheck COMMAND time_series_allocation_check)

    include(GoogleTest)
    gtest_discover_tests(portfolio_tests)
endif()


option(BUILD_PYTHON_BINDINGS "Build the optional backtesting Python package" ON)
option(BUILD_BENCHMARKS "Build offline time-series benchmarks" OFF)

if(BUILD_PYTHON_BINDINGS)
    find_package(Python 3.10 REQUIRED COMPONENTS Interpreter Development.Module)
    execute_process(COMMAND "${Python_EXECUTABLE}" -m pybind11 --cmakedir
        OUTPUT_VARIABLE pybind11_DIR OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE pybind11_status)
    if(NOT pybind11_status EQUAL 0)
        message(FATAL_ERROR "Install pybind11 into the selected Python environment")
    endif()
    find_package(pybind11 CONFIG REQUIRED)
    set_target_properties(trader PROPERTIES POSITION_INDEPENDENT_CODE ON)
    pybind11_add_module(_backtesting bindings/module.cpp bindings/indicators.cpp bindings/strategy.cpp bindings/execution.cpp bindings/results.cpp bindings/engine.cpp bindings/batch.cpp bindings/python_strategy.cpp)
    target_link_libraries(_backtesting PRIVATE trader)
    set_target_properties(_backtesting PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/python/backtesting")
    # Mirror the complete Python package for the CMake development build.
    file(GLOB_RECURSE QBE_PYTHON_SOURCES CONFIGURE_DEPENDS
        RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/python"
        "python/backtesting/*.py" "python/backtesting/*.pyi" "python/backtesting/py.typed")
    foreach(QBE_PYTHON_SOURCE IN LISTS QBE_PYTHON_SOURCES)
        configure_file("python/${QBE_PYTHON_SOURCE}" "python/${QBE_PYTHON_SOURCE}" COPYONLY)
    endforeach()
    # Remove the obsolete generated facade stub after moving native stubs.
    file(REMOVE "${CMAKE_BINARY_DIR}/python/backtesting/__init__.pyi")
    install(TARGETS _backtesting LIBRARY DESTINATION backtesting COMPONENT python)
    install(DIRECTORY python/backtesting/ DESTINATION backtesting COMPONENT python_sources
        FILES_MATCHING PATTERN "*.py" PATTERN "*.pyi" PATTERN "py.typed"
        PATTERN "__pycache__" EXCLUDE)
    if(BUILD_TESTING)
        add_test(NAME PythonAPI COMMAND "${Python_EXECUTABLE}" -m pytest -q "${CMAKE_CURRENT_SOURCE_DIR}/test/python")
        set_tests_properties(PythonAPI PROPERTIES ENVIRONMENT "PYTHONPATH=${CMAKE_BINARY_DIR}/python:${CMAKE_CURRENT_SOURCE_DIR}/examples")
    endif()
endif()

if(BUILD_BENCHMARKS)
    add_executable(time_series_benchmark benchmarks/time_series_benchmark.cpp)
    target_link_libraries(time_series_benchmark PRIVATE trader)
    target_compile_definitions(time_series_benchmark PRIVATE QBE_BENCHMARK_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
endif()
