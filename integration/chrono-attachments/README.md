# Attachment chronoshift collisions

The teleport locomotor's MakeRoom occupant loop can destroy the moving unit
when an attached part occupies its destination. Attached units remain in the
cell object chain even with OccupiesCell=no. Removing a child can also trigger
the parent's configured destruction weapon. Filter attachment relatives before
this collision handling, using the existing root-parent relationship so nested
children and siblings are included. Other occupants retain native behavior.
This is only an internal-damage exclusion, not a one-cell footprint. Front,
body and rear occupying parts of a 1x3 arrangement keep their own occupation
and block outsiders. A top part can share its body's cell; OccupiesCell still
decides whether it blocks unrelated units. No occupation flags, component
positions or ordinary cell-entry rules are changed by the teleport filter.
Unwarp checks occupants again after arrival; a child can follow its parent
between these two passes. Both passes need the same attachment filtering.

The native hook is at 7182DC, returns 71842F for a relative, and otherwise replays
MOV EDX,[ESI] / MOV ECX,ESI / CALL [EDX+160h] (10 bytes). EBP is the teleport
locomotor and ESI the current occupant. Both routes have the same stack depth.
Unwarp is hooked at 7187C1 (10 bytes), with ESI=locomotor and EDI=occupant;
relatives skip to NextObject at 71880A. This is before the Ares self-crush guard
at 7187DA, which only excludes the moving object itself, not attached parts.
Ares 3.0 and 3.0p1 replace the loop at 718275 and resume at 7184CE, bypassing
this hook. Their own loops are therefore patched only when both known byte
signatures match.
The bridge saves NextObject at ESP+20h, reads the moving Foot at original
ESP+14h, preserves registers/flags, and resumes either at the original virtual
call or at NextObject. Verified module-relative entry/continue/next offsets are
4BA10/4BA18/4BB01 (3.0) and 4C670/4C678/4C761 (3.0p1).

Run run.ps1 in an x86 Visual Studio developer shell with -Python, -Game (YR
1.001 gamemd.exe), -Ares (3.0p1 Ares.dll), -Ares30 (3.0 Ares.dll), and -OutDir. Use the local AI work
directory for output when available. The test extracts current production code;
it verifies actual engine bytes, runs the real compiled x86 assembly bridge,
checks parent/child/sibling/nested/unrelated/self/null/missing-extension cases,
and rejects every single-byte mismatch in each version's two Ares signatures.
It also extracts ordinary cell-entry logic to check that front/body/rear parts
remain solid to outsiders before and after the teleport-only filter. These
checks verify occupation decisions, not full-game map placement or pathfinding.
The bridge is compiled and executed both with /Od and /O2. No game process is
launched, no INI settings or save fields are added.

Game validation still needs a parent with child attachments teleported to clear
ground and back, repeated warps, FLH=0 and nonzero FLH, OccupiesCell=yes/no,
and destinations containing unrelated blockers. Repeat after save/load. Check
that neither parent nor children die from their own overlap and that unrelated
blockers retain their previous behavior.
