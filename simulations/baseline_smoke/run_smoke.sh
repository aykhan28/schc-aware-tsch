#!/usr/bin/env bash
# Run the baseline smoke scenarios headless and store the mote logs under logs/.
#   ./run_smoke.sh            -> runs orchestra and msf (6P/sf-simple)
#   ./run_smoke.sh orchestra  -> runs a single scenario
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
CONTIKI="$ROOT/third_party/contiki-ng"
LOGS="$ROOT/logs"
SEED="${SEED:-123456}"

mkdir -p "$LOGS"

run() {
  local name="$1" csc="$HERE/smoke-$1.csc" outdir="$LOGS/cooja_$1"
  rm -rf "$outdir" && mkdir -p "$outdir"
  # Launched through Gradle so the Java toolchain required by Cooja is used.
  "$CONTIKI/tools/cooja/gradlew" --no-watch-fs -q -p "$CONTIKI/tools/cooja" run \
       --args="--no-gui --contiki=$CONTIKI --logdir=$outdir --random-seed=$SEED $csc" \
       > "$LOGS/cooja_run_$name.log" 2>&1 || true
  # The ScriptRunner writes every mote line into COOJA.testlog.
  cp "$outdir/COOJA.testlog" "$LOGS/smoke_$name.log"
  echo "$name: $(wc -l < "$LOGS/smoke_$name.log") lines -> logs/smoke_$name.log"
}

for s in "${@:-orchestra msf}"; do
  for n in $s; do run "$n"; done
done
