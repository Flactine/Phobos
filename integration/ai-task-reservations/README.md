# Unified AI identities and reservations

Second implementation stage, by 凌风之云awa. Optional third-stage new-request
arbitration/soft budgets are described in `../ai-task-arbitration/README.md`.
`AITaskRegistry` supplies the shared
64-bit monotonic identity space used by observation, garrison staffing, bridge
repair and MCV expansion. Identity is independent of object addresses, native
UniqueID reuse, unit types and diagnostic sequence numbers.

## Modes and compatibility

```ini
; rulesmd.ini / rules include, AI section
[AI]
AI.System.Mode=Assisted       ; Legacy (default), Observe, Assisted
AI.System.Diagnostics=no     ; default no, bounded records and cached summaries
AI.System.ScanBudget=12      ; observation only, default 12, range 3..256
AI.System.Interval=8         ; observation only, default 8 logical frames, 1..300
```

Legacy retains the existing reservation paths without central admission.
Observe collects shared identities and shadow claims; collisions cannot reject
gameplay work. Assisted adds admission for the three existing managed systems.
Their individual switches still control whether they run. Existing scope and
unit/factory qualification, mission order, costs, refunds, timeout rules and
route policies remain in the original modules. Human/passive/defeated owners
and campaigns cannot start registry tasks.

Assisted changes only these resource conflicts: a second managed task cannot
claim the same unit or producer request, garrison pending slots cannot exceed
the supplied remaining capacity, and native Team recruitment cannot take a
managed unit. Existing ownership transfer, native mission override and actor
timeouts release the claims. Queries immediately ignore claims of a different
or defeated owner. A lost task ID does not authorize issuing or cancelling a
native order. An existing deployment team's special rules remain native.

## Lifetimes and ownership

- A garrison request keeps one ID through pending acceptance, paid/limbo product,
  travel and actual arrival. Producer and unit claims transfer together. An idle
  unit gets an ID before an order is issued. Target-slot totals change once at
  begin/end; pending-to-unit acceptance never adds a second slot.
- Expansion and repair retain their project IDs. Factory observations may have
  child production IDs with `parent` pointing to the managed project. If an
  ordinary production observation predates a garrison assignment, its ID is also
  retained as a child instead of rewriting history.
- Factory acceptance binds the actual product, not merely its type. A producer
  request stays held while its bound product is in limbo; exit/usable-unit review,
  cancellation or invalidation releases it. Native factories retain actual
  production/billing ownership. Native ordinary production is not replaced by a
  global queue, and native remaining cost is not reserved or charged again.
- Native Team remains the authority for membership. There is no per-frame member
  enumeration or copied membership inventory. Pure native production/team
  discovery is still sampled and may miss short-lived work; this is not a complete
  native event journal.
- Completion requires an existing positive event, such as observed delivery,
  garrison admission or established expansion. Bridge retirement and deletion
  do not invent objective success or a refund. Terminal records are not retained
  as an unbounded history; a parent ID can refer to a retired project.

## Cost and persistence

No physical hook, patch, export or cross-DLL ABI is added. The existing House
callback flushes at most one registry detail row/frame and one cached summary
every 300 frames. There are 192 event slots and 192 detail rows per session;
suppressed events are counted. The registry adds no world, map, cell, member or
whole-task simulation scan. Existing actor/observer budgets remain unchanged.

Hot unit/producer queries use hash lookups and cached claim owners. Pointer hashes
never decide arbitration order. A record change allocates/updates indices at the
existing task transition; records are capped at 8192, with 256 slots unavailable
to new pure observations. Saturation drops telemetry and rejects new Assisted
managed admissions without issuing native commands. It cannot cancel existing
native work. This is a work bound, not a measured FPS or timing guarantee.

Reverse references limit destruction work to affected tasks. Invalidation uses
cached POD events, no host calls, formatting, logging or new allocations. It
removes stale claims immediately. Loading keeps swizzle destinations stable, then
rebuilds derived indices at the existing post-swizzle callback before simulation.
Duplicate restored claims are declined deterministically; actor validity checks
discard stale local references without taking another task's native order.

Shared IDs, next ID, mode, roots and claims are saved. Garrison, repair and
expansion save their IDs; observation schema advances to 2. Private stream layout
is now `0x10000000` with the optional arbiter, public Recloud5 unchanged. Start a new game; older layout saves
are incompatible, and changing the INI does not retrofit a saved task system.

## Evidence and validation

`[AITaskRegistry] revision=1` records readiness, created/reserved/conflict/phase/end
events, parent and native target/unit/producer IDs, cached active counts,
conflicts, rejections and dropped events. Each has frame/PID/tick. Existing
`AITask revision=2`, `AIGarrisonTrace revision=2`, `AIMap revision=2` and
`AIBaseGrowth revision=3` provide actor detail with shared IDs. Garrison's main
diagnostic revision is 4. After loading, counters/log quotas reset and IDs persist.

Phase values: 0 requested, 1 producing, 2 assigned, 3 executing. End reasons are
completed/cancelled/reassigned/invalidated/inactive/retired; they describe ledger
lifetimes, not a tactical victory assessment. Missing sampled/logged events are
not evidence of failure.

Build Release and retain binary privacy checks. Compare registered hook/patch
inventories to the installed baseline; no independent regression suite is added.
Developer game checks: each mode; two claimants for one unit/producer; two
parallel garrison requests; slow paid/exit-blocked products; target destruction,
capture, mission override and producer loss; engineer consumption; spare MCVs
already in a deployment team; save/load during pending/production/travel/deploy;
large battles and mass deletion. Use identical scene/configuration to compare
overhead. Source/build/inventory checks do not establish smoothness or multiplayer
synchronization.

Native references: `ra2-decomp/src/factory.cpp` Factory AI/Set/Abandon/Completed,
`src/team.cpp` recruitment and native Team AI, and the existing registered
Team::CanAdd span `6EA61D/6`. The latter still uses the same false continuation;
Assisted substitutes the central claim query, Legacy/Observe retain old queries.
The implementation does not add qualifications inferred from raw height,
coordinates, cost formulas, or arbitrary unit flags.
