# Bridge connection lookup revision 1

Reference: ra2-decomp src/map.cpp Zone_Connection_Index (56DA10),
Compute_Zone_Connections (56D6E0), src/mouse.cpp Mouse::Load (5BDF70),
and the native 16-byte connection layout. Native bytes and all continuation
instructions are checked against the actual game executable before delivery.

## Semantics

The existing native entry finds the lowest connection index at or after start
whose Type is 0 and whose bounds match the query. It does NOT test IsPassable.
The cache indexes geometry and connection numbers only, never passability.
Callers still read current bridge state from the original connection object.
YRpp's Cell field at +0Ch is native integer Type, not a dereferenceable pointer.

Vertical connections are bucketed by From.X; all other Type-0 records by From.Y.
Each list retains original ascending connection indices. Query axis strips
select candidates; each exact check uses the current native record. Take the
minimum matching index across all selected buckets, preserving start-index,
first-match and -1 behavior. Bounds are NOT normalized; reversed endpoints and
even non-axis-aligned records keep the native asymmetric tests.

Eight or more total connections and distances 0..16 use the index. Tiny tables,
broader/unsupported arguments, other Map instances, rebuilding/loading and
allocation failures retain the original native loop. These thresholds select
an acceleration method, not game eligibility. No route scores, map cells or
connection records are changed. No random numbers or unordered-result iteration.

## Cache lifetime

Before Compute_Zone_Connections clears/appends geometry, mark the cache dirty
and disable indexed queries until its native return. Also detect Items/count
changes at each query. Mouse::Load disables indexed reads through native load;
the existing post-swizzle callback re-enables with a dirty cache. The existing
Scenario_ClearClasses clears geometry scratch. No cache pointers are saved.
Read failures remain on native queries until scenario clear or successful load.
Bridge damage/repair changes to IsPassable do not need geometry rebuilding.
Known native geometry writers and current platform sources were reviewed;
unregistered external direct writes to coordinates at unchanged pointer/count
are not claimed to be covered. Such a writer must invalidate this cache too.

## ABI and instrumentation

Added complete Syringe spans:
- 56DA10/7: SUB ESP,8; MOV EAX,[ESP+14h]. ECX=Map;
  entry [ESP+4]=Cell reference, +8=maxdist, +Ch=start index.
  Indexed result resumes plain RET 0Ch at 56DAC3, without a native prologue.
- 56DAB9/6 and 56DAC6/5: native miss/hit epilogues finish observation and replay
  original stack/register cleanup. Success result is native [ESP+24h].
- 56D6E0/5 and 56D9FC/7: geometry rebuild begin/end; no native operation skipped.
- 5BDF70/5: native map deserialization begins; existing 67E685 callback ends load.

Fixed eight-deep trace scratch covers indexed and fallback query timing.
NavigationPerformance ABI 2 appends BridgeLookup and BridgeBuild phases and
sampled work counters. Old IDs remain stable; mismatched ABI disconnects
profiling gracefully, not navigation. NativeItems counts original fallback
loop iterations inferred exactly from returned index/count and nonnegative
start; CandidateTests counts indexed exact geometry checks. They are separate
workloads, not hypothetical time savings. BuildItems counts the full table read.
Busy/small/unsupported fallbacks and allocation failure are separately visible.

Build/relocation/privacy and actual hook/patch inventory checks are required.
No standalone regression suite added. Developer validates multiple nearby
bridges, shared endpoints, bridge-under traffic, destroyed/repaired bridges,
map changes and same-build saves; profile multi-bridge and low-bridge maps.
No frame-rate improvement is promised without comparable in-game logs.
