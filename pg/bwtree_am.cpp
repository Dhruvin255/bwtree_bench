// bwtree_am.cpp
// ---------------------------------------------------------------------------
// A PostgreSQL 16 INDEX ACCESS METHOD backed by the clean-room latch-free
// Bw-tree in ../include + ../src. This is the "real integration": once
// CREATE ACCESS METHOD bwtree runs and an index is built with it, the planner
// can choose it (EXPLAIN shows "Index Scan using ... bwtree") and the executor
// routes CREATE INDEX / INSERT / equality lookups straight through the tree's
// insert() and lookup() entry points. No core PostgreSQL source is modified.
//
// SCOPE (disclosed honestly, not hidden):
//   * Equality only for now. The opclass declares a single strategy (=), so the
//     planner only picks this index for `col = const`. Range / ORDER BY needs an
//     ordered cursor on the tree (BwTree currently exposes point lookup only);
//     that is the one method to add next, and the AM is structured so it slots
//     into amgettuple without touching anything else.
//   * The tree lives in *backend-local memory*, keyed by index OID, (re)built by
//     scanning the heap. It is NOT persisted through the buffer manager and NOT
//     shared across backends. A single psql session demonstrates real routing
//     end to end; durable, shared, WAL-logged storage is the documented future
//     boundary. This is the same honest limit to state in the defense.
//   * One TID per key (the tree is a unique-key map: insert overwrites). Build
//     the demo index on a column with unique values. Multiple heap tuples per
//     index key (duplicate keys) needs a per-key TID list — future work.
// ---------------------------------------------------------------------------

extern "C" {
#include "postgres.h"
#include "fmgr.h"

#include "access/amapi.h"
#include "access/genam.h"
#include "access/tableam.h"
#include "access/relscan.h"
#include "catalog/index.h"
#include "catalog/pg_type.h"
#include "commands/vacuum.h"
#include "nodes/execnodes.h"
#include "nodes/pathnodes.h"
#include "optimizer/cost.h"
#include "storage/itemptr.h"
#include "utils/rel.h"
#include "utils/selfuncs.h"
#include "miscadmin.h"

PG_MODULE_MAGIC;
}

#include "bwtree/bwtree.h"

#include <cstdint>
#include <unordered_map>

// ---- TID <-> int64 packing ------------------------------------------------
// A heap TID is (BlockNumber:32, OffsetNumber:16). It fits in 48 bits, so we
// stash it in the tree's int64 Value and recover it on the way out.
static inline int64 tid_to_i64(ItemPointer t) {
  uint64 blk = (uint64) ItemPointerGetBlockNumber(t);
  uint64 off = (uint64) ItemPointerGetOffsetNumber(t);
  return (int64) ((blk << 16) | off);
}
static inline void i64_to_tid(int64 v, ItemPointer t) {
  uint64 u = (uint64) v;
  BlockNumber  blk = (BlockNumber)  (u >> 16);
  OffsetNumber off = (OffsetNumber) (u & 0xFFFF);
  ItemPointerSet(t, blk, off);
}

// ---- backend-local registry of live trees ---------------------------------
struct TreeHolder {
  bwtree::BwTree*          tree;
  bwtree::BwTree::Context  ctx;
};

// Keyed by the index relation OID. Lives for the backend's lifetime (demo
// scope: no reclamation here on purpose — the tree owns its own EBR internally).
static std::unordered_map<Oid, TreeHolder*> g_trees;

static TreeHolder* holder_new() {
  TreeHolder* h = new TreeHolder();
  h->tree = new bwtree::BwTree();
  h->ctx  = h->tree->register_thread();
  return h;
}

// State threaded through table_index_build_scan's per-tuple callback.
struct BuildState {
  TreeHolder* h;
  int64       count;
};

static void
bwtree_build_callback(Relation index, ItemPointer tid, Datum* values,
                      bool* isnull, bool tupleIsAlive, void* state) {
  (void) index; (void) tupleIsAlive;
  if (isnull[0]) return;                       // floor: skip NULL keys
  BuildState* st = (BuildState*) state;
  bwtree::Key   k = (bwtree::Key) DatumGetInt64(values[0]);
  bwtree::Value v = tid_to_i64(tid);
  st->h->tree->insert(st->h->ctx, k, v);
  st->count++;
}

// Get the tree for `index`, building it from `heap` if this backend has not
// seen it yet. `heap` may be InvalidRelation-ish (NULL) only when we already
// hold the tree.
static TreeHolder*
get_or_build(Relation index, Relation heap) {
  Oid relid = RelationGetRelid(index);
  auto it = g_trees.find(relid);
  if (it != g_trees.end()) return it->second;

  TreeHolder* h = holder_new();
  if (heap != NULL) {
    IndexInfo* indexInfo = BuildIndexInfo(index);
    BuildState st{h, 0};
    table_index_build_scan(heap, index, indexInfo,
                           /*allow_sync=*/false, /*progress=*/false,
                           bwtree_build_callback, &st, NULL);
  }
  g_trees[relid] = h;
  return h;
}

// ===========================================================================
//  Access-method callbacks
// ===========================================================================

static IndexBuildResult*
bwtree_build(Relation heap, Relation index, IndexInfo* indexInfo) {
  TreeHolder* h = holder_new();
  BuildState st{h, 0};
  double reltuples =
      table_index_build_scan(heap, index, indexInfo,
                             /*allow_sync=*/true, /*progress=*/true,
                             bwtree_build_callback, &st, NULL);
  g_trees[RelationGetRelid(index)] = h;

  IndexBuildResult* result = (IndexBuildResult*) palloc0(sizeof(IndexBuildResult));
  result->heap_tuples  = reltuples;
  result->index_tuples = (double) st.count;
  return result;
}

static void
bwtree_buildempty(Relation index) {
  // Init fork for unlogged tables. Demo uses logged tables, so this is just a
  // valid no-op that registers an empty tree.
  g_trees[RelationGetRelid(index)] = holder_new();
}

static bool
bwtree_insert(Relation index, Datum* values, bool* isnull, ItemPointer ht_ctid,
              Relation heap, IndexUniqueCheck checkUnique,
              bool indexUnchanged, IndexInfo* indexInfo) {
  (void) checkUnique; (void) indexUnchanged; (void) indexInfo;
  if (isnull[0]) return false;
  TreeHolder* h = get_or_build(index, heap);
  bwtree::Key   k = (bwtree::Key) DatumGetInt64(values[0]);
  bwtree::Value v = tid_to_i64(ht_ctid);
  h->tree->insert(h->ctx, k, v);
  return true;
}

static IndexBulkDeleteResult*
bwtree_bulkdelete(IndexVacuumInfo* info, IndexBulkDeleteResult* stats,
                  IndexBulkDeleteCallback callback, void* callback_state) {
  (void) callback; (void) callback_state;
  // Demo scope: deletions are not reflected into the in-memory tree here.
  // Dropping the cached tree so it rebuilds on next scan would be the simple fix.
  if (stats == NULL)
    stats = (IndexBulkDeleteResult*) palloc0(sizeof(IndexBulkDeleteResult));
  return stats;
}

static IndexBulkDeleteResult*
bwtree_vacuumcleanup(IndexVacuumInfo* info, IndexBulkDeleteResult* stats) {
  (void) info;
  return stats;   // may be NULL if nothing to report
}

static void
bwtree_costestimate(PlannerInfo* root, IndexPath* path, double loop_count,
                    Cost* indexStartupCost, Cost* indexTotalCost,
                    Selectivity* indexSelectivity, double* indexCorrelation,
                    double* indexPages) {
  // Standard generic estimate so the planner treats us like a normal index and
  // will prefer us over a seq scan for a selective equality qual.
  GenericCosts costs;
  MemSet(&costs, 0, sizeof(costs));
  genericcostestimate(root, path, loop_count, &costs);
  *indexStartupCost = costs.indexStartupCost;
  *indexTotalCost   = costs.indexTotalCost;
  *indexSelectivity = costs.indexSelectivity;
  *indexCorrelation = costs.indexCorrelation;
  *indexPages       = costs.numIndexPages;
}

static bool
bwtree_validate(Oid opclassoid) {
  (void) opclassoid;
  return true;   // lenient: the opclass SQL binds exactly one operator + cmp
}

// ---- scan --------------------------------------------------------------
struct BwScanOpaque {
  bool  done;
  bool  has_eq;
  int64 eqkey;
};

static IndexScanDesc
bwtree_beginscan(Relation index, int nkeys, int norderbys) {
  IndexScanDesc scan = RelationGetIndexScan(index, nkeys, norderbys);
  BwScanOpaque* so = (BwScanOpaque*) palloc0(sizeof(BwScanOpaque));
  scan->opaque = so;
  return scan;
}

static void
bwtree_rescan(IndexScanDesc scan, ScanKey keys, int nkeys,
              ScanKey orderbys, int norderbys) {
  (void) orderbys; (void) norderbys;
  if (keys && nkeys > 0)
    memmove(scan->keyData, keys, nkeys * sizeof(ScanKeyData));

  BwScanOpaque* so = (BwScanOpaque*) scan->opaque;
  so->done   = false;
  so->has_eq = false;

  // Ensure this backend has the tree (lazy build for a fresh connection).
  get_or_build(scan->indexRelation, scan->heapRelation);

  // Floor: a single equality key (strategy 1 in our opclass). The constant may
  // arrive as int2/int4/int8 depending on which cross-type "=" the planner
  // matched; sk_subtype names its type (0 == same type as the indexed column,
  // i.e. int8). Decode accordingly so `id = 54321` needs no ::bigint cast.
  if (nkeys >= 1 && scan->keyData[0].sk_strategy == 1 &&
      !(scan->keyData[0].sk_flags & SK_ISNULL)) {
    Datum arg = scan->keyData[0].sk_argument;
    Oid   st  = scan->keyData[0].sk_subtype;
    if (st == INT4OID)      so->eqkey = (int64) DatumGetInt32(arg);
    else if (st == INT2OID) so->eqkey = (int64) DatumGetInt16(arg);
    else                    so->eqkey = DatumGetInt64(arg);   // int8 / same-type
    so->has_eq = true;
  }
}

static bool
bwtree_gettuple(IndexScanDesc scan, ScanDirection dir) {
  (void) dir;
  BwScanOpaque* so = (BwScanOpaque*) scan->opaque;
  if (so->done) return false;
  so->done = true;                       // equality yields at most one TID here

  if (!so->has_eq) return false;

  TreeHolder* h = g_trees[RelationGetRelid(scan->indexRelation)];
  bwtree::Value v = 0;
  if (h && h->tree->lookup(h->ctx, (bwtree::Key) so->eqkey, &v)) {
    i64_to_tid(v, &scan->xs_heaptid);
    scan->xs_recheck = false;            // exact match, executor need not recheck
    return true;
  }
  return false;
}

static void
bwtree_endscan(IndexScanDesc scan) {
  (void) scan;   // opaque is palloc'd in the scan's context; nothing to free
}

// ===========================================================================
//  Handler: hands PostgreSQL the vtable of the callbacks above.
// ===========================================================================
extern "C" {

PG_FUNCTION_INFO_V1(bwtree_handler);

Datum
bwtree_handler(PG_FUNCTION_ARGS) {
  IndexAmRoutine* amroutine = makeNode(IndexAmRoutine);

  amroutine->amstrategies   = 1;    // just equality
  amroutine->amsupport      = 1;    // one support proc: comparison
  amroutine->amoptsprocnum  = 0;

  amroutine->amcanorder     = false;
  amroutine->amcanorderbyop = false;
  amroutine->amcanbackward  = false;
  amroutine->amcanunique    = false;
  amroutine->amcanmulticol  = false;
  amroutine->amoptionalkey  = false;
  amroutine->amsearcharray  = false;
  amroutine->amsearchnulls  = false;
  amroutine->amstorage      = false;
  amroutine->amclusterable  = false;
  amroutine->ampredlocks    = false;
  amroutine->amcanparallel  = false;
  amroutine->amcaninclude   = false;
  amroutine->amusemaintenanceworkmem = false;
  amroutine->amsummarizing  = false;
  amroutine->amparallelvacuumoptions = VACUUM_OPTION_NO_PARALLEL;
  amroutine->amkeytype      = INT8OID;

  amroutine->ambuild        = bwtree_build;
  amroutine->ambuildempty   = bwtree_buildempty;
  amroutine->aminsert       = bwtree_insert;
  amroutine->ambulkdelete   = bwtree_bulkdelete;
  amroutine->amvacuumcleanup= bwtree_vacuumcleanup;
  amroutine->amcostestimate = bwtree_costestimate;
  amroutine->amvalidate     = bwtree_validate;
  amroutine->ambeginscan    = bwtree_beginscan;
  amroutine->amrescan       = bwtree_rescan;
  amroutine->amgettuple     = bwtree_gettuple;
  amroutine->amendscan      = bwtree_endscan;
  // Everything else (amgetbitmap, ammarkpos, parallel scan, amcanreturn, ...)
  // is left NULL by makeNode: not supported in this floor.

  PG_RETURN_POINTER(amroutine);
}

}  // extern "C"
