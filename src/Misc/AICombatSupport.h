#pragma once

class CCINIClass;
class TechnoClass;
class TeamClass;
class PhobosStreamReader;
class PhobosStreamWriter;

class AICombatSupport final
{
public:
	static void LoadRules(CCINIClass* ini);
	static void ObserveDamage(TechnoClass* victim, TechnoClass* attacker, int damage);
	static void Tick();
	static bool OwnsTeam(TeamClass* team);
	static bool UpdateTeam(TeamClass* team);
	static bool HoldingTeam(TeamClass* team);
	static void AfterLoad();
	static void PointerGotInvalid(void* object, bool removed);
	static void Clear();
	static bool SaveGlobals(PhobosStreamWriter& stream);
	static bool LoadGlobals(PhobosStreamReader& stream);
};
