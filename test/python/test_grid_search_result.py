from optimizer_fixture import optimizer
import csv
import os
import subprocess
import sys

import pytest
from backtesting.batch import ProcessCandidateResult, ProcessBacktestError, BacktestErrorPhase
from backtesting.optimization import OptimizationResult, GridSearch, GridSearchConfig, ParameterGrid
from test_ranking import success, search, objective
from test_batch_runner import market
from test_process_batch import spec
from test_grid_search import factory


def failed(candidate_id, message='bad, "value"\nsecond line'):
    return ProcessCandidateResult.failure(candidate_id, {},
        ProcessBacktestError(BacktestErrorPhase.EXECUTION, message, 'ValueError', 'trace'))


def test_records_and_csv(tmp_path):
    source = search([success('a', .1), failed('failed'), success('b', .3), success('c', .2)])
    source.parameters_by_id['a']['total_return'] = 'parameter value'
    ranking = optimizer.rank(source, objective=objective(), constraints=[lambda c: c.candidate_id != 'c'])
    rows = optimizer.to_records(source, ranking=ranking)
    assert [r['candidate_id'] for r in rows] == ['a', 'failed', 'b', 'c']
    assert rows[0]['parameter.total_return'] == 'parameter value'
    assert rows[0]['metric.total_return'] == .1
    assert rows[0]['ranking.rank'] == 2
    assert rows[1]['status'] == 'FAILED'
    assert rows[1]['metric.total_return'] is None
    assert rows[1]['ranking.exclusion_reason'] == 'failed'
    assert rows[1]['error.phase'] == 'EXECUTION'
    assert rows[3]['ranking.exclusion_reason'] == 'constraint_rejected'
    assert [r['candidate_id'] for r in optimizer.to_records(source, ranking=ranking, order='ranked')] == ['b', 'a', 'failed', 'c']
    path = tmp_path / 'result.csv'
    optimizer.to_csv(source, path, ranking=ranking, order='ranked')
    with path.open(newline='') as stream:
        csv_rows = list(csv.DictReader(stream))
    assert csv_rows[0]['candidate_id'] == 'b'
    assert csv_rows[2]['error.message'] == 'bad, "value"\nsecond line'
    assert csv_rows[2]['metric.total_return'] == ''
    rows[0]['parameter.window'] = 999
    assert optimizer.to_records(source)[0]['parameter.window'] == 2
    # Records own values; no persistent report cache duplicates result state.
    source.parameters_by_id['a']['window'] = 100
    assert optimizer.to_records(source)[0]['parameter.window'] == 100
    assert rows[0]['parameter.window'] == 999


def test_ranking_validation():
    source = search([success('a', .1)])
    unrelated = search([success('a', .1)])
    with pytest.raises(ValueError, match='execution'):
        optimizer.to_records(source, ranking=optimizer.rank(unrelated, objective=objective()))
    ranking = optimizer.rank(source, objective=objective())
    source.parameters_by_id['a']['window'] = 100
    with pytest.raises(ValueError, match='parameters'):
        optimizer.to_records(source, ranking=ranking)
    with pytest.raises(TypeError):
        optimizer.to_records(source, ranking='invalid')
    duplicate = search([success('a', .1), success('a', .2)])
    with pytest.raises(ValueError, match='Duplicate'):
        optimizer.to_records(duplicate)


def test_empty_and_unranked_result(tmp_path):
    result = OptimizationResult([], {}, 6, 0, 6)
    assert optimizer.to_records(result) == []
    assert result.skipped_count == 6
    optimizer.to_csv(result, tmp_path / 'empty.csv')
    assert (tmp_path / 'empty.csv').read_text().startswith('candidate_id,status,')
    with pytest.raises(ValueError, match='requires a ranking'):
        optimizer.to_records(result, order='ranked')
    with pytest.raises(ValueError, match='order'):
        optimizer.to_records(result, order='other')


def test_missing_annual_return():
    assert optimizer.to_records(search([success('a', .1, annual=None)]))[0]['metric.annual_return'] is None


def test_real_native_records(market):
    universe, data = market
    source = GridSearch(GridSearchConfig(ParameterGrid({'window': [3, 5]}), factory)).run(
        universe=universe, data=data)
    rows = optimizer.to_records(source, ranking=optimizer.rank(source, objective=objective()))
    assert len(rows) == 2
    assert rows[0]['metric.total_return'] == source.candidate_results[0].metrics.total_return
    assert rows[1]['parameter.window'] == 5


def test_no_matplotlib_import_or_execution():
    script = '''
import sys
from importlib.abc import MetaPathFinder
class Block(MetaPathFinder):
    def find_spec(self, fullname, path, target=None):
        if fullname == "matplotlib" or fullname.startswith("matplotlib."):
            raise ModuleNotFoundError("blocked", name="matplotlib")
sys.meta_path.insert(0, Block())
import backtesting.optimization as api
from backtesting.optimization import OptimizationResult, ObjectiveConfig, OptimizationDirection
from backtesting.batch import MetricsSnapshot, ProcessCandidateResult, BatchRunner
BatchRunner.run = lambda *a, **k: (_ for _ in ()).throw(AssertionError("execution"))
assert not hasattr(api, "OptimizationReport")
assert not hasattr(api, "rank_candidates")
assert OptimizationResult.__module__.endswith("optimization_result")
c = ProcessCandidateResult.success("a", {}, MetricsSnapshot(.1, .1, .2, .3, .4, 10))
r = OptimizationResult([c], {"a": {"window": 5}}, 1, 1, 0)
assert not hasattr(r, "report")
assert not hasattr(r, "rank")
assert not hasattr(r, "plot")
from backtesting.optimization import Optimizer, TrainTestEvaluator, GridSearch, GridSearchConfig, ParameterGrid
from backtesting.batch import MeanReversionJob
optimizer = Optimizer(algorithm=GridSearch(GridSearchConfig(ParameterGrid({}), lambda cid, p: MeanReversionJob(cid))),
    evaluator=TrainTestEvaluator(objective=ObjectiveConfig("total_return", OptimizationDirection.MAXIMIZE)))
ranking = optimizer.rank(r, objective=ObjectiveConfig("total_return", OptimizationDirection.MAXIMIZE))
assert optimizer.to_records(r, ranking=ranking)[0]["ranking.rank"] == 1
assert not any(k == "matplotlib" or k.startswith("matplotlib.") for k in sys.modules)
try:
    optimizer.plot(r, x="window")
except ImportError as error:
    assert "[plot]" in str(error)
else:
    raise AssertionError("Expected missing plotting dependency")
'''
    subprocess.run([sys.executable, '-c', script], check=True, env=os.environ.copy())


@pytest.fixture
def plt():
    matplotlib = pytest.importorskip('matplotlib')
    matplotlib.use('Agg', force=True)
    from matplotlib import pyplot
    yield pyplot
    pyplot.close('all')


def test_curve_gap_fixed_and_svg(plt, tmp_path, monkeypatch):
    source = search([success('a', .1), failed('b'), success('c', .3), success('d', .4)])
    source.parameters_by_id.clear()
    source.parameters_by_id.update({
        'a': {'window': 10, 'entry': 2.0}, 'b': {'window': 20, 'entry': 2.0},
        'c': {'window': 30, 'entry': 2.0}, 'd': {'window': 10, 'entry': 3.0},
    })
    figure, ax = plt.subplots()
    assert optimizer.plot(source, x='window', metric='total_return', fixed={'entry': 2.0}, ax=ax) is figure
    import numpy as np
    assert list(ax.lines[0].get_xdata()) == [10, 20, 30]
    assert np.isnan(ax.lines[0].get_ydata()[1])
    monkeypatch.setattr(plt, 'show', lambda: pytest.fail('show called'))
    figure = optimizer.plot(source, x='window', fixed={'entry': 2.0})
    figure.savefig(tmp_path / 'curve.svg')
    assert (tmp_path / 'curve.svg').read_text().find('<svg') >= 0


def test_heatmap_values_and_missing_cells(plt):
    source = search([success('a', .1), failed('b'), success('c', .3)])
    source.parameters_by_id.clear()
    source.parameters_by_id.update({
        'a': {'window': 10, 'entry': 1.0}, 'b': {'window': 20, 'entry': 1.0},
        'c': {'window': 20, 'entry': 2.0},
    })
    figure, ax = plt.subplots()
    assert optimizer.plot(source, x='window', y='entry', metric='total_return', ax=ax) is figure
    values = ax.images[0].get_array()
    assert values.shape == (2, 2)
    assert values[0, 0] == .1 and values[1, 1] == .3
    assert values.mask.tolist() == [[False, True], [True, False]]
    assert [t.get_text() for t in ax.get_xticklabels()] == ['10', '20']
    assert [t.get_text() for t in ax.get_yticklabels()] == ['1.0', '2.0']


def test_plot_slice_errors(plt):
    source = search([success('a', .1), success('b', .2)])
    source.parameters_by_id.clear()
    source.parameters_by_id.update({'a': {'x': 1, 'y': 'a'}, 'b': {'x': 1, 'y': 'b'}})
    with pytest.raises(ValueError, match='Ambiguous'):
        optimizer.plot(source, x='x')
    with pytest.raises(ValueError, match='numeric'):
        optimizer.plot(source, x='y')
    for kwargs in [dict(x='unknown'), dict(x='x', metric='bad'),
                   dict(x='x', fixed={'unknown': 1}), dict(x='x', fixed={'x': 1})]:
        with pytest.raises(ValueError):
            optimizer.plot(source, **kwargs)
    with pytest.raises(ValueError, match='No plottable'):
        optimizer.plot(source, x='x', fixed={'y': 'absent'})
    with pytest.raises(ValueError, match='distinct'):
        optimizer.plot(source, x='x', y='x')
    with pytest.raises(ValueError, match='No plottable'):
        optimizer.plot(search([failed('a')]), x='window')


def test_records_are_independent_values():
    candidate = success('a', .1)
    source = search([candidate])
    ranking = optimizer.rank(source, objective=objective())
    records = optimizer.to_records(source, ranking=ranking)
    object.__setattr__(candidate.metrics, 'total_return', float('nan'))
    assert records[0]['metric.total_return'] == .1
    assert optimizer.to_records(source)[0]['metric.total_return'] is None
    assert records[0]['ranking.objective_value'] == .1


def test_heatmap_categorical_and_ambiguous_duplicates(plt):
    source = search([success('a', .1), success('b', .2)])
    source.parameters_by_id.clear()
    source.parameters_by_id.update({'a': {'policy': 'first', 'enabled': False},
                                    'b': {'policy': 'second', 'enabled': True}})
    ax = optimizer.plot(source, x='policy', y='enabled').axes[0]
    assert [t.get_text() for t in ax.get_xticklabels()] == ['first', 'second']
    assert [t.get_text() for t in ax.get_yticklabels()] == ['False', 'True']
    source.parameters_by_id['b'].update(source.parameters_by_id['a'])
    with pytest.raises(ValueError, match='Ambiguous'):
        optimizer.plot(source, x='policy', y='enabled')
