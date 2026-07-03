//
// bench.cpp — YCSB-style benchmark for the latch-free Bw-tree.
//
// Structures (common Session interface):
//   bwtree     : the latch-free Bw-tree (this project)
//   shardedmap : N independent (std::map + shared_mutex) shards, key-hashed.
//                A baseline that ACTUALLY scales (point ops only; no range scan).
//   sharedmap  : single std::map + std::shared_mutex (reader/writer lock)
//   mutexmap   : single std::map + std::mutex (coarse lock)
//   stdmap     : bare std::map (single-thread reference)
//
// Workloads: named C/B/A/W (read fractions 1.0/0.95/0.5/0.05) OR a custom list
// via --readratios. Distributions: uniform, zipf(theta). Metrics: throughput,
// p50 / p99 / p99.9 latency.
//
// Build:  g++ -O2 -std=c++20 -pthread -I. bench.cpp bwtree_core.cpp -o bench
// Run examples:
//   ./bench out.csv --threads "1 2 4 8 16 32" --ops 4000000 --keys 1000000 --trials 5
//   ./bench wr.csv  --readratios "1.0 0.9 0.75 0.5 0.25 0.1 0.0" --threads "8" --ops 4000000
//   ./bench sk.csv  --readratios "0.5" --dists "zipf" --theta 1.2 --threads "8"
//
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <memory>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <atomic>
#include <random>
#include <chrono>
#include <algorithm>

#include "bwtree/bwtree.h"

using clk = std::chrono::steady_clock;

static int g_shards = 64;   // shard count for shardedmap (set via --shards)

// ----------------------------- Zipfian -------------------------------------
struct ZipfParams {
  int64_t n; double theta, zetan, alpha, eta;
  static double zeta(int64_t n, double theta) {
    double s = 0.0;
    for (int64_t i = 1; i <= n; i++) s += 1.0 / std::pow((double) i, theta);
    return s;
  }
  ZipfParams(int64_t n_, double theta_) : n(n_), theta(theta_) {
    zetan = zeta(n, theta);
    double zeta2 = zeta(2, theta);
    alpha = 1.0 / (1.0 - theta);
    eta = (1.0 - std::pow(2.0 / (double) n, 1.0 - theta)) / (1.0 - zeta2 / zetan);
  }
};
struct ZipfGen {
  const ZipfParams& p; std::mt19937_64 rng;
  std::uniform_real_distribution<double> u{0.0, 1.0};
  ZipfGen(const ZipfParams& p_, uint64_t seed) : p(p_), rng(seed) {}
  int64_t next() {
    double uu = u(rng), uz = uu * p.zetan;
    if (uz < 1.0) return 0;
    if (uz < 1.0 + std::pow(0.5, p.theta)) return 1;
    int64_t r = (int64_t) ((double) p.n * std::pow(p.eta * uu - p.eta + 1.0, p.alpha));
    if (r < 0) r = 0; if (r >= p.n) r = p.n - 1;
    return r;
  }
};
enum class Dist { Uniform, Zipf };

// ----------------------------- index wrappers ------------------------------
struct BwIndex {
  bwtree::BwTree tree;
  struct Session {
    bwtree::BwTree* t; bwtree::BwTree::Context ctx;
    inline void insert(int64_t k, int64_t v) { t->insert(ctx, k, v); }
    inline bool lookup(int64_t k) { int64_t o; return t->lookup(ctx, k, &o); }
  };
  Session make_session() { return Session{&tree, tree.register_thread()}; }
  void preload(const std::vector<int64_t>& ks) { auto s = make_session(); for (int64_t k : ks) s.insert(k, k); }
  static const char* name() { return "bwtree"; }
};

struct ShardedMapIndex {
  struct Shard { std::map<int64_t, int64_t> m; std::shared_mutex mu; };
  std::vector<std::unique_ptr<Shard>> shards; size_t n;
  ShardedMapIndex() { n = (size_t) g_shards; shards.resize(n); for (auto& s : shards) s = std::make_unique<Shard>(); }
  static inline size_t mix(int64_t k) { uint64_t x = (uint64_t) k; x ^= x >> 33; x *= 0xff51afd7ed558ccdULL; x ^= x >> 33; return (size_t) x; }
  struct Session {
    ShardedMapIndex* p;
    inline void insert(int64_t k, int64_t v) { auto& s = *p->shards[mix(k) % p->n]; std::unique_lock<std::shared_mutex> g(s.mu); s.m[k] = v; }
    inline bool lookup(int64_t k) { auto& s = *p->shards[mix(k) % p->n]; std::shared_lock<std::shared_mutex> g(s.mu); return s.m.find(k) != s.m.end(); }
  };
  Session make_session() { return Session{this}; }
  void preload(const std::vector<int64_t>& ks) { for (int64_t k : ks) { auto& s = *shards[mix(k) % n]; s.m[k] = k; } }
  static const char* name() { return "shardedmap"; }
};

struct SharedMapIndex {
  std::map<int64_t, int64_t> m; std::shared_mutex mu;
  struct Session {
    SharedMapIndex* p;
    inline void insert(int64_t k, int64_t v) { std::unique_lock<std::shared_mutex> g(p->mu); p->m[k] = v; }
    inline bool lookup(int64_t k) { std::shared_lock<std::shared_mutex> g(p->mu); return p->m.find(k) != p->m.end(); }
  };
  Session make_session() { return Session{this}; }
  void preload(const std::vector<int64_t>& ks) { for (int64_t k : ks) m[k] = k; }
  static const char* name() { return "sharedmap"; }
};

struct MutexMapIndex {
  std::map<int64_t, int64_t> m; std::mutex mu;
  struct Session {
    MutexMapIndex* p;
    inline void insert(int64_t k, int64_t v) { std::lock_guard<std::mutex> g(p->mu); p->m[k] = v; }
    inline bool lookup(int64_t k) { std::lock_guard<std::mutex> g(p->mu); return p->m.find(k) != p->m.end(); }
  };
  Session make_session() { return Session{this}; }
  void preload(const std::vector<int64_t>& ks) { for (int64_t k : ks) m[k] = k; }
  static const char* name() { return "mutexmap"; }
};

struct StdMapIndex {
  std::map<int64_t, int64_t> m;
  struct Session {
    StdMapIndex* p;
    inline void insert(int64_t k, int64_t v) { p->m[k] = v; }
    inline bool lookup(int64_t k) { return p->m.find(k) != p->m.end(); }
  };
  Session make_session() { return Session{this}; }
  void preload(const std::vector<int64_t>& ks) { for (int64_t k : ks) m[k] = k; }
  static const char* name() { return "stdmap"; }
};

struct RunResult { double thr_mops, p50_us, p99_us, p999_us; };

template <class Idx>
RunResult run_one(int threads, double read_ratio, Dist dist,
                  int64_t keyspace, long ops_total, const ZipfParams& zp, uint64_t seedbase) {
  Idx idx;
  { std::vector<int64_t> ks((size_t) keyspace); for (int64_t i = 0; i < keyspace; i++) ks[(size_t) i] = i; idx.preload(ks); }

  long ops_per = ops_total / threads;
  std::vector<std::vector<float>> lat((size_t) threads);
  std::atomic<bool> go{false}; std::atomic<int> ready{0};

  auto worker = [&](int tid) {
    auto sess = idx.make_session();
    std::mt19937_64 rng(seedbase + 1000ull * (uint64_t) tid + 7);
    std::uniform_int_distribution<int64_t> uni(0, keyspace - 1);
    std::uniform_real_distribution<double> coin(0.0, 1.0);
    ZipfGen zg(zp, seedbase + 31ull * (uint64_t) tid + 3);
    auto& L = lat[(size_t) tid]; L.reserve((size_t) ops_per);
    ready.fetch_add(1, std::memory_order_release);
    while (!go.load(std::memory_order_acquire)) {}
    for (long i = 0; i < ops_per; i++) {
      int64_t k = (dist == Dist::Zipf) ? zg.next() : uni(rng);
      bool do_read = coin(rng) < read_ratio;
      auto t0 = clk::now();
      if (do_read) { volatile bool r = sess.lookup(k); (void) r; }
      else         { sess.insert(k, k); }
      auto t1 = clk::now();
      L.push_back((float) std::chrono::duration<double, std::micro>(t1 - t0).count());
    }
  };

  std::vector<std::thread> ts;
  for (int t = 0; t < threads; t++) ts.emplace_back(worker, t);
  while (ready.load(std::memory_order_acquire) < threads) {}
  auto start = clk::now();
  go.store(true, std::memory_order_release);
  for (auto& t : ts) t.join();
  auto end = clk::now();

  double secs = std::chrono::duration<double>(end - start).count();
  long total = ops_per * threads;
  double thr = (secs > 0) ? (double) total / secs : 0.0;

  std::vector<float> all; all.reserve((size_t) total);
  for (auto& v : lat) all.insert(all.end(), v.begin(), v.end());
  std::sort(all.begin(), all.end());
  auto pct = [&](double q) { return all.empty() ? 0.0 : (double) all[std::min(all.size() - 1, (size_t) (all.size() * q))]; };
  return {thr / 1e6, pct(0.50), pct(0.99), pct(0.999)};
}

static RunResult dispatch(const std::string& st, int th, double rr, Dist d,
                          int64_t keys, long ops, const ZipfParams& zp, uint64_t seed) {
  if (st == "bwtree")     return run_one<BwIndex>(th, rr, d, keys, ops, zp, seed);
  if (st == "shardedmap") return run_one<ShardedMapIndex>(th, rr, d, keys, ops, zp, seed);
  if (st == "sharedmap")  return run_one<SharedMapIndex>(th, rr, d, keys, ops, zp, seed);
  if (st == "mutexmap")   return run_one<MutexMapIndex>(th, rr, d, keys, ops, zp, seed);
  return run_one<StdMapIndex>(th, rr, d, keys, ops, zp, seed);
}

static std::vector<std::string> split(const std::string& s) {
  std::vector<std::string> out; size_t pos = 0;
  while (pos < s.size()) {
    size_t sp = s.find(' ', pos);
    std::string tok = s.substr(pos, sp == std::string::npos ? std::string::npos : sp - pos);
    if (!tok.empty()) out.push_back(tok);
    if (sp == std::string::npos) break; pos = sp + 1;
  }
  return out;
}

int main(int argc, char** argv) {
  const char* out = (argc > 1 && argv[1][0] != '-') ? argv[1] : "bench_results.csv";
  long ops = 2000000; int64_t keys = 1000000; int trials = 5; double theta = 0.99;
  std::vector<int> threadlist = {1, 2, 4, 8};
  std::vector<std::string> dists = {"uniform", "zipf"};
  std::vector<std::string> structures = {"bwtree", "shardedmap", "sharedmap", "mutexmap", "stdmap"};
  std::vector<std::pair<std::string, double>> workloads;   // empty -> named C/B/A/W
  std::vector<double> readratios;

  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if      (a == "--ops"     && i + 1 < argc) ops = atol(argv[++i]);
    else if (a == "--keys"    && i + 1 < argc) keys = atol(argv[++i]);
    else if (a == "--trials"  && i + 1 < argc) trials = atoi(argv[++i]);
    else if (a == "--theta"   && i + 1 < argc) theta = atof(argv[++i]);
    else if (a == "--shards"  && i + 1 < argc) g_shards = atoi(argv[++i]);
    else if (a == "--threads" && i + 1 < argc) { threadlist.clear(); for (auto& t : split(argv[++i])) threadlist.push_back(atoi(t.c_str())); }
    else if (a == "--dists"   && i + 1 < argc) dists = split(argv[++i]);
    else if (a == "--structures" && i + 1 < argc) structures = split(argv[++i]);
    else if (a == "--readratios" && i + 1 < argc) { readratios.clear(); for (auto& r : split(argv[++i])) readratios.push_back(atof(r.c_str())); }
  }

  if (!readratios.empty()) { for (double r : readratios) { char b[16]; snprintf(b, sizeof b, "r%02d", (int) std::lround(r * 100)); workloads.push_back({std::string(b), r}); } }
  else workloads = { {"C", 1.0}, {"B", 0.95}, {"A", 0.50}, {"W", 0.05} };

  ZipfParams zp(keys, theta);
  FILE* f = fopen(out, "w");
  fprintf(f, "structure,workload,dist,theta,threads,keys,ops,trial,throughput_mops,p50_us,p99_us,p999_us\n");
  fflush(f);
  fprintf(stderr, "[bench] ops=%ld keys=%ld trials=%d theta=%.2f shards=%d threads={", ops, (long) keys, trials, theta, g_shards);
  for (int t : threadlist) fprintf(stderr, "%d ", t); fprintf(stderr, "} structures={");
  for (auto& s : structures) fprintf(stderr, "%s ", s.c_str()); fprintf(stderr, "}\n");

  auto emit = [&](const std::string& st, const std::string& wl, const std::string& dn, int th, int tr, RunResult r) {
    fprintf(f, "%s,%s,%s,%.3f,%d,%ld,%ld,%d,%.4f,%.4f,%.4f,%.4f\n",
            st.c_str(), wl.c_str(), dn.c_str(), theta, th, (long) keys, ops, tr, r.thr_mops, r.p50_us, r.p99_us, r.p999_us);
    fflush(f);
    fprintf(stderr, "  %-10s %s/%-7s t=%-2d trial %d: %7.2f Mops/s  p50=%.3f p99=%.3f p99.9=%.3f us\n",
            st.c_str(), wl.c_str(), dn.c_str(), th, tr, r.thr_mops, r.p50_us, r.p99_us, r.p999_us);
  };

  for (auto& wl : workloads)
    for (auto& dn : dists) {
      Dist d = (dn == "zipf") ? Dist::Zipf : Dist::Uniform;
      for (int th : threadlist)
        for (int tr = 0; tr < trials; tr++) {
          uint64_t seed = 0xBEEFull + 100003ull * (uint64_t) tr + 13ull * (uint64_t) th + (uint64_t) (wl.second * 1000);
          for (auto& st : structures) {
            if (st == "stdmap" && th != 1) continue;
            emit(st, wl.first, dn, th, tr, dispatch(st, th, wl.second, d, keys, ops, zp, seed));
          }
        }
    }
  fclose(f);
  fprintf(stderr, "[bench] wrote %s\n", out);
  return 0;
}
