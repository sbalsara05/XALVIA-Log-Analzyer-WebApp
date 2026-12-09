#!/usr/bin/env bash
# Compile logx_name_ok() from main/BLE/ble_logxfer.c on the host and check which
# file names the device will serve over BLE. Needs gcc.
#   firmware/tools/tests/test_name_filter.sh
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
src="$here/../../main/BLE/ble_logxfer.c"
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT

{
  printf '#include <stdio.h>\n#include <string.h>\n#include <stdbool.h>\n'
  sed -n '/^static bool logx_name_ok/,/^static uint16_t logx_payload_size/p' "$src" | sed '$d'
  cat <<'C'
int main(void)
{
    struct { const char *n; bool want; } c[] = {
        {"12345678_20261208_101010_7.txt", 1}, {"12345678_7.txt", 1}, {"12345678_logtrack.txt", 1},
        {"00000001_20261208_000000_65535.txt", 1},
        {"../12345678_7.txt", 0}, {"12345678_7.txt/..", 0}, {"1234567_7.txt", 0}, {"123456789_7.txt", 0},
        {"12345678__7.txt", 0}, {"12345678_7", 0}, {"12345678_7.csv", 0}, {"payload.csv", 0},
        {"devicelog.txt", 0}, {"12345678_2026120_101010_7.txt", 0}, {"12345678_20261208_10101_7.txt", 0},
        {"12345678_20261208_101010.txt", 0}, {"12345678_20261208_101010_7_1.txt", 0},
        {"abcdefgh_logtrack.txt", 0}, {"12345678_LOGTRACK.txt", 0}, {".txt", 0}, {"", 0},
        {"12345678_7.TXT", 0}, {"12345678_-7.txt", 0}, {"12345678_ 7.txt", 0},
    };
    int bad = 0;
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++)
    {
        bool got = logx_name_ok(c[i].n);
        if (got != c[i].want)
        {
            printf("FAIL %-38s got %d want %d\n", c[i].n, got, c[i].want);
            bad++;
        }
    }
    printf("%u cases, %d failed\n", (unsigned)(sizeof c / sizeof c[0]), bad);
    return bad != 0;
}
C
} > "$tmp/name_test.c"

gcc -Wall -Wextra -Werror -fsanitize=address,undefined -o "$tmp/name_test" "$tmp/name_test.c"
"$tmp/name_test"
