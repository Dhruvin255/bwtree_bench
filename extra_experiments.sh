#!/usr/bin/env bash
# Design-validation + correctness experiments, using the tree bundled in this dir.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; cd "$HERE"
CXX="${CXX:-g++}"; mkdir -p extra
echo "### 1. consolidation-threshold sweep ###"
echo "structure,threshold,keys,ops,read_ratio,thr_mops,avg_chain_len,rss_kb,bytes_per_key" > extra/threshold_sweep.csv
for T in 2 4 8 16 32 64; do
  $CXX -O2 -std=c++20 -DBWTREE_CONSOLIDATE_THRESHOLD=$T -I. bwprobe.cpp bwtree_core.cpp -o /tmp/bwprobe_$T
  /tmp/bwprobe_$T --keys 5000 --ops 2000000 --read 0.5 >> extra/threshold_sweep.csv
  echo "  threshold=$T done"
done
echo "### 2. size + memory scaling (bwtree vs std::map) ###"
echo "structure,threshold,keys,ops,read_ratio,thr_mops,avg_chain_len,rss_kb,bytes_per_key" > extra/size_scaling.csv
$CXX -O2 -std=c++20 -I. bwprobe.cpp bwtree_core.cpp -o /tmp/bwprobe8
for K in 10000 50000 200000 1000000; do
  /tmp/bwprobe8 --keys $K --ops 2000000 --read 0.5            >> extra/size_scaling.csv
  /tmp/bwprobe8 --keys $K --ops 2000000 --read 0.5 --stdmap   >> extra/size_scaling.csv
  echo "  keys=$K done"
done
echo "### 3. concurrency correctness oracle ###"
$CXX -O2 -std=c++20 -pthread -I. concurrency_stress.cpp bwtree_core.cpp -o /tmp/stress
/tmp/stress > extra/correctness.txt 2>&1 || true; cat extra/correctness.txt
echo "### 4. ThreadSanitizer race check ###"
$CXX -O1 -g -fsanitize=thread -std=c++20 -pthread -I. concurrency_stress.cpp bwtree_core.cpp -o /tmp/stress_tsan
TSAN_OPTIONS="halt_on_error=0" /tmp/stress_tsan > extra/tsan.txt 2>&1 || true
if grep -q 'data race' extra/tsan.txt; then echo "RESULT: races detected"; else echo "RESULT: no data races reported"; fi
echo "### regenerating figures ###"
if command -v jupyter >/dev/null 2>&1; then python3 build_notebook.py && jupyter nbconvert --to notebook --execute --inplace bwtree_benchmarks.ipynb; else python3 make_figures.py; fi
echo "### DONE ###"
