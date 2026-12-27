import pytest
import backtesting as bt
from backtesting.batch import (
    BatchRunner, BatchBackend, BatchConfig, GraphJob,
    MeanReversionJob, SmaCrossoverJob, NativeBatchRunner, ProcessBatchRunner,
    BatchExecutionError, ProcessProfileConfig,
)
from backtesting.batch.process_worker import load_market_data
from test_process_batch import spec, make_job, metric_tuple


@pytest.fixture
def market(spec):
    data = load_market_data(spec)
    registry = bt.InstrumentRegistry(data.instruments)
    return bt.InstrumentUniverse(data.instruments, registry), data


@pytest.mark.parametrize('backend', [BatchBackend.AUTO, BatchBackend.NATIVE, BatchBackend.PROCESS])
@pytest.mark.parametrize('kind', ['native', 'python', 'mixed', 'empty'])
def test_backend_matrix(monkeypatch, spec, market, backend, kind):
    import backtesting.batch.batch_runner as module
    calls = []
    class Native:
        def run(self, **kwargs):
            calls.append('native')
            return []
    class Process:
        def run(self, **kwargs):
            calls.append('python')
            return []
    monkeypatch.setattr(module, 'NativeBatchRunner', Native)
    monkeypatch.setattr(module, 'ProcessBatchRunner', Process)
    native = MeanReversionJob('native')
    python = make_job(spec)
    jobs = {'native': [native], 'python': [python], 'mixed': [native, python], 'empty': []}[kind]
    kwargs = dict(zip(('universe', 'data'), market)) if kind == 'native' else {}
    invalid = kind == 'mixed' or (kind == 'native' and backend == BatchBackend.PROCESS) or (kind == 'python' and backend == BatchBackend.NATIVE)
    if invalid:
        with pytest.raises(ValueError):
            BatchRunner().run(jobs, config=BatchConfig(backend), **kwargs)
        assert calls == []
    else:
        assert BatchRunner().run(jobs, config=BatchConfig(backend), **kwargs) == []
        assert calls == ([] if kind == 'empty' else [kind])


def test_preflight(monkeypatch, spec, market):
    import backtesting.batch.batch_runner as module
    def forbidden(*args, **kwargs):
        pytest.fail('backend constructed for invalid input')
    monkeypatch.setattr(module, 'NativeBatchRunner', forbidden)
    monkeypatch.setattr(module, 'ProcessBatchRunner', forbidden)
    runner = BatchRunner()
    native = MeanReversionJob('n')
    universe, data = market
    invalid = [
        ([42], {}), ('text', {}), ([native], {}),
        ([native, native], {}), ([make_job(spec)], {'data': data}),
        ([native], {'max_pending': 2}), ([native], {'profiling': ProcessProfileConfig('/tmp/qbe-profile')}),
        ([native, SmaCrossoverJob('s', 0, 2, 3)], {'universe': universe, 'data': data}),
        ([], {'max_pending': 0}), ([], {'max_pending': True}),
        ([], {'profiling': 'invalid'}), ([], {'config': 'invalid'}),
        ([], {'config': BatchConfig(BatchBackend.NATIVE), 'max_pending': 2}),
    ]
    for jobs, kwargs in invalid:
        with pytest.raises((TypeError, ValueError)):
            runner.run(jobs, **kwargs)
    config = BatchConfig()
    config.max_workers = 0
    with pytest.raises((TypeError, ValueError)):
        runner.run([], config=config)


def test_errors_preserved(monkeypatch, spec):
    import backtesting.batch.batch_runner as module
    error = BatchExecutionError('broken pool', [], ['one'])
    class Process:
        def run(self, **kwargs):
            raise error
    monkeypatch.setattr(module, 'ProcessBatchRunner', Process)
    with pytest.raises(BatchExecutionError) as caught:
        BatchRunner().run([make_job(spec)])
    assert caught.value is error
    assert caught.value.incomplete_ids == ('one',)


@pytest.mark.parametrize("kind", ["native", "graph"])
def test_native_equivalence(market, kind):
    universe, data = market
    jobs = [MeanReversionJob('a', window=3), MeanReversionJob('b', window=5)]
    if kind == "graph":
        builder = bt.GraphBuilder()
        builder.set_output({"MSFT": builder.constant(0.5)})
        plan = builder.compile_plan(universe)
        jobs = [GraphJob('a', plan), GraphJob('b', plan)]
    config = BatchConfig(max_workers=2)
    direct = NativeBatchRunner().run(jobs, universe, data, config)
    actual = BatchRunner().run(jobs, universe=universe, data=data, config=config)
    assert [r.candidate_id for r in actual] == ['a', 'b']
    assert [metric_tuple(r.metrics) for r in actual] == [metric_tuple(r.metrics) for r in direct]


def test_process_equivalence(spec):
    jobs = [make_job(spec, 'a'), make_job(spec, 'b')]
    config = BatchConfig(max_workers=2)
    direct = ProcessBatchRunner().run(jobs, config)
    actual = BatchRunner().run(jobs, config=config, max_pending=2)
    assert [r.to_payload()['metrics'] for r in actual] == [r.to_payload()['metrics'] for r in direct]
    assert [r.candidate_id for r in actual] == ['a', 'b']
