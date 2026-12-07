#!/usr/bin/env bash
# RK1 real-time bench: first run creates a private Python environment and installs paramiko.
set -euo pipefail
cd "$(dirname "$0")"
if [[ ! -x .venv/bin/python ]]; then
    echo "正在创建运行环境（仅第一次）……"
    python3 -m venv .venv
    .venv/bin/python -m pip install -q --upgrade pip
    .venv/bin/python -m pip install -q -r requirements.txt
fi
exec .venv/bin/python rk1_rtbench.py "$@"
