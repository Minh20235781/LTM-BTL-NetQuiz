#!/usr/bin/env bash
set -euo pipefail
if [[ $(id -u) -eq 0 ]]; then
    SUDO=()
else
    SUDO=(sudo)
fi
"${SUDO[@]}" apt-get update
"${SUDO[@]}" apt-get install -y build-essential pkg-config libgtk-3-dev libpq-dev \
    libssl-dev postgresql-client python3 xvfb xauth
printf '\nDependencies installed. Run: make doctor && make && make test\n'
