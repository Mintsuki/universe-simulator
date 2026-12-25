#!/bin/bash
# Looks for flicker: visits the places in flicker.txt in real time and has the game itself watch the
# picture (script command `flicker`). Prints a line for each, OK or FAIL with what jumps, trembles or
# changes too fast, or shows a mesh, where and when, and whether a pattern repeats in it (weave.py); the exit code is 1 if any failed. Failures leave a picture and a
# map (red: jumps, green: trembles, blue: too fast) in OUT.
#   tests/flicker.sh [parts, e.g. ab] [frames] ; OUT=dir, SEED=1
cd "$(dirname "$0")/.." || exit 1
PARTS=${1:-abcdef} FRAMES=${2:-240} OUT=${OUT:-build/flicker} SEED=${SEED:-1}
mkdir -p "$OUT"
S="$OUT/flicker_$PARTS.script" L="$OUT/flicker_$PARTS.log"
{
    printf 'ready 6\nui 0\norbits 0\nenv NO_LIGHTNING 1\n' # (flashes are meant to be sudden)
    grep -v '^#' tests/flicker.txt | while read -r part name _ how; do
        case "$PARTS" in *"$part"*) ;; *) continue ;; esac
        printf '%s\nwait 90\nshot %s/%s.png\nflicker %s %s %s/%s_map.png\n' "$(sed 's/; */\n/g' <<< "$how")" "$OUT" "$name" "$FRAMES" "$name" "$OUT" "$name"
    done
    echo quit
} > "$S"
./build/universe --seed "$SEED" --script "$S" > "$L" 2>&1
code=$?
grep -A8 'flicker .*: \(OK\|FAIL\|INVALID\)' "$L" | grep -E 'flicker .*: |^\[info\]   ' | sed 's/^\[info\] //'
grep -iE '\[error\]|link failed|compile' "$L" | head -5
# Patterns that repeat, in the pictures of the same places.
woven=0
if python3 -c 'import numpy' 2>/dev/null && command -v ffmpeg >/dev/null; then
    pics=$(sed -n 's/^shot //p' "$S")
    # shellcheck disable=SC2086
    weave=$(printf '%s\n' $pics | xargs -P 8 -n 2 python3 tests/weave.py) || woven=1
    grep FAIL <<< "$weave"
fi
want=$(grep -c '^flicker' "$S") got=$(grep -c 'flicker .*: \(OK\|FAIL\|INVALID\)' "$L") bad=$(grep -c 'flicker .*: \(FAIL\|INVALID\)' "$L")
echo "flicker: $got of $want places watched, $bad failed (game exit code $code)"
[ "$woven" = 0 ] || echo "weave: FAIL"
[ "$code" = 0 ] && [ "$got" = "$want" ] && [ "$bad" = 0 ] && [ "$woven" = 0 ]
