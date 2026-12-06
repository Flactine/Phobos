# Idle AI building plans and MCV expansion

## Revision 2: native extra yards, idle MCVs and local start-up

The first live log with commit 410b641a had no managed expansion-search/deployment
events for the reported Allied/Soviet cases. The previous implementation only
registered its own vehicle, leaving native/script-produced extra MCVs/yards out
of the growth state machine. Native TeamClass::TMission_DEPLOY (6ED4D0) checks
the current cell and flushes obstructions, but does not choose a replacement
destination when that cell is illegal. Native UnitClass::AI additionally queues
Hunt for recovery only when the house has no yard. These are verified uncovered
paths; the old log cannot identify the exact Soviet vehicle/script line.

Register successful extra-yard deployment through the existing 739889 callback,
including native scripts; retain initial-yard semantics and the two center flags.
Start-up plans save their yard and actual site, enter native main/defense queues,
and keep a local search origin (radius 12) instead of falling back to all old-base
anchors. They include a normally paid, eligible cheapest direct-fire defense
from the side's native list, excluding empty garrison/bunker shells. Reactive
defense already samples all operational owned buildings, so the new yard is an
anchor there without moving the global base center or commandeering combat teams.

Scan spare MCVs only at bounded project reviews. Unassigned idle MCVs and a
single-member MCV team on native action 9 may be reserved; do not take other
scripted missions. The existing 6E9443 TeamClass::AI callback holds only the
reserved deployment step at its already-reviewed whole-function epilogue 6E94C1,
after force-jump handling and before other script processing. No new physical
hooks. Save/load includes local demands, pending yards and the spare-job flag;
registration caches rebuild through the existing global load path. Revision 2
logs distinguish local queueing, offers, actual sites and completion with yard ID.

Scope: only AI houses whose native automatic plan was generated and which opt
into `[AI] AI.BuildingPlanner=yes`; campaign/manual plans and disabled behavior
remain unchanged. Existing deferred demands retain native cancellation/refund
and their nodes. The previous selector had no generic idle refill, so exhausting
a plan did not create new strategic building demand.

## Idle plans and accounting

At the existing selector's idle exit, at most one demand is added per review
(90 logic frames per house). Superweapon buildings come first, then war factories,
airfields, barracks and naval yards. Rules category lists and Factory types identify
these roles. Members still require AIBuildThis, normal country/tech/prerequisite,
factory, route-whitelist and native/Ares CanBuild checks. A member is not a grant.
Only the main placement type is supplemented when CountAsMain defines forms.

The desired count is max(1, AIBuildCounts[difficulty]) + max(0, AIExtraCounts[difficulty]);
missing values default to 1 and 0. This intentionally differs from Ares' initial
random 0..AIExtraCounts roll, as requested. Read both tags through INI_EX only for
present keys so map overlays retain earlier values. Inventory is assembled once
per idle review, not per candidate: alive owned buildings (including virtuals),
unique native factory products and accepted in-transit construction cores.
Existing pending nodes prevent duplicate demands. New nodes precede a stop marker
without dropping or reordering old work. A blocked superweapon does not starve
other types after it enters the planner's normal cooldown.

## Expansion state machine

Only exhaustion of the complete local candidate pass marks spatial pressure;
exhausting the per-frame/per-pass work budget is not proof of no space. Expansion
with a newly purchased MCV requires this pressure; existing idle spare MCVs may
use the verified search independently (revision 2). Expansion
is enabled by default *inside* the opt-in planner, independently disabled with
AI.BuildingPlanner.Expand=no. One project per house searches before ordering a
vehicle. It preserves existing yards and only uses extra Rules.BaseUnit MCVs with
a real ConstructionYard deployment. Compatible idle, unassigned units are preferred;
busy unassigned/in-production MCVs prevent repeated purchases.
The selected idle MCV is reserved during the search itself, so native ambient
auto-deployment cannot consume it before a destination is verified. Cancelling a
project refunds only its tracked factory product, never a later same-type order.

The bounded search verifies native legal deployment plus disjoint starter power,
refinery and requested-building footprints. It prefers sites near ore and can
accept construction-only space later in a pass. Engine movement-zone connectivity
and clear-to-move checks reject unresolved/disconnected components; this first
version does not organize transport across islands. Dynamic blockages and unusual
locomotors remain with native pathfinding plus a progress timeout. Failure to find
a verified starter site means no MCV order, not a claim that every conceivable
layout is impossible.

The global tick allows 16 heavy probes (configurable 1..64) and 256 cheap search
steps per logic frame, shared round-robin across houses. No full-map synchronous
scan or fabricated game objects. Purchase additionally reserves the normal power
and refinery start-up costs; native FactoryClass handles actual billing and
production. Only the exact project product is cancelled/refunded on timeout.
Unit moves/deploys through native Move and Unload missions, with one move order,
native progress tracking and same-build saved project state. Resolved deployment
forms share UnitExt's existing query; shared UnitTypes and unit coordinates are
never temporarily rewritten. Recruitment and automatic Guard deployment consult
the existing shared reservation callbacks; membership uses a derived hash index.

After native successful deployment, wait until the new yard is operational before
adding work. Near ore, one extra refinery is allowed beyond its previous count;
the requested production/superweapon still obeys its target count. Pending work
is reused. Native Core/PlaceFirst queues continue owning their normal construction.
New yard anchors support local placement on different elevations without changing
the global center when the user disabled center relocation. Naval planning keeps
float clearance, border space and AINavalYardAdjacency and may use the nearest
owned yard rather than the original hardcoded first yard.

## Existing base-center controls and verified entries

Reference `ra2-decomp/src/unit.cpp: Try_To_Deploy` and `house.cpp: Begin_Construction`,
GenerateAIBuildList and Where_To_Place_Building; `base.cpp: Is_Built`. Native AI
deployment moves BaseNodes[0] and calls 50C920 to redirect many existing units.
Reserved expansion and adopted additional AI yards skip that initial-base reset, through the existing
739889 AISetBaseCenter callback (EBP=unit, EBX=already-unlimboed building; whole
LEA EDX,[EBX+9Ch], six bytes; normal return 0, managed continuation 73992B).
No new physical hook or patch. Starting-yard, disabled-planner, human and campaign deployment retain their original paths.

- AISetBaseCenter=yes selects the new yard unless a valid AIBiasSpawnCell selector
  has priority; no and multiple yards retains the old center. A sole remaining
  new yard retains the native recovery fallback even with AISetBaseCenter=no.
- AIBiasSpawnCell=yes continues selecting through the original 4FD538 callback;
  its global center preference cannot overwrite a saved expansion destination.
- AIAutoDeployMCV continues controlling ambient Guard behavior. A reserved project
  cannot deploy on its way out of the factory; explicit Unload at the destination
  remains allowed even when ambient automatic deployment is disabled.
- Existing 450319/444113 factory callbacks, 6EA61D recruitment callback and 4F8440
  house tick are reused without changing their native stack/register contracts.

## Diagnostics and persistence

Settings: Expand=yes, ExpansionRetryDelay=900, ExpansionStallDelay=900,
ExpansionBudget=16, Diagnostics=no, all prefixed AI.BuildingPlanner. Native
planner must be enabled. Readiness and bounded events use [AIBaseGrowth]; optional
600-frame summaries report reviews, search steps, native probes, orders, deployments,
timeouts and QPC total/peak ticks/frequency. Timers run only when diagnostics is on.
These are extension-scope measurements, not whole-game CPU or FPS claims.

Canonical quotas/configuration and projects (including paid factory/vehicle refs,
progress, coordinates and anchor refs) save in a framed global block and swizzle.
Reservation caches rebuild only after load is complete. Clear/destruction callbacks
do not invoke stale game objects. Private layout advances; public Recloud5 stays.
Build and mandatory privacy/registration checks are required; developer tests
native/Core/PlaceFirst, full/busy bases, small islands, save/load during each stage,
destroyed/captured producers and all base-center flag combinations in game.
