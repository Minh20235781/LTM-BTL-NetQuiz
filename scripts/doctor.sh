#!/usr/bin/env bash
set -u
failed=0
for tool in gcc make pkg-config python3 psql; do
    if command -v "$tool" >/dev/null 2>&1; then
        printf '[OK] %s\n' "$tool"
    else
        printf '[MISSING] %s\n' "$tool"
        failed=1
    fi
done
for lib in gtk+-3.0 libpq openssl; do
    if pkg-config --exists "$lib"; then
        printf '[OK] %s %s\n' "$lib" "$(pkg-config --modversion "$lib")"
    else
        printf '[MISSING] %s\n' "$lib"
        failed=1
    fi
done
if [[ -n ${DATABASE_URL:-} ]]; then
    printf '[INFO] DATABASE_URL is set (value hidden).\n'
else
    printf '[INFO] DATABASE_URL is not set. TCP smoke mode still works.\n'
fi
if [[ -n ${DISPLAY:-}${WAYLAND_DISPLAY:-} ]]; then
    printf '[OK] Graphical display configured.\n'
else
    printf '[INFO] No display; run GTK smoke test through xvfb-run.\n'
fi
exit "$failed"
