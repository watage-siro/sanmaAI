#!/bin/sh
set -eu

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
: > "$tmp/empty"
printf '{"type":"start_game"}\n{"type":"end_game"}\n' > "$tmp/no-decisions"

expect_error() {
    expected=$1
    shift
    status=0
    "$@" > "$tmp/output" 2>&1 || status=$?
    if [ "$status" -eq 0 ] || [ "$status" -ge 126 ] ||
        ! grep -Fq -- "$expected" "$tmp/output" ||
        grep -Fq 'RESULT: PASS' "$tmp/output"; then
        printf 'Expected error (%s), got exit %s from %s\n' "$expected" "$status" "$*" >&2
        cat "$tmp/output" >&2
        exit 1
    fi
}

# One real position keeps the successful check and shard tests small.
awk '{print} /^END$/{exit}' tools/evcorpus.txt > "$tmp/one"
awk '
    $1 == "DISC" || $1 == "CMP" {next}
    $1 == "HAND" || $1 == "VIS" || $1 == "OD" {
        for (i = 2; i <= NF; ++i) $i = 0
    }
    $1 == "CHOOSE" {$2 = -1}
    {print}
' "$tmp/one" > "$tmp/no-values"
expect_error 'no EV values compared' ./build/evcorpus check "$tmp/no-values"
for repeat in 0 -1 1junk; do
    expect_error '--repeat must be a positive integer' \
        ./build/evcorpus check "$tmp/one" --repeat "$repeat"
done
# A typo in a LIVE position used to silently use the LIVE defaults.
awk '$1 == "POS" {$3 = "livv"} {print}' "$tmp/one" > "$tmp/unknown-profile"
expect_error 'unknown profile: livv' ./build/evcorpus check "$tmp/unknown-profile"
cat "$tmp/one" "$tmp/unknown-profile" > "$tmp/unknown-profile-other-shard"
expect_error 'unknown profile: livv' \
    ./build/evcorpus check "$tmp/unknown-profile-other-shard" --shard 0/2
for mode in check dump; do
    for pow2 in 4junk 3 31 -1 2147483648; do
        expect_error '--pow2 requires an integer' \
            ./build/evcorpus "$mode" "$tmp/one" --pow2 "$pow2"
    done
    expect_error '--pow2 requires an integer' ./build/evcorpus "$mode" "$tmp/one" --pow2
    expect_error 'unexpected argument --unknown' ./build/evcorpus "$mode" "$tmp/one" --unknown
    expect_error 'unexpected argument' ./build/evcorpus "$mode" "$tmp/one" "$tmp/one"
    expect_error 'no positions selected' ./build/evcorpus "$mode" "$tmp/empty"
    expect_error 'no positions selected' ./build/evcorpus "$mode" "$tmp/one" --shard 1/2
    for bad_line in 'CTX' 'CTX 28 27 0 0 0 0 0 0 1' 'CTX 99 27 0 0 0 0 0 0 0' 'CHOOSE' 'DISC 0' 'CMP 0'; do
        awk -v bad="$bad_line" 'BEGIN {split(bad, words)} $1 == words[1] {$0 = bad} {print}' \
            "$tmp/one" > "$tmp/bad"
        expect_error 'invalid corpus line' ./build/evcorpus "$mode" "$tmp/bad"
    done
done
./build/evcorpus check "$tmp/one" --shard 0/2 > "$tmp/output"
grep -Fq 'RESULT: PASS' "$tmp/output"
./build/evcorpus dump "$tmp/one" > "$tmp/dump"
sed '/^#/d' "$tmp/one" > "$tmp/expected"
cmp "$tmp/expected" "$tmp/dump"

for limit in 4junk -1 18446744073709551616; do
    expect_error '--sim-max requires a nonnegative integer' \
        ./build/evcorpus capture "$tmp/out" --sim-max "$limit" "$tmp/empty"
done
expect_error 'unexpected argument --unknown' ./build/evcorpus capture "$tmp/out" "$tmp/empty" --unknown
expect_error 'no logs given' ./build/evcorpus capture "$tmp/out"
expect_error 'no positions captured' ./build/evcorpus capture "$tmp/out" "$tmp/empty"
expect_error 'no positions captured' ./build/evcorpus capture "$tmp/out" "$tmp/no-decisions"
expect_error 'no discards compared' ./build/equiv check "$tmp/empty"
printf 'POS turns=1\n' > "$tmp/no-discards"
expect_error 'no discards compared' ./build/equiv check "$tmp/no-discards"
{
    printf 'POS hand=1'
    i=1
    while [ "$i" -lt 34 ]; do
        printf ',0'
        i=$((i + 1))
    done
    printf ' turns=0\nSIM 0:0:0:0:0\nLIVE 0:0:0:0:0\n'
} > "$tmp/equiv-one"
./build/equiv check --cachepow2 4 "$tmp/equiv-one" > "$tmp/output"
for pow2 in 4junk 3 31 -1 2147483648; do
    expect_error '--cachepow2 requires an integer' \
        ./build/equiv check --cachepow2 "$pow2" "$tmp/equiv-one"
done
expect_error '--cachepow2 requires an integer' ./build/equiv check "$tmp/equiv-one" --cachepow2
expect_error 'unexpected argument --unknown' ./build/equiv check --unknown "$tmp/equiv-one"
expect_error 'unexpected argument' ./build/equiv check "$tmp/equiv-one" "$tmp/equiv-one"
expect_error 'unexpected argument --unknown' ./build/equiv build "$tmp/out" "$tmp/empty" --unknown
expect_error 'no positions captured' ./build/equiv build "$tmp/out" "$tmp/empty"
expect_error 'no positions captured' ./build/equiv build "$tmp/out" "$tmp/no-decisions"
test ! -e "$tmp/out"

expect_error 'no input logs' ./build/defense_oracle
expect_error 'no prefixes compared' ./build/defense_oracle "$tmp/empty"
printf '{"type":"start_kyoku"}\n{"type":"end_kyoku"}\n' > "$tmp/boundary-only"
expect_error 'no play events compared' ./build/defense_oracle "$tmp/boundary-only"
printf '{"type":"start_kyoku"}\n{"type":"tsumo"}\n{"type":"end_kyoku"}\n' > "$tmp/actorless"
expect_error 'malformed event (tsumo)' ./build/defense_oracle "$tmp/actorless"
grep -Fq 'no play events compared' "$tmp/output"
for event in '{"type":"tsumo","actor":0}' '{"type":"dahai","actor":0}' \
             '{"type":"hora","actor":0}' '{"type":"pon","actor":1,"pai":"E","consumed":["E","E"]}' \
             '{"type":"ankan","actor":1}' '{"type":"nukidora","actor":3}'; do
    printf '%s\n' '{"type":"start_kyoku"}' '{"type":"tsumo","actor":0,"pai":"?"}' \
        "$event" '{"type":"end_kyoku"}' > "$tmp/malformed"
    expect_error 'malformed event' ./build/defense_oracle "$tmp/malformed"
done
for event in '{"type":"kakan","actor":0,"pai":"N","consumed":["E","S","W"]}' \
             '{"type":"ankan","actor":0,"consumed":["E","E","E","S"]}' \
             '{"type":"daiminkan","actor":0,"target":1,"pai":"E","consumed":["E","E","S"]}'; do
    printf '%s\n' '{"type":"start_kyoku"}' "$event" '{"type":"end_kyoku"}' > "$tmp/bad-kan"
    expect_error 'malformed event' ./build/defense_oracle "$tmp/bad-kan"
done
kakan='{"type":"kakan","actor":0,"pai":"5p","consumed":["5p","5p","5pr"]}'
printf '%s\n' '{"type":"start_kyoku"}' "$kakan" '{"type":"end_kyoku"}' > "$tmp/no-pon"
expect_error 'kakan does not match an active pon' ./build/defense_oracle "$tmp/no-pon"

cat > "$tmp/pon-prefix" <<'EOF'
{"type":"start_kyoku"}
{"type":"tsumo","actor":1,"pai":"?"}
{"type":"dahai","actor":1,"pai":"5pr"}
{"type":"pon","actor":0,"target":1,"pai":"5pr","consumed":["5p","5p"]}
{"type":"dahai","actor":0,"pai":"N"}
{"type":"tsumo","actor":1,"pai":"?"}
{"type":"dahai","actor":1,"pai":"S"}
{"type":"tsumo","actor":2,"pai":"?"}
{"type":"dahai","actor":2,"pai":"W"}
{"type":"tsumo","actor":0,"pai":"5p"}
EOF
sim_kakan='{"type":"kakan","actor":0,"pai":"5p","consumed":["5pr","5p","5p","5p"]}'
for event in "$kakan" "$sim_kakan"; do
    cp "$tmp/pon-prefix" "$tmp/kan"
    printf '%s\n' "$event" '{"type":"tsumo","actor":0,"pai":"?"}' '{"type":"end_kyoku"}' >> "$tmp/kan"
    ./build/defense_oracle "$tmp/kan" > "$tmp/output"
done
for event in '{"type":"kakan","actor":1,"pai":"5p","consumed":["5p","5pr","5p"]}' \
             '{"type":"kakan","actor":0,"pai":"5p","consumed":["5p","5p","5p"]}'; do
    cp "$tmp/pon-prefix" "$tmp/kan"
    printf '%s\n' "$event" '{"type":"end_kyoku"}' >> "$tmp/kan"
    expect_error 'kakan does not match an active pon' ./build/defense_oracle "$tmp/kan"
done

expect_error '--games must be positive' ./build/legal_oracle --games 0
./build/legal_oracle --games 1 --probe-per-category 0 > "$tmp/output"
grep -Fq 'A-enumeration-unexplained=0' "$tmp/output"

expect_error 'no tests selected' env SIM_TEST_ONLY=nonexistent ./build/test_sim
SIM_TEST_ONLY=S ./build/test_sim > "$tmp/output"
for seat in -1 3 0junk; do
    expect_error '--ev-seat requires an integer' ./build/sim_run --ev-seat "$seat"
done
expect_error '--ev-seat requires an integer' ./build/sim_run --ev-seat
for games in 0 -1 1junk 18446744073709551616; do
    expect_error '--games requires an integer' ./build/sim_run --games "$games"
done
expect_error '--games requires an integer' ./build/sim_run --games
case $(getconf LONG_BIT) in
    32) long_max=2147483647 ;;
    64) long_max=9223372036854775807 ;;
esac
expect_error '--games is too large for --crn' ./build/sim_run --games "$long_max" --crn
for seed in -1 1junk 18446744073709551616; do
    expect_error '--seed requires an integer' ./build/sim_run --seed "$seed"
done
expect_error '--seed requires an integer' ./build/sim_run --seed

expect_error 'unknown option: --validte' ./build/sim_run --games 1 \
    --ev-seat-profile none --log "$tmp/not-started" --validte
test ! -e "$tmp/not-started"
expect_error '--ev-seat-profile requires a profile' ./build/sim_run --ev-seat-profile
for option in --log --defense-trace --ev-latency-log; do
    expect_error "$option requires a path" ./build/sim_run "$option"
    expect_error "$option requires a path" ./build/sim_run "$option" --validate
    expect_error "$option requires a path" ./build/sim_run "$option" ""
done
expect_error 'cannot open match log' ./build/sim_run --log "$tmp/missing/match.jsonl"
expect_error 'cannot open defense trace' ./build/sim_run --defense-trace "$tmp/missing/trace.jsonl"
expect_error 'cannot open EV latency log' ./build/sim_run --ev-latency-log "$tmp/missing/latency.jsonl"

./build/sim_run --games 1 --seed 18446744073709551615 --ev-seat 2 \
    --ev-seat-profile none --validate --log "$tmp/sim.jsonl" > "$tmp/output"
grep -Fq 'violations=0' "$tmp/output"
./build/defense_oracle "$tmp/sim.jsonl" > "$tmp/output"
expect_error 'no prefixes compared' ./build/defense_oracle "$tmp/sim.jsonl" "$tmp/empty"
expect_error 'no play events compared' ./build/defense_oracle "$tmp/sim.jsonl" "$tmp/boundary-only"

expect_error 'violations=1' ./build/test_sim_run_violation --games 1 --ev-seat-profile none --validate
grep -Fq 'seat 2' "$tmp/output"
printf 'test_gate_cli: passed\n'
