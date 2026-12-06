# AirCluster / Ares targeting bridge

## Scope and behavior

New explicit mode only. Existing modes call the original selector unchanged.
Candidates are living, on-map, non-limbo enemy Foot objects for which the host
`IsInAir()` is true; fully cloaked objects are excluded, matching the cloak policy
of Ares' GeneticMutator/PsychicDominator cluster selectors. No new fog visibility
requirement is imposed. Actual enemy airborne objects count independently,
including airborne attachments. Ground objects never participate.

The candidate is an occupied cell, not a free-form optimal circle center. Count
every eligible unit inside an inclusive Euclidean radius, default 4 Cell. Equal
scores retain the first candidate in Y/X order. Each house/frame shares an
immutable coordinate-only snapshot, with no retained object pointers or RNG use.
Snapshots are cleared at scenario reset and load. Type settings are serialized;
private stream layout advances to 0x0C, public Recloud5 stays unchanged.

## Reference and contracts

Reference: Ares `Ext/SWType/Hooks.Targeting.cpp` (`TryFire`, `TargetingInfo`, cluster
selectors), `Ext/SWType/Body.cpp` (AI defaults/constraints) and `Misc/SWTypes.h`.
Actual shipped Ares 3.0p1 (PE timestamp 0x61DAA114) has a slightly different
optimized result contract from the reference source: an 8-byte output record
with CellStruct at +0 and a success byte at +4. Do not substitute the source
enum interpretation for the checked binary ABI.

- Ares RVA 0x38DF6: CALL 0x390E0 from TryFire, after payment eligibility,
  targeting constraints and construction of Ares-owned targeting data.
  Stack arguments are explicit output pointer and info pointer; callee RET 8,
  EAX returns output. Original TryFire checks success and calls Fire_SW once.
- Info prefix: Super +0, House +4, Ares type extension +8, NewSWType +12.
  Opaque TargetingData follows at +16; we never copy or allocate its STL fields.
- CanFireAt: NewSWType virtual slot +4, thiscall with opaque data pointer,
  CellStruct value and `manual=false`. It remains the host's current virtual
  implementation, including other extensions' valid overrides.
- Ares RVA 0x34003: enum reader CALL 0x34720; ECX points at the mode value,
  three stack arguments INI_EX pointer, section and key; RET 12. INI_EX starts
  with CCINIClass*. AirCluster stores new mode 21; normal values call original.
  Mode 21 falls outside Ares' existing defaults table; explicit AI constraints
  and explicit AI target/house restrictions still apply in the original host.
- Ares extension mode offset +0x210 is verified by both the reader caller and
  the selector's mode-load instructions. Full call sequences, reader ABI and
  CanFireAt dispatch instructions are checked before either patch is applied.
- Calls are installed through Phobos Patch, verified by readback, and rolled
  back as a group on verification failure. Unknown versions/mismatched bytes
  leave both call sites intact and log blocked. Only Ares 3.0p1 is supported.

These are two runtime Ares CALL changes, no new native Syringe registrations.
The remaining compatibility limitation is another DLL rewriting these calls
after startup; a startup signature cannot guarantee arbitrary later patches.

## Game validation

Developer verifies the ready startup record, correct aircraft/jumpjet clustering,
no launch without valid airborne enemies, cost/recharge/AI constraints, and
same-build save/load. No independent regression suite is required. The density
target only fixes location selection: AA-only attachments still cannot fire at
ground targets, and flight behavior is tested separately from targeting.
