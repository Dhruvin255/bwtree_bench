# What this evaluation reports (and why)

"Reporting results" sounds vague, but it's concrete: a reader of your paper will
ask **three questions**, and each experiment answers exactly one of them.

---

## Q1 — "How fast is it, and how does it compare?"  (PERFORMANCE → this is YCSB)

The YCSB benchmark drives your Bw-tree against `std::map` protected by a mutex and
by a reader/writer lock, under realistic operation mixes.

- **Throughput vs threads** — does it scale as cores are added? *(the headline; needs multi-core hardware)*
- **Throughput across workloads** (read-only → write-heavy) — how the read/write ratio changes the picture
- **Throughput under skew** (Zipfian hot keys) — behavior when everyone hits the same few keys
- **Latency p50/p99** — typical and worst-case cost of one operation
- **Single-thread throughput** — the overhead you pay to be lock-free

> *We report Mops/s and microseconds, as bar charts and line plots, against the baselines.*

## Q2 — "Is the design built right?"  (DESIGN VALIDATION → Bw-tree-specific)

These probe the tree's **own internal mechanisms** — you cannot get them from YCSB.

- **Consolidation-threshold sweep** — the tree merges a leaf's delta chain once it
  hits a threshold. We sweep that knob and show throughput **peaks at the value the
  code ships with (8)** — evidence the constant is tuned, not arbitrary.
- **Delta-chain length** — how long chains actually grow (this *is* the core Bw-tree idea).
- **Memory (bytes per key) vs size** — is it space-competitive? *(it beats `std::map` at 1M keys)*
- **Throughput vs dataset size** — cache/tree-height effects as the index grows.

> *We report a throughput-vs-threshold peak curve, chain-length growth, and bytes/key vs size.*

## Q3 — "Is it actually correct?"  (CORRECTNESS & SAFETY)

The hardest thing to demonstrate for a lock-free structure — and the most important.

- **Concurrent oracle** — many threads run a pattern whose correct final contents are
  known in advance; the tree's final state must match exactly (no lost updates).
- **ThreadSanitizer** — the same test compiled with race detection; a clean run
  validates the CAS memory ordering and epoch-based reclamation.

> *We report PASS + "0 data races" — short, but it's the proof the whole thing works.*

---

## One sentence for the paper

> *We evaluate the Bw-tree along three axes: (1) YCSB throughput and latency vs locked
> `std::map` baselines; (2) design-validation studies of the consolidation threshold,
> delta-chain length, and memory footprint; and (3) correctness under a concurrent
> oracle and a ThreadSanitizer race check.*

The notebook `bwtree_benchmarks.ipynb` walks through all three with the figures.
