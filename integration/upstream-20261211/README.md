# Upstream synchronization

Merged Phobos develop through `20d94317`, including self-heal caching, cached SQDG animation lookup, reduced per-frame calls and engineer repair at a waypoint.

Conflict resolution retains this fork's grouped radiation processing, unremapped terrain palettes, passenger-granted effects, AE chaining and death-weapon replacement. Self-heal and SQDG caches reset when scenarios are cleared, including the load path. Self-owned AE expiry weapons run after recalculation and replacement effects, as upstream requires.

## Script numbering migration

| Number | Platform | Action |
| --- | --- | --- |
| 10105 | Upstream Phobos | Repair building at waypoint |
| 20000 | Kaleidoscope | Drop carried vehicle |
| 20001 | Kaleidoscope | Pick up vehicle at waypoint |
| 20002 | Recloud | Approach engineer raid target |
| 20003 | Recloud | Capture engineer raid target |

Replace the old raid pair `10105,0` / `10106,0` with `20002,0` / `20003,0`. Do not replace every occurrence of 10105: upstream's new repair action uses that ID legitimately. No old raid aliases remain.

The migration helper defaults to the existing War of Dawn `WODRAIDSC` ScriptType. It changes only its paired raid actions and preserves other bytes and line endings. For other sections, specify `--section SECTION_ID` explicitly. It validates all files before writing and refuses partial or ambiguous migrations.

```powershell
python integration/upstream-20261211/migrate-raid-scripts.py path/to/aimd.ini
python integration/upstream-20261211/migrate-raid-scripts.py path/to/aimd.ini --apply
```

Deploy the matching Phobos DLL together with migrated AI configuration. The new `EngineerRepairable` building extension field advances the private save layout to `0x19000000`. Start a new game; older saves are incompatible.
