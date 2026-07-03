#!/usr/bin/env bash
# Big benchmark battery (~2-4 h depending on your CPU). Three experiments:
#   1. thread scaling to saturation+oversubscription, incl. a sharded baseline
#   2. write-ratio sweep (0..100% writes) at 8 and 16 threads
#   3. access-skew sweep (Zipfian theta) at 8 and 16 threads
#
# Runtime knobs (env vars):  OPS (default 8M), TRIALS (5), KEYS (1M)
#   shorter:  OPS=4000000 ./overnight.sh        longer:  OPS=20000000 ./overnight.sh
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; cd "$HERE"
CXX="${CXX:-g++}"; OPS="${OPS:-8000000}"; TRIALS="${TRIALS:-5}"; KEYS="${KEYS:-1000000}"

echo ">> building bench"
$CXX -O2 -std=c++20 -pthread -I. bench.cpp bwtree_core.cpp -o bench

if command -v nproc >/dev/null 2>&1; then C=$(nproc); else C=$(sysctl -n hw.logicalcpu 2>/dev/null || echo 8); fi
THREADS="1 2 4 8"; for n in 12 16 24 32 48 64; do [ "$n" -le $((C*2)) ] && THREADS="$THREADS $n"; done
echo ">> cores=$C  threads=[$THREADS]  ops/run=$OPS  trials=$TRIALS"
echo ">> (finishes too fast? re-run with  OPS=20000000 ./overnight.sh )"
START=$(date +%s)

echo; echo "===== Battery 1/3: thread scaling (bwtree vs sharded / shared / mutex) ====="
./bench results.csv --threads "$THREADS" --ops "$OPS" --keys "$KEYS" --trials "$TRIALS"

echo; echo "===== Battery 2/3: write-ratio sweep @ 8 and 16 threads ====="
./bench results_writeratio.csv --readratios "1.0 0.9 0.75 0.5 0.25 0.1 0.0" \
        --threads "8 16" --ops "$OPS" --keys "$KEYS" --trials "$TRIALS"

echo; echo "===== Battery 3/3: access-skew (Zipfian theta) sweep @ 8 and 16 threads ====="
rm -f results_skew.csv; first=1
for TH in 0.50 0.70 0.90 0.99 1.10 1.30; do
  ./bench /tmp/skew_$TH.csv --readratios "0.5" --dists "zipf" --theta "$TH" \
          --threads "8 16" --ops "$OPS" --keys "$KEYS" --trials "$TRIALS"
  if [ "$first" = 1 ]; then cat /tmp/skew_$TH.csv > results_skew.csv; first=0; else tail -n +2 /tmp/skew_$TH.csv >> results_skew.csv; fi
  echo "  theta=$TH done"
done

echo; echo ">> regenerating figures"
if python3 -c "import nbconvert,nbformat" 2>/dev/null; then
  python3 build_notebook.py && jupyter nbconvert --to notebook --execute --inplace bwtree_benchmarks.ipynb && echo ">> open bwtree_benchmarks.ipynb"
else
  python3 make_figures.py && echo ">> figures in figures/  (pip install nbconvert nbformat to also refresh the notebook)"
fi
END=$(date +%s); echo ">> ALL DONE in $(( (END-START)/60 )) min"
