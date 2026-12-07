#!/bin/bash
# Run a full chunked CRN measurement locally, chunk by chunk, through
# scripts/measure_chunk.sh -- the same runner GitHub Actions uses
# (.github/workflows/measure.yml). The output files are identical to the CI
# artifacts, so a measurement started locally can be finished on Actions (or
# vice versa): just collect every measure-<base_seed>-chunk<idx>.* file.
#
# Usage: measure_local.sh <base_seed> [games_per_chunk=28] [chunks=6] \
#          [profile=sim] [out_dir=measure-out-<base_seed>]
#
# Env:
#   MAX_PARALLEL=N  run up to N chunks concurrently (default 1 = sequential;
#                   this VM has ~1.5 shared cores, so >2 rarely helps here)
#   VALIDATE=1|0    passed through to measure_chunk.sh (default 1)
#   TOTAL_SETS=N    passed through; with chunks x games_per_chunk > N the
#                   last chunk runs only the remaining sets (e.g. 167)
set -u

if [ $# -lt 1 ]; then
  echo "usage: $0 <base_seed> [games_per_chunk=28] [chunks=6] [profile=sim] [out_dir]" >&2
  exit 2
fi
BASE=$1
GPC=${2:-28}
CHUNKS=${3:-6}
PROFILE=${4:-sim}
OUT_DIR=${5:-"measure-out-${BASE}"}
MAX_PARALLEL=${MAX_PARALLEL:-1}

cd "$(dirname "$0")/.." || exit 1
export CHUNKS

run_one() {
  ./scripts/measure_chunk.sh "$1" "$BASE" "$GPC" "$PROFILE" "$OUT_DIR"
}

if [ "$MAX_PARALLEL" -le 1 ]; then
  for i in $(seq 0 $((CHUNKS - 1))); do
    run_one "$i" || echo "warning: chunk $i failed (see $OUT_DIR/measure-${BASE}-chunk${i}.log)" >&2
  done
else
  running=0
  for i in $(seq 0 $((CHUNKS - 1))); do
    run_one "$i" &
    running=$((running + 1))
    if [ "$running" -ge "$MAX_PARALLEL" ]; then
      wait -n || true
      running=$((running - 1))
    fi
  done
  wait
fi

echo "--- summary ($OUT_DIR) ---"
fail=0
for i in $(seq 0 $((CHUNKS - 1))); do
  f="$OUT_DIR/measure-${BASE}-chunk${i}.log"
  if [ -f "$f" ] && grep -q "done exit=0" "$f"; then
    grep "^games=" "$f" || true
    grep "^ev-" "$f" || true
  else
    echo "chunk $i: MISSING or FAILED ($f)"
    fail=1
  fi
done
[ "$fail" -eq 0 ] && echo "ALL CHUNKS DONE"
exit $fail
