# Opt-in trigger scheduling and facility automatic repair

## Reference paths and intentional differences

The native selector is TeamType::Suggested_New_Team (6F0AB0), called synchronously
by House AI at 4F8A6A and followed by TeamType::CreateTeam at 4F8AAD. Native
AITrigger::ConditionMet (41E720), including this branch's named Conditions hook,
retains all qualification gates. The scheduler intercepts only already-qualified
entries, before the native integer-weight distribution is populated. Native team
and defense quotas and the outer lottery cadence remain authoritative.

When enabled, a priority tier precedes weighted selection. Native integer weight
5000 exclusivity applies within that tier. Native RNG, distribution allocation,
and destruction remain native; the opt-in path validates weights and rescales an
overflowing total. The original late duplicate veto (owned team is reforming or
not moving and shares Team1/Team2) is applied before drawing, so it does not erase
an otherwise useful draw. Group slots count actual preparing teams, per House.
Defaults are one slot for a single-team trigger, two for a paired trigger; group
defaults to the trigger ID. Per-trigger caps should agree within a group.

Only teams matched to the selected trigger's House, TeamType and creation frame
receive origin metadata. The native caller creates these teams synchronously.
Trigger policy text is compiled after the trigger array exists; pointer lookup is
cached, not a repeated trigger-array search. One owned-team snapshot is made per
native lottery; no periodic unit/world scan or extra condition/RNG calls.

Preparation timeout defaults to zero. A team must never have reached full
strength, must not be forced active, and must not have started a script. Once
candidates have newly changed membership, native dirty-strength recomputation
settles first so a just-completed team cannot be cancelled using stale flags.
Empty never-started teams are still eligible, since native retains their dirty
bit until they receive members. Once
cancelling it cannot recruit or run scripts. Four global member releases per
logical frame bound cancellation work. Native LiberateMember (6EA870) maintains
the TaskForce counts/linked list and invokes native idle handling; the released
unit becomes recruitable, and active non-passengers return to Guard. Empty-team
retirement uses native dirty-strength processing (6EA3E0) and its normal return-
false/exit path, never deleting a live member or calling delete on the callback's
Team. IsHasBeen is set only after the list is empty to allow native retirement.
The native destructor's success/failure weight feedback is retained. Group retry
cooldown is 300 frames; cancelling teams continue consuming slots while draining.

Origin, timeout/cancellation state and group cooldowns persist in the same DLL's
save stream; derived snapshots/pointers are rebuilt. Private layout offset changes
to 06000000, with public Recloud5 unchanged. New configuration overlays rules/map
values only when keys are present. Disabling the feature replays the native path.

## Hook contracts

| Entry | Whole original instructions / context | Outcome |
| --- | --- | --- |
| 6F0C29 / 5 | MOV EAX,[A8B210]; House at ESP+14h; initialized CDF | Build one snapshot, replay |
| 6F0C61 / 6 | FLD qword [ESI+B8h]; ESI qualified trigger | Enabled: collect and jump 6F0CB6 without pushing x87; disabled replay |
| 6F0CC4 / 6 | MOV EAX,[ESP+5Ch]; XOR EDI,EDI; CDF ESP+44h | Fill native tickets; replay before native RNG |
| 6F0D26 / 6 | MOV ESI,[EDI+DCh]; EDI chosen trigger | Record pending origin; replay |
| 6E8B46 / 7 | Existing Team CTOR MOV [ESI+0Ch],vtable | Reuse extension allocation, add origin metadata |
| 6E917B / 5 | MOV AL,[ESI+7Dh]; TEST AL,AL | Preparation update; pending cancellation skips to 6E94C1 (same stack epilogue) |
| 7367AC / 5 | CALL 455DD0; ECX House / EDX Unit, no stack args | Scoped fastcall wrapper around original search |
| 455E5D / 6 | ADD EDI,9Ch; ESI facility, EDI Unit | In automatic scope only, disabled candidate continues at 455EDE |

Native CDF add 6F25E0 uses thiscall and one Ticket pointer argument (RET 4).
It updates item count but not total; total is updated only after a successful add.
CDF size 1Ch, total at +18h, entries are trigger-pointer/integer pairs.

## Facility behavior

BuildingType AI.AutoRepair defaults true. Only Unit::Update's automatic wounded
AI idle/AreaGuard branch is wrapped, retaining its 16-frame cadence, health,
owner, queued-mission and harvester checks. Native facility radio qualification
runs before the tag filter. Rejection continues the search so a farther enabled
facility may still be selected. Explicit/manual/script searches are unscoped and
unchanged. This deliberately does not disable repair capability or all Enter
missions. The Antares reference at 455E4F changes radio eligibility; this new hook
is after its success continuation and does not copy/reimplement that predicate.

## Verification and diagnostics

Build Release and retain built-in privacy checks. Verify full native instruction
spans and actual Phobos/Ares/Kaleidoscope hook/static patch records plus declared
Kaleidoscope runtime writes; hidden third-party writes are outside that coverage.
No standalone regression suite is required. In-game validation is by developer:
same-group contention, paired triggers, native conditions, timeout with partial
members, save/load during preparation/cancellation, one disabled/another enabled
repair facility, and explicit repair orders. Do not interpret source or build
checks as proof of in-game behavior/performance.

AI.Scheduler.Diagnostics enables bounded event records and 300-frame cumulative
counts, with revision/PID/tick identifiers. Qualified means after all native
conditions; blocked-before-entry candidates are not included. Counts distinguish
busy types, capacity, cooldown, invalid weights, lower priority, selections,
actual creations, timeouts and member releases. BuildingType INI logs explicit
AI.AutoRepair values. No per-frame target/facility log spam.
