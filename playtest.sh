#!/usr/bin/env bash
# Playtest helper: refresh the play build, then run the client with verbose logging
# to a timestamped file. The local server the client starts keeps 100 autosaves,
# so a whole campaign can be inspected later with kot_saveview (the campaign lobby
# hides its own autosaves control).
#   ./playtest.sh              # 100 autosaves, log: playtest-<date-time>.log
#   AUTOSAVES=0 ./playtest.sh  # no autosaves
set -euo pipefail
cd "$(dirname "$0")"

AUTOSAVES="${AUTOSAVES:-100}"
# make play reconfigures CMake and rebuilds changed sources (ninja skips up-to-date
# objects). Generated art is data, refreshed by `make art` when content changed.
make -q build/.art-stamp 2>/dev/null || make art
make play

log="playtest-$(date +%Y%m%d-%H%M%S).log"
commit=$(git rev-parse --short HEAD 2>/dev/null || echo nogit)
git diff --quiet HEAD 2>/dev/null || commit="$commit-dirty"
{
    echo "playtest: $(./build-play/bin/kot_client --version)"
    echo "playtest: commit $commit"
    echo "Log: $log (client and its local server)"
    echo "Autosaves: $AUTOSAVES per day in ~/.local/share/kot_server/saves"
    echo "In the client: Solo game -> Play a campaign. Quit the client to stop."
} | tee "$log"

QT_LOGGING_RULES="${QT_LOGGING_RULES:-kot.*.debug=true}" \
    ./build-play/bin/kot_client --server-autosaves "$AUTOSAVES" 2>&1 | tee -a "$log"
