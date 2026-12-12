#!/usr/bin/env bash
set -euo pipefail

workspace_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$workspace_dir"

python -m venv .venv-container
.venv-container/bin/python -m pip install numpy matplotlib pytest mypy build pybind11

# CMake owns the development package. An editable-install finder can otherwise
# redirect imports to the separate pip build, even with PYTHONPATH configured.
.venv-container/bin/python -m pip uninstall -y quant-backtesting-engine

# Python Test Explorer and Run/Debug File use the same CMake package as GDB.
mkdir -p .vscode
printf 'PYTHONPATH=%s/build-container/python:%s/examples\nMPLBACKEND=Agg\n' \
    "$workspace_dir" "$workspace_dir" > .vscode/container.env

echo 'Environment ready. Select a CMake kit and Debug/Release variant, then configure and build.'
