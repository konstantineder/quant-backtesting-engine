"""The benchmark launcher must keep host and container binaries separate."""
import errno
import importlib.util
from pathlib import Path

import pytest


@pytest.fixture
def runner():
    path = Path(__file__).resolve().parents[2] / "benchmarks/run.py"
    spec = importlib.util.spec_from_file_location("benchmark_runner", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@pytest.mark.parametrize("system,build", [("linux", "build-container"), ("darwin", "build-python")])
def test_default_binary_matches_execution_environment(runner, monkeypatch, tmp_path, system, build):
    monkeypatch.setattr(runner.sys, "platform", system)
    assert runner.default_executable(tmp_path) == tmp_path / build / "time_series_benchmark"


@pytest.mark.parametrize("error", [errno.ENOENT, errno.ENOEXEC, errno.EACCES])
def test_unusable_binary_reports_native_build_instructions(runner, monkeypatch, tmp_path, capsys, error):
    root = Path(__file__).resolve().parents[2]
    executable = tmp_path / "foreign-build/time_series_benchmark"
    monkeypatch.setattr(runner.sys, "argv", ["run.py", "--executable", str(executable),
        "--data", str(root / "examples/data"), "--output", str(tmp_path / "results")])
    commands = []

    def fail(command, *, check):
        assert check is True
        commands.append(command)
        raise OSError(error, "unusable binary")

    monkeypatch.setattr(runner.subprocess, "run", fail)
    with pytest.raises(SystemExit) as caught:
        runner.main()
    assert caught.value.code == 2
    assert commands[0][0] == str(executable)
    message = capsys.readouterr().err
    assert "Cannot execute benchmark" in message
    assert "-DBUILD_BENCHMARKS=ON" in message
    assert "--target time_series_benchmark" in message
    assert "--executable" in message
