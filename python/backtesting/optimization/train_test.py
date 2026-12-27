"""Percentage-based chronological train/test boundaries."""
from dataclasses import dataclass
import math
from .._backtesting import HistoricalMarketData

@dataclass(frozen=True)
class TrainTestSplit:
    train_stop: int
    test_stop: int

    def __post_init__(self) -> None:
        if type(self.train_stop) is not int or type(self.test_stop) is not int:
            raise TypeError("Train/test boundaries need to be integer valued")
        if not self.train_stop < self.test_stop:
            raise ValueError("Training boundary needs to be located before test boundary")
        if self.train_stop < 2 or self.test_stop - self.train_stop < 2:
            raise ValueError("Training and test data need to contain at least two observations")

    @property
    def train_slice(self) -> slice:
        return slice(0, self.train_stop)

    @property
    def test_slice(self) -> slice:
        return slice(self.train_stop, self.test_stop)

@dataclass(frozen=True)
class TrainTestConfig:
    train_fraction: float = 0.8

    def __post_init__(self) -> None:
        if type(self.train_fraction) not in (int, float):
            raise TypeError("Train fraction needs to be numeric")
        if not 0 < self.train_fraction < 1 or not math.isfinite(self.train_fraction):
            raise ValueError("Train fraction must be finite and lie in the interval (0,1)")
        object.__setattr__(self, "train_fraction", float(self.train_fraction))

    def split(
        self,
        data: HistoricalMarketData,
    ) -> TrainTestSplit:
        if not isinstance(data, HistoricalMarketData):
            raise TypeError("data must be HistoricalMarketData")
        num_bars = data.num_bars
        train_stop = math.floor(num_bars * self.train_fraction)

        return TrainTestSplit(
            train_stop=train_stop,
            test_stop=num_bars
        )
