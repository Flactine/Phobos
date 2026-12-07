# Real Jumpjet airport production, revision 1

User scope: airports manufacture actual Jumpjet UnitType products without automatic fake Aircraft registration or conversion. Existing ThisIsAJumpjet production remains outside the opt-in path. War of Dawn player/AI rules and scripts are now migrated; see [integration details](../wod-airport-migration/README.md).

## Reference and contracts

- Native `ra2-decomp/src/house.cpp`, AI_Unit at 4FEA60 and AI_Aircraft at 4FF210, consume separate RTTI missing-type lists; Team::Recruit at 6EAA90 scans category-specific arrays. True Unit TaskForce entries permit ordinary Unit recruitment. House::Factory_Producing_This at 4F83C0 scans FactoryClass objects, including the existing independent adapters, so its duplicate-production query remains useful.
- Native building Factory_AI at 4500F0 starts and bills its selected product. Telescope IndependentProduction already owns manufacturing, payment, queue adapters, cancellation, delivery and persistence for opt-in independent producers. The new path reuses that core rather than creating another scheduler or fabricating an Aircraft.
- Actual gamemd bytes at 443C71: `xor ebx,ebx; cmp edi,ebx; mov esi,ecx` (six bytes). Product is EDI; producer is **ECX**, because MOV ESI has not executed. 443C71 conversion stays legacy-only. At 44409C/44498E, ESI is already the producer (confirmed by native field loads); an authoritative synchronous independent mixed-exit query selects the existing continuations 4445FB/444638. Real Units receive no persistent JumpjetFromAirport flag. The old flag and conversion remain unchanged for legacy products. No new hook or patch declaration.
- The existing 5F7A89 Ares tail hook rejects ordinary factories for tagged airport products. Telescope's existing Find/HostFactory adapters scope the current product category for actual airport candidates and call original Ares selection. No RTTI or unit registration change. A small revisioned export handshake blocks new delivery with an older Phobos. New read-only interop carries product policy and active exit identity, not raw native registers.

## Opt-in configuration

```ini
[AirportBuildingType]
; Keep Factory=AircraftType; non-naval, non-WeaponsFactory.
Production.Independent=true
Production.AirportJumpjets=true
Production.Categories=AircraftType,UnitType
Production.Types=OrdinaryAircraftID,RealJumpjetID

[RealJumpjetID]
; A real, normally buildable UnitType with Jumpjet Locomotor and Naval=no.
Production.FromAirport=true
```

All new booleans default false. Explicit Categories is required and may contain one to three distinct InfantryType/UnitType/AircraftType lanes; each has its own cost and queue. A Unit lane alone is also valid. Keep a legal unit exit. Real unit cost, time, build limits and RTTI apply. FromAirport is exclusive to configured airport independent producers. Normal aircraft may use an Aircraft lane; legacy ThisIsAJumpjet proxies are rejected only in opted-in airport producers because conversion destroys the queue's original object. Original airports/proxies remain unchanged when flags are absent.

This requires paired Phobos/Kaleidoscope plus the supported Ares integration. It does not give Unit objects native aircraft docking, rearming, return protocols or Aircraft dock quotas. Icons and recruitment retain Unit category. The War of Dawn integration enables the seven airports and transfers the 31 old proxy production contracts to real units; hidden alternate forms stay hidden. Other mods still need a coordinated TechLevel/prerequisite/cost and proxy-reference migration.

## AI, performance and persistence

An eligible registered airport inspects the house's existing ProducingUnitTypeIndex and ordinary ProducingAircraftTypeIndex once per 16-frame stagger, alternating lane preference without RNG. Ordinary aircraft reuse Phobos AIProduction::CanStartAircraft. At most two expensive duplicate/eligibility attempts occur per global frame, shared across houses. It starts only an idle Unit lane, reuses CanOrder and Factory_Producing_This, and keeps the native Unit request until successful delivery. Ordinary native factories cannot claim that tagged product at Phobos's existing dispatch. Candidate discovery reuses existing independent producer iteration, without a second strategic world search or RNG choice. Native duplicate/quota queries still inspect factory and aircraft arrays; at most two admitted attempts occur per frame, and their cost grows with factory/aircraft counts. Host eligibility queries for a tagged product may examine owned buildings, just as existing factory lookup does. This is a bounded adapter, not a measured FPS result or a new strategic unit chooser.

Existing independent core adapters stay in FactoryClass::Array for native duplicate/build-limit observation. Native aircraft primary queue and pending aircraft demand are preserved across mixed delivery. AI completion clears only the matching Unit/Aircraft demand. Cancellation/destruction retain current independent refund handling. Aircraft categories are included in index invalidation and saved lane validation. Independent core stream version is 36, saves both opt-in ID sets, and retains loading older versions; Phobos private layout is 0x12000000 for the bundled changes, requiring a new game for this delivery.

FactoryOwners/BuildAt, captured producers, map overrides, airport destruction while producing and parallel ordinary aircraft need in-game validation. Native qualification is reused; there is no blanket promotion of a forbidden or incomplete product. Logs report `airport-jumpjet revision=1 ... exit-ready` and accepted AI product IDs; existing queue catalog/exit diagnostics supply settlement outcomes. Ready is capability, not proof of production, recruitment or combat.

## Manual checks

Start a new game with one test Unit and one opted-in airport. Check real ID/cost/queue on click, pause/cancel/refund, dock/exit blockage, no war-factory alternative, multiple airports and ordinary Aircraft parallel delivery. Save mid-production and after release, reload the same build and check identity/count/refund. Give an AI TaskForce the real Unit ID and verify missing demand, a single in-flight product, real release, recruitment and script action. Check capture, power loss, loss of prerequisite and destruction. Verify flags absent preserves original airports and proxy conversion; do not put proxy products into a migrated airport list. The War of Dawn scripts now use original Unit IDs; other mods need equivalent TaskForce migration.
