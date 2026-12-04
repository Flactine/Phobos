# Non-occupying attachment cell acquisition

Native TryAutoTargetObject selects one cell occupant before testing weapon
verses. An OccupiesCell=no child can otherwise mask its parent when that child
has zero verses. 6F8A76/6 (MOV ECX,[ESI+21Ch]) is after the shared lifetime guard
6F8A30 and before damage-target owner selection. EDI is the candidate. For a
non-occupying attachment only, clear native tentative EBP and resume NextObject
at 6F8B3E. Other candidates replay the original instruction. Global object scans,
manual targeting, occupying children and armor values are unchanged. No new
persistent state or map scans. Validate actual DLL overlaps, native boundaries,
privacy and build; game validation uses DRED/DREDDD and normal targets.
