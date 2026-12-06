#!/usr/bin/env bash
# Build the portable core with strict C11 warnings and run each named test.
set -euo pipefail

root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
cc="${CC:-gcc}"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

flags=(-std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror -Isrc)

for header in drv8874_config.h drv8874_ipropi.h drv8874_port.h drv8874.h; do
    printf '#include "%s"\nint main(void) { return 0; }\n' "$header" |
        "$cc" "${flags[@]}" -x c -fsyntax-only -
done

"$cc" "${flags[@]}" -g -O1 -fsanitize=undefined -fno-sanitize-recover=all \
    src/drv8874.c src/drv8874_ipropi.c tests/unit/test_drv8874_core.c -o "$tmp/test_drv8874"

"$tmp/test_drv8874" --list > "$tmp/scenarios"
if [[ ! -s "$tmp/scenarios" ]]; then
    echo "No host test scenarios discovered" >&2
    exit 1
fi

count=0
while IFS= read -r scenario; do
    [[ -n "$scenario" ]]
    "$tmp/test_drv8874" "$scenario"
    count=$((count + 1))
done < "$tmp/scenarios"

printf 'PASS: %d host scenarios (%s)\n' "$count" "$cc"
