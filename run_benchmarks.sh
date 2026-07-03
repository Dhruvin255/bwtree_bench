#!/usr/bin/env bash
# Group 1 (YCSB): build, run the throughput/latency sweep on THIS machine's cores,
# regenerate figures. Usage: ./run_benchmarks.sh ["1 2 4 8 16"]
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; cd "$HERE"
CXX="${CXX:-g++}"
echo ">> building bench"
$CXX -O2 -std=c++20 -pthread -I. bench.cpp bwtree_core.cpp -o bench
if [ -n "$1" ]; then THREADS="$1"; else
  if command -v nproc >/dev/null 2>&1; then C=$(nproc); else C=$(sysctl -n hw.logicalcpu 2>/dev/null || echo 8); fi
  T="1"; n=2; while [ "$n" -le "$C" ]; do T="$T $n"; n=$((n*2)); done; THREADS="$T"
fi
echo ">> YCSB sweep on threads: $THREADS  (real cores => real scalability)"
./bench results.csv --ops 2000000 --keys 1000000 --trials 5 --threads "$THREADS"
echo ">> regenerating figures"
if python3 -c "import nbconvert,nbformat" 2>/dev/null; then
  python3 build_notebook.py && jupyter nbconvert --to notebook --execute --inplace bwtree_benchmarks.ipynb && echo ">> open bwtree_benchmarks.ipynb"
else
  python3 make_figures.py && echo ">> figures in figures/ (pip install nbconvert nbformat to also refresh the notebook)"
fi
