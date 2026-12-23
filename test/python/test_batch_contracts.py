"""Transferable descriptions preserve configuration without executing user code."""
import builtins
import json
from pathlib import Path
import pickle

import numpy as np
import pytest
from backtesting.batch import MarketDataSpec, PythonBacktestJob, PythonStrategySpec


def job():
    return PythonBacktestJob(
        "candidate-0042",
        PythonStrategySpec("not_imported.strategies", "Container.Strategy", {"window": 20, "nested": {"values": [True, None, 2.]}}),
        MarketDataSpec({"MSFT": "missing/MSFT.csv", "AAPL": "missing/AAPL.csv"}),
        parameters={"window": 20, "nested": [1, {"entry": 2.}]},
        backtest_config={"initial_cash": 12345., "bars_per_year": 365.,
            "trading_constraint_mode": "CASH_ONLY", "record_signals": False,
            "financing": {"cash_interest_rate": .01, "borrowing_rate": .02,
                "short_borrow_rate": .03, "day_count_basis": 360.,
                "dividends": [{"instrument": 1, "date": "2024-01-03", "amount_per_unit": .25}]}},
        execution_config={"commission_bps": 1., "slippage_bps": 2.})


def test_full_job_roundtrip_keeps_every_field_and_instrument_order():
    original = job()
    payload = original.to_payload()
    restored = PythonBacktestJob.from_payload(json.loads(json.dumps(payload, sort_keys=True, allow_nan=False)))
    assert restored == original
    assert list(restored.data.files) == ["MSFT", "AAPL"]
    assert all(Path(path).is_absolute() for path in restored.data.files.values())
    assert restored.strategy.kwargs["window"] == 20
    assert restored.backtest_config["record_signals"] is False
    assert restored.backtest_config["financing"]["dividends"][0]["instrument"] == 1
    assert PythonBacktestJob.from_payload(pickle.loads(pickle.dumps(payload))) == original


@pytest.mark.parametrize("spec", [PythonStrategySpec("strategies", "Factory", {"window": 20}), MarketDataSpec({"MSFT": "x.csv"})])
def test_nested_descriptions_roundtrip_independently(spec):
    assert type(spec).from_payload(json.loads(json.dumps(spec.to_payload()))) == spec


def test_input_output_and_restored_payloads_do_not_alias_job():
    original = job()
    payload = original.to_payload()
    restored = PythonBacktestJob.from_payload(payload)
    payload["strategy"]["kwargs"]["nested"]["values"].append("changed")
    payload["parameters"]["nested"][1]["entry"] = 99.
    payload["backtest_config"]["financing"]["dividends"][0]["amount_per_unit"] = 99.
    payload["data"]["files"][0]["path"] = "/changed.csv"
    payload["execution_config"]["commission_bps"] = 99.
    assert original == restored
    assert original.execution_config["commission_bps"] == 1.
    assert original.to_payload()["parameters"]["nested"][1]["entry"] == 2.


def test_constructor_copies_nested_sources_and_description_objects():
    kwargs = {"nested": [1]}
    files = {"MSFT": "a.csv"}
    strategy = PythonStrategySpec("strategies", "Factory", kwargs)
    data = MarketDataSpec(files)
    parameters = {"nested": [2]}
    config = {"financing": {"dividends": [{"instrument": 0, "date": "2024-01-01", "amount_per_unit": 1.}]}}
    execution = {"commission_bps": 1.}
    result = PythonBacktestJob("owned", strategy, data, parameters, config, execution)
    kwargs["nested"].append(99)
    strategy.kwargs["nested"].append(88)
    files.clear()
    data.files.clear()
    parameters["nested"].clear()
    config["financing"]["dividends"].clear()
    execution["commission_bps"] = 99.
    assert result.strategy.kwargs == {"nested": [1]}
    assert list(result.data.files) == ["MSFT"]
    assert result.parameters == {"nested": [2]}
    assert len(result.backtest_config["financing"]["dividends"]) == 1
    assert result.execution_config["commission_bps"] == 1.


@pytest.mark.parametrize("name", ["", "module.<locals>.Factory", "<lambda>", "a..b", "a-b", "class"])
def test_invalid_factory_names_are_rejected(name):
    with pytest.raises(ValueError):
        PythonStrategySpec("valid_module", name)
    with pytest.raises(ValueError):
        PythonStrategySpec(name, "Factory")


@pytest.mark.parametrize("value", [lambda: None, object(), np.array([1.]), np.float64(1.), (1, 2), {1: "x"}, float("nan"), float("inf"), -float("inf")])
def test_non_json_values_are_rejected_without_string_coercion(value):
    with pytest.raises((ValueError, TypeError)):
        PythonStrategySpec("strategies", "Factory", {"value": value})
    payload = job().to_payload()
    payload["parameters"]["bad"] = value
    with pytest.raises((ValueError, TypeError)):
        PythonBacktestJob.from_payload(payload)


def test_cyclic_metadata_is_rejected():
    cyclic = []
    cyclic.append(cyclic)
    with pytest.raises(ValueError, match="cycles"):
        PythonStrategySpec("strategies", "Factory", {"bad": cyclic})


@pytest.mark.parametrize("version", [None, 0, 2, True, "1"])
@pytest.mark.parametrize("spec", [PythonStrategySpec("strategies", "Factory"), MarketDataSpec({"MSFT": "x.csv"}), job()])
def test_unknown_versions_are_rejected(spec, version):
    payload = spec.to_payload()
    payload["schema_version"] = version
    with pytest.raises(ValueError, match="schema_version"):
        type(spec).from_payload(payload)


@pytest.mark.parametrize("spec", [PythonStrategySpec("strategies", "Factory"), MarketDataSpec({"MSFT": "x.csv"}), job()])
def test_missing_or_extra_fields_are_rejected(spec):
    payload = spec.to_payload()
    payload.pop(next(key for key in payload if key != "schema_version"))
    with pytest.raises(ValueError):
        type(spec).from_payload(payload)
    payload = spec.to_payload()
    payload["unexpected"] = 1
    with pytest.raises(ValueError):
        type(spec).from_payload(payload)


def test_invalid_ids_data_and_configuration_shapes_are_rejected():
    with pytest.raises(ValueError):
        PythonBacktestJob("", job().strategy, job().data)
    with pytest.raises(TypeError):
        PythonBacktestJob(42, job().strategy, job().data)
    for files in ({}, {"": "x.csv"}, {"MSFT": ""}, {"MSFT": 42}):
        with pytest.raises((ValueError, TypeError)):
            MarketDataSpec(files)
    payload = job().data.to_payload()
    payload["files"].append(payload["files"][0])
    with pytest.raises(ValueError, match="Duplicate instrument"):
        MarketDataSpec.from_payload(payload)
    for config in ({"record_signals": 1}, {"unknown": 1}, {"trading_constraint_mode": "OTHER"},
                   {"financing": {"dividends": [{"date": "2024-01-01"}]}}, {"initial_cash": float("inf")}):
        with pytest.raises((ValueError, TypeError)):
            PythonBacktestJob("bad", job().strategy, job().data, backtest_config=config)


def test_serialization_does_not_import_strategy_or_read_data(monkeypatch):
    original_import = builtins.__import__
    def guarded_import(name, *args, **kwargs):
        if name.startswith("not_imported"):
            raise AssertionError("description creation must not import user strategies")
        return original_import(name, *args, **kwargs)
    def fail(*args, **kwargs):
        raise AssertionError("description creation must not open data files")
    with monkeypatch.context() as context:
        context.setattr(builtins, "__import__", guarded_import)
        context.setattr(builtins, "open", fail)
        context.setattr(Path, "open", fail)
        original = job()
        restored = PythonBacktestJob.from_payload(original.to_payload())
    assert restored == original


def test_defaults_are_complete_and_do_not_share_mutable_containers():
    a = PythonBacktestJob("a", PythonStrategySpec("strategies", "Factory"), MarketDataSpec({"MSFT": "a.csv"}))
    b = PythonBacktestJob("b", a.strategy, a.data)
    a.backtest_config["financing"]["dividends"].append({"instrument": 0})
    assert b.backtest_config["financing"]["dividends"] == []
    assert b.backtest_config["initial_cash"] == 100000.
    assert b.execution_config == {"commission_bps": 0., "slippage_bps": 0.}
