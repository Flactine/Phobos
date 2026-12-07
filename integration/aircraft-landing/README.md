# Extended aircraft final approach

Reference: local ra2-decomp, src/fly.cpp (native 4CCB40 Process, 4CD2A0
Landing_Takeoff_AI, 4CD600 Movement_AI, 4CEFB0 Nearing_Target, 4CFA70 Land),
src/aircraft.cpp (419C80 Mission_Enter, 41BBD0 TryNearestDockBuilding). Addresses
and complete hook instructions were checked against the actual native image.
The decompilation is a reference; this patch changes the existing hook/bridge,
without copying a replacement movement or radio state machine.

## Confirmed differences and correction

The extension interpolates to a positive destinationHeight (ground + 1) while
native Movement_AI uses a minimum downward step of 20 for ordinary aircraft.
It can reach zero before native Land establishes its landing state. Native Enter
also treats height zero as a landing transition; layer, tether and arrival have
not necessarily completed in this premature-ground case. This is a confirmed
reachable mismatch, not proof that every reported return stall has that cause.

For an Enter mission whose destination is the selected airport and whose radio
link exists, interpolation stops inside the native half-cell final-approach
radius. Return zero from the existing 4CF3D0/7 hook replays MOV EBP,[ESP+20h] /
MOV AL,[EBP+5Ch] and continues the native descent/deceleration/Land path. During
earlier approach keep at least Landing_Altitude + 20, avoiding premature physical
touchdown. Existing carrier payload and HunterSeeker branches remain separate;
non-return flight, explicit EarlyDescend=no and the default feature-off path keep
their existing behavior. No position/facing pinning, fake radio replies, forced
ammo, manually completed landing or skipped occupancy checks are introduced.

The aircraft mission bridge previously reported return success merely because
DockNowHeadingTo was non-null. It now verifies a current/queued Enter or Return
with the actual matching destination after native EnterIdleMode. Candidate
selection alone does not cancel orbit fallback. Telescope's orbit dispatcher
also yields to native Enter with matching destination and reciprocal radio
links, including orders begun without a player Order event. AI Team aircraft
still retain their existing exclusion from orbit control.

## Evidence / diagnostics

Startup marker AircraftLanding revision=1 identifies this correction. While the
existing Kaleidoscope performance collector is enabled, log at most 64 unique
aircraft final-approach snapshots per rules load: ID, type, frame, mission/status,
height, flight level, horizontal distance, speed and locomotor flags. No global
aircraft scans or per-frame log spam. These snapshots prove handoff was reached,
not that native parking completed. Any remaining failure needs the new session's
states; prior logs did not capture these landing states.

Revision 4 fixes a diagnostic-only destructor fault. Native Aircraft destruction
at 414080 clears Class/Type before both late extension-removal hooks at 4141FA
and 41426D. The old removal observer formatted Type->ID (null + 24h), causing an
AV in strnlen. Store the fixed-size type ID and last live mission/status/dock
sample when starting/updating a trace. Removal reads only the base object's
still-live UniqueID to locate that record, logs cached values with
removal-state=last-live-sample, then erases it before any height, locomotion,
landing-altitude or type query. Diagnostic traces remain transient and unsaved;
no movement, landing, destruction or extension-release order is changed.

Existing Ares HunterSeeker hook shares 4CF3D0/7 and is retained; no new physical
hooks or persistent fields. Compare actual foreign hook/patch records. Build and
privacy checks are required, with in-game ORCA/multi-pad return and command
responsiveness verified by the developer. Public version stays Recloud5.

## Revision 3

Airport-bound Enter with its dock destination/link now uses the entire native
4CF3D0 descent path, including deceleration before Land, rather than switching
only inside half a cell. In the companion orbit dispatcher, any native Enter
owns the return protocol; a temporarily absent reciprocal radio link must not
restart Circle/Move_To while descending. Landing traces require stopped native
landing/takeoff flags, exact landing altitude and a cleared destination before
reporting touchdown; IsInAir alone is only a layer threshold.

## Revision 5

The Enter/dock-destination handoff no longer requires ContainsLink. Native
Mission_Enter (419C80, TRAVEL) may legitimately lose or renegotiate that link;
Nearing_Target (4CEFB0) then uses New_LZ, and Process_Landing (4CE840) verifies
the link before touchdown. Previously those same returns could re-enter early
descent when the link disappeared. This is a confirmed uncovered branch, and a
candidate for reported BEAG/B2 stalls; the previous run's traces do not establish
it as the sole cause. Native occupancy checks, radio negotiation and RearApproach
remain intact. The unreachable altitude clamp after the handoff is removed.

Traces now start within the native three-cell approach radius, or with native
landing/takeoff already active. Limits remain 64 per rules load, 16 per type and
four cycles per aircraft. This avoids spending the quota on distant flights.
Live outcomes include link losses, landing/takeoff frame counts, flight level
and speed. Removed objects still use only cached last-live data. No new hooks,
save fields, gameplay timeouts, automatic repositioning or forced landing.

## Revision 6

Native TryNearestDockBuilding (41BBD0) sends RADIO_CAN_LOAD and rewrites
DockNowHeadingTo; it is not a read-only lookup. The extension no longer polls
it during Enter/Return or while parked. Native mission/radio code owns those
reservations. AI Team aircraft also retain the native StateUpdate Land branch,
matching the existing Team exclusions in the extended Guard/AreaGuard logic.
These are source-level interference fixes; the last recorded ORCA returns all
completed normally, so the sole cause of the later reported stall is unproven.

The old global 64-start budget was exhausted during that run. It now renews
every 3600 logic frames (same per-type/cycle caps). A landed trace remains for
120 frames, and existing aircraft updates probe Guard near its dock every
16 frames for active landing/takeoff above landing altitude. Four height
reversals after touchdown yield a bounded post-touchdown-oscillation event.
This extends evidence to failures that start after Enter completed; no order,
position, speed, radio or locomotor flag is written by diagnostics.

## Revision 7

The PID 26564 J16 samples all reached touchdown but left observation at Sleep two frames later. Extend the post-touchdown observer to Sleep/Guard/AreaGuard, monitor relevant near-airport transitions for 1200 frames, use planar proximity for idle probes, and log independent post-touchdown height reversals, ammo and target/destination/dock IDs. Retain bounded quotas and cached-only destructor handling. Movement is unchanged and the bobbing cause remains unresolved. See `../ai-field-fixes/README.md` for session evidence and validation.
