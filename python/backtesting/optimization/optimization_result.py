"""Search evidence and optional holdout evaluation; analysis belongs to Optimizer."""
from dataclasses import dataclass
from typing import Literal, TypeAlias
from ..batch.batch_runner import BatchResults
from .parameter_value import ParameterValue
from .ranking import RankingResult
from .train_test import TrainTestSplit
from .._backtesting import CandidateResult
from ..batch.process_result import ProcessCandidateResult

RecordValue: TypeAlias = ParameterValue | None
RecordOrder: TypeAlias = Literal["search", "ranked"]

@dataclass(frozen=True)
class OptimizationResult:
    candidate_results: BatchResults
    parameters_by_id: dict[str, dict[str, ParameterValue]]
    total_count: int
    accepted_count: int
    skipped_count: int
    split: TrainTestSplit | None = None
    ranking: RankingResult | None = None
    test_result: CandidateResult | ProcessCandidateResult | None = None

    @property
    def selected_parameters(self) -> dict[str, ParameterValue] | None:
        best = None if self.ranking is None else self.ranking.best
        return None if best is None else dict(best.parameters)
