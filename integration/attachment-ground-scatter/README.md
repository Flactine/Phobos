# Ground scatter notifications and airborne attachment parents

The reported Airsupport uses MIGE2 with MIGEDD attachment vehicles,
InheritHeightStatus=yes and OccupiesCell=yes. The runtime at commit 124e6c98
records an AI-native release at frame 24539, house 4. DirectionalSW correctly
does not own that flight. The old log has no per-plane scatter trace, so it
cannot prove the exact runtime callback sequence.

Verified source path: CellClass::Incoming (481670) may request ground occupants
to scatter according to IQ/forced/global scatter rules. The existing 4817A8
attachment hook admits occupying attachments; 4817C3 then forwarded Scatter to
their top-level parent. Native AircraftClass::Scatter (41A590) calls
Enter_Idle_Mode when the current mission permits scatter. Repeated ground-cell
notices can therefore abort an airborne parent's attack.

Only an attachment's airborne root is excluded from this ground-cell forwarding.
Ordinary occupants, grounded roots, direct aircraft Scatter callers and all
non-attachment inputs retain their previous behavior. Use the engine IsInAir
predicate, not a guessed height. This does not route AI superweapons through the
directional planner, change release counts/targets, or add a custom flight path.
Up to 24 revision-1 AttachmentScatter events in the Phobos log identify child,
parent, type, mission, frame, PID and tick for live validation.

The same incoming callback incorrectly contained render-sort helper returns.
Those return integers while a Syringe callback returns a code continuation,
potentially jumping to a sort key for carrier payloads/multi-cell units. Remove
these unrelated returns; no render helper is executed from CellClass::Incoming.

Reuses 4817C3; no new hook. Native instructions at that point are MOV ECX,[ESP+18h],
MOV EAX,[ESP+38h], followed by the three arguments and virtual Scatter call at
4817D3. Both handled routes continue at 4817D9 before the loop increment; no
native arguments have been pushed at entry. Preserve ESI=occupant, EBP=threat,
EBX=forced and the existing STACK_OFFSET(2Ch,Ch) no-kidding input.

Build and mandatory privacy/registration checks; developer verifies AI/human
flybys, ordinary ground avoidance, grounded attachment vehicles, carrier payloads,
multi-cell units and same-DLL save/load. No independent regression suite added.
