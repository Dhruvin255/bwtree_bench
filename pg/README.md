# Bw-tree as a PostgreSQL 16 index access method

This wires the clean-room latch-free Bw-tree (`../include`, `../src`) into
PostgreSQL 16 as a real **index access method**. After install, the planner can
choose it and the executor routes `CREATE INDEX` / `INSERT` / equality lookups
straight through the tree. No PostgreSQL core source is modified.

## Files
- `bwtree_am.cpp` — the access method: handler + callbacks (`ambuild`,
  `aminsert`, `ambeginscan`, `amrescan`, `amgettuple`, `amendscan`,
  `amcostestimate`, ...), plus the bridge that builds/holds a `BwTree` per index.
- `bwtree.control`, `bwtree--1.0.sql` — the extension: creates the access method
  and a `bigint` operator class (`=`, with cross-type members so no cast is needed).
- `Makefile` — builds `bwtree.so` and installs it.
- `demo.sql` — the live demo.

## Requirements
- PostgreSQL 16 **with server dev headers** (Ubuntu/Debian:
  `postgresql-16 postgresql-server-dev-16`), and `g++` with C++20.

## Build, install, run
```sh
cd pg
make                 # builds bwtree.so
make install         # installs into $(pg_config --pkglibdir) and .../extension
                     #   (use sudo if those dirs are root-owned)

createdb bwdemo
psql -d bwdemo -f demo.sql
```

## What the demo shows
- `CREATE EXTENSION bwtree;` then `CREATE INDEX ... USING bwtree (id);`
  (100k rows build in ~0.1 s).
- `EXPLAIN` reports **`Index Scan using t_id_bw`** for `WHERE id = 54321`
  (no cast) — the planner picked the Bw-tree index.
- `EXPLAIN ANALYZE` shows `actual rows=1` — the executor really ran through
  `amgettuple -> tree.lookup`.
- A live `INSERT` flows through `aminsert -> tree.insert` and is then found via
  the index.

## Honest scope (state these as the boundaries, not gaps to hide)
- **Equality only.** The opclass declares one strategy (`=`), so the planner only
  picks this index for `col = const`. Range / `ORDER BY` needs an ordered cursor
  on the tree (it currently exposes point lookup only); that method is the next
  step and slots into `amgettuple` without touching the rest of the AM.
- **Backend-local memory.** The tree is (re)built by scanning the heap and lives
  in the backend, keyed by index OID. It is not persisted through the buffer
  manager and not shared across backends. A single session demonstrates real
  routing end to end; durable, shared, WAL-logged storage is future work.
- **One TID per key.** The tree is a unique-key map (insert overwrites), so build
  the demo index on a unique column. Per-key TID lists (duplicate keys) are
  future work.
