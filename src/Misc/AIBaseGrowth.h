#pragma once
#include <GeneralStructures.h>
struct AIProductionOffer;
class CCINIClass;
class HouseClass;
class FootClass;
class UnitClass;
class BuildingClass;
class BuildingTypeClass;
class TechnoTypeClass;
class PhobosStreamReader;
class PhobosStreamWriter;
class TeamClass;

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
    static bool HoldDeploymentTeam(TeamClass* team);
    static bool ChooseProduction(BuildingClass* producer,TechnoTypeClass*& candidate);
    static bool ProposeProduction(BuildingClass* producer, AIProductionOffer& offer);
    static unsigned long long CommitProduction(const AIProductionOffer& offer);
    static BuildingClass* ForwardYard(HouseClass*);
    static void GuardForwardYard(FootClass*);
    static bool IsCaptureAnchor(BuildingClass*);
    static void OnForwardCapture(HouseClass*, BuildingClass*);
    static void OnExit(BuildingClass* producer,FootClass* product);
    static bool OnDeployed(UnitClass* unit,BuildingClass* yard);
    static bool PreferredSite(HouseClass* house,BuildingTypeClass* type,CellStruct& origin,CellStruct& at);
    static void RecordSite(HouseClass* house,BuildingTypeClass* type,const CellStruct& at);
    static int PlacementLevel(HouseClass* house,const CellStruct& cell,int original);
    static void PointerGotInvalid(void* pointer,bool removed);
    static bool SaveGlobals(PhobosStreamWriter& stream);
    static bool LoadGlobals(PhobosStreamReader& stream);
};
