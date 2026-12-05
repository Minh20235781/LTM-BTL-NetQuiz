#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
python3 scripts/check-conflicts.py
make doctor
make -B -j2 CFLAGS='-std=c11 -O2 -g -Wall -Wextra -Wpedantic -Werror'
make test
