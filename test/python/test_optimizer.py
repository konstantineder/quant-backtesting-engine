import numpy as np
import pytest
import backtesting as bt
from backtesting.batch import BatchConfig, BatchBackend, BatchRunner, MeanReversionJob, GraphJob, BacktestStatus
from backtesting.optimization import (Optimizer, TrainTestEvaluator, TrainTestConfig, GridSearch,
    GridSearchConfig, ParameterGrid, ObjectiveConfig, OptimizationDirection)
from test_batch_runner import market
from test_process_batch import spec, make_job, metric_tuple


def make_optimizer(factory, constraints=()):
    return Optimizer(algorithm=GridSearch(GridSearchConfig(ParameterGrid({'window': [3, 5]}), factory)),
        evaluator=TrainTestEvaluator(split=TrainTestConfig(.5),
            objective=ObjectiveConfig("total_return", OptimizationDirection.MAXIMIZE), constraints=constraints))


@pytest.mark.parametrize('kind', ['native', 'graph'])
def test_holdout_matches_manual(market, kind):
    universe, data = market
    config = bt.BacktestConfig(initial_cash=1000.)
    execution = bt.ExecutionModel(1., 2.)
    seen = []
    if kind == 'graph':
        builder = bt.GraphBuilder()
        builder.set_output({'MSFT': builder.constant(.5)})
        plan = builder.compile_plan(universe)
    def factory(cid, p):
        with pytest.raises(TypeError):
            p['window'] = 999
        job = (MeanReversionJob(cid, window=p['window'], config=config, execution_model=execution)
               if kind == 'native' else GraphJob(cid, plan, config=config, execution_model=execution))
        seen.append(job)
        return job
    optimizer = make_optimizer(factory)
    assert seen == []
    result = optimizer.run(universe=universe, data=data, batch_config=BatchConfig(max_workers=2))
    best = result.ranking.best
    assert len(seen) == 3 and seen[-1].candidate_id == best.candidate_id + '-test'
    assert seen[-1] is not seen[0] and seen[-1] is not seen[1]
    training = data.slice(0, result.split.train_stop)
    testing = data.slice(result.split.train_stop, result.split.test_stop)
    manual = optimizer.algorithm.run(universe=universe, data=training)
    assert [metric_tuple(r.metrics) for r in manual.candidate_results] == [
        metric_tuple(r.metrics) for r in result.candidate_results]
    expected = BatchRunner().run([factory(best.candidate_id+'-test', best.parameters)],
                                 universe=universe, data=testing)[0]
    assert metric_tuple(result.test_result.metrics) == metric_tuple(expected.metrics)
    assert result.test_result.metrics.num_bars == testing.num_bars
    params = result.selected_parameters
    params['window'] = 99
    assert result.selected_parameters['window'] != 99
    assert optimizer.to_records(result, order='ranked')[0]['ranking.rank'] == 1


def test_test_data_cannot_influence_selection(market):
    universe, data = market
    factory = lambda cid, p: MeanReversionJob(cid, window=p['window'])
    optimizer = make_optimizer(factory)
    baseline = optimizer.run(universe=universe, data=data)
    bars = data.ohlcv(0)
    bars[baseline.split.train_stop:, :4] *= np.linspace(.3, 4., data.num_bars-baseline.split.train_stop)[:, None]
    changed_data = bt.HistoricalMarketData(data.dates, data.instruments, *(bars[:, i] for i in range(5)))
    changed = optimizer.run(universe=universe, data=changed_data)
    assert changed.selected_parameters == baseline.selected_parameters
    assert [metric_tuple(r.metrics) for r in changed.candidate_results] == [
        metric_tuple(r.metrics) for r in baseline.candidate_results]


def test_no_winner_and_repeated_runs(market):
    universe, data = market
    calls = []
    def factory(cid, p):
        calls.append(cid)
        return MeanReversionJob(cid, window=p['window'])
    optimizer = make_optimizer(factory, [lambda c: False])
    for _ in range(2):
        result = optimizer.run(universe=universe, data=data)
        assert result.test_result is None and result.selected_parameters is None
    assert calls == ['grid-0', 'grid-1'] * 2


def test_test_failure_does_not_trigger_reselection(market):
    universe, data = market
    calls = []
    def factory(cid, p):
        calls.append(cid)
        return MeanReversionJob(cid, window=p['window'], instrument_index=9 if cid.endswith('-test') else 0)
    result = make_optimizer(factory).run(universe=universe, data=data)
    assert result.test_result.status == BacktestStatus.FAILED
    assert len(calls) == 3


def test_preflight_and_mismatched_python_source(market, spec, monkeypatch):
    universe, data = market
    optimizer = make_optimizer(lambda cid, p: MeanReversionJob(cid))
    with pytest.raises(ValueError):
        optimizer.run(universe=universe, data=data, batch_config=BatchConfig(BatchBackend.PROCESS))
    with pytest.raises(TypeError):
        TrainTestEvaluator(objective=None)
    import backtesting.batch.batch_runner as module
    monkeypatch.setattr(module, 'ProcessBatchRunner', lambda: pytest.fail('process started'))
    with pytest.raises(ValueError):
        make_optimizer(lambda cid, p: make_job(spec, cid)).run(universe=universe, data=data.slice(0, data.num_bars-1))


def test_factory_errors_and_infrastructure_identity(market, monkeypatch):
    universe, data = market
    def factory(cid, p):
        return MeanReversionJob('wrong' if cid.endswith('-test') else cid)
    with pytest.raises(ValueError, match='Test job preparation') as caught:
        make_optimizer(factory).run(universe=universe, data=data)
    assert isinstance(caught.value.__cause__, ValueError)
    import backtesting.optimization.grid_search as module
    from backtesting.batch import BatchExecutionError
    error = BatchExecutionError('failed worker', [], ['grid-0'])
    class Runner:
        def run(self, **kwargs):
            raise error
    monkeypatch.setattr(module, 'BatchRunner', Runner)
    with pytest.raises(BatchExecutionError) as caught:
        make_optimizer(lambda cid, p: MeanReversionJob(cid)).run(universe=universe, data=data)
    assert caught.value is error


def test_one_result_type_without_wrapped_or_copied_evidence(market, monkeypatch):
    from backtesting.optimization import OptimizationResult
    universe, data = market
    optimizer = make_optimizer(lambda cid, p: MeanReversionJob(cid, window=p['window']))
    original_run = optimizer.algorithm.run
    captured = []
    def capture(**kwargs):
        value = original_run(**kwargs)
        captured.append(value)
        return value
    monkeypatch.setattr(optimizer.algorithm, 'run', capture)
    holdout = optimizer.run(universe=universe, data=data)
    plain = captured[0]
    assert type(plain) is type(holdout) is OptimizationResult
    assert plain.split is None and plain.ranking is None and plain.test_result is None
    assert plain.selected_parameters is None
    assert holdout.split is not None and holdout.ranking is not None
    assert holdout.candidate_results is plain.candidate_results
    assert holdout.parameters_by_id is plain.parameters_by_id
    assert not hasattr(holdout, 'search_result')
