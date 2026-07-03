-- demo.sql — run live during the presentation:
--   psql -d <db> -f demo.sql
-- Each section is one talking point proving the tree is really in the loop.

\echo
\echo ===== 1. Install the access method (CREATE ACCESS METHOD bwtree) =====
DROP TABLE IF EXISTS t CASCADE;
DROP EXTENSION IF EXISTS bwtree CASCADE;
CREATE EXTENSION bwtree;
SELECT amname, amtype FROM pg_am WHERE amname = 'bwtree';

\echo
\echo ===== 2. A table of 100k unique bigint keys =====
CREATE TABLE t (id bigint, payload text);
INSERT INTO t SELECT g, 'row_' || g FROM generate_series(1, 100000) g;

\echo
\echo ===== 3. Build the index USING bwtree =====
\echo         (CREATE INDEX -> ambuild -> scans the heap -> tree.insert per row)
\timing on
CREATE INDEX t_id_bw ON t USING bwtree (id);
\timing off
SELECT c.relname AS index, am.amname
  FROM pg_class c JOIN pg_am am ON am.oid = c.relam
  WHERE c.relname = 't_id_bw';

\echo
\echo ===== 4. The PLANNER chooses the Bw-tree index for equality (no cast) =====
SET enable_seqscan = off;
EXPLAIN (COSTS off) SELECT payload FROM t WHERE id = 54321;

\echo
\echo ===== 5. EXPLAIN ANALYZE proves the executor RUNS through the index =====
\echo         (amgettuple -> tree.lookup -> returns the heap TID)
EXPLAIN (ANALYZE, COSTS off, TIMING off, SUMMARY off)
  SELECT payload FROM t WHERE id = 54321;

\echo
\echo ===== 6. Correctness: present keys resolve, absent keys return nothing =====
SELECT * FROM t WHERE id = 1;
SELECT * FROM t WHERE id = 100000;
SELECT count(*) AS should_be_zero FROM t WHERE id = 999999;

\echo
\echo ===== 7. A live INSERT flows through aminsert, then is found via the index =====
INSERT INTO t VALUES (100001, 'freshly_inserted');
EXPLAIN (COSTS off) SELECT * FROM t WHERE id = 100001;
SELECT * FROM t WHERE id = 100001;

\echo
\echo ===== done =====
