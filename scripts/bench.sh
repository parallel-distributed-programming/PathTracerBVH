#!/usr/bin/env bash
# Run ./pt over several thread counts, several times each, and print one CSV
# row per run on standard output. Progress messages go to standard error.
#
# usage: [THREADS="1 2 4 8"] [REPS=3] [PT=./pt] bash scripts/bench.sh [pt options] > results.csv
# example:
#   THREADS="1 2 4 8 16" bash scripts/bench.sh -S 1 -D 5 -w 128 -h 128 -s 64 > results.csv
#
# Every value in a row is read from pt's own output, so the row records what
# pt actually did (for example openmp=off if it was built without OpenMP).
set -euo pipefail

THREADS=${THREADS:-"1 2 4 8"}
REPS=${REPS:-3}
PT=${PT:-./pt}
HOST=$(hostname)

echo "host,openmp,threads,scene,detail,width,height,spp,max_depth,run,build_s,render_s,rays,mrays_s,checksum,rmse"
for t in $THREADS; do
  for r in $(seq 1 "$REPS"); do
    echo "threads=$t run=$r" >&2
    OMP_NUM_THREADS=$t "$PT" -o /dev/null "$@" |
      awk -v host="$HOST" -v run="$r" -v asked="$t" '
        # key=value words, e.g. "scene=1 detail=5" or "size=128x128 spp=64"
        { for (i = 1; i <= NF; i++) if ($i ~ /^[a-z_]+=/) { split($i, kv, "="); v[kv[1]] = kv[2] } }
        /^openmp: on/  { omp = "on" }
        /^openmp: off/ { omp = "off"; v["threads"] = 1 }
        /^build /      { build = $2; render = $5 }
        /^rays=/       { mrays = $(NF - 1) }
        /^checksum/    { sum = $3 }
        /^RMSE/        { rmse = $NF }
        END {
          if (omp == "off" && asked > 1)
            print "warning: pt was built without OpenMP (make clean && make OPENMP=1)" > "/dev/stderr"
          split(v["size"], wh, "x")
          printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n", host, omp, v["threads"],
                 v["scene"], v["detail"], wh[1], wh[2], v["spp"], v["max_depth"], run,
                 build, render, v["rays"], mrays, sum, rmse
        }'
  done
done
