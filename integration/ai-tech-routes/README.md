# AI technology routes

`[AITechRoutes]` registers route IDs. Country keys `AI.TechRoutes` and
`AI.TechRouteChances` both default empty. Each route's `Buildings` is a complete
building production whitelist, including common economy/power and upgrades.
Lists correspond by position; percentages (optional `%`, up to six decimals)
must total exactly 100. No normalization/default weights. Invalid registrations,
buildings, definitions, percentages or list lengths disable the whole country
policy and retain native behavior. Explicit empty Buildings denies all buildings.
Rules/maps overlay present keys only; comparisons are case-insensitive.

Each AI house selects once through the synchronized Scenario RNG in existing
base-plan/house-update simulation callbacks. CanBuild, condition and rendering
queries never select or draw random numbers. Zero weights cannot win. Selected
ID/resolved status are saved in HouseExt, canonical configuration in a framed
global block. Derived membership/index caches rebuild after loading; no reroll.
The private stream layout changes; public Recloud5 stays unchanged.

## Native reference and shared entries

Reference: `ra2-decomp/src/house.cpp`, AI_Has_Prerequisites (505360),
GenerateAIBuildList (5054B0), AI_Building (4FE3E0), and its defense candidates.
The existing four PlannedPrerequisites CALL wrappers deny nonmembers before
calling the public native/Ares predicate. Existing 505576 callback filters the
native AIBuildThis candidate list; the shared node picker and final 4FEA3C
dispatch also filter native power/defense substitutions. Existing 4F8361 result
callback denies AI building CanBuild queries while preserving inventory-only
checks. This also covers automatic/plugin/reactive orders using CanBuild.
Existing 4F8440 update callback initializes houses without generated plans.
No new physical hooks/patches; original call/register/return contracts unchanged.

Membership never grants prerequisites, ownership, factories, funds or plan
inclusion. PlaceBuilding.Extra forms transitively inherit listed main types,
independently of CountAsMain. Shared/cyclic forms are visited once. Initial,
captured and unit-deployed buildings are not removed. Humans retain old behavior.

Named trigger conditions add `Type=TechRoute`, `Route=<registered ID>` with
the existing Self/Enemy/Neutral subjects. This only filters the primary predicate;
it does not globally alter unit production. No virtual marker building is needed.

Configuration readiness/errors and selections log as AITechRoutes. Compiled
membership checks are indexed reads; no per-frame building scans/allocations.
Build and mandatory hook/privacy checks precede developer in-game verification:
independent same-country rolls, invalid sums, save/load, water forms, native and
Core/PlaceFirst/plugin/reactive orders. No separate regression suite required.
