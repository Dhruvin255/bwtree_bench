# Results summary

Three groups of experiments. Each answers one reader question (see `WHAT_WE_REPORT.md`).
The YCSB numbers below are from **multi-core hardware** (real parallel speedup).

## Group 1 — Performance (YCSB)  → Figs 1–6  ★ headline
- **Single-thread cost (the trade-off's price):** Bw-tree ~1.4 vs `std::map` ~3.1
  Mops/s on read-only (~2.2x overhead), widening to ~7x on write-heavy — mapping-table
  indirection + delta chain + epoch bookkeeping.
- **Multi-core payoff (the win):** the Bw-tree **scales** while the locked maps
  **collapse**. At 8 threads, throughput (Mops/s):

  | workload | Bw-tree | shared_mutex | mutex |
  |---|---|---|---|
  | read-only (C) | **5.0** | 2.6 | 1.0 |
  | balanced (A)  | **3.8** | 0.35 | 1.0 |
  | write-heavy (W) | **3.2** | 0.32 | 1.2 |

- **Scaling 1→8 threads:** Bw-tree **3.5x (read) → 6.3x (write-heavy)**; the locked
  baselines *lose* throughput (0.1–0.4x) as contention serializes them.
- **Crossover at ~2–3 threads (Figs 2–3):** the Bw-tree starts slowest but overtakes
  both locked maps within a few threads. That X-shape is the central result.
- The small dip at 8 threads (e.g. read-only 5.4@4 → 5.0@8) reflects performance
  vs efficiency cores on the test CPU — worth stating honestly.

## Group 2 — Design validation  → Figs 7–9
- **Threshold sweep:** throughput **peaks at the shipped consolidation threshold (8)**;
  falls off both sides. Proves the tuning constant is right.
- **Delta-chain length** grows ~0.5 → 31 as the threshold rises 2 → 64.
- **Memory:** at **1M keys, Bw-tree ≈ 58 B/key vs `std::map` ≈ 64** — packed leaves
  beat red-black-tree node overhead at scale (small sizes: fixed overhead dominates).
- **Chain length is ~constant in N** (set by threshold, not dataset size).

## Group 3 — Correctness & safety
- **Concurrent oracle:** 4 threads, 60k ops → **final count = ground truth, PASS**.
- **ThreadSanitizer: 0 data races** → CAS ordering + epoch reclamation validated.

## Reproduce
- YCSB (your cores):       `./run_benchmarks.sh`
- Design + correctness:    `./extra_experiments.sh`
- Figures only (no Jupyter): `python3 make_figures.py`
