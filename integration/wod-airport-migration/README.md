# War of Dawn airport, Desolator and custom-foundation integration

The user explicitly selected migrating both player and AI airport production. This applies to the game directory; these files record the exact configuration changes without redistributing entire original rules files. `rules-overrides.ini` and `aimd-overrides.ini` are review references of values applied directly to the original definitions, not additional active includes. Applying the same values to original sections avoids depending on include index iteration order.

## Airport migration

31 Aircraft proxies now have TechLevel=-1 and Unbuildable=yes; the corresponding real registered Jumpjet Units have Production.FromAirport=yes. Their build prerequisites, house restrictions, Owner, purchase cost and production-time modifiers come from the old proxy. Combat weapons, armor, health and movement remain real-unit data. Seven aircraft factories use independent AircraftType/UnitType lanes, explicit product lists and native factory bonus participation. Ordinary aircraft remain listed and use the existing AI aircraft request/quota path. Jumpjets retain Unit icons, counting and recruitment; no native aircraft return/rearm protocol is added.

AI references switch APQ_AI1, SHAD_AI1, SCHP_AI1, HELI_AI1, ZEP_AI1 and YDSAH_AI1 to their original parent IDs. XUAMBF_AI1 is also retired in favor of its actual parent XUAMB; this seventh definition is not in the current VehicleTypes list and has no active global AI reference. Definitions and registrations are retained but production is disabled. Naval CARRIER_AI1, DRED_AI1 and BSUB_AI1 are outside this migration and unchanged. There are 29 token replacements in aimd.ini and one in the Soviet route conditions, including enemy-count criteria.

Three secret-lab boons switch FakeHLVX/FakeAPQ2/FakeKAZE to real IDs. AV14's previous YAAIRC prerequisite is an unregistered spelling with no prerequisite group; it becomes the existing YAAIRF. APQ2 and YDSAH retain their previous hidden TechLevel=-1 rather than gaining new normal production. AV14_Hover, HIND_Hover and SHAD_Hover explicitly retain hidden TechLevel=-1 and opt out of airport production so exposing their parents cannot expose alternate forms by inheritance.

The migration audit parses staged and installed files, checks registry/type/locomotor identity, cost and prerequisite transfer, owner restrictions, airport product coverage, hidden forms, naval-copy preservation and script linkage. Static checks do not establish in-game completion or recruitment. Map-specific AI/rules overrides can replace the global settings and need their own review.

## Desolator use

Only DESODEPTSK-G changes to the newly registered WODDESOSMART-G script: attack infantry, mark success, attack vehicles, briefly guard, then repeat. Suicide becomes no for that team. The previous WODDESOSCR-G forced-deployment script is retained byte-semantically unchanged, and global action 9 remains forced. The mixed Desolator infantry team already uses an ordinary attack script and keeps it. DESO remains opted into AI.CombatDeploy under Assisted mode.

AICombatDeploy revision 2 adds automatic undeploy after the finite deploy ammunition is consumed, restoring ordinary movement/primary combat while it reloads. External mission changes release automatic ownership; unsafe assessment always relinquishes its claim even if a native order already changed the mission. Forced deployments are not claimed or undone. Global 32 cell/bin and 64 object checks per frame, 64 states, 120-frame assessment window and 30-frame review cooldown are unchanged. Nearby susceptible allies can withhold deployment; lingering radiation cannot be recalled and future friendly movement is not predicted.

## Ares custom foundations

Reference: Ares BuildingType ExtData::LoadFoundation writes custom cell lists to native FoundationData with enum 0x7f; Building/Hooks.Foundation at 45EC90/45ECA0 supplies custom dimensions. Native GetFoundationData and width/height methods are reused, not a copied Ares extension-memory layout.

The former planner read correct outer dimensions but tested the whole rectangle. Its access and reserved-site filters also treated holes as occupied. This is a confirmed source-level over-rejection for irregular footprints, not proof of the cause of every reported placement failure.

Custom placements now cache actual occupied row spans from GetFoundationData. Placement spacing is a union of margins around occupied cells; zero spacing preserves holes. Adjacent identical spans are batched into native rectangle probes, so a full rectangular custom footprint typically takes one native area query. Existing buildable-terrain handling, CanCreateHere, height/proximity gates, naval rules and final placement remain authoritative. Ordinary non-custom rectangle behavior is retained.

Planner placement, paid fallback, expansion legality, reserved building overlap and production access use these helpers. Bounding dimensions remain for search ordering, distance heuristics and defense minimum-spacing scoring. This is not a rewrite of every original AI routine or every third-party placement extension.

Derived cache: at most 256 shapes, dimensions up to 64 cells, spacing up to 16, and at most 65536 temporary row intervals per shape. Unsupported/oversized shapes or an exhausted cache conservatively retain the previous rectangle check. Failed shape preparations are cached too, avoiding repeated large temporary work per candidate. Cache resets on rules/report setup and after load; it is not saved. Work stays inside existing per-house candidate budgets; no world scan or per-candidate mask allocation is added. First-use shape construction still has a bounded CPU cost. At most 32 cache-preparation details log `[AIPlanner] revision=3 phase=custom-foundation`; readiness is not placement success.

## Game verification

Start a new game: saved type/configuration data do not pick up this migration automatically. Check player and AI production for each faction, especially ordinary aircraft plus Jumpjet parallel queues, cancel/refund, route restrictions, secret-lab boons, real-ID team recruitment, capture and same-build save/load. Check DESO against effective enemies, immune targets and nearby allies, both before and after its deploy shot is spent. Compare a fully rectangular and an L-shaped custom building with an obstacle only in the hole, compact zero-spacing search, bib access, reserved expansion space, map borders and actual paid placement. Performance percentages require the same game scenario and measurements.

The later wall/permanent-defense refill fix is documented separately in [prepared defense dispatch](../ai-defense-dispatch/README.md) and is bundled in the same final Release delivery.

## Final installed Release

Phobos SHA-256: `218d501dabaa8bc68e27eb6e021c41d2999c3e98be2cbaf936bc848857c48fd9`. Companion SHA-256: `0c7ad4b22b76c68528b4f8fac8d80e9089528893e864ac27a12dd6d736b5b2b7`. Installed DLL privacy and the installed migration audit pass. Physical hook registrations have zero delta; the previous 30 Phobos generic-scanner overlap pairs remain with zero canonical delta, not a no-overlap pass. No PDB or backup is delivered. Game behavior checks remain pending; start a new game for the migrated unit and script definitions.

Current successor delivery: [AI retaliation control](../ai-retaliation/README.md), private save layout `0x13000000`; the hashes above identify the preceding delivery.
