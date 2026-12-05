#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ -f .env ]]; then
    # .env is a trusted, local shell configuration, not received from clients.
    set -a
    source .env
    set +a
fi
exec ./bin/exam_server "$@"
