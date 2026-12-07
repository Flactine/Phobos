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

## Revision 2: native section spelling and explicit failure evidence

Native INIClass::Find_Section (526810; ra2-decomp/src/ini.cpp) hashes section
bytes as written. Folding a registered Electric ID to ELECTRIC before calling
Exists/ReadString therefore fails to read [Electric] Buildings. The garrison
plan loader already resolves normalized IDs to their actual section spelling.
Tech routes now use the same approach for the registry, definitions and countries.
The section inventory is built only during rules/map loading; no per-frame scan,
new native hook or extra RNG draw is added. Canonical saved IDs stay folded.
Present-key overlays, explicitly empty Buildings, invalid-policy fallback and
building/form eligibility retain their previous contracts.

[AITechRoutes] revision=2 now records each route's validity, missing Buildings
or unknown building type, and distinguishes unregistered routes from invalid
definitions in country policy errors. A house resolving without a valid policy
gets one bounded selection-skipped record: country-not-configured versus
invalid-country-policy. A valid country still draws once and logs selected;
queries never cause selection or reroll. No new stream fields are introduced.

The inspected game config registers Electric/Industry, defines 18/23 registered
buildings and binds only Russians at 60%/40%. Rules do not bind China or YuriGen;
the inspected match spawn config selects those two countries. Fixing native
lookup does not extend the policy to them. Keep explicit country bindings and
verify a Russians AI logs ready and selected in a new game. In-game result and
same-build save/load remain developer validation; no independent suite is added.

## Revision 3: preserve owned construction-yard planning roots

The Russians/Electric run selected its route correctly but never submitted
NAREFN. NAREFN was allowed; NACNST was intentionally absent from both route
production whitelists. The candidate filter at 505576 also removed NACNST from
the native generator's candidate set. In ra2-decomp house.cpp Make_Base_Nodes
(5054B0), BuildConst enters startingqueue only when found in that candidate set.
Without this root, the dependency rounds cannot admit POWER,NACNST products such
as NAREFN. Extra refinery insertion only duplicates a refinery already admitted;
it does not repair a missing root. Idle refill can still buy NAHAND using actual
owned prerequisites, which explains the observed power/barracks-only start.

The existing 505576/6 callback now retains a denied BuildConst candidate solely
when the house has a matching alive, owned, non-limbo, on-map, non-selling yard.
PlaceBuildingIdentity::Matches preserves host identity semantics. Native
construction missions are accepted as planning anchors, matching the generator's
original future-plan semantics. Other candidate gates and hidden-form policy are
unchanged. The membership check visits only the small BuildConst list, and only
root candidates examine owned buildings during generation; there is no new
steady-state or global scan.

Actual CanBuild, node selection, power/defense substitution, final dispatch,
reactive orders and expansion still use the original Allows whitelist. An owned
yard outside the whitelist does not gain permission to be produced or rebuilt;
absent/foreign/selling yards do not become synthetic prerequisites. No automatic
whitelist expansion, forced NAREFN order, new hook, RNG draw or saved field is
introduced. `[AITechRoutes] revision=3 phase=planning-root policy=owned-anchor-only`
identifies the restored fact. Route section spelling/validation fixes remain.

Start a new game to regenerate the plan. Loading a save whose BaseNodes already
lost dependencies does not reconstruct those nodes. Developer verification:
Russians/Electric and Industry with NACNST omitted but an initial owned NACNST;
observe planning-root then NAREFN selection/production. A missing/selling or
foreign yard and a forbidden actual NACNST order must retain their original
denial. Disabled/unconfigured routes and fixed map plans retain their paths.
Build and artifact/privacy verification do not substitute for these game checks.
