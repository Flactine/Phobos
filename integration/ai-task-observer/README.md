# Read-only AI task observation

This is the first implementation slice of the modern AI coordinator. The observer
still creates telemetry rather than gameplay orders. Default mode is Legacy;
Observe is opt-in. The second stage adds shared identities and opt-in Assisted
reservation admission in `../ai-task-reservations/README.md`; strategic decisions
remain in the existing modules.
Configuration and examples are in the Chinese fork feature manual.

## Reference and deliberate boundaries

- `ra2-decomp/src/factory.cpp`: Factory::AI (4C9B20), Set (4C9C70),
  Abandon (4C9FF0), Completed (4CA1A0). A 54-stage finished product is not
  necessarily delivered. Read Production.Value, Balance, Object, OnHold and
  IsSuspended without calling progress-mutating helpers or billing methods.
- `ra2-decomp/src/team.cpp`: Team::AI (6E9140) and destructor (6E8DE0).
  Recruitment, script execution and native feedback keep ownership. Observed
  script position and AchievedGreatSuccess are not modern objective success.
- Team origins use the existing TeamExt SchedulerTrigger when present. They are
  explicitly unattributed otherwise. Observation does not enable AI.Scheduler.
- Production records use the actual product pointer as their live key, with a
  separately allocated monotonic TaskID. Types and Team UniqueID are not order
  identities. A product retained in a factory after placement keeps its task ID.
- Existing `ConstructionInterop::BuildingPending` distinguishes companion
  construction where available. Without that service, only the native
  Construction mission is recognized. Detached limbo products stay unresolved;
  no inference turns core travel or virtual delivery into failure or completion.
- Expansion notifications are placed before the old Trace quota check. Only
  projects whose expansion-search start was observed are tracked. Ordinary
  extra-yard adoption does not open an unfinishable expansion observation.
- No qualification, candidate pool, native object, production counter, mission,
  RNG stream, payment, refund or weight is changed. All existing feature toggles
  retain their meanings. Humans, passive houses, defeated houses and campaigns
  are outside the observation scope; exclusion affects records only.

## Shared entry and persistence

The existing House update callback at 4F8440/5 calls Tick after its existing AI
services. The callback's register/stack contract, replay and return are unchanged.
The existing 67E685/5 post-swizzle callback rebuilds derived indices before
simulation resumes. Existing rules loading and TypeRegistry clear/save/load/invalidation dispatchers
register the service. There are no new hooks, patches, exports or cross-DLL ABI.

The framed global block stores schema 2, configuration and active records. The
shared registry saves the next TaskID; observations retain those IDs and parents.
Pointer swizzle targets remain in stable Loaded vector elements until
load has finished. Runtime maps, reverse references, aggregates, scan cursors,
performance counters and diagnostic quotas rebuild/reset. A save before the
first post-load sample also preserves the waiting Loaded records. TaskIDs survive
same-build save/load; a new scenario starts a new sequence. Readiness and loaded
markers distinguish capture segments. The private stream layout advances from
the previous layout to 0x10000000, including Legacy saves; the public version is unchanged.

## Single-thread performance contract

- Legacy returns before sampling, allocation or performance clock reads.
- Observe defaults to a shared 12 work items every 8 logical frames. Factory
  discovery, Team discovery and active-record review rotate within this budget.
  Native arrays are visited at most once per lane per slice. A task already
  sampled in the same frame skips duplicate factory/team/companion queries.
  The companion construction predicate currently iterates its active construction
  jobs, so a work-item cap is not a constant CPU-time guarantee. There is no map,
  cell, Techno or member-list scan and no additional path/weapon evaluation.
- Array mutation can delay/miss observations; short-lived products can be missed.
  Unattached/free-created products are not invented as factory orders. This is
  sampled telemetry, not an atomic inventory or a complete event journal.
- Reverse object-to-task references limit invalidation to affected records.
  No whole-task scan runs for each removed unit. Waiting load references are
  invalidated separately without calling host methods. Restoring derived indices
  is one bounded-by-4096 load-time rebuild, not part of steady-state sampling.
- Per-house aggregates update with record changes. Summaries never enumerate all
  tasks: approximately every 300 frames there is one global row and one rotating
  house row. At most two detail rows per logical frame, with separate overall
  quotas of 192 stage rows and 128 ending rows. Suppressed rows are counted.
- At most 4096 records are retained. Saturation drops new observations, never
  native work. There is no unbounded completed-task history.
- With diagnostics enabled only, QPC measures Tick slices, including synchronous
  calls/logging within them. Load-time index reconstruction is outside Tick. work-ticks / frequency gives covered cumulative
  seconds; peak-ticks / frequency gives the largest covered slice. Invalidation,
  expansion callbacks, the complete native AI and rendering are outside this
  measurement. No overhead percentage or FPS improvement is claimed without
  an identical-scene in-game comparison.

## Developer game verification

Build the DLL, retain binary privacy checks, and compare actual hook/patch
inventories with the baseline. No independent regression suite is added.

Use a new skirmish with AI.System.Mode=Observe and Diagnostics=yes. Check native
building/unit production, separate defense and reactive factories, incomplete
construction, core travel, two same-type products, preparation/script transitions,
and managed MCV expansion. Missing short-lived observations must not be reported
as gameplay failure. Object deletion ends a record with unknown outcome, not a
fabricated refund/success result.

Save/load while manufacturing, placing, assembling and expanding; verify task IDs
persist. Cover ownership changes, defeat and starting another scenario. Run the
same scene with Legacy, Observe without diagnostics, and Observe with diagnostics
to distinguish sampling and log costs. Large battles and mass destruction check
invalidation spikes. Use matching binaries/configuration for multiplayer. Source,
build and inventory checks do not establish runtime synchronization or smoothness.
