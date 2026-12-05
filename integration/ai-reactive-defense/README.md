# AI defense spacing and temporary response

Explicit per-type AI.Defense.MinSpacing (Cell units, default 0) compares the
Euclidean gap between rectangular foundation bounds of the same type. Logical
PlaceBuilding identities share the restriction. Only AI placement is affected.
This does not change native AIBaseSpacing or human placement. Existing adaptive
candidate and final placement/fallback entries call the common site policy.

On hostile damage to an AI building, the existing damage entry opens a 180-frame
emergency interval. One new spacing-violating tower per type may bypass spacing
per threat wave. Pre-existing buildings are recorded, never retrospectively sold.
New bypass towers are tracked for native sale after the threat remains absent
for QuietDelay. The interval requires damage, not merely seeing a distant enemy.

AI.ReactiveDefense defaults off. Candidate lists are the native [AI]
AlliedBaseDefenses/SovietBaseDefenses/ThirdBaseDefenses lists, selected by side.
Country, technology, prerequisites, factory and build limits still use CanBuild
and FindFactory; cost uses GetActualCost. Prefer cheapest applicable defense,
then lower TechLevel. Unstaffed bunkers/upgrades are excluded from this temporary
response, since they cannot immediately fire. Native Anti* values choose the
role. Plans need not be modified.

Enemy sampling is round-robin, at most 32 FootClass entries per logic frame,
not a per-tower/full-map search. Existing discovered/cloak visibility is checked.
Linear motion extrapolation uses two observed positions; it is a heuristic,
not path prediction or new vision. Operational building anchors are cached for
30 frames and rebuilt when building count changes. Site search handles 24
candidates per 8-frame review, checking native area/proximity/CanCreateHere and
weapon coverage. No terrain or placement eligibility is replaced by the score.

Each house owns at most one private paid factory. It never remains in either
normal production slot while producing or waiting. The companion construction
service ticks it once per frame and synchronously borrows/restores only the
defense primary for placement, cancellation or completion. A regular completed
product is held until a legal site can cover the approaching enemy. Space failure
is deferred/cancelled after 600 ready frames. Retreat/lost target cancels with
normal refunds after QuietDelay; the same wave is not restarted indefinitely.
Normal economic and defense orders remain independently schedulable.

PlaceFirst and Core use the existing construction Prepare/Place/Cancel/Finish
paths. Their own build-first/place-first timing is preserved; preproduction
cannot bypass their construction stage. The exact site is tracked even while
limbo/travelling, and sale waits until it is operational. Retired factories do
not retire an in-flight core's future building. Ordinary same-type construction
and cancellation do not select a private order. Same-build save/load stores
private factories, threat-wave state and pending temporary sites through native
pointer swizzling; anchor/motion caches are rebuilt, not saved.

Reference: ra2-decomp house.cpp 507B80/507D70/507F60 (defense candidate lists),
4FB0E0 (Place_Object), 500850 (Set_Factory); factory.cpp 4C9B20 (AI/payment);
native acceptance 5069CD..506A38, area 586780 and proximity 50B760.
No new physical hooks: existing rules, house tick, damage, placement and global
save/invalidation dispatchers are reused. Companion exports are
Phobos_AIReactiveOwnsFactory@4, Phobos_AIReactiveAllowsConstructionSite@12 and
Kaleidoscope_ConstructionExternal@12. Core footprint checks consult the same
spacing policy, including automatic target changes. An accepted temporary site's
emergency spacing exception is saved with that site and survives core travel;
it never bypasses terrain or occupancy checks. This prevents a quiet base from
stranding an already dispatched emergency core solely because the spacing
exception's initial attack interval expired.
Missing companion service reports blocked; no private order is started.

Performance diagnostics include bounded events and cumulative scan/site/order/
sale counters, CPU work-us and peak-us with PID/tick. These are not FPS claims.
Build, native instruction/ABI, export inventory and privacy checks accompany
delivery. Actual aircraft, construction, refunds, saves and AI responses are
developer in-game verification, not independently executed regression suites.
