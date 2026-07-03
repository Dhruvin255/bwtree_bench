-- CREATE EXTENSION bwtree;  installs the access method + a bigint opclass with
-- cross-type equality so `bigint_col = <int literal>` needs no cast.
\echo Use "CREATE EXTENSION bwtree" to load this file. \quit

CREATE FUNCTION bwtree_handler(internal)
RETURNS index_am_handler
AS 'MODULE_PATHNAME'
LANGUAGE C;

CREATE ACCESS METHOD bwtree TYPE INDEX HANDLER bwtree_handler;
COMMENT ON ACCESS METHOD bwtree IS 'latch-free Bw-tree (clean-room)';

CREATE OPERATOR FAMILY bwtree_int8_fam USING bwtree;

CREATE OPERATOR CLASS bwtree_int8_ops
  DEFAULT FOR TYPE int8 USING bwtree FAMILY bwtree_int8_fam AS
    OPERATOR 1 = (int8, int8),
    FUNCTION 1 btint8cmp(int8, int8);

-- Family-level (cross-type) members must name their associated types.
ALTER OPERATOR FAMILY bwtree_int8_fam USING bwtree ADD
    OPERATOR 1 = (int8, int4),
    OPERATOR 1 = (int8, int2),
    FUNCTION 1 (int8, int4) btint84cmp(int8, int4),
    FUNCTION 1 (int8, int2) btint82cmp(int8, int2);
