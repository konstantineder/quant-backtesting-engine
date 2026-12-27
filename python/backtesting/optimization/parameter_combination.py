from .parameter_value import ParameterValue
from dataclasses import dataclass

@dataclass(frozen=True)
class ParameterCombination:
    index: int
    parameters: dict[str, ParameterValue]
