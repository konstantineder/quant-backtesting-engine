import math

import pytest
from backtesting.optimization import ParameterGrid


def test_product_order_and_indices():
    grid = ParameterGrid({'window': [10, 20], 'entry': [1.5, 2.0]})
    assert len(grid) == 4
    assert [(c.index, c.parameters) for c in grid] == [
        (0, {'window': 10, 'entry': 1.5}), (1, {'window': 10, 'entry': 2.0}),
        (2, {'window': 20, 'entry': 1.5}), (3, {'window': 20, 'entry': 2.0}),
    ]
    assert list(grid) == list(grid)


def test_empty_and_repeated_values():
    grid = ParameterGrid({})
    assert len(grid) == 1
    assert [(c.index, c.parameters) for c in grid] == [(0, {})]
    assert grid.select().accepted_count == 1
    assert len(ParameterGrid({'x': [1, 1]})) == 2
    assert [c.parameters for c in ParameterGrid({'x': [1, 1]})] == [{'x': 1}, {'x': 1}]


@pytest.mark.parametrize('values', [[True, False], [1, 2], [1.0, 2.0], ['a', 'b'], (1, 2), range(2)])
def test_supported_values(values):
    assert len(ParameterGrid({'x': values})) == 2


@pytest.mark.parametrize('parameters, error', [
    ([], TypeError), ({1: [1]}, TypeError), ({'': [1]}, ValueError),
    ({'  ': [1]}, ValueError), ({'x': []}, ValueError),
    ({'x': 'abc'}, TypeError), ({'x': b'abc'}, TypeError),
    ({'x': bytearray(b'abc')}, TypeError), ({'x': {1, 2}}, TypeError),
    ({'x': 1}, TypeError), ({'x': [None]}, TypeError),
    ({'x': [[1]]}, TypeError), ({'x': [1, 'a']}, TypeError),
    ({'x': [True, 1]}, TypeError), ({'x': [1, 1.0]}, TypeError),
    ({'x': [math.nan]}, ValueError), ({'x': [math.inf]}, ValueError),
    ({'x': [-math.inf]}, ValueError),
])
def test_validation(parameters, error):
    with pytest.raises(error):
        ParameterGrid(parameters)


def test_independent_ownership():
    values = [1, 2]
    source = {'x': values}
    grid = ParameterGrid(source)
    values.append(3)
    source['y'] = [4]
    iterator = iter(grid)
    first = next(iterator)
    first.parameters['x'] = 999
    assert next(iterator).parameters == {'x': 2}
    assert next(iter(grid)).parameters == {'x': 1}
    selection = grid.select()
    selection.combinations[0].parameters['x'] = 100
    assert grid.select().combinations[0].parameters == {'x': 1}


def test_constraints_and_stable_indices():
    grid = ParameterGrid({'short': [5, 10], 'long': [5, 20]})
    result = grid.select([lambda p: p['short'] < p['long']])
    assert [c.index for c in result.combinations] == [1, 3]
    assert (result.total_count, result.accepted_count, result.skipped_count) == (4, 2, 2)
    assert grid.select().accepted_count == 4
    assert grid.select([lambda p: False]).skipped_count == 4


def test_short_circuit():
    calls = []
    def later(p):
        calls.append(p['x'])
        return True
    result = ParameterGrid({'x': [1, 2]}).select([lambda p: p['x'] > 1, later])
    assert calls == [2]
    assert result.accepted_count == 1


@pytest.mark.parametrize('value', [None, 1, 0, 'yes', [], object()])
def test_strict_boolean(value):
    with pytest.raises(TypeError, match='Constraint 0.*combination 0'):
        ParameterGrid({'x': [1]}).select([lambda p: value])


def test_constraint_failures():
    original = RuntimeError('invalid relation')
    def fail(p):
        if p['x'] == 2:
            raise original
        return True
    with pytest.raises(ValueError, match='Constraint 1.*combination 1') as caught:
        ParameterGrid({'x': [1, 2]}).select([lambda p: True, fail])
    assert caught.value.__cause__ is original
    with pytest.raises(TypeError, match='callable'):
        ParameterGrid({}).select([42])


def test_constraint_readonly():
    def mutate(p):
        p['x'] = 2
        return True
    grid = ParameterGrid({'x': [1]})
    with pytest.raises(ValueError) as caught:
        grid.select([mutate])
    assert isinstance(caught.value.__cause__, TypeError)
    assert next(iter(grid)).parameters == {'x': 1}


@pytest.mark.parametrize('error', [KeyboardInterrupt, SystemExit])
def test_interrupts_propagate(error):
    def stop(p):
        raise error()
    with pytest.raises(error):
        ParameterGrid({}).select([stop])


def test_huge_grid_is_not_materialized():
    grid = ParameterGrid({str(i): [False, True] for i in range(40)})
    assert len(grid) == 2 ** 40
    assert next(iter(grid)).index == 0
