#!/usr/bin/env bash
# The scoring panel on one longrun seed's snapshot series (run from the repository root):
#   tools/longrun/run_panel.sh RUN_DIR
# 1. the panel's own neutral control, as designed: `neutral --mode world` (gen 0 copied by the
#    world's copy, Wright-Fisher, no selection), one control generation per snapshot step;
# 2. `history` on the run with that control (Kolmogorov, Adami, composition, fixation per
#    snapshot), scorecard rows (with the build stamp) appended to RUN_DIR/panel/panel-scorecard.csv;
# 3. scripts/panel_plot.py on the history table.
set -euo pipefail
run="$1"
[ -d "$run/history/gen-0000" ] || { echo "no $run/history/gen-0000"; exit 2; }
rm -rf "$run/control-neutral"
nice -n 10 ./build/src/evo-lab-panel neutral --run "$run/history" --mode world \
  --out-run "$run/control-neutral" --seed 1
nice -n 10 ./build/src/evo-lab-panel history --run "$run/history" --control "$run/control-neutral" \
  --out "$run/panel" --source "$(basename "$run")"
hist=$(ls -t "$run"/panel/*_history.csv | head -1)
python3 scripts/panel_plot.py "$hist" "$run/panel/panel_history.png"
echo "history: $hist"
