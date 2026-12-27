from optimizer_fixture import optimizer
from types import SimpleNamespace

import pytest
from backtesting.batch import (
    BacktestStatus, BacktestErrorPhase, MetricsSnapshot, ProcessCandidateResult,
    ProcessBacktestError, BatchConfig,
)
from backtesting.optimization import (
    GridSearch, GridSearchConfig, OptimizationResult, ParameterGrid,
    ObjectiveConfig, OptimizationDirection as Direction, ExclusionReason as Reason,
)
from test_process_batch import spec, make_job
from test_batch_runner import market
from test_grid_search import factory


def success(candidate_id, value, annual=.1, drawdown=.2):
    return ProcessCandidateResult.success(candidate_id, {'backend': True},
        MetricsSnapshot(value, annual, drawdown, .3, value, 20))


def search(results):
    return OptimizationResult(results, {r.candidate_id: {'window': i + 2} for i, r in enumerate(results)},
                            len(results), len(results), 0)


def objective(metric='total_return', direction=Direction.MAXIMIZE):
    return ObjectiveConfig(metric, direction)


@pytest.mark.parametrize('direction, expected', [
    (Direction.MAXIMIZE, ['b', 'c', 'a', 'd']),
    (Direction.MINIMIZE, ['d', 'a', 'b', 'c']),
])
def test_order_and_ties(direction, expected):
    source = search([success('a', .1), success('b', .3), success('c', .3), success('d', -.2)])
    ranking = optimizer.rank(source, objective=objective(direction=direction))
    assert [r.candidate_id for r in ranking.ranked_candidates] == expected
    assert ranking.best is ranking.ranked_candidates[0]
    assert ranking.top(2) == ranking.ranked_candidates[:2]
    assert ranking.top(0) == ()
    assert ranking.top(100) == ranking.ranked_candidates
    assert [r.candidate_id for r in source.candidate_results] == ['a', 'b', 'c', 'd']
    assert ranking.excluded_candidates == ()


@pytest.mark.parametrize('metric', ['total_return', 'annual_return', 'max_drawdown', 'volatility', 'sharpe_ratio'])
def test_supported_objectives(metric):
    candidate = success('a', .4)
    ranked = optimizer.rank(search([candidate]), objective=objective(metric)).best
    assert ranked.objective_value == getattr(candidate.metrics, metric)
    assert ranked.candidate_result is candidate
    assert ranked.metrics is candidate.metrics


@pytest.mark.parametrize('metric, error', [('unknown', ValueError), ('num_bars', ValueError), (42, TypeError)])
def test_invalid_objective(metric, error):
    with pytest.raises(error):
        objective(metric)


@pytest.mark.parametrize('direction', ['maximize', None, 1])
def test_invalid_direction(direction):
    with pytest.raises(TypeError):
        objective(direction=direction)


def test_exclusion_reasons():
    failed = ProcessCandidateResult.failure('failed', {},
        ProcessBacktestError(BacktestErrorPhase.EXECUTION, 'bad', 'ValueError', 'trace'))
    # Defensive cases not constructible through the validated process-result API.
    missing = SimpleNamespace(candidate_id='missing', status=BacktestStatus.SUCCESS, metrics=None)
    nonfinite = [SimpleNamespace(candidate_id=str(value), status=BacktestStatus.SUCCESS,
                                metrics=SimpleNamespace(annual_return=value))
                 for value in (float('nan'), float('inf'), -float('inf'))]
    source = search([failed, missing, success('unavailable', .1, annual=None), *nonfinite])
    ranking = optimizer.rank(source, objective=objective('annual_return'))
    assert ranking.best is None
    assert ranking.top(1) == ()
    assert [e.reason for e in ranking.excluded_candidates] == [
        Reason.FAILED, Reason.MISSING_METRICS, Reason.UNAVAILABLE_OBJECTIVE,
        Reason.NONFINITE_OBJECTIVE, Reason.NONFINITE_OBJECTIVE, Reason.NONFINITE_OBJECTIVE,
    ]


def test_constraints_and_short_circuit():
    calls = []
    def later(candidate):
        calls.append(candidate.candidate_id)
        return True
    ranking = optimizer.rank(search([success('a', .1, drawdown=.4), success('b', .3)]), objective=objective(), constraints=[lambda c: c.metrics.max_drawdown <= .3, later])
    assert calls == ['b']
    assert ranking.best.candidate_id == 'b'
    assert ranking.excluded_candidates[0].candidate_id == 'a'
    assert ranking.excluded_candidates[0].reason == Reason.CONSTRAINT_REJECTED
    assert ranking.excluded_candidates[0].constraint_index == 0


@pytest.mark.parametrize('value', [None, 0, 1, 'true', [], object()])
def test_constraint_boolean(value):
    with pytest.raises(TypeError, match="constraint 0.*'a'"):
        optimizer.rank(search([success('a', .1)]), objective=objective(), constraints=[lambda c: value])


def test_constraint_errors():
    original = RuntimeError('predicate error')
    def fail(candidate):
        raise original
    with pytest.raises(ValueError, match="constraint 1.*'a'") as caught:
        optimizer.rank(search([success('a', .1)]), objective=objective(), constraints=[lambda c: True, fail])
    assert caught.value.__cause__ is original
    with pytest.raises(TypeError, match='callable'):
        optimizer.rank(search([]), objective=objective(), constraints=[1])


@pytest.mark.parametrize('error', [KeyboardInterrupt, SystemExit])
def test_interrupts(error):
    def fail(candidate):
        raise error()
    with pytest.raises(error):
        optimizer.rank(search([success('a', .1)]), objective=objective(), constraints=[fail])


def test_ownership_and_no_execution(monkeypatch):
    import backtesting.batch.batch_runner as module
    monkeypatch.setattr(module.BatchRunner, 'run', lambda *args, **kwargs: pytest.fail('unexpected execution'))
    source = search([success('a', .1)])
    ranked = optimizer.rank(source, objective=objective()).best
    assert dict(ranked.parameters) == {'window': 2}
    source.parameters_by_id['a']['window'] = 999
    assert ranked.parameters['window'] == 2
    with pytest.raises(TypeError):
        ranked.parameters['window'] = 3
    assert source.candidate_results[0].parameters == {'backend': True}


@pytest.mark.parametrize('k, error', [(-1, ValueError), (True, TypeError), (1.0, TypeError), ('2', TypeError)])
def test_invalid_top(k, error):
    with pytest.raises(error):
        optimizer.rank(search([]), objective=objective()).top(k)


def test_empty_and_malformed_inputs():
    empty = optimizer.rank(search([]), objective=objective())
    assert empty.best is None and empty.ranked_candidates == () and empty.excluded_candidates == ()
    with pytest.raises(TypeError):
        optimizer.rank(search([]), objective=object())
    with pytest.raises(ValueError, match='Duplicate'):
        optimizer.rank(search([success('a', .1), success('a', .2)]), objective=objective())
    source = search([success('a', .1)])
    source.parameters_by_id.clear()
    with pytest.raises(ValueError, match='Missing grid parameters'):
        optimizer.rank(source, objective=objective())


def test_real_native_and_process_equivalence(spec, market):
    universe, data = market
    grid = ParameterGrid({'window': [3, 5]})
    config = BatchConfig(max_workers=2)
    native = GridSearch(GridSearchConfig(grid, factory)).run(universe=universe, data=data, batch_config=config)
    def python_factory(candidate_id, params):
        return make_job(spec, candidate_id, factory='PythonMeanReversionStrategy',
                        kwargs={'window': params['window']})
    process = GridSearch(GridSearchConfig(grid, python_factory)).run(batch_config=config)
    native_ranked = optimizer.rank(native, objective=objective())
    process_ranked = optimizer.rank(process, objective=objective())
    assert len(native_ranked.ranked_candidates) == len(process_ranked.ranked_candidates) == 2
    assert [c.candidate_id for c in native_ranked.ranked_candidates] == [c.candidate_id for c in process_ranked.ranked_candidates]
    assert [c.objective_value for c in native_ranked.ranked_candidates] == pytest.approx(
        [c.objective_value for c in process_ranked.ranked_candidates])
