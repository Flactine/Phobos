#pragma once
#include <GeneralStructures.h>
class CCINIClass;
class HouseClass;
class FootClass;
class UnitClass;
class BuildingClass;
class BuildingTypeClass;
class TechnoTypeClass;
class PhobosStreamReader;
class PhobosStreamWriter;

class AIBaseGrowth final
{
public:
    static void LoadRules(CCINIClass* ini);
    static void Clear();
    static void Tick();
    static bool Refill(HouseClass* house);
    static void NoLocalSpace(HouseClass* house,BuildingTypeClass* type);
    static void SiteRecovered(HouseClass* house,BuildingTypeClass* type);
    static bool Reserved(FootClass* unit);
    static bool ChooseProduction(BuildingClass* producer,TechnoTypeClass*& candidate);
    static void OnExit(BuildingClass* producer,FootClass* product);
    static bool OnDeployed(UnitClass* unit,BuildingClass* yard);
    static int PlacementLevel(HouseClass* house,const CellStruct& cell,int original);
    static void PointerGotInvalid(void* pointer,bool removed);
    static bool SaveGlobals(PhobosStreamWriter& stream);
    static bool LoadGlobals(PhobosStreamReader& stream);
};
