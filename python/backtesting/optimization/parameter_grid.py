"""Deterministic parameter products and parent-side constraint filtering."""
from collections.abc import Callable, Iterator, Mapping, Sequence
import itertools
import math
from types import MappingProxyType
from typing import TypeAlias

from .parameter_value import ParameterValue
from .parameter_combination import ParameterCombination
from .parameter_selection import ParameterSelection

ParameterConstraint: TypeAlias = Callable[
    [Mapping[str, ParameterValue]], bool
]

class ParameterGrid:
    def __init__(
        self,
        parameters: Mapping[str, Sequence[ParameterValue]],
    ) -> None:
        if not isinstance(parameters, Mapping):
            raise TypeError("parameters must be a mapping")
        self._parameters: dict[str, tuple[ParameterValue, ...]] = {}
        for name, values in parameters.items():
            if not isinstance(name, str):
                raise TypeError("Parameter names must be strings")
            if not name.strip():
                raise ValueError("Parameter names must not be blank")
            if not isinstance(values, Sequence) or isinstance(values, (str, bytes, bytearray)):
                raise TypeError(f"Parameter {name!r} requires a value sequence")
            snapshot = tuple(values)
            if not snapshot:
                raise ValueError(f"Parameter {name!r} requires at least one value")
            expected = type(snapshot[0])
            for value in snapshot:
                if type(value) not in (bool, int, float, str):
                    raise TypeError(f"Parameter {name!r} contains an unsupported scalar type")
                if type(value) is not expected:
                    raise TypeError(f"Parameter {name!r} values must have the same type")
                if isinstance(value, float) and not math.isfinite(value):
                    raise ValueError(f"Parameter {name!r} values must be finite")
            self._parameters[name] = snapshot

    def __len__(self) -> int:
        return math.prod(len(values) for values in self._parameters.values())

    def __iter__(self) -> Iterator[ParameterCombination]:
        names = tuple(self._parameters)

        for index, values in enumerate(
            itertools.product(*self._parameters.values())
        ):
            yield ParameterCombination(
                index=index,
                parameters=dict(zip(names, values)),
            )

    def select(
        self,
        constraints: Sequence[ParameterConstraint] = (),
    ) -> ParameterSelection:
        predicates = tuple(constraints)

        if any(not callable(predicate) for predicate in predicates):
            raise TypeError("Each constraint must be callable")

        accepted: list[ParameterCombination] = []
        total = 0

        for combination in self:
            total += 1
            parameters = MappingProxyType(combination.parameters)

            for constraint_index, predicate in enumerate(predicates):
                try:
                    result = predicate(parameters)
                except Exception as error:
                    raise ValueError(
                        f"Constraint {constraint_index} failed for "
                        f"combination {combination.index}"
                    ) from error

                if type(result) is not bool:
                    raise TypeError(
                        f"Constraint {constraint_index} must return bool "
                        f"for combination {combination.index}"
                    )

                if not result:
                    break
            else:
                accepted.append(combination)

        return ParameterSelection(
            combinations=tuple(accepted),
            total_count=total,
        )
