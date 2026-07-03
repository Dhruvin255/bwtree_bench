//
// bwprobe.cpp — single-thread structural + memory probe for the Bw-tree.
//
// Reports throughput, average leaf delta-chain length, and resident memory after
// a preload + mixed churn. The consolidation threshold is compile-time, so the
// evaluation sweeps it by rebuilding:
//     g++ ... -DBWTREE_CONSOLIDATE_THRESHOLD=16 ... -o bwprobe16
//
// Modes:
//   (default)   load `keys` into the Bw-tree, run `ops` mixed read/overwrite,
//               print: structure,threshold,keys,ops,read_ratio,thr_mops,
//                      avg_chain_len,rss_kb,bytes_per_key
//   --stdmap    same load/churn into std::map (threshold/chain are n/a) for the
//               memory-footprint comparison.
//
// CLI: ./bwprobe --keys N --ops M [--read R] [--stdmap]
//
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <map>
#include <random>
#include <chrono>
#include <fstream>
#include <sstream>

#include "bwtree/bwtree.h"

using clk = std::chrono::steady_clock;

static long rss_kb() {                       // resident set size from /proc
  std::ifstream f("/proc/self/status");
  std::string line;
  while (std::getline(f, line))
    if (line.rfind("VmRSS:", 0) == 0) {
      std::istringstream is(line.substr(6));
      long v; is >> v; return v;             // kB
    }
  return -1;
}

int main(int argc, char** argv) {
  long keys = 200000, ops = 2000000;
  double read_ratio = 0.5;
  bool use_std = false;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if      (a == "--keys"   && i + 1 < argc) keys = atol(argv[++i]);
    else if (a == "--ops"    && i + 1 < argc) ops  = atol(argv[++i]);
    else if (a == "--read"   && i + 1 < argc) read_ratio = atof(argv[++i]);
    else if (a == "--stdmap") use_std = true;
  }

  long base = rss_kb();
  std::mt19937_64 rng(12345);
  std::uniform_int_distribution<int64_t> uni(0, keys - 1);
  std::uniform_real_distribution<double> coin(0.0, 1.0);

  double thr = 0.0, acl = 0.0; long rss = 0;

  if (use_std) {
    std::map<int64_t, int64_t> m;
    for (int64_t i = 0; i < keys; i++) m[i] = i;
    auto t0 = clk::now();
    for (long j = 0; j < ops; j++) {
      int64_t k = uni(rng);
      if (coin(rng) < read_ratio) { volatile bool r = (m.find(k) != m.end()); (void) r; }
      else                        { m[k] = k; }
    }
    auto t1 = clk::now();
    thr = ops / std::chrono::duration<double>(t1 - t0).count() / 1e6;
    rss = rss_kb();
    double bpk = (base > 0 && rss > 0) ? (double) (rss - base) * 1024.0 / (double) keys : 0.0;
    printf("stdmap,NA,%ld,%ld,%.2f,%.4f,NA,%ld,%.1f\n", keys, ops, read_ratio, thr, rss - base, bpk);
    return 0;
  }

  bwtree::BwTree tree;
  auto ctx = tree.register_thread();
  for (int64_t i = 0; i < keys; i++) tree.insert(ctx, i, i);
  auto t0 = clk::now();
  for (long j = 0; j < ops; j++) {
    int64_t k = uni(rng);
    if (coin(rng) < read_ratio) { int64_t o; volatile bool r = tree.lookup(ctx, k, &o); (void) r; }
    else                        { tree.insert(ctx, k, k); }
  }
  auto t1 = clk::now();
  thr = ops / std::chrono::duration<double>(t1 - t0).count() / 1e6;
  acl = tree.debug_avg_leaf_chain_len();
  size_t cnt = tree.debug_count_keys();
  rss = rss_kb();
  double bpk = (base > 0 && rss > 0) ? (double) (rss - base) * 1024.0 / (double) keys : 0.0;

  if (cnt != (size_t) keys)
    fprintf(stderr, "[warn] count=%zu expected=%ld\n", cnt, keys);

  printf("bwtree,%d,%ld,%ld,%.2f,%.4f,%.3f,%ld,%.1f\n",
         (int) bwtree::kConsolidateThreshold, keys, ops, read_ratio, thr, acl, rss - base, bpk);
  return 0;
}
