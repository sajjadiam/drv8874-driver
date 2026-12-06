#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
"${CC:-gcc}" -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror \
    -fsanitize=undefined -fno-sanitize-recover=all -Isrc -Iports/stm32 -Itests/mocks \
    -Iexamples/stm32g030_ph_en src/drv8874.c src/drv8874_ipropi.c \
    examples/stm32g030_ph_en/motor_example.c \
    ports/stm32/drv8874_stm32g0.c tests/unit/test_stm32g0_adapter.c -o "$tmp/adapter"
"$tmp/adapter"
