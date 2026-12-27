from dataclasses import dataclass

from .parameter_combination import ParameterCombination

@dataclass(frozen=True)
class ParameterSelection:
    combinations: tuple[ParameterCombination, ...]
    total_count: int

    @property
    def accepted_count(self) -> int:
        return len(self.combinations)

    @property
    def skipped_count(self) -> int:
        return self.total_count - self.accepted_count
