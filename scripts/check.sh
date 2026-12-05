#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
make doctor
make -B -j2 CFLAGS='-std=c11 -O2 -g -Wall -Wextra -Wpedantic -Werror'
make test
