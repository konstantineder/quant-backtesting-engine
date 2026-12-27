"""Objective configuration and ranking value types for OptimizationResult."""
from __future__ import annotations

from collections.abc import Callable, Mapping
from dataclasses import dataclass, field
from enum import Enum
from types import MappingProxyType
from typing import Literal, TypeAlias

from .._backtesting import CandidateResult, PerformanceMetrics
from ..batch.process_result import MetricsSnapshot, ProcessCandidateResult
from .parameter_value import ParameterValue

ObjectiveMetric: TypeAlias = Literal[
    "total_return", "annual_return", "max_drawdown", "volatility", "sharpe_ratio"
]
_METRICS = ("total_return", "annual_return", "max_drawdown", "volatility", "sharpe_ratio")


class OptimizationDirection(Enum):
    MAXIMIZE = "maximize"
    MINIMIZE = "minimize"


@dataclass(frozen=True)
class ObjectiveConfig:
    metric: ObjectiveMetric
    direction: OptimizationDirection

    def __post_init__(self) -> None:
        if not isinstance(self.metric, str):
            raise TypeError("metric must be a supported metric name")
        if self.metric not in _METRICS:
            raise ValueError(f"Unsupported objective metric: {self.metric!r}")
        if not isinstance(self.direction, OptimizationDirection):
            raise TypeError("direction must be OptimizationDirection")


@dataclass(frozen=True)
class RankedCandidate:
    candidate_id: str
    parameters: Mapping[str, ParameterValue]
    objective_value: float
    candidate_result: CandidateResult | ProcessCandidateResult
    metrics: PerformanceMetrics | MetricsSnapshot

    def __post_init__(self) -> None:
        # Parameter scalars are immutable; own the dictionary behind the proxy.
        object.__setattr__(self, "parameters", MappingProxyType(dict(self.parameters)))


EligibilityConstraint: TypeAlias = Callable[[RankedCandidate], bool]


class ExclusionReason(Enum):
    FAILED = "failed"
    MISSING_METRICS = "missing_metrics"
    UNAVAILABLE_OBJECTIVE = "unavailable_objective"
    NONFINITE_OBJECTIVE = "nonfinite_objective"
    CONSTRAINT_REJECTED = "constraint_rejected"


@dataclass(frozen=True)
class ExcludedCandidate:
    candidate_id: str
    reason: ExclusionReason
    constraint_index: int | None = None


@dataclass(frozen=True)
class RankingResult:
    objective: ObjectiveConfig
    ranked_candidates: tuple[RankedCandidate, ...]
    excluded_candidates: tuple[ExcludedCandidate, ...]

    # Identity provenance lets reports reject rankings from another execution.
    _source_results: tuple[CandidateResult | ProcessCandidateResult, ...] = field(
        default=(), repr=False, compare=False,
    )

    @property
    def best(self) -> RankedCandidate | None:
        return self.ranked_candidates[0] if self.ranked_candidates else None

    def top(self, k: int) -> tuple[RankedCandidate, ...]:
        if type(k) is not int:
            raise TypeError("k must be an integer")
        if k < 0:
            raise ValueError("k must be nonnegative")
        return self.ranked_candidates[:k]
