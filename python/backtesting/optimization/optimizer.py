"""Small optimizer facade over existing search, metrics and batch execution."""
from __future__ import annotations
from dataclasses import dataclass, replace
from collections.abc import Mapping, Sequence
from typing import TYPE_CHECKING, cast
from os import PathLike
import csv
import math
from .._backtesting import PerformanceMetrics, BacktestStatus, CandidateResult, HistoricalMarketData, InstrumentUniverse, BatchConfig, BatchBackend
from ..batch import BatchRunner, PythonBacktestJob
from ..batch.process_result import ProcessCandidateResult
from .grid_search import GridSearch
from .optimization_result import OptimizationResult, RecordValue, RecordOrder
from .parameter_value import ParameterValue
from .ranking import ObjectiveConfig, ObjectiveMetric, EligibilityConstraint, RankingResult, RankedCandidate, ExcludedCandidate, ExclusionReason, OptimizationDirection
from .train_test import TrainTestConfig, TrainTestSplit

if TYPE_CHECKING:
    from matplotlib.axes import Axes
    from matplotlib.figure import Figure

_METRIC_NAMES = ("total_return", "annual_return", "max_drawdown", "volatility", "sharpe_ratio", "num_bars")

@dataclass(frozen=True)
class TrainTestEvaluator:
    objective: ObjectiveConfig
    split: TrainTestConfig = TrainTestConfig()
    constraints: Sequence[EligibilityConstraint] = ()

    def __post_init__(self) -> None:
        if not isinstance(self.objective, ObjectiveConfig) or not isinstance(self.split, TrainTestConfig):
            raise TypeError("Expected ObjectiveConfig and TrainTestConfig")
        constraints = tuple(self.constraints)
        if any(not callable(c) for c in constraints):
            raise TypeError("Constraints must be callable")
        object.__setattr__(self, "constraints", constraints)

class Optimizer:
    def __init__(self, *, algorithm: GridSearch, evaluator: TrainTestEvaluator) -> None:
        if not isinstance(algorithm, GridSearch) or not isinstance(evaluator, TrainTestEvaluator):
            raise TypeError("Expected GridSearch and TrainTestEvaluator")
        self.algorithm = algorithm
        self.evaluator = evaluator

    @staticmethod
    def _search(result: OptimizationResult) -> OptimizationResult:
        if not isinstance(result, OptimizationResult):
            raise TypeError("result must be OptimizationResult")
        return result

    def run(self, *, universe: InstrumentUniverse, data: HistoricalMarketData,
            batch_config: BatchConfig | None = None) -> OptimizationResult:
        if not isinstance(universe, InstrumentUniverse) or not isinstance(data, HistoricalMarketData):
            raise TypeError("Expected native universe and market data")
        if batch_config is not None and not isinstance(batch_config, BatchConfig):
            raise TypeError("batch_config must be BatchConfig")
        cfg = BatchConfig() if batch_config is None else BatchConfig(batch_config.backend, batch_config.max_workers)
        if cfg.backend == BatchBackend.PROCESS:
            raise ValueError("Holdout currently supports native/graph jobs only")
        cfg = BatchConfig(BatchBackend.NATIVE, cfg.max_workers)
        split = self.evaluator.split.split(data)
        search_result = self.algorithm.run(universe=universe, data=data.slice(0, split.train_stop), batch_config=cfg)
        ranking = self.rank(search_result)
        test_result = None
        if ranking.best is not None:
            candidate_id = ranking.best.candidate_id + "-test"
            try:
                job = self.algorithm.make_job(candidate_id, ranking.best.parameters)
                if isinstance(job, PythonBacktestJob):
                    raise TypeError("Test job must be native/graph")
            except Exception as error:
                raise ValueError(f"Test job preparation failed for {candidate_id!r}") from error
            outcome = BatchRunner().run([job], universe=universe,
                data=data.slice(split.train_stop, split.test_stop), config=cfg)[0]
            if not isinstance(outcome, CandidateResult):
                raise TypeError("Expected native test result")
            test_result = outcome
        return replace(search_result, split=split, ranking=ranking, test_result=test_result)

    def rank(
        self, result: OptimizationResult, *, objective: ObjectiveConfig | None = None,
        constraints: Sequence[EligibilityConstraint] | None = None,
    ) -> RankingResult:
        search_result = self._search(result)
        objective = self.evaluator.objective if objective is None else objective
        constraints = self.evaluator.constraints if constraints is None else constraints
        if not isinstance(objective, ObjectiveConfig):
            raise TypeError("objective must be ObjectiveConfig")
        predicates = tuple(constraints)
        if any(not callable(predicate) for predicate in predicates):
            raise TypeError("Each eligibility constraint must be callable")

        ranked: list[RankedCandidate] = []
        excluded: list[ExcludedCandidate] = []
        seen: set[str] = set()
        for candidate_result in search_result.candidate_results:
            candidate_id = candidate_result.candidate_id
            if candidate_id in seen:
                raise ValueError(f"Duplicate candidate ID: {candidate_id!r}")
            seen.add(candidate_id)
            if candidate_id not in search_result.parameters_by_id:
                raise ValueError(f"Missing grid parameters for candidate {candidate_id!r}")
            if candidate_result.status != BacktestStatus.SUCCESS:
                excluded.append(ExcludedCandidate(candidate_id, ExclusionReason.FAILED))
                continue
            metrics = candidate_result.metrics
            if metrics is None:
                excluded.append(ExcludedCandidate(candidate_id, ExclusionReason.MISSING_METRICS))
                continue
            value = getattr(metrics, objective.metric)
            if value is None:
                excluded.append(ExcludedCandidate(candidate_id, ExclusionReason.UNAVAILABLE_OBJECTIVE))
                continue
            if not math.isfinite(value):
                excluded.append(ExcludedCandidate(candidate_id, ExclusionReason.NONFINITE_OBJECTIVE))
                continue
            candidate = RankedCandidate(candidate_id, search_result.parameters_by_id[candidate_id],
                                        float(value), candidate_result, metrics)
            for index, predicate in enumerate(predicates):
                try:
                    accepted = predicate(candidate)
                except Exception as error:
                    raise ValueError(
                        f"Eligibility constraint {index} failed for candidate {candidate_id!r}"
                    ) from error
                if type(accepted) is not bool:
                    raise TypeError(
                        f"Eligibility constraint {index} must return bool for candidate {candidate_id!r}"
                    )
                if not accepted:
                    excluded.append(ExcludedCandidate(candidate_id, ExclusionReason.CONSTRAINT_REJECTED, index))
                    break
            else:
                ranked.append(candidate)

        ranked.sort(key=lambda candidate: candidate.objective_value,
                    reverse=objective.direction == OptimizationDirection.MAXIMIZE)
        return RankingResult(objective, tuple(ranked), tuple(excluded),
                             tuple(search_result.candidate_results))

    def _table(
        self, search_result: OptimizationResult, ranking: RankingResult | None,
    ) -> tuple[tuple[str, ...], list[dict[str, RecordValue]], tuple[str, ...]]:
        if ranking is not None and not isinstance(ranking, RankingResult):
            raise TypeError("ranking must be RankingResult")
        results: tuple[CandidateResult | ProcessCandidateResult, ...] = tuple(search_result.candidate_results)
        ids = [r.candidate_id for r in results]
        if len(set(ids)) != len(ids):
            raise ValueError("Duplicate candidate ID")
        for candidate_id in ids:
            if candidate_id not in search_result.parameters_by_id:
                raise ValueError(f"Missing grid parameters for candidate {candidate_id!r}")
        rank_by_id: dict[str, int] = {}
        values: dict[str, float] = {}
        reasons: dict[str, str] = {}
        if ranking is not None:
            if len(ranking._source_results) != len(results) or any(
                a is not b for a, b in zip(ranking._source_results, results)
            ):
                raise ValueError("Ranking does not belong to this search execution")
            ranked_ids = [r.candidate_id for r in ranking.ranked_candidates]
            excluded_ids = [r.candidate_id for r in ranking.excluded_candidates]
            if len(set(ranked_ids + excluded_ids)) != len(ids) or set(ranked_ids + excluded_ids) != set(ids):
                raise ValueError("Ranking must partition search candidates exactly once")
            if len(ranked_ids + excluded_ids) != len(ids):
                raise ValueError("Ranking contains duplicate entries")
            source_by_id = {r.candidate_id: r for r in results}
            for index, candidate in enumerate(ranking.ranked_candidates, 1):
                if candidate.candidate_result is not source_by_id[candidate.candidate_id]:
                    raise ValueError("Ranking candidate does not belong to this search execution")
                if dict(candidate.parameters) != search_result.parameters_by_id[candidate.candidate_id]:
                    raise ValueError("Ranking grid parameters do not match search")
                rank_by_id[candidate.candidate_id] = index
                values[candidate.candidate_id] = candidate.objective_value
            reasons = {e.candidate_id: e.reason.value for e in ranking.excluded_candidates}
        names = dict.fromkeys(name for candidate_id in ids
                              for name in search_result.parameters_by_id[candidate_id])
        columns = (
            "candidate_id", "status", *(f"parameter.{name}" for name in names),
            *(f"metric.{name}" for name in _METRIC_NAMES),
            "ranking.rank", "ranking.objective_value", "ranking.exclusion_reason",
            "error.phase", "error.message",
        )
        records: list[dict[str, RecordValue]] = []
        for result in results:
            candidate_id = result.candidate_id
            row: dict[str, RecordValue] = dict.fromkeys(columns)
            row.update(candidate_id=candidate_id, status=result.status.name)
            row.update({f"parameter.{k}": v for k, v in search_result.parameters_by_id[candidate_id].items()})
            if result.status == BacktestStatus.SUCCESS and result.metrics is not None:
                for name in _METRIC_NAMES:
                    value = getattr(result.metrics, name)
                    row[f"metric.{name}"] = value if value is not None and math.isfinite(value) else None
            row["ranking.rank"] = rank_by_id.get(candidate_id)
            row["ranking.objective_value"] = values.get(candidate_id)
            row["ranking.exclusion_reason"] = reasons.get(candidate_id)
            if result.error is not None:
                row["error.phase"] = result.error.phase.name
                row["error.message"] = result.error.message
            records.append(row)
        ranked_ids_order = tuple(rank_by_id) + tuple(i for i in ids if i not in rank_by_id)
        return columns, records, ranked_ids_order

    def to_records(
        self, result: OptimizationResult, *, ranking: RankingResult | None = None, order: RecordOrder = "search",
    ) -> list[dict[str, RecordValue]]:
        if ranking is None:
            ranking = result.ranking
        result = self._search(result)
        if order not in ("search", "ranked"):
            raise ValueError("order must be 'search' or 'ranked'")
        if order == "ranked" and ranking is None:
            raise ValueError("Ranked ordering requires a ranking")
        _, records, ranked_ids = self._table(result, ranking)
        if order == "ranked":
            by_id = {row["candidate_id"]: row for row in records}
            return [by_id[candidate_id] for candidate_id in ranked_ids]
        return records

    def to_csv(
        self, result: OptimizationResult, path: str | PathLike[str], *, ranking: RankingResult | None = None,
        order: RecordOrder = "search",
    ) -> None:
        records = self.to_records(result, ranking=ranking, order=order)
        columns = tuple(records[0]) if records else self._table(self._search(result), ranking)[0]
        with open(path, "w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=columns)
            writer.writeheader()
            writer.writerows(records)

    def plot(
        self, result: OptimizationResult, *, x: str, y: str | None = None, metric: str = "sharpe_ratio",
        fixed: Mapping[str, ParameterValue] | None = None, ax: Axes | None = None,
    ) -> Figure:
        result = self._search(result)
        if y is None:
            target = self._parameter_curve(result, parameter=x, metric=metric, fixed=fixed, ax=ax)
        else:
            target = self._parameter_heatmap(result, x=x, y=y, metric=metric, fixed=fixed, ax=ax)
        return cast("Figure", target.figure)

    def _plot_slice(
        self, result: OptimizationResult, axes: tuple[str, ...], metric: str,
        fixed: Mapping[str, ParameterValue] | None,
    ) -> list[dict[str, RecordValue]]:
        parameter_names = {name for row in result.parameters_by_id.values() for name in row}
        if len(set(axes)) != len(axes):
            raise ValueError("Plot axes must use distinct parameters")
        for name in axes:
            if name not in parameter_names:
                raise ValueError(f"Unknown parameter: {name!r}")
        if metric not in _METRIC_NAMES:
            raise ValueError(f"Unknown metric: {metric!r}")
        filters = {} if fixed is None else dict(fixed)
        for name in filters:
            if name not in parameter_names:
                raise ValueError(f"Unknown fixed parameter: {name!r}")
            if name in axes:
                raise ValueError("A plotted parameter cannot also be fixed")
        rows = [row for row in self.to_records(result) if all(
            type(row[f"parameter.{k}"]) is type(v) and row[f"parameter.{k}"] == v
            for k, v in filters.items()
        )]
        seen: set[tuple[RecordValue, ...]] = set()
        for row in rows:
            point = tuple(row[f"parameter.{name}"] for name in axes)
            if point in seen:
                raise ValueError("Ambiguous parameter slice; add fixed filters or remove duplicate grid values")
            seen.add(point)
        if not any(row[f"metric.{metric}"] is not None for row in rows):
            raise ValueError("No plottable data remains in this slice")
        return rows

    @staticmethod
    def _axes(ax: Axes | None) -> Axes:
        try:
            from matplotlib import pyplot as plt
        except ImportError as error:
            raise ImportError("Install quant-backtesting-engine[plot] to use optimization plots") from error
        return ax if ax is not None else plt.subplots()[1]

    def _parameter_curve(
        self, result: OptimizationResult, *, parameter: str, metric: str = "",
        fixed: Mapping[str, ParameterValue] | None = None, ax: Axes | None = None,
    ) -> Axes:
        rows = self._plot_slice(result, (parameter,), metric, fixed)
        points: list[tuple[float, float]] = []
        for row in rows:
            x = row[f"parameter.{parameter}"]
            if isinstance(x, bool) or not isinstance(x, (int, float)):
                raise ValueError("Parameter curves require numeric parameter values")
            numeric = float(x)
            if not math.isfinite(numeric):
                raise ValueError("Parameter coordinates must be finite")
            value = row[f"metric.{metric}"]
            points.append((numeric, float(value) if value is not None else math.nan))
        points.sort(key=lambda point: point[0])
        target = self._axes(ax)
        target.plot([x for x, _ in points], [value for _, value in points], marker="o")
        target.set(xlabel=parameter, ylabel=metric, title=f"{metric} by {parameter}")
        return target

    def _parameter_heatmap(
        self, result: OptimizationResult, *, x: str, y: str, metric: str = "",
        fixed: Mapping[str, ParameterValue] | None = None, ax: Axes | None = None,
    ) -> Axes:
        rows = self._plot_slice(result, (x, y), metric, fixed)
        import numpy as np
        xs = list(dict.fromkeys(row[f"parameter.{x}"] for row in rows))
        ys = list(dict.fromkeys(row[f"parameter.{y}"] for row in rows))
        values = np.full((len(ys), len(xs)), np.nan)
        for row in rows:
            value = row[f"metric.{metric}"]
            if value is not None:
                values[ys.index(row[f"parameter.{y}"]), xs.index(row[f"parameter.{x}"])] = value
        target = self._axes(ax)
        image = target.imshow(np.ma.masked_invalid(values), origin="lower", aspect="auto", interpolation="none")
        target.set_xticks(range(len(xs)), labels=[str(value) for value in xs])
        target.set_yticks(range(len(ys)), labels=[str(value) for value in ys])
        target.set(xlabel=x, ylabel=y, title=metric)
        target.figure.colorbar(image, ax=target, label=metric)
        return target
