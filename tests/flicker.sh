#!/bin/bash
# Looks for flicker: visits the places in flicker.txt in real time and has the game itself watch the
# picture (script command `flicker`). Prints a line for each, OK or FAIL with what jumps, trembles or
# changes too fast, or shows a mesh, where and when; the exit code is 1 if any failed. Failures leave a picture and a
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
want=$(grep -c '^flicker' "$S") got=$(grep -c 'flicker .*: \(OK\|FAIL\|INVALID\)' "$L") bad=$(grep -c 'flicker .*: \(FAIL\|INVALID\)' "$L")
echo "flicker: $got of $want places watched, $bad failed (game exit code $code)"
[ "$code" = 0 ] && [ "$got" = "$want" ] && [ "$bad" = 0 ]
