#pragma once
class CCINIClass;
class InfantryClass;
class PhobosStreamReader;
class PhobosStreamWriter;

// Optional automatic combat behavior. Explicit script action 9 stays native.
class AICombatDeploy final
{
public:
	static void Update(InfantryClass* unit);
	static void LoadRules(CCINIClass* ini);
	static void AfterLoad();
	static void Clear();
	static void PointerGotInvalid(void* object, bool removed);
	static bool SaveGlobals(PhobosStreamWriter& stream);
	static bool LoadGlobals(PhobosStreamReader& stream);
};
