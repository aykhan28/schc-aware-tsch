#!/usr/bin/env bash
# Run the Phase 2 smoke scenarios headless and store the mote logs under logs/.
#   ./run_phase2.sh             -> runs orchestra, msf and schc_aware
#   ./run_phase2.sh schc_aware  -> runs a single scenario
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
CONTIKI="$ROOT/third_party/contiki-ng"
LOGS="$ROOT/logs"
SEED="${SEED:-123456}"

mkdir -p "$LOGS"

run() {
  local name="$1" csc="$HERE/smoke-$1.csc" outdir="$LOGS/cooja_phase2_$1"
  rm -rf "$outdir" && mkdir -p "$outdir"
  # Launched through Gradle so the Java toolchain required by Cooja is used.
  "$CONTIKI/tools/cooja/gradlew" --no-watch-fs -q -p "$CONTIKI/tools/cooja" run \
       --args="--no-gui --contiki=$CONTIKI --logdir=$outdir --random-seed=$SEED $csc" \
       > "$LOGS/cooja_run_phase2_$name.log" 2>&1 || true
  # The ScriptRunner writes every mote line into COOJA.testlog.
  cp "$outdir/COOJA.testlog" "$LOGS/phase2_$name.log"
  echo "$name: $(wc -l < "$LOGS/phase2_$name.log") lines -> logs/phase2_$name.log"
}

for s in "${@:-orchestra msf schc_aware}"; do
  for n in $s; do run "$n"; done
done
