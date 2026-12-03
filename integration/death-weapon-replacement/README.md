# Warhead death-weapon replacement

Configuration and behavior are documented in the extra-features manual under 弹头替换死亡武器.

## Existing paths and behavior changes

- WarheadTypeExt::DetonateOnOneUnit installs state after existing alive/limbo/sinking/warp and CanTargetHouse/CanAffectTarget gates, before ownership changes, conversion, crit or other nested lethal effects. PossibleCellSpreadDetonate includes configured replacements. ApplyPerTargetEffectsOnDetonate continues choosing detonation versus ReceiveDamage application; no second per-frame or global scan is added.
- State lives on TechnoExt for all Techno subclasses, uses the native frame timer, and serializes weapon, invoker, captured house, ownership policy and timer. Techno/house detach notifications invalidate references. Expiry is queried lazily; the current native type provides the original fallback weapon, rather than a stale cached original.
- The only new physical hook is 0x70D6A0/6: full MOV ECX,[EAX+D18h]. ESI is the victim, EAX its type. Active replacement sets EDI and branches to 0x70D6EB, preserving native weapon Damage * type DeathWeaponDamageModifier and additionalDamage. With no active replacement, return 0 replays the original instruction. No shared type is modified.
- Reuses existing 0x70D77F/8 ProjectileFix, after SetWeapon and native initialization, before SetLocation/Explode. EBX is bullet, ESI victim, EAX coordinates. Only the selected replacement bullet receives owner metadata. Native SetWeapon at 0x46B260 writes only WeaponType; the ownership write deliberately occurs after initialization. FirerHouse supplies extension effects and the existing DamageHouse hook's native damage-area House argument.
- Target ownership keeps the dying techno as bullet Owner. Invoker ownership keeps its stored techno only while its current House matches the captured one; otherwise Owner is null and FirerHouse retains the captured House. This avoids a live, mind-controlled invoker overriding the requested frozen House, and never retains an invalid techno pointer. Invalid/missing captured House falls back to victim.
- Does not force native Explodes/death/crush/interception eligibility or change global UseGlobalDeathWeaponDamage. No new global native damage filter. No new public release number; private stream layout offset is 0x04000000.

## Native and host inspection

Disassembled the actual gamemd.exe FireDeathWeapon 0x70D690–0x70D796 and SetWeapon 0x46B260. Checked the new span against installed Phobos/Ares/Kaleidoscope hook declarations and source patches; existing ProjectileFix is shared, not duplicated. Kaleidoscope's construction death detour at 0x70D690/7 does not overlap the new span and continues to control its own construction death eligibility.

## Manual game validation

After a successful Release build, developer checks timed expiry, overwrite/refresh, fatal first hit, captured invoker House after death/mind control, target ownership changes, all supported Techno kinds, and save/load using the same DLL. No independent regression suite is required.
