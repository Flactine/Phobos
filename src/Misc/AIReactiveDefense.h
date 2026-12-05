#pragma once
#include <GeneralStructures.h>
class CCINIClass;class HouseClass;class BuildingClass;class BuildingTypeClass;
class TechnoClass;class FactoryClass;class PhobosStreamReader;class PhobosStreamWriter;
class AIReactiveDefense final {
public:
 static void LoadRules(CCINIClass*);
 static void Tick();
 static void ObserveDamage(TechnoClass*,TechnoClass*,int);
 static bool AllowsSite(HouseClass*,BuildingTypeClass*,const CellStruct&);
 static bool OwnsFactory(FactoryClass*);
 static void PointerGotInvalid(void*,bool);
 static void Clear();
 static bool SaveGlobals(PhobosStreamWriter&);
 static bool LoadGlobals(PhobosStreamReader&);
};
