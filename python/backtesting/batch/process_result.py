"""Owning process results. Only versioned primitive payloads cross processes."""
from __future__ import annotations

from dataclasses import asdict, dataclass, field
from typing import cast

from .._backtesting import BacktestErrorPhase, BacktestStatus, PerformanceMetrics
from .contracts import _mapping, _number, _payload, _text


def _enum_name(value: object, members: dict[str, object], name: str) -> object:
    text = _text(value, name)
    if text not in members:
        raise ValueError(f"Unknown {name}: {text}")
    return members[text]


@dataclass(frozen=True)
class MetricsSnapshot:
    total_return: float
    annual_return: float | None
    max_drawdown: float
    volatility: float
    sharpe_ratio: float
    num_bars: int

    def __post_init__(self) -> None:
        for name in ("total_return", "max_drawdown", "volatility", "sharpe_ratio"):
            object.__setattr__(self, name, _number(getattr(self, name), name))
        if self.annual_return is not None:
            object.__setattr__(self, "annual_return", _number(self.annual_return, "annual_return"))
        if type(self.num_bars) is not int or self.num_bars < 0:
            raise ValueError("num_bars must be a nonnegative integer")

    @classmethod
    def from_native(cls, value: PerformanceMetrics) -> MetricsSnapshot:
        return cls(value.total_return, value.annual_return, value.max_drawdown,
                   value.volatility, value.sharpe_ratio, value.num_bars)

    def to_payload(self) -> dict[str, object]:
        return {"schema_version": 1, **asdict(self)}

    @classmethod
    def from_payload(cls, payload: object) -> MetricsSnapshot:
        row = _payload(payload, {"total_return", "annual_return", "max_drawdown", "volatility", "sharpe_ratio", "num_bars"})
        if type(row["num_bars"]) is not int:
            raise TypeError("num_bars must be an integer")
        return cls(_number(row["total_return"], "total_return"),
                   None if row["annual_return"] is None else _number(row["annual_return"], "annual_return"),
                   _number(row["max_drawdown"], "max_drawdown"), _number(row["volatility"], "volatility"),
                   _number(row["sharpe_ratio"], "sharpe_ratio"), row["num_bars"])


@dataclass(frozen=True)
class ProcessBacktestError:
    phase: BacktestErrorPhase
    message: str
    exception_type: str
    traceback: str

    def __post_init__(self) -> None:
        if not isinstance(self.phase, BacktestErrorPhase):
            raise TypeError("phase must be BacktestErrorPhase")
        if self.phase not in tuple(BacktestErrorPhase.__members__.values()):
            raise ValueError("Unknown error phase")
        if not isinstance(self.message, str) or not isinstance(self.traceback, str):
            raise TypeError("message and traceback must be strings")
        _text(self.exception_type, "exception_type")

    def to_payload(self) -> dict[str, object]:
        return {"schema_version": 1, "phase": self.phase.name, "message": self.message,
                "exception_type": self.exception_type, "traceback": self.traceback}

    @classmethod
    def from_payload(cls, payload: object) -> ProcessBacktestError:
        row = _payload(payload, {"phase", "message", "exception_type", "traceback"})
        if not isinstance(row["message"], str) or not isinstance(row["traceback"], str):
            raise TypeError("message and traceback must be strings")
        phase = cast(BacktestErrorPhase, _enum_name(row["phase"], dict(BacktestErrorPhase.__members__), "phase"))
        return cls(phase, row["message"], _text(row["exception_type"], "exception_type"), row["traceback"])


@dataclass(frozen=True)
class ProcessCandidateResult:
    candidate_id: str
    parameters: dict[str, object]
    status: BacktestStatus
    metrics: MetricsSnapshot | None
    error: ProcessBacktestError | None
    # Primitive diagnostics distinguish process initialization from candidate work.
    diagnostics: dict[str, object] = field(default_factory=dict)

    def __post_init__(self) -> None:
        _text(self.candidate_id, "candidate_id")
        if not isinstance(self.status, BacktestStatus):
            raise TypeError("status must be BacktestStatus")
        success = self.status == BacktestStatus.SUCCESS and isinstance(self.metrics, MetricsSnapshot) and self.error is None
        failure = self.status == BacktestStatus.FAILED and self.metrics is None and isinstance(self.error, ProcessBacktestError)
        if not (success or failure):
            raise ValueError("Result must contain exactly a success with metrics or a failure with error")
        object.__setattr__(self, "parameters", _mapping(self.parameters, "parameters"))
        object.__setattr__(self, "diagnostics", _mapping(self.diagnostics, "diagnostics"))

    @classmethod
    def success(cls, candidate_id: str, parameters: dict[str, object], metrics: MetricsSnapshot,
                diagnostics: dict[str, object] | None = None) -> ProcessCandidateResult:
        return cls(candidate_id, parameters, BacktestStatus.SUCCESS, metrics, None, diagnostics or {})

    @classmethod
    def failure(cls, candidate_id: str, parameters: dict[str, object], error: ProcessBacktestError,
                diagnostics: dict[str, object] | None = None) -> ProcessCandidateResult:
        return cls(candidate_id, parameters, BacktestStatus.FAILED, None, error, diagnostics or {})

    def to_payload(self) -> dict[str, object]:
        return {"schema_version": 1, "candidate_id": self.candidate_id,
                "parameters": _mapping(self.parameters, "parameters"), "status": self.status.name,
                "metrics": self.metrics.to_payload() if self.metrics is not None else None,
                "error": self.error.to_payload() if self.error is not None else None,
                "diagnostics": _mapping(self.diagnostics, "diagnostics")}

    @classmethod
    def from_payload(cls, payload: object) -> ProcessCandidateResult:
        row = _payload(payload, {"candidate_id", "parameters", "status", "metrics", "error", "diagnostics"})
        status = cast(BacktestStatus, _enum_name(row["status"], dict(BacktestStatus.__members__), "status"))
        return cls(_text(row["candidate_id"], "candidate_id"), _mapping(row["parameters"], "parameters"), status,
                   None if row["metrics"] is None else MetricsSnapshot.from_payload(row["metrics"]),
                   None if row["error"] is None else ProcessBacktestError.from_payload(row["error"]),
                   _mapping(row["diagnostics"], "diagnostics"))
