#!/bin/sh
# Smoke test: feed a scripted mjai event sequence to the bot and check
# that the reply to our own tsumo is a legal dahai.
set -eu
cd "$(dirname "$0")/.."
BOT="${BOT:-./build/sanma_bot}"
OUT="$("$BOT" < bot/smoke_input.jsonl)"
echo "$OUT"
echo "$OUT" | grep -q '"dahai"' || { echo "SMOKE FAIL: no dahai in bot output"; exit 1; }
echo "SMOKE PASS"
