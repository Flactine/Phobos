# AI warhead retaliation control

Author: 凌风之云awa. Scope: War of Dawn `VenusSpecial` and an opt-in warhead flag. Default behavior is unchanged.

## Cause and implementation

The configured VenusSpecial is an Ares `GenericWarhead` using VenusSWH. The local Ares GenericWarhead reference passes its firing Building to DamageArea; the vanilla GeneticConverter and Ares GeneticMutator reference paths pass a null attacker. These are different paths despite their similar in-game names.

Native Techno::Take_Damage can override a surviving AI victim's mission to attack the damage source without requiring that source to be within sight or weapon range. Is_Allowed_To_Retaliate is the narrow eligibility gate. Native Base_Is_Attacked rejects Building sources; it does not require suppressing unrelated base alarms to fix this direct retaliation.

```ini
; Rules warhead section. Default no. Independent of AI.System.Mode.
[VenusSWH]
SuppressRetaliation.AI=yes
```

Only this dedicated warhead is enabled in the installed game configuration. VenusSWH2, ordinary weapons and other superweapons are unchanged. The tag applies to every hit using the configured warhead, regardless of source, so shared warheads should be considered deliberately.

The existing 708AC5 cease-fire hook retains its physical registration and existing checks, then denies native retaliation for non-human owners on the tagged warhead. It does not clear the attacker, replace damage, cancel current targets, block explicit script orders, or use Nonprovocative, which also changes alerts/events. It does not attempt generic delayed-superweapon provenance tracking.

## Binary contract and cost

Verified against installed gamemd.exe: 708AC5 covers `mov eax,[esi]`, `push ebx`, `mov ecx,esi` (2+1+2 bytes). ESI is still the victim, EBP the attacker, and the warhead argument is at ESP+20h after the native 18h-byte frame. Return 0 replays the original instructions; 708B17 is the balanced native false epilogue. The later 708AD0 changes ESI to a weapon, so the 708B0B hook cannot safely read the victim through ESI.

The event path reads one cached warhead flag and owner status. No new per-frame work, world scans, allocations, random draws or hook registrations are added. The temporary configuration/hit logs, diagnostic counter and source lookup were removed after the reported reproduction confirmed this path. The current build emits no AIRetaliation diagnostics. No measured FPS claim is made.

The bool is initialized, read from INI and serialized. Private save layout is `0x13000000`; public Recloud5 and companion independent-production stream 36 are unchanged. The initial upgrade from older private layouts requires a new game. This diagnostic cleanup keeps the same serialized fields and layout as its instrumented 0x13000000 predecessor.

## Validation

Release compilation, installed binary privacy, unchanged registration/overlap inventory, paired manifest identity, existing migration audit and exact one-key configuration diff are required for delivery. The predecessor has 30 known generic-scanner overlap pairs; zero canonical delta does not constitute a no-overlap pass.

The reported VenusSpecial reproduction is verified below. Other unit types, ordinary weapon/player regressions and save/reload remain manual test scenarios. Scripted attacks or other strategic decisions may still independently select the firing building.

## Instrumented predecessor delivery

Phobos SHA-256: `323294d9dd728cc1118a332310be6f50b7917537e0b25f5ea52b2902c653359a`. Unchanged companion SHA-256: `0c7ad4b22b76c68528b4f8fac8d80e9089528893e864ac27a12dd6d736b5b2b7`. Release build and both installed DLL privacy checks passed; paired manifest hashes match actual binaries. The existing real-Jumpjet/Desolator migration audit passes. All 2620 physical registrations and the canonical 30-pair overlap baseline are unchanged. The game configuration differs by exactly one inserted VenusSWH key. No PDB or backup is delivered. The reproduction below was subsequently verified on this instrumented binary.

## Verified reported reproduction and diagnostic removal

The user reported normal visible behavior. Archived log `debug.20261206-225552.log` (PID 15928) records one VenusSpecial launch and three suppressed retaliation eligibility checks on frame 3237, all with VenusSWH and source YATECH ID 1039334. The three distinct E2 victims are 1040104, 1040111 and 1040070. A normal EXIT event follows on frame 3502. This confirms the intended interception in this reproduction; it does not establish the final target/mission state for every affected unit or coverage of other weapons and unit types.

After verification, both configuration and per-check AIRetaliation log output, the static report counter and diagnostic attacker lookup were removed. The suppression predicate, cease-fire handling, false epilogue, INI initialization/reading and serialization remain unchanged. Existing archived game logs were retained as evidence. There is no new save layout change for this cleanup.

## Installed diagnostic-free Release

Phobos SHA-256: `6ad82ee00f07e58d53ca4b4d2c85a478194ce4d8a807e4eebec2c5be62f703b0`. Companion is unchanged. Release compilation, both installed privacy checks, unchanged 2620-entry physical inventory, zero delta from the canonical 30-pair overlap baseline, paired manifest identity and the existing installed migration audit pass. The game configuration is unchanged from the verified reproduction. The DLL contains no AIRetaliation diagnostic marker. Private save layout remains `0x13000000`; the cleanup itself does not require a new game. The diagnostic-free binary has not been independently replayed in-game.
