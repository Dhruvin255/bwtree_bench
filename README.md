# Bw-tree — Evaluation Suite

Read `WHAT_WE_REPORT.md` (what we measure & why), then open
`bwtree_benchmarks.ipynb` (figures + explanations), then `RESULTS.md` (findings).

## Experiments
**Group 1 — Performance (YCSB), `bench.cpp`.** Throughput + p50/p99/p99.9 latency vs:
- `shardedmap` — 64-shard `std::map`+`shared_mutex` (a baseline that *scales*; point ops only)
- `sharedmap` / `mutexmap` — single reader-writer / coarse lock
- `stdmap` — 1-thread reference

Workloads C/B/A/W (or custom `--readratios`), uniform + zipfian(`--theta`).

**Group 2 — Design validation, `bwprobe.cpp`.** Consolidation-threshold sweep,
delta-chain length, memory & size scaling.

**Group 3 — Correctness, `concurrency_stress.cpp` (+ ThreadSanitizer).**

## Run it
```bash
# Quick YCSB sweep on your cores (minutes):
./run_benchmarks.sh                       # or ./run_benchmarks.sh "1 2 4 8 16 32"

# BIG overnight battery (~2-4 h): thread scaling + write-ratio sweep + skew sweep
./overnight.sh                            # raise OPS to lengthen: OPS=20000000 ./overnight.sh

# Design validation + correctness + ThreadSanitizer:
./extra_experiments.sh

# Figures only (no Jupyter needed):
python3 make_figures.py
```
`overnight.sh` writes `results.csv` (scaling), `results_writeratio.csv`,
`results_skew.csv`; the figures + notebook regenerate automatically (it uses
`make_figures.py` if `nbconvert`/`nbformat` aren't installed).

## Figures
1–6 performance (incl. tail latency) · 7–9 design validation · 10 write-ratio ·
11 access-skew. All in `figures/` and embedded in the notebook.

## Note on the sharded baseline
`shardedmap` is a strong point-op competitor, but it hash-partitions keys, so it
**cannot do ordered range scans** and gives no tail-latency guarantee under
contention — both of which the latch-free Bw-tree provides. Report throughput
*and* these qualitative advantages together.
