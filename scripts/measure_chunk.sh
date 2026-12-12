#!/bin/bash
# Run ONE chunk of a CRN measurement. This script is the single chunk runner
# used by BOTH local runs (scripts/measure_local.sh) and GitHub Actions
# (.github/workflows/measure.yml), so a measurement can move between this
# machine and CI mid-way: same chunk index + same base seed + same
# games-per-chunk => same chunk seed => same walls.
#
# Usage: measure_chunk.sh <chunk_index> <base_seed> <games> <profile> <out_dir>
#   <profile> is sim_run's --ev-seat-profile value: sim | live
#
# Seed scheme (mirrors sim/run_main.cpp and the chunked local baseline runs):
# inside sim_run --crn, wall set i of a run uses seed (run seed + i*7919).
# A measurement is a sequence of wall sets 0..N-1 off <base_seed>, so chunk
# <chunk_index> covering sets [chunk_index*games, chunk_index*games+games)
# must be started with
#   chunk_seed = base_seed + chunk_index * games * 7919
# which reproduces exactly the walls of one monolithic
#   sim_run --games N --seed <base_seed> --crn
# run, and of the in-flight chunked local baseline
# (base 20261208, 28 games/chunk: chunk seeds 20261208, 20482940, 20704672,
# 20926404, ...).
#
# Outputs in <out_dir> (same names locally and as CI artifacts):
#   measure-<base_seed>-chunk<idx>.log    header + sim_run stdout/stderr
#   measure-<base_seed>-chunk<idx>.jsonl  sim_run --log (mjai JSONL)
#   measure-<base_seed>-chunk<idx>.trace.jsonl  defense decision trace
#                                         (only when DEFENSE and DEFENSE_TRACE are on)
#   measure-<base_seed>-chunk<idx>.latency.jsonl  root EV latency (only when EV_LATENCY=1)
# The log header records the flag variables below (unset if absent).
#
# Optional env:
#   VALIDATE=1|0   pass --validate to sim_run (default 1)
#   ENVIRONMENT=l0|l1  opponent lineup (default l0)
#   DEFENSE=1|0    pass --ev-defense (default 0)
#   DEFENSE_TRACE=1|0  write trace when defense is on (default 1)
#   COMMON_TURN_CAP=1/true enables the cap, 0/false explicitly disables it.
#   Unset COMMON_TURN_CAP follows the shipped default (ON).
#   COMMON_TURN=1/true enables common T, 0/false explicitly disables it.
#   Unset COMMON_TURN follows the shipped default (ON).
#   PHASE5=1/true enables phase 5, 0/false explicitly disables it.
#   Unset PHASE5 follows the shipped default (ON). L0_PHASE5 default OFF.
#   NUKI_VALUE=1/0 enables/disables the estimator. Unset follows the default (ON).
#   NUKI_LOG=1    record nuki decisions in the chunk's .nuki.jsonl file
#   EV_LATENCY=1  pass --ev-latency-log with the chunk's output path (default 0)
#   TOTAL_SETS=N   if set (and CHUNKS set), the last chunk runs only the
#                  remaining sets, e.g. TOTAL_SETS=167 with 6 chunks x 28
#                  games makes the last chunk 27 games (the local baseline).
#   CHUNKS=N       total chunk count (only used together with TOTAL_SETS)
#   SIM_RUN=path   sim_run binary (default: <repo>/build/sim_run; build it
#                  first with `make sim_run` -- this script never builds, so
#                  it is safe to run while another measurement uses build/)
set -u

if [ $# -ne 5 ]; then
  echo "usage: $0 <chunk_index> <base_seed> <games> <profile> <out_dir>" >&2
  exit 2
fi
IDX=$1; BASE=$2; GAMES=$3; PROFILE=$4; OUT_DIR=$5

ENVIRONMENT=${ENVIRONMENT:-l0}
DEFENSE_TRACE=${DEFENSE_TRACE:-1}
case "$ENVIRONMENT" in
  l0|l1) ;;
  *) echo "invalid ENVIRONMENT" >&2; exit 2 ;;
esac
case "$DEFENSE_TRACE" in
  1|true|0|false) ;;
  *) echo "invalid DEFENSE_TRACE" >&2; exit 2 ;;
esac

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SIM_RUN=${SIM_RUN:-"$ROOT/build/sim_run"}
if [ ! -x "$SIM_RUN" ]; then
  echo "error: sim_run not found/executable at $SIM_RUN (run 'make sim_run' first)" >&2
  exit 2
fi

START=$(( IDX * GAMES ))
if [ -n "${TOTAL_SETS:-}" ] && [ -n "${CHUNKS:-}" ] && [ "$IDX" -eq $(( CHUNKS - 1 )) ]; then
  GAMES=$(( TOTAL_SETS - START ))
  if [ "$GAMES" -le 0 ]; then
    echo "error: TOTAL_SETS=$TOTAL_SETS leaves no sets for chunk $IDX" >&2
    exit 2
  fi
fi
CHUNK_SEED=$(( BASE + START * 7919 ))

mkdir -p "$OUT_DIR"
OUT_DIR=$(cd "$OUT_DIR" && pwd)
NAME="measure-${BASE}-chunk${IDX}"
LOG="$OUT_DIR/${NAME}.log"
JSONL="$OUT_DIR/${NAME}.jsonl"

{
  echo "=== chunk $IDX: sets $START..$((START + GAMES - 1)) seed=$CHUNK_SEED games=$GAMES ==="
  printf 'VALIDATE=%s DEFENSE=%s COMMON_TURN_CAP=%s COMMON_TURN=%s EV_LATENCY=%s NUKI_VALUE=%s NUKI_LOG=%s PHASE5=%s L0_PHASE5=%s ENVIRONMENT=%s DEFENSE_TRACE=%s\n' \
    "${VALIDATE-unset}" "${DEFENSE-unset}" "${COMMON_TURN_CAP-unset}" \
    "${COMMON_TURN-unset}" "${EV_LATENCY-unset}" "${NUKI_VALUE-unset}" "${NUKI_LOG-unset}" \
    "${PHASE5-unset}" "${L0_PHASE5-unset}" "$ENVIRONMENT" "$DEFENSE_TRACE"
} > "$LOG"

ARGS="--games $GAMES --ev-seat-profile $PROFILE --seed $CHUNK_SEED --crn --environment $ENVIRONMENT"
LOG_ARGS=(--log "$JSONL")
if [ "${VALIDATE:-1}" = "1" ] || [ "${VALIDATE:-1}" = "true" ]; then
  ARGS="$ARGS --validate"
fi
if [ "${DEFENSE:-0}" = "1" ] || [ "${DEFENSE:-0}" = "true" ]; then
  ARGS="$ARGS --ev-defense"
  if [ "$DEFENSE_TRACE" = "1" ] || [ "$DEFENSE_TRACE" = "true" ]; then
    LOG_ARGS+=(--defense-trace "$OUT_DIR/${NAME}.trace.jsonl")
  fi
fi
case "${PHASE5:-}" in
  1|true) ARGS="$ARGS --ev-phase5" ;;
  0|false) ARGS="$ARGS --ev-no-phase5" ;;
esac
case "${L0_PHASE5:-0}" in
  1|true) ARGS="$ARGS --l0-phase5" ;;
esac
case "${COMMON_TURN_CAP:-}" in
  1|true) ARGS="$ARGS --ev-common-turn-cap" ;;
  0|false) ARGS="$ARGS --ev-no-common-turn-cap" ;;
esac
case "${COMMON_TURN:-}" in
  1|true) ARGS="$ARGS --ev-common-turn" ;;
  0|false) ARGS="$ARGS --ev-no-common-turn" ;;
esac
LATENCY_ARGS=()
if [ "${EV_LATENCY:-0}" = "1" ]; then
  LATENCY_ARGS=(--ev-latency-log "$OUT_DIR/${NAME}.latency.jsonl")
fi

NUKI_ARGS=()
case "${NUKI_VALUE:-}" in
  1|true) NUKI_ARGS+=(--ev-nuki-value) ;;
  0|false) NUKI_ARGS+=(--ev-no-nuki-value) ;;
esac
if [ "${NUKI_LOG:-0}" = "1" ]; then
  NUKI_ARGS+=(--nuki-log "$OUT_DIR/${NAME}.nuki.jsonl")
fi

# shellcheck disable=SC2086
"$SIM_RUN" $ARGS "${LOG_ARGS[@]}" "${LATENCY_ARGS[@]}" "${NUKI_ARGS[@]}" >> "$LOG" 2>&1
RC=$?
echo "=== chunk $IDX done exit=$RC ===" >> "$LOG"
exit $RC
