#pragma once

#include <GeneralStructures.h>

class CCINIClass;
class HouseClass;
class PhobosStreamReader;
class PhobosStreamWriter;

// Read-only observation using the shared registry's task identities. No orders,
// billing, qualification overrides or simulation RNG calls are permitted here.
class AITaskObserver final
{
public:
	static void LoadRules(CCINIClass* ini);
	static void Tick();
	static void ExpansionEvent(HouseClass* owner, const char* phase,
		const char* type, const CellStruct& cell, const char* reason);
	static void PointerGotInvalid(void* object, bool removed);
	static void AfterLoad();
	static void Clear();
	static bool LoadGlobals(PhobosStreamReader& stream);
	static bool SaveGlobals(PhobosStreamWriter& stream);
};
