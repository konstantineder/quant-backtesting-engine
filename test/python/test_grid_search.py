from types import SimpleNamespace

import pytest
from backtesting.batch import (
    BatchRunner, BatchConfig, MeanReversionJob, BatchExecutionError, BacktestStatus,
)
from backtesting.optimization import ParameterGrid, GridSearchConfig, GridSearch
from test_process_batch import spec, make_job, metric_tuple
from test_batch_runner import market


def factory(candidate_id, parameters):
    return MeanReversionJob(candidate_id, window=parameters['window'])


def forbid_execution(monkeypatch):
    import backtesting.optimization.grid_search as module
    class Forbidden:
        def __init__(self):
            pytest.fail('backend constructed during preparation failure')
    monkeypatch.setattr(module, 'BatchRunner', Forbidden)


@pytest.mark.parametrize('kwargs, error', [
    ({'grid': {}}, TypeError), ({'make_job': 1}, TypeError),
    ({'candidate_prefix': ''}, ValueError), ({'candidate_prefix': '  '}, ValueError),
    ({'candidate_prefix': 42}, TypeError), ({'constraints': [42]}, TypeError),
])
def test_invalid_config(kwargs, error):
    fields = dict(grid=ParameterGrid({'window': [3]}), make_job=factory)
    fields.update(kwargs)
    with pytest.raises(error):
        GridSearchConfig(**fields)
    with pytest.raises(TypeError):
        GridSearch(None)


def test_lifecycle_and_snapshots(monkeypatch):
    calls = []
    retained = []
    seen_jobs = []
    def predicate(p):
        calls.append(p['window'])
        return p['window'] != 4
    def make(candidate_id, parameters):
        retained.append(parameters)
        job = factory(candidate_id, parameters)
        seen_jobs.append(job)
        return job
    constraints = [predicate]
    config = GridSearchConfig(ParameterGrid({'window': [3, 4, 5]}), make,
                              constraints, candidate_prefix='mean')
    constraints.clear()
    search = GridSearch(config)
    assert calls == []
    import backtesting.optimization.grid_search as module
    class Runner:
        def run(self, **kwargs):
            return [SimpleNamespace(candidate_id=j.candidate_id, parameters={'unrelated': True})
                    for j in kwargs['jobs']]
    monkeypatch.setattr(module, 'BatchRunner', Runner)
    result = search.run()
    assert calls == [3, 4, 5]
    assert result.parameters_by_id == {'mean-0': {'window': 3}, 'mean-2': {'window': 5}}
    assert [r.candidate_id for r in result.candidate_results] == ['mean-0', 'mean-2']
    assert (result.total_count, result.accepted_count, result.skipped_count) == (3, 2, 1)
    with pytest.raises(TypeError):
        retained[0]['window'] = 100
    result.parameters_by_id['mean-0']['window'] = 100
    second = search.run()
    assert second.parameters_by_id['mean-0'] == {'window': 3}
    assert seen_jobs[0] is not seen_jobs[2]


@pytest.mark.parametrize('mode', ['raise', 'wrong_id', 'wrong_type', 'mutation'])
def test_preparation_fails_before_backend(monkeypatch, mode):
    forbid_execution(monkeypatch)
    original = RuntimeError('factory failed')
    def make(candidate_id, p):
        if p['window'] == 3:
            return factory(candidate_id, p)
        if mode == 'raise':
            raise original
        if mode == 'wrong_id':
            return MeanReversionJob('incorrect')
        if mode == 'wrong_type':
            return 42
        p['window'] = 5
    search = GridSearch(GridSearchConfig(ParameterGrid({'window': [3, 4]}), make))
    with pytest.raises(ValueError, match='combination 1') as caught:
        search.run()
    assert caught.value.__cause__ is not None
    if mode == 'raise':
        assert caught.value.__cause__ is original


def test_empty_selection_and_execution_validation():
    def never(*args):
        pytest.fail('factory called for rejected combination')
    search = GridSearch(GridSearchConfig(ParameterGrid({'window': [3]}), never, [lambda p: False]))
    result = search.run()
    assert result.candidate_results == []
    assert result.parameters_by_id == {}
    assert (result.total_count, result.accepted_count, result.skipped_count) == (1, 0, 1)
    with pytest.raises(ValueError):
        search.run(max_pending=0)


@pytest.mark.parametrize('error_type', [KeyboardInterrupt, SystemExit])
def test_factory_interrupts(monkeypatch, error_type):
    forbid_execution(monkeypatch)
    def make(*args):
        raise error_type()
    with pytest.raises(error_type):
        GridSearch(GridSearchConfig(ParameterGrid({}), make)).run()


def test_infrastructure_exception_identity(monkeypatch):
    import backtesting.optimization.grid_search as module
    error = BatchExecutionError('broken pool', [], ['grid-0'])
    class Runner:
        def run(self, **kwargs):
            raise error
    monkeypatch.setattr(module, 'BatchRunner', Runner)
    with pytest.raises(BatchExecutionError) as caught:
        GridSearch(GridSearchConfig(ParameterGrid({'window': [3]}), factory)).run()
    assert caught.value is error


def test_native_search(market):
    universe, data = market
    config = BatchConfig(max_workers=2)
    result = GridSearch(GridSearchConfig(ParameterGrid({'window': [3, 4, 5]}), factory,
                                       [lambda p: p['window'] != 4])).run(
        universe=universe, data=data, batch_config=config)
    direct = BatchRunner().run([MeanReversionJob('grid-0', window=3),
                               MeanReversionJob('grid-2', window=5)],
                              universe=universe, data=data, config=config)
    assert [r.candidate_id for r in result.candidate_results] == ['grid-0', 'grid-2']
    assert [metric_tuple(r.metrics) for r in result.candidate_results] == [metric_tuple(r.metrics) for r in direct]


def test_python_search_with_candidate_failure(spec):
    def make(candidate_id, parameters):
        return make_job(spec, candidate_id,
                        factory='CounterStrategy' if parameters['valid'] else 'bad_constructor')
    config = BatchConfig(max_workers=2)
    result = GridSearch(GridSearchConfig(ParameterGrid({'valid': [True, False]}), make)).run(
        batch_config=config, max_pending=2)
    direct = BatchRunner().run([make('grid-0', {'valid': True}), make('grid-1', {'valid': False})], config=config)
    assert [r.status for r in result.candidate_results] == [r.status for r in direct]
    assert result.candidate_results[1].status == BacktestStatus.FAILED
    assert metric_tuple(result.candidate_results[0].metrics) == metric_tuple(direct[0].metrics)
    assert result.parameters_by_id['grid-1'] == {'valid': False}
