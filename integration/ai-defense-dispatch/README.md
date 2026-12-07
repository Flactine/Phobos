# Prepared permanent defense and wall queue refill

## Confirmed source bottleneck and observed session

Reference `ra2-decomp/src/house.cpp`, House::AI_Building at 4FE3E0: BuildStructure != STRUCT_NONE returns before node selection, -3 wall expansion, -1 defense resolution and final dispatch. Phobos split final Combat dispatch into a separate paid factory, but its UpdateAIDefenseProduction idle branch still waited for that native entry. Already accepted jobs advanced independently; their next request could wait on the ordinary building slot. This source dependency is confirmed.

In debug.20261206-215813.log, PID 26016, the recorded house-1 GATECH placement is frame 12258, with GAWALL accepted at 12264. Earlier GAWALL accepts/placements appear at 10048/10264. The pattern is consistent with the reported gate. This run reports AICombatDeploy revision 1 and precedes the current unit/script migration; it does not validate the newly migrated airport or Desolator behavior. The limited log does not exclude other causes of stalls.

## Fix and boundaries

The existing deterministic defense worker can now refill its idle Combat slot from existing concrete base nodes with an already published nonempty site, or previously placed nodes awaiting permitted rebuild. The worker does not need an empty ordinary building slot or another native AI_Building call. It covers Combat walls and prepared permanent defenses, while initial defense choice and -1/-3 marker expansion remain in native order. It does not invent a late superweapon demand merely because CanBuild succeeds.

It stops at the native -2 barrier, skips built nodes through native Base::Is_Built at 42E780 (including wall overlays), and reuses CanPickNode, rebuild policy, garrison admission, tech-route restrictions, ordinary prerequisites, paid-placement deferral, core node reservation and existing TryStartAIDefenseProduction. Current power reserve follows AI_Building's PowerDrain/PowerSurplus/blackout/drain/BuildConst conditions. Power shortage waits for ordinary planning; the refill worker does not inject a power order or write ProducingBuildingTypeIndex. Existing money, builder/power checks, hosted upgrades, refunds, retry and placement ownership remain in the existing paid pipeline. Another owner of Primary_ForDefenses blocks refill.

This is enabled only for the existing opt-in automatic planner, excluding humans, campaign and non-generated plans through its existing eligibility. No new INI switch or physical hook is added. Review is staggered every eight frames per house, at most 16 node steps in one review, at most 32 node steps and two expensive dispatch attempts per global frame. Cursors are derived integers for at most 64 houses; rules setup, frame rewind and load reset them. No scene-wide unit scan or extra random selection is added. Native checks and factory creation still have their ordinary costs; bounds do not imply a measured FPS improvement.

Negative markers and concrete unprepared (0,0) nodes still wait for native selection. Existing defense minimum-spacing rules, site legality, power/funds shortages and a busy Combat slot can still delay construction. Prepared work's refill timing changes by design; this is not unrestricted production of all future Combat nodes.

## Diagnostics and game checks

`[AIPermanentDefense] revision=2` advertises the worker budgets. The collection state still reflects AI.System.Diagnostics; scheduling follows AI.BuildingPlanner. Successful refill emits `phase=prepared-dispatch`, while production/placement transitions now include main-order. A nonnegative main-order on a successful prepared dispatch is direct evidence that the ordinary order no longer blocks that request. Existing 192 detail and 300-frame snapshot limits remain.

Test a long main building and several already prepared missing wall segments: the defense queue should take successive segments without another main completion. Repeat with a permitted permanent-defense rebuild, normal first-time negative defense marker, power/funds shortage, occupied reactive-defense slot, destroyed yard, capture and same-build load. Verify that the ordinary order and its paid progress survive defense placement. Check that unprepared future superweapons are not started by the refill worker. These are pending game checks, not inferred successes from compilation.

## Final installed Release

Phobos SHA-256: `218d501dabaa8bc68e27eb6e021c41d2999c3e98be2cbaf936bc848857c48fd9`. Companion SHA-256: `0c7ad4b22b76c68528b4f8fac8d80e9089528893e864ac27a12dd6d736b5b2b7`. Installed DLL privacy and the installed migration audit pass. Physical hook registrations have zero delta; the previous 30 Phobos generic-scanner overlap pairs remain with zero canonical delta, not a no-overlap pass. No PDB or backup is delivered. Game behavior checks remain pending; start a new game for the migrated unit and script definitions.

Current successor delivery: [AI retaliation control](../ai-retaliation/README.md), private save layout `0x13000000`; the hashes above identify the preceding delivery.
