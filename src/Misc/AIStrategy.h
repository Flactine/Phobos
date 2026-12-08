#pragma once
class CCINIClass;
class HouseClass;
class TechnoClass;
class TeamClass;
class FootClass;
class BuildingClass;
class AbstractClass;
class PhobosStreamReader;
class PhobosStreamWriter;

class AIStrategy final
{
  public:
	static void LoadRules(CCINIClass*);
	static bool BarracksFirst(HouseClass*);
	static bool ForwardBases(HouseClass*);
	static bool CaptureBases(HouseClass*);
	static void Tick();
	static void Damage(TechnoClass*, TechnoClass*, int);
	static bool Mobilized(TeamClass*);
	static void ReviewTeam(TeamClass*);
	static void Raid(TeamClass*, bool capture);
	static void Rescue(TeamClass*, TechnoClass*);
	static AbstractClass* ResolveTarget(TechnoClass*, AbstractClass*);
	static bool Detouring(FootClass*);
	static void Clear();
	static void PointerGotInvalid(void*, bool);
	static bool SaveGlobals(PhobosStreamWriter&);
	static bool LoadGlobals(PhobosStreamReader&);
};
