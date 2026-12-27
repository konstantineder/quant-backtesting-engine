import csv
import json
from dataclasses import replace
from pathlib import Path

import numpy as np
import pytest
from backtesting.batch import (BatchConfig, BatchBackend, MarketDataSpec, ProcessBatchRunner, ProcessCandidateResult)
from backtesting.batch.process_worker import load_market_data
from test_process_batch import spec, make_job, metric_tuple
from test_batch_runner import market
from test_optimizer import make_optimizer


def factory_for(spec):
    return lambda cid, p: make_job(spec, cid, factory='PythonMeanReversionStrategy', kwargs={'window': p['window']})


@pytest.mark.parametrize('backend', [BatchBackend.AUTO, BatchBackend.PROCESS])
def test_python_holdout_matches_manual(spec, market, backend):
    universe, data = market
    original = spec.to_payload()
    optimizer = make_optimizer(factory_for(spec))
    result = optimizer.run(universe=universe, data=data, batch_config=BatchConfig(backend, 2))
    assert isinstance(result.test_result, ProcessCandidateResult)
    assert result.test_result.metrics.num_bars == 8
    assert all(r.metrics.num_bars == 8 for r in result.candidate_results)
    selected = result.ranking.best
    job = optimizer.algorithm.make_job(selected.candidate_id+'-test', selected.parameters)
    manual = ProcessBatchRunner().run([replace(job, data=MarketDataSpec(dict(spec.files), 8, 16))],
                                       BatchConfig(max_workers=1))[0]
    assert metric_tuple(result.test_result.metrics) == metric_tuple(manual.metrics)
    assert result.test_result.diagnostics['data_load_count'] == 1
    assert spec.to_payload() == original


def test_test_data_perturbation_and_repeatability(spec, market, tmp_path):
    universe, data = market
    baseline = make_optimizer(factory_for(spec)).run(universe=universe, data=data, batch_config=BatchConfig(max_workers=1))
    with Path(spec.files['MSFT']).open() as stream:
        rows = list(csv.DictReader(stream))
    for i, row in enumerate(rows[8:]):
        for name in ('Open', 'High', 'Low', 'Close'):
            row[name] = str(float(row[name]) * (1+i*.2))
    path = tmp_path / 'changed.csv'
    with path.open('w', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=rows[0].keys())
        writer.writeheader()
        writer.writerows(rows)
    changed_spec = MarketDataSpec({'MSFT': str(path)})
    changed = make_optimizer(factory_for(changed_spec)).run(universe=universe, data=load_market_data(changed_spec),
                                                           batch_config=BatchConfig(max_workers=1))
    assert changed.selected_parameters == baseline.selected_parameters
    assert [metric_tuple(r.metrics) for r in changed.candidate_results] == [metric_tuple(r.metrics) for r in baseline.candidate_results]


def test_versions_and_native_slice_equivalence(spec, market):
    _, data = market
    assert spec.to_payload()['schema_version'] == 1
    bounded = MarketDataSpec(dict(spec.files), 4, 12)
    payload = bounded.to_payload()
    assert payload['schema_version'] == 2
    restored = MarketDataSpec.from_payload(json.loads(json.dumps(payload)))
    assert restored.to_payload() == payload
    np.testing.assert_array_equal(load_market_data(restored).ohlcv(0), data.ohlcv(0)[4:12])
    assert load_market_data(restored).dates == data.dates[4:12]
    assert MarketDataSpec.from_payload(spec.to_payload()).stop_bar is None
    for start, stop in [(-1, None), (True, 4), (0, False), (2, 2), (3, 2)]:
        with pytest.raises(ValueError):
            MarketDataSpec(dict(spec.files), start, stop)
    for version in (True, 0, 3):
        with pytest.raises(ValueError):
            MarketDataSpec.from_payload({**payload, 'schema_version': version})
    with pytest.raises(IndexError):
        load_market_data(MarketDataSpec(dict(spec.files), 0, 100))


def test_python_no_winner_and_history_boundary(spec, market, monkeypatch):
    universe, data = market
    result = make_optimizer(factory_for(spec), [lambda c: False]).run(
        universe=universe, data=data, batch_config=BatchConfig(max_workers=1))
    assert result.test_result is None
    assert result.selected_parameters is None
    assert all(r.diagnostics['data_load_count'] == 1 for r in result.candidate_results)


def test_source_mismatch_fails_before_workers(spec, market, monkeypatch):
    import backtesting.batch.batch_runner as module
    universe, data = market
    monkeypatch.setattr(module, 'ProcessBatchRunner', lambda: pytest.fail('workers started'))
    with pytest.raises(ValueError, match='reference data'):
        make_optimizer(factory_for(spec)).run(universe=universe, data=data.slice(0, 15))
