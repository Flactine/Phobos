# Enhanced scatter and stray compatibility

Original behavior is referenced from `ra2-decomp/src/cell.cpp` (`Incoming`,
481670), `unit.cpp` (`Scatter`, 743A50), `infantry.cpp` (`Scatter`, 51D0D0),
and `team.cpp` (`Coordinate_Move`, 6EBAD0). Prefer that local reconstruction
for control flow; instruction boundaries and register/stack contracts are
checked against the actual game binary.

## Scatter

Both enhanced cell traversal paths snapshot Foot objects before calling
Scatter, just as native Incoming snapshots objects. Eight pointers fit on the
stack; unusually dense cells use an unbounded overflow vector. A scoped typed
Detach listener nulls deleted snapshot entries. Existing alliance, tether,
boarding-link, attachment, facing and cooldown filters are unchanged.

The nonempty-threat vehicle replacement at 743E08 now queues Move before
assigning its destination, matching native 74404A and the infantry replacement.
The area-guard archive-point special case and destination recording remain.
Disabled-feature and the native empty-threat vehicle path are unchanged.

## Stray

6EB680 and 6EBB86 retain the existing relaxed team-center admission checks.
The final override at 6EBF2F is removed. A replacement at 6EBCCE changes only
an overcrowded member's target-distance result. The native per-member stray
value already includes RelaxedStray and the airborne multiplier. Only cell
targets are relaxed; moving-object targets retain native handling.

Hook contract: EBP=Team, ESI=Foot, EAX=distance, [ESP+14h]=stray. Eight stolen
bytes are complete MOV ECX,[ESP+14h]; MOV [ESP+18h],EAX. Returning zero replays
both and resumes the native CMP EAX,ECX at 6EBCD6. No stack depth, x87 or flags
from before the hook are consumed by that comparison. Height/landing tests,
pending navigation, unloading, member admission, Lagging_Units, IsMoving and
the accumulated finished flag are not bypassed. In particular, this is not a
request to stop a moving member or clear a still-pending navigation order.

Each Team extension keeps two transient caches (team center and cell target),
invalidated by frame, center or origin change and on load. No cached object
pointers or serialized cache data. An initial small scan rejects noncrowded
areas cheaply; only a full base area causes one expansion, capped at 12 cells.
Sorted distance samples carry prefix counts, shared by all member queries.
Beyond the cap native distance handling is retained, not treated as arrival.

Samples count only foundation cells actually encountered in range, include
the existing multi-cell hull owner grid on the same bridge layer as GetContent,
and cap one cell at three infantry slots. Invisible/passable buildings retain
their prior exclusion. The preexisting density threshold (2*r*r cells, three
slots each) remains an estimate, not a locomotor-specific free-space solver.
No global unit scans, pathfinding calls, random draws or per-frame logs added.

Build validation uses the actual native instruction spans, installed hook and
patch inventories and binary privacy checks. Game behavior is verified by the
developer; no separate regression suite is required.
