# Makefile — Bw-tree PostgreSQL 16 index access method.
#
#   make            build bwtree.so from the AM glue + your tree in ../src
#   make install    copy into PostgreSQL's lib + extension dirs (may need sudo)
#   make clean
#
# Then, in psql:  CREATE EXTENSION bwtree;
#
# Requires the PG server dev headers (Debian/Ubuntu: postgresql-server-dev-16).

PG_CONFIG ?= pg_config
PG_INCLUDESERVER := $(shell $(PG_CONFIG) --includedir-server)
PKGLIBDIR        := $(shell $(PG_CONFIG) --pkglibdir)
SHAREDIR         := $(shell $(PG_CONFIG) --sharedir)

TREE_INC := ../include
CXX      ?= g++
CXXFLAGS := -std=c++20 -O2 -fPIC -fno-strict-aliasing -Wno-register \
            -I$(PG_INCLUDESERVER) -I$(TREE_INC)

# A PostgreSQL loadable module resolves PG symbols (palloc, etc.) at load time
# against the running server, so the link step differs by platform.
#   Linux : a normal shared object with undefined symbols allowed.
#   macOS : a bundle with dynamic_lookup so those symbols resolve at load.
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
  LINKFLAGS := -bundle -undefined dynamic_lookup
else
  LINKFLAGS := -shared
endif

MODULE := bwtree
OBJS   := bwtree_am.o bwtree_tree.o

all: $(MODULE).so

bwtree_am.o: bwtree_am.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

bwtree_tree.o: ../src/bwtree.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(MODULE).so: $(OBJS)
	$(CXX) $(LINKFLAGS) -o $@ $(OBJS)

install: all
	install -m 755 $(MODULE).so         $(PKGLIBDIR)/
	install -m 644 $(MODULE).control    $(SHAREDIR)/extension/
	install -m 644 $(MODULE)--1.0.sql   $(SHAREDIR)/extension/

clean:
	rm -f $(OBJS) $(MODULE).so

.PHONY: all install clean
