# PlaceBuilding.CountAsMain

Default yes on the Extra main type; registers the listed land/water forms as additional prerequisite/AI identities. A form keeps its own identity and may satisfy several mains. Build adjacency matrices only after rules parsing or lazily after load; deduplicate land/water, shared, nested and cyclic references. No per-frame world scan.

Only native ActiveBuildingTypes counter mutations add aliases. Native Counter total, OwnedBuildingTypes and FactoryProducedBuildingTypes remain physical/independent, preserving BuildLimit/BuildLimitGroup. Save/load retains the native alias counters; no second addition during loading. Bind counter addresses at existing House constructor/load callbacks; unbind at destruction and clear on scenario teardown. A disabled main contributes no mapping.

Reviewed native1.001: successful Counter::Increment49FA54/Decrement49FAC4 are after committed item/Total writes, with ESI=this/EBX=index/ECX=Items. Five overwritten bytes are POP ESI; MOV EAX,[ECX+EBX*4]; POP EBX. EnsureItem may move Items when adding a higher-index main; refresh ECX before native replay. RET4 stays native. Failed native allocation tails never reach these hooks.

Base::GetBuildingForNode42E8C4 covers CMP[EBX+520h],EBP and JNE, eight bytes. A matching identity continues42E8CC only after native coordinate and owner checks; nonmatches replay upgrade fallback. House::FindBuildingOfType4FD06D covers PUSH EAX/LEA ECX,[EBX+5500h], seven bytes. A live alias may bypass the owned-count call by continuing4FD079 without pushing its argument; this is stack-equivalent to native RET4. The six-byte type comparison at4FD0C5 selects4FD0CB or4FD0F2 while preserving limbo/sector filters. No owned-count mutation is used to bypass the existence gate.

Local Antares src/Enum/Prerequisites.cpp HouseOwnsSpecific reads ActiveBuildingTypes. RequirementsMet uses that path for Prerequisite.Negative and PrerequisiteOverride; normal/generic prerequisite main lists also reach it. Existing Phobos AITrigger support reads the same active counter. Generic-prerequisite Alternates that use CountOwnedNow for arbitrary technos retain their original independent owned-count path; this feature does not change all owned-count consumers into prerequisite tests.

The sidebar uses the logical main counter directly for enabled mains, avoiding a second summation of already-aliased lists. Placement eligibility, main production costs, actual form properties and existing AI upgrade/sector/coordinate checks remain on their original paths. The feature does not change AI placement into directional form selection.

The serialized building-type switch changes the extension layout. VERSION_EX_PATCH is6 so saves with the previous native Phobos signature are rejected instead of reading the shifted fields. Use one matching DLL for save/load; no migration of old saves is provided.

Build/ABI and actual published hook inventories must be checked before delivery. No independent regression suite is needed. Developer verifies prerequisite/negative/override lists, AI conditions and base nodes, capture/destruction/selling, shared forms, disabled tags and save/load in game.
