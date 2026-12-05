# Navigation revision 1

Reference: local ra2-decomp src/astar.cpp, queue.cpp, map.cpp and foot.cpp;
actual gamemd 1.001 instruction spans are checked in the delivery evidence.
No changes are made to the decomp project.

## Behavior changes

Phobos hierarchical rectilinear corridor admission now respects the native
outer retry's ZoneIndices banned edges at each level. The existing straight-corridor threat policy is retained. The rectilinear
discount applies only to the new
passability step, never to parent accumulated cost, threat or diagonal cost.
These are deliberate route-selection corrections; coastal and blocked
routes can differ from the previous Phobos build. Neighbor and heap order are
otherwise retained. Existing seven AStar CALL replacements remain in place.

## Allocation reuse

The singleton search Reset at 42C1C0/8 preserves the native reset time and clears
exactly SubZonesCounts entries of all nine arrays. Capacity grows by 1.5x with a
minimum 64 entries; no delayed subzone maintenance or ID renumbering. A sidecar
checks all three original pointers before reuse. Replacement storage uses the
native allocator; the unmodified native destructor frees it. 42A900/5 forgets
capacity metadata before native frees, including reinitialization at the same
address. Non-singleton searches run native Reset. No pointers are serialized.
Reset replacement resumes the native plain RET 42C285 before its prologue ran.

## Command group indexes

64CDA0/6 and 64D980/6 bracket fixed scratch for four nested groups; deeper or
unsupported groups retain the native loops. Event keys include the full target
ID and RTTI; first match in the original inclusive search interval is retained,
including the original queue-ring wrap. 64D6E0/6 and 64D816/6 skip only the
inlined event lookup, resuming native writes at 64D718 and 64D84E respectively.
64D77C/8 skips nonmatching members of the sorted mover list using per-cell next
links. Native taken flags, selected members' coordinate checks, sorting keys,
qualification, chosen cells and event writes remain in their original order.
No asynchronous world updates occur within this synchronous command batch.
Fixed tables support the native 256-entry event queue, with no persistent unit
references or unordered iteration used to decide outcomes.

## Performance collector

The optional NavigationPerformance ABI 2 queries the companion collector;
discovery never enables it. Source RAII scopes cover regular, hierarchical,
final-path processing, optimization, buffer Reset and command groups. Work
counters are aggregated only on sampled frames: regular processed nodes,
hierarchical nodes created, failed calls, accepted/banned line corridors,
command members/skipped comparisons, indexed event hits, reset allocations and
zero bytes. Regular and hierarchical calls include retries, not unique commands.
There is no per-cell clock query or per-cell log. Inclusive scopes overlap;
use collector self time rather than summing inclusive times.

With Performance.Diagnostics.Native=yes, the companion observes the native
full-request, distance, attack-position, subzone, global-zone and Basic_Path
entry chains. Basic_Path includes the existing underwater callback, whose own
Underwater.Path timing remains separate. HookGuard validates declared entry
chains; rejected observers are reported as blocked, without bypassing the
original gameplay. A registered provider does not prove any request was sampled.

Release build, actual binary span/privacy and relocation checks are required.
Developer validates group orders, mixed movement types, congestion/blocked
routes, coast/bridge/dynamic terrain changes and same-build save/load in game.
No independent regression suite is added; no FPS gain is claimed before logs.

Bridge lookup acceleration and its appended counters are documented in [bridge-index.md](bridge-index.md).

Regular node counter revision 2 counts the main-loop node after limit/goal
checks and before successor expansion. Revision 1 incorrectly incremented only
the empty-heap failure branch, so its Regular.Expanded values must not be used
as full search workload. Existing timing and other work counters are unaffected.
