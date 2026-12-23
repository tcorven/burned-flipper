#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 T. Corven
# Additional permission under GNU GPL v3 section 7: see esp32_companion/LICENSE-EXCEPTION.md
# Round-trip ESP32 formatter output through the Flipper core parser.
# pr_protocol.c is plain C: compile it with gcc, the rest with g++, then link.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
CORE="$HERE/../../../flipper_app/core"
OUT="$HERE/build_cross"
mkdir -p "$OUT"
if [ ! -f "$CORE/pr_protocol.c" ]; then
    echo "missing $CORE/pr_protocol.c" >&2
    exit 2
fi
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
gcc -std=c99 -Wall -Wextra -Werror -O1 -g $SAN -I"$CORE" -c "$CORE/pr_protocol.c" -o "$OUT/pr_protocol.o"
g++ -std=c++17 -Wall -Wextra -Werror -O1 -g $SAN -I"$HERE/.." -I"$CORE" -c "$HERE/cross_check.cpp" -o "$OUT/cross_check.o"
g++ -std=c++17 -Wall -Wextra -Werror -O1 -g $SAN -I"$HERE/.." -c "$HERE/../pr_esp_parse.cpp" -o "$OUT/pr_esp_parse.o"
g++ $SAN "$OUT/cross_check.o" "$OUT/pr_esp_parse.o" "$OUT/pr_protocol.o" -o "$OUT/cross_check"
"$OUT/cross_check"
