"""Versioned process job descriptions; construction does not load market data.

Only plain JSON values cross this boundary. Domain validation and construction
of native execution/financing objects belong to worker initialization.
"""
from __future__ import annotations

from dataclasses import dataclass, field
import keyword
import math
from pathlib import Path
from typing import ClassVar, cast


def _copy_json(value: object, active: set[int] | None = None) -> object:
    if value is None or type(value) in (str, bool, int):
        return value
    if type(value) is float:
        if not math.isfinite(value):
            raise ValueError("JSON numbers must be finite")
        return value
    if type(value) not in (dict, list):
        raise TypeError("Payload values must be plain JSON-compatible values")
    if active is None:
        active = set()
    if id(value) in active:
        raise ValueError("Payload values must not contain cycles")
    active.add(id(value))
    try:
        if isinstance(value, list):
            return [_copy_json(item, active) for item in value]
        result: dict[str, object] = {}
        for key, item in cast(dict[object, object], value).items():
            if type(key) is not str:
                raise TypeError("Payload dictionary keys must be strings")
            result[key] = _copy_json(item, active)
        return result
    finally:
        active.remove(id(value))


def _mapping(value: object, name: str) -> dict[str, object]:
    result = _copy_json(value)
    if not isinstance(result, dict):
        raise TypeError(f"{name} must be a dictionary")
    return cast(dict[str, object], result)


def _text(value: object, name: str) -> str:
    if not isinstance(value, str):
        raise TypeError(f"{name} must be a string")
    if not value:
        raise ValueError(f"{name} must not be empty")
    return value


def _qualified_name(value: object, name: str) -> str:
    text = _text(value, name)
    if any(not part.isidentifier() or keyword.iskeyword(part) for part in text.split(".")):
        raise ValueError(f"{name} must be a dotted Python name (no lambdas or local definitions)")
    return text


def _payload(value: object, fields: set[str]) -> dict[str, object]:
    result = _mapping(value, "payload")
    if type(result.get("schema_version")) is not int or result["schema_version"] != 1:
        raise ValueError("Unsupported or missing payload schema_version")
    if set(result) != fields | {"schema_version"}:
        raise ValueError("Payload has missing or unknown fields")
    return result


def _number(value: object, name: str) -> float:
    if type(value) not in (int, float):
        raise TypeError(f"{name} must be a number")
    try:
        number = float(cast("int | float", value))
    except OverflowError as error:
        raise ValueError(f"{name} must be representable as a finite double") from error
    if not math.isfinite(number):
        raise ValueError(f"{name} must be finite")
    return number


def _defaults(values: object, defaults: dict[str, object], name: str) -> dict[str, object]:
    result = _mapping(values, name)
    if set(result) - set(defaults):
        raise ValueError(f"Unknown {name} fields: {sorted(set(result) - set(defaults))}")
    return {**defaults, **result}


def _backtest_config(value: object) -> dict[str, object]:
    config = _defaults(value, {
        "initial_cash": 100000., "bars_per_year": 252.,
        "trading_constraint_mode": "UNRESTRICTED", "record_signals": True, "financing": {},
    }, "backtest_config")
    for key in ("initial_cash", "bars_per_year"):
        config[key] = _number(config[key], key)
    if config["trading_constraint_mode"] not in ("UNRESTRICTED", "CASH_ONLY"):
        raise ValueError("Unknown trading_constraint_mode")
    if type(config["record_signals"]) is not bool:
        raise TypeError("record_signals must be a bool")
    financing = _defaults(config["financing"], {
        "cash_interest_rate": 0., "borrowing_rate": 0., "short_borrow_rate": 0.,
        "day_count_basis": 365., "dividends": [],
    }, "financing")
    for key in ("cash_interest_rate", "borrowing_rate", "short_borrow_rate", "day_count_basis"):
        financing[key] = _number(financing[key], key)
    payments = financing["dividends"]
    if not isinstance(payments, list):
        raise TypeError("dividends must be a list")
    normalized: list[object] = []
    for payment in payments:
        item = _mapping(payment, "dividend")
        if set(item) != {"instrument", "date", "amount_per_unit"}:
            raise ValueError("Dividend requires instrument, date and amount_per_unit")
        if type(item["instrument"]) is not int or item["instrument"] < 0:
            raise ValueError("Dividend instrument must be a nonnegative integer slot")
        item["date"] = _text(item["date"], "dividend date")
        item["amount_per_unit"] = _number(item["amount_per_unit"], "amount_per_unit")
        normalized.append(item)
    financing["dividends"] = normalized
    config["financing"] = financing
    return config


def _execution_config(value: object) -> dict[str, float]:
    config = _defaults(value, {"commission_bps": 0., "slippage_bps": 0.}, "execution_config")
    return {key: _number(item, key) for key, item in config.items()}


@dataclass
class PythonStrategySpec:
    module: str
    qualname: str
    kwargs: dict[str, object] = field(default_factory=dict)
    SCHEMA_VERSION: ClassVar[int] = 1

    def __post_init__(self) -> None:
        self.module = _qualified_name(self.module, "module")
        self.qualname = _qualified_name(self.qualname, "qualname")
        self.kwargs = _mapping(self.kwargs, "kwargs")
        if any(not key.isidentifier() or keyword.iskeyword(key) for key in self.kwargs):
            raise ValueError("kwargs keys must be Python parameter names")

    def to_payload(self) -> dict[str, object]:
        return {"schema_version": self.SCHEMA_VERSION, "module": self.module,
                "qualname": self.qualname, "kwargs": _mapping(self.kwargs, "kwargs")}

    @classmethod
    def from_payload(cls, payload: object) -> PythonStrategySpec:
        row = _payload(payload, {"module", "qualname", "kwargs"})
        return cls(_text(row["module"], "module"), _text(row["qualname"], "qualname"),
                   _mapping(row["kwargs"], "kwargs"))


@dataclass
class MarketDataSpec:
    files: dict[str, str]
    start_bar: int = 0
    stop_bar: int | None = None
    SCHEMA_VERSION: ClassVar[int] = 1

    def __post_init__(self) -> None:
        if type(self.start_bar) is not int or self.start_bar < 0:
            raise ValueError("start_bar must be a nonnegative integer")
        if self.stop_bar is not None and (type(self.stop_bar) is not int or self.stop_bar <= self.start_bar):
            raise ValueError("stop_bar must be an integer greater than start_bar")
        files = _mapping(self.files, "files")
        if not files:
            raise ValueError("files must not be empty")
        self.files = {_text(instrument, "instrument"): str(Path(_text(path, "CSV path")).absolute())
                      for instrument, path in files.items()}

    def to_payload(self) -> dict[str, object]:
        # JSON objects can be sorted/reordered by intermediaries. A list retains
        # the universe's slot order even under json.dumps(..., sort_keys=True).
        result: dict[str, object] = {
            "schema_version": self.SCHEMA_VERSION,
            "files": [
                {"instrument": instrument, "path": path} 
                for instrument, path in self.files.items()
            ]
        }
        if self.start_bar != 0 or self.stop_bar is not None:
            result.update(schema_version=2, start_bar=self.start_bar, stop_bar=self.stop_bar)
        return result

    @classmethod
    def from_payload(cls, payload: object) -> MarketDataSpec:
        raw = _mapping(payload, "MarketDataSpec")
        version = raw.get("schema_version")
        if type(version) is not int or version not in (1, 2):
            raise ValueError("Unsupported MarketDataSpec schema_version")
        if version == 2 and not {"start_bar", "stop_bar"}.issubset(raw):
            raise ValueError("MarketDataSpec schema_version 2 requires window bounds")
        fields = {"files"} if version == 1 else {"files", "start_bar", "stop_bar"}
        # Reuse the common field checker, whose version-1 contract stays unchanged.
        row = _payload({**raw, "schema_version": 1}, fields)
        start = row.get("start_bar", 0)
        stop = row.get("stop_bar")
        if type(start) is not int or (stop is not None and type(stop) is not int):
            raise ValueError("Window bounds must be integers")
        if not isinstance(row["files"], list):
            raise TypeError("Payload files must be an ordered list")
        files: dict[str, str] = {}
        for entry in row["files"]:
            item = _mapping(entry, "file entry")
            if set(item) != {"instrument", "path"}:
                raise ValueError("File entries require instrument and path")
            instrument = _text(item["instrument"], "instrument")
            if instrument in files:
                raise ValueError(f"Duplicate instrument: {instrument}")
            files[instrument] = _text(item["path"], "CSV path")
        return cls(files, start, stop)


@dataclass
class PythonBacktestJob:
    candidate_id: str
    strategy: PythonStrategySpec
    data: MarketDataSpec
    parameters: dict[str, object] = field(default_factory=dict)
    backtest_config: dict[str, object] = field(default_factory=dict)
    execution_config: dict[str, float] = field(default_factory=dict)
    SCHEMA_VERSION: ClassVar[int] = 1

    def __post_init__(self) -> None:
        self.candidate_id = _text(self.candidate_id, "candidate_id")
        if not isinstance(self.strategy, PythonStrategySpec) or not isinstance(self.data, MarketDataSpec):
            raise TypeError("strategy and data must be description objects")
        self.strategy = PythonStrategySpec.from_payload(self.strategy.to_payload())
        self.data = MarketDataSpec.from_payload(self.data.to_payload())
        self.parameters = _mapping(self.parameters, "parameters")
        self.backtest_config = _backtest_config(self.backtest_config)
        self.execution_config = _execution_config(self.execution_config)

    def to_payload(self) -> dict[str, object]:
        return {
            "schema_version": self.SCHEMA_VERSION, 
            "candidate_id": self.candidate_id,
            "strategy": self.strategy.to_payload(), 
            "data": self.data.to_payload(),
            "parameters": _mapping(self.parameters, "parameters"),
            "backtest_config": _backtest_config(self.backtest_config),
            "execution_config": _execution_config(self.execution_config)
        }

    @classmethod
    def from_payload(cls, payload: object) -> PythonBacktestJob:
        row = _payload(payload, {"candidate_id", "strategy", "data", "parameters", "backtest_config", "execution_config"})
        return cls(
            candidate_id=_text(row["candidate_id"], "candidate_id"),
            strategy=PythonStrategySpec.from_payload(row["strategy"]),
            data=MarketDataSpec.from_payload(row["data"]),
            parameters=_mapping(row["parameters"], "parameters"),
            backtest_config=_mapping(row["backtest_config"], "backtest_config"),
            execution_config=_execution_config(row["execution_config"])
        )
