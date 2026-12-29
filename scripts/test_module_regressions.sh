#!/usr/bin/env bash
# Host checks for o65m modules. Use the same UI implementation as the Supervisor.
set -euo pipefail
cd "$(dirname "$0")/.."
sdk=${CANOPUS_ROOT:-_canopus}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
modules=canopus/modules
check() {
    local name=$1
    shift
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Wno-unused-function \
        -I"$modules/o65m-core-o65m" -I"$modules/music-player-o65m" \
        -I"$modules/sleep-h4-o65m/src" "scripts/test_$name.c" "$@" -o "$tmp/$name"
    "$tmp/$name"
    echo "PASS $name"
}
check core_settings -DCANOPUS_HOST=1 -I"$sdk/sdk/c" "$sdk/runtime/ui/canopus_ui.c"
check core_power -DCANOPUS_HOST=1 -I"$sdk/sdk/c" \
    -I"$sdk/targets/redmi-watch-5-esim-3.110.078/generated" -lm
check brightness_island -DCANOPUS_HOST=1 -I"$sdk/sdk/c" \
    -I"$sdk/targets/redmi-watch-5-esim-3.110.078/generated" -lm
check notify_native
check core_ephemeris
check honeycomb_layout -DO65M_HC_HOST_TEST -lm
check honeycomb_events
check music_player_lrc
check music_sleep
check sleep_metrics

for suite in breath_lifecycle cpu_lifecycle pressure_bounds sleep_lifecycle scrollbar_lifecycle rec_lifecycle music_lifecycle video_lifecycle; do
    check "$suite" -DCANOPUS_HOST=1 -I"$sdk/sdk/c" \
        -I"$sdk/targets/redmi-watch-5-esim-3.110.078/generated" "$sdk/runtime/ui/canopus_ui.c"
done
