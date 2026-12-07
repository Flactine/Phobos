# AI field fixes and targeted diagnostics

User scope: stop support pursuing fast attackers across the map, add a separate optional combat deployment policy while preserving forced script deployment, diagnose permanent defenses and J16 airport bobbing, and audit airport-produced Jumpjets without changing AI scripts yet.

## Support revision 3

The previous `Protect` followed the live victim, and repeated damage refreshed its location. A victim pursuing a withdrawing aircraft could move the protection point with it. A support loan also had no individual fixed pursuit boundary. This is a confirmed source-level omission; the previous session's limited support events do not quantify every observed chase.

The incident now retains its initial protection point until the victim/context changes or the recent-hit window expires. Each loan saves its own immutable protection point and its responder's departure position. New `[AI]` keys:

```ini
AI.System.Support.ChaseRadius=12       ; 2..32 cells, ordinary support pursuit limit
AI.System.Support.NavalChaseRadius=64  ; 8..128 cells, naval pursuit limit
```

An attacker outside that radius can still be engaged if the selected responder is already in native `IsCloseEnoughToAttack` range. The responder itself must remain inside the protection circle or its initial approach distance, with a two-cell squared tolerance for path deviations. A helper starting farther away may move toward the protection point, but it cannot freely grow that envelope. Existing global proposal, scan and order budgets remain in force. The loan is reviewed by the existing bounded order reviews and Team callback; this is a discrete simulation bound, not a continuous motion barrier.

When a land/fleet loan exceeds its boundary, it enters a saved return stage. The Team stays intact and its script line is held through the existing Team AI gate. Its member cursor submits at most one return command per loan/frame, sharing AIRetarget's existing global command budget, without synchronously scanning the Team. It returns to the representative responder's departure cell, then restores the original focus. Idle stock returns to native guard. The same fleeing support target is not reinstalled as the previous focus. Return has a 600-frame ceiling, including cursor processing; it is not an indefinite reservation. Capture, native script changes and invalidation interrupt ownership as before. Aircraft end the support loan through the existing native ownership path; their airport return protocol is retained. Mixed groups do not receive new Move orders for airport-bound members already entering/returning or out of ammunition. This does not suppress an independent offensive order after the support loan ends, nor prove a return path is reachable.

`[AICombatSupport] revision=3` reports the new radii and cumulative `leash-stops`, `leash-denied`, `return-completed`, `return-expired`. Bounded detail events include `leash-return` and return outcomes. Support/return orders save their cursor and protection/departure anchors. Pointer invalidation only nulls tracked pointers; no native calls, logging or allocation are added there.

## Optional unit combat deployment

The user explicitly selected preserving the forced meaning of script action 9. **No script action or AI script file is changed by this feature.** Explicit action 9 and action 11 assigning Unload remain authoritative. A unit-level opt-in policy works separately in ordinary stationary Attack/Guard/AreaGuard behavior:

```ini
[AI]
AI.System.Mode=Assisted
AI.System.CombatDeploy=no ; default no
AI.System.Diagnostics=no ; shared bounded diagnostics

[DESO]
AI.CombatDeploy=no ; default no; game integration enables it explicitly
```

Current scope is deployable infantry with `DeployFire=yes`, an AreaFire deployment weapon and positive RadLevel, with CellSpread 0..32. Human, passive and campaign owners, transported/absorbed/garrisoning units, moving units, special missions and foreign managed reservations retain their behavior. A scripted forced deploy is not vetoed, so existing forced DESO scripts can still deploy immediately until the user later elects to change those scripts.

Assessment uses the actual deploy weapon and RadType, effective Versus/shield armor, type/radiation immunity, type-immunity ownership, warhead house/health/veterancy/invoker/invulnerability gates, direct damage air/ground eligibility and radiation's building application setting. Radiation exposure uses the existing circular `CellRangeEnumerator(spread+0.5)` convention from RadSite. Ground and bridge contents are checked incrementally. Aerial candidates are read from the native AircraftTracker's nearby spatial bins, using verified `GetVectorIndex` semantics (`ra2-decomp/src/ahandle2.cpp`, 412AC0), without filling its mutable CurrentVector or building a temporary target list. The synchronous `getCellSpreadItems` helper is intentionally not used because it has no resumable work budget. Direct air-blast candidates receive a distance/height check; radiation exposure itself retains the native `!IsInAir()` rule for mobile units (`ra2-decomp/src/foot.cpp`).

A positive, visible, native-AI-discovered enemy effect must be found and the complete assessed footprint must have no potential allied damage. Neutral/passive houses do not provide the enemy benefit. This is conservative potential-damage eligibility, not a full combat simulation: incidental secondary effects, every third-party immunity and future movement are not exhaustively predicted. Friendly units can enter an already created radiation field later; this system does not erase existing fields. The incremental observation is not an atomic world snapshot. A partial/budget-expired assessment never grants deployment.

All AIs share at most 32 map-cell/spatial-bin steps and 64 object checks per logic frame, 64 tracked infantry states, a 120-frame assessment window and 30-frame review cooldown. Dense or crowded scenes can delay or withhold auto deployment; fixed bounds do not guarantee milliseconds. Only the existing Techno AI entry is reused, and non-opted-in types return before assessment. Explicitly controlled deployment is never claimed. The system tracks automatic deployment ownership so it may request native undeploy when an owned deployment becomes unsafe or has no effective enemy, restoring the prior target/guard. Ownership transfer clears the claim. Configured types and owned automatic deployment state are saved; query cursors are derived and rebuilt on load. Details are capped at 96 per rules load under `[AICombatDeploy] revision=2`.

## Permanent defenses: separate diagnostic chain

Reference: native `HouseClass::AI_Building` (4FE3E0), defense marker expansion, and this fork's `Hooks.AIDualBuildingProduction.cpp`. Permanent defenses originate in BaseNodes and use the dedicated main defense slot. `AIReactiveDefense` is a separate private temporary queue, so its counters cannot establish permanent-defense success.

Session PID 26564 (debug log stamped 2026-12-06 19:56:55) recorded temporary-defense cumulative counters of started=44, placed=25, sold=22 by frame 73800. Those counters are not permanent structures. It also recorded native planner demands for NALASR, but had no dedicated record linking permanent demand acceptance, rejection and placement. Therefore the reported lack of permanent/frontline defenses remains **unresolved**, not proved fixed or proved absent. Do not change build quotas or infer a cause from temporary sales.

`[AIPermanentDefense] revision=1` is observation only. With the common diagnostics switch it records the native plan's remaining -1 markers, concrete Combat nodes, placed flags, last selected node/frame, ordinary/defense pending type slots and primary/dedicated factory state every 300 frames per AI. Existing selection updates the last-selected fields; House AI also samples, so a busy ordinary slot does not hide the plan. Bounded transition details identify accepted permanent production, slot/builder/funds/CanBuild rejection, active core delivery, accepted placement and exhausted retries. There is no extra eligibility probe, RNG call, quota change, independent production dispatch or new physical hook. At most 192 transition details are emitted; plan summaries continue. Combat counts include superweapons and are labeled accordingly, not falsely presented as a precise tower count.

## J16 landing revision 7: confirmed evidence gap

In that same PID 26564 session all 11 recorded J16 approaches produced touchdown, then `mission-changed` roughly two frames later with mission=0 (Sleep). No recorded sample established the bobbing cause. Revision 6 retained its post-touchdown trace only for Guard, and the idle probe only considered Guard plus a 3D distance less than three cells. It therefore lost Sleep parking and could miss an aircraft vertically displaced above its airport. These diagnostic gaps are confirmed; the movement fault's cause remains **unresolved**.

Revision 7 includes Sleep, Guard and AreaGuard in the idle probe; uses planar airport proximity; monitors relevant parked/return/nearby un-targeted Move states for 1200 frames after touchdown; keeps independent post-touchdown min/max/reversal counts; and records at most eight mission/status transitions per trace. Live records add ammo, target/destination/dock IDs and the native moving destination. Four post-touchdown height reversals emit a bounded oscillation event. Stable parking is not labeled an active failed approach. Existing 64 starts per 3600 frames, per-type/per-aircraft caps and cached-only destructor handling remain. No height, speed, heading, radio, ammo or locomotor state is written by these diagnostics.

## Real airport Jumpjets

The later user request explicitly authorizes implementing direct real Unit production. Implemented a paired opt-in path; see [contracts, configuration and tests](../airport-jumpjets/README.md). The earlier proposed proxy-demand adapter is superseded. Unit/proxy definitions and AI scripts remain unmigrated, as requested. Legacy proxy conversion remains for unconverted airports.

## Delivery and manual verification

Private stream layout advances to `0x12000000`; public Recloud5 remains unchanged. Start a new game. Release only; no new physical hook or patch declarations are intended. Check the actual installed DLL hash and privacy, paired manifests, and inventory delta against the installed predecessor. The predecessor already contains 30 overlaps in the generic Telescope scanner; preserve/report the canonical baseline and do not claim a no-overlap pass.

Manual scenarios: lure ground AA with a fast aircraft past the fixed protection boundary, including a borrowed Team and idle stock; check withdrawal and reservation release. Exercise native forced action 9 separately from opt-in automatic DESO combat, with susceptible enemies, immune/healed enemies, nearby ground/bridge/air allies, limited ammunition, moving/transported units, capture and same-build save/load. Record permanent-plan summaries from early development through tower production or a reproducible stall. Reproduce J16 bobbing and keep the new Sleep/parked transition traces with the same session's PID/tick; do not combine old and new sessions as one causal sequence.

## Previous Release evidence (before game migration)

- Phobos SHA-256: `829e10c1af5febf7475b9aadbce3301e2c7eaa0c8ebbaa6d218687a4412f8112`.
- Kaleidoscope SHA-256: `0c7ad4b22b76c68528b4f8fac8d80e9089528893e864ac27a12dd6d736b5b2b7`; build ID `6d008b2a-da23-428f-85d2-eeb2b7730666`.
- Both installed DLLs passed privacy checks and match their Release outputs and paired manifests. PDB files were not copied; no game binary backup was made.
- Physical registrations remain Phobos 2620 and companion 460, delta zero. Companion hook governance passes. Phobos retains the predecessor's 30 generic-scanner overlap pairs; canonical delta zero is not a no-overlap pass.
- The installed predecessor had already received separate active-effect exports / companion updates while its manifests still referenced the older pair. The rebuilt outputs preserve every installed export (Phobos adds three airport helpers, companion adds two) and include the current committed source. Manifests now match actual installed binaries.
- Game configuration enables bounded pursuit plus the DESO automatic combat policy via `wod-ai-combat.ini`. `aimd.ini` is unchanged. Airport unit/proxy definitions and AI scripts are not migrated; the new airport capability is opt-in and not yet exercised by existing game unit definitions.
- Permanent-defense and J16 instrumentation require a fresh reproduction; their gameplay causes remain unresolved. New game required for private layout `0x12000000`.

The later user-authorized migration is recorded in [War of Dawn integration](../wod-airport-migration/README.md). Its rules/script changes supersede the earlier unmigrated delivery status above. Revision 2 additionally releases spent-ammo automatic deployments.

A subsequent session established a native ordinary-slot gate for the next prepared defense request. The [bounded prepared-work dispatcher](../ai-defense-dispatch/README.md) now addresses that dependency. Initial markers, other placement failures and J16 bobbing still require their own evidence.
