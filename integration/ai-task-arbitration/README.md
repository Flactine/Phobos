# Managed AI arbitration and soft budgets

Third implementation stage, by 凌风之云awa. This integration covers new paid
garrison, bridge-engineer and expansion-MCV requests. Existing in-progress work,
idle-unit reservations, original Team/Script execution and actual factory billing
remain in their existing owners. No independent regression suite is added.

## Configuration

Rules `[AI]` keys, with defaults and accepted ranges:

```ini
[AI]
AI.System.Mode=Assisted
AI.System.Arbitration=no                  ; default no; yes requires Assisted
AI.System.Arbitration.Interval=8          ; per-producer probe cooldown, logical frames, 1..300
AI.System.Arbitration.CandidateBudget=12  ; global source-proposal calls/logical frame, 3..96
AI.System.Arbitration.SubmitBudget=2      ; global accepted new requests/logical frame, 1..8
AI.System.Arbitration.FactoryBudget=4     ; background factory samples/logical frame, 1..32
AI.System.ReserveMoney=2000               ; managed spending floor, credits, 0..1000000
AI.System.Arbitration.AgeStep=300          ; logical frames per +50 waiting points, 1..18000
AI.System.Arbitration.AgeLimit=200         ; maximum waiting bonus, points, 0..1000
AI.System.Diagnostics=no                  ; existing shared diagnostics switch
```

Values clamp to the stated ranges; overlays change explicitly present keys only.
Legacy and Observe cannot enforce arbitration. With this feature off, the existing
repair/expansion/garrison dispatch branch is retained. The three modules' individual
enable switches and native qualification still apply.

## Selection and scope

The existing `BuildingClass_AI_Factory_NavalProductionFix` span 450319/6 calls
the arbiter instead of immediately accepting the first module's request. It
registers producers in callback order, rotates them, and compares up to one
qualified intention from each module for the current producer. This removes
module-call-order priority **within that producer**; it is not a new global
strategy queue comparing every factory's possible work at once. Producers share
one per-house financial view and the global work/submission bounds.

An occupied native factory is never taken over. Original harvester/weeder unit
candidates go directly back to the host. Economic buildings remain entirely in
the original construction path. Other ordinary candidates continue unchanged
when a managed request is deferred. No new direct DemandProduction, payment,
refund, cancellation or movement call is introduced.

Base priorities are economic-recovery expansion 750, anti-air garrison 600,
bridge repair 500, other garrison 400, ordinary expansion 200. Existing garrison
damage evidence adds 100 for 1800 frames. Economic-recovery expansion means the
existing desired work is power/refinery and the house currently has low power,
no resource destination or no resource gatherer. These are native house counters
and the existing building identity predicate; there is no new unit/world scan.

Waiting adds 50 points per AgeStep, capped by AgeLimit, and survives same-build
save/load. Completed/changed intentions reset their age. Score, waiting age and
then source enum resolve local ties deterministically; no new RNG is drawn.
Aging cannot bypass money, qualification or in-flight reservations and is not a
guarantee against permanently higher urgency. Producer rotation and a maximum
of two maintenance items/frame prevent a permanently absent/busy head from
creating an unbounded scan. Inactive entries expire after 90 frames without a
dispatch callback. Scheduling registration is capped at 1024 producers.

## Financial accounting

New intentions use `GetActualCost(owner)`, preserving the host's price semantics.
For each house, admission compares native `Available_Money` against cached
nonnegative factory `Balance`, pending managed promises, and a cash floor.
The floor doubles while power/destination/gatherer recovery is needed. Only an
economic-recovery expansion can use this floor, while still covering its MCV
and the original power/refinery startup requirement. Free requests do not need
cash. Waiting priority cannot override the financial check.

A promise is recorded before returning the selected type to the native caller.
When the existing actor binds the accepted product, the arbiter updates that
one factory and transfers the purchase promise to its remaining native Balance.
Already paid portions are reflected by native available money and are not
reserved again. The background loop also samples at most FactoryBudget array
entries/frame and reviews at most two promises/frame. Same-object balance changes
update cached totals without rebuilding reference indices. Native queues,
companion-only costs and changes between visits are not an atomic inventory:
this is a soft, rolling view, not a guaranteed account balance or full economic AI.
Temporary conservatism or missed commitments between samples is possible.

Expansion startup money remains promised until its existing root task ends
(the original established-yard/defer boundary), even if the original producer
disappears. Cancellation, delivery or loss of the producer claim clears a pending
purchase without inventing a payment/refund. Task termination releases its own
promise immediately via the shared registry. Replacing an old root's intention
credits that root's old promise once and rechecks the resulting full budget.
Ordinary native AI may continue spending: this floor applies only to new managed
requests and does not lock the game's bank account.

Promises are capped at 256, cached factory obligations at 4096. At a cap, new
managed submission is deferred; native work is not cancelled. A failed cache
transfer retains the conservative purchase promise until delivery/claim release.

## Lifetime, diagnostics and verification

Wait/probe state and promises are saved. Swizzled vectors remain stable until the
existing post-swizzle callback rebuilds rotation and reverse indices, after the
task registry is ready. Financial samples and counters reset and warm gradually.
Private layout is `0x10000000`, public Recloud5 unchanged; start a new game.
Older layout saves are incompatible even when this optional feature is disabled.

Invalidation touches only reverse references and the fixed three current offers.
It does not call the host, allocate new records or log. There are no new physical
hooks, patches, exports, cross-DLL ABI changes or per-frame whole-task/world scans.
Proposal budgets bound source calls, not the internal cost of their existing
native qualification/placement queries or milliseconds. QPC scopes include the
arbiter's proposal work; overlapping module timers must not be added together.

`[AITaskArbiter] revision=1` reports ready/disabled/blocked-mode, settings and
post-load warming; decisions include submitted/soft-budget/submit-budget/
no-qualified-offer, task/source/type, native producer/target IDs, score, age,
money, known-unpaid, promised, floor, cost and old-promise credit, frame/PID/tick.
Money/commitment values are captured before recording the new promise. Source
enum is expansion 2, garrison 3, repair 4. First garrison intentions have no task
ID until committed; target/type/producer identify those deferrals. At most one
decision row/frame, 128 detail rows and 128 queued rows/session; dropped counts
and cached summaries continue every 300 frames. Cached product count is not a
coverage percentage of the factory array, which also includes empty factories.

Build Release, retain binary privacy checks, compare installed hook inventories,
and verify the actual installed hash/configuration. Native reference:
`ra2-decomp/src/factory.cpp` Factory::AI (4C9B20), Set (4C9C70), Abandon (4C9FF0),
Completed (4CA1A0); FactoryClass::Balance is unpaid credit and progress inspection
must not invoke a completing/billing helper. Module ProposeProduction methods
retain their existing eligibility checks; CommitProduction validates the selected
local state before recording the original request.

Developer game checks: feature off/Observe/Assisted; simultaneous garrison vs
repair and garrison vs expansion; low money/power/miner recovery; parallel
producers; discounts/free products; accepted/cancelled/exit-blocked products;
producer/target capture or loss; long waits; startup money while MCV travels;
same-build save/load and cache warming. Compare identical scenes for performance
and synchronization. Build/source/inventory checks cannot establish gameplay
quality, smoothness or multiplayer synchronization.
