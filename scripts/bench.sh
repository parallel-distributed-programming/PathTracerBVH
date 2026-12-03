#!/usr/bin/env bash
# Run ./pt over several thread counts, several times each, and print one CSV
# row per run on standard output. A short summary of each run goes to
# standard error, so it stays on screen when the CSV is redirected to a file.
#
# usage: [THREADS="1 2 4 8"] [REPS=3] [PT=./pt] bash scripts/bench.sh [pt options] > results.csv
# example:
#   THREADS="1 2 4 8 16" bash scripts/bench.sh -S 1 -D 5 -w 128 -h 128 -s 64 > results.csv
#
# Every value in a row is read from pt's own output, so the row records what
# pt actually did (for example openmp=off if it was built without OpenMP).
# Ray count and checksum must be the same in every run: the first run is the
# reference, and the summary marks any run that differs from it.
set -euo pipefail

THREADS=${THREADS:-"1 2 4 8"}
REPS=${REPS:-3}
PT=${PT:-./pt}
HOST=$(hostname)

echo "host,openmp,threads,scene,detail,width,height,spp,max_depth,run,build_s,render_s,rays,mrays_s,checksum,furnace,rmse"
ref=""
for t in $THREADS; do
  for r in $(seq 1 "$REPS"); do
    row=$(OMP_NUM_THREADS=$t "$PT" -o /dev/null "$@" |
      awk -v host="$HOST" -v run="$r" -v asked="$t" -v ref="$ref" '
        # key=value words, e.g. "scene=1 detail=5" or "size=128x128 spp=64"
        { for (i = 1; i <= NF; i++) if ($i ~ /^[a-z_]+=/) { split($i, kv, "="); v[kv[1]] = kv[2] } }
        /^openmp: on/  { omp = "on" }
        /^openmp: off/ { omp = "off"; v["threads"] = 1 }
        /^build /      { build = $2; render = $5 }
        /^rays=/       { mrays = $(NF - 1) }
        /^checksum/    { sum = $3 }
        /^furnace/     { for (i = 1; i < NF; i++) if ($i == "=") furnace = $(i + 1) }
        /^RMSE/        { rmse = $NF }
        END {
          if (omp == "") {
            omp = "unknown"
            print "warning: pt does not print its OpenMP status (rebuild it from the current sources)" > "/dev/stderr"
          }
          if (omp == "off" && asked > 1)
            print "warning: pt was built without OpenMP (make clean && make OPENMP=1)" > "/dev/stderr"
          split(v["size"], wh, "x")
          printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n", host, omp, v["threads"],
                 v["scene"], v["detail"], wh[1], wh[2], v["spp"], v["max_depth"], run,
                 build, render, v["rays"], mrays, sum, furnace, rmse
          # summary on screen
          check = (ref == "") ? "reference" : (ref == v["rays"] "," sum) ? "same" : "DIFFERENT from first run"
          line = sprintf("threads=%-3s run=%s  openmp=%-3s render=%7.3f s  rays=%s  checksum=%s",
                         v["threads"], run, omp, render, v["rays"], sum)
          if (furnace != "") line = line "  furnace=" furnace
          if (rmse != "") line = line "  rmse=" rmse
          print line "  " check > "/dev/stderr"
        }')
    echo "$row"
    [ -n "$ref" ] || ref=$(echo "$row" | cut -d, -f13,15)
  done
done
