#pragma once
#include <GeneralStructures.h>
struct AIProductionOffer;
class CCINIClass;
class HouseClass;
class BuildingClass;
class BuildingTypeClass;
class TechnoTypeClass;
class FootClass;
class AITriggerTypeClass;
class PhobosStreamReader;
class PhobosStreamWriter;
class AIMapAdaptation final
{
public:
    static void LoadRules(CCINIClass* ini);
    static void Clear();
    static void Tick();
    static bool AdjustsWeights(HouseClass* house);
    static int Weight(HouseClass* house,AITriggerTypeClass* trigger,int nativeWeight);
    static bool ReserveSpace(HouseClass* house);
    static void NoteSpacePressure(HouseClass* house);
    static bool HasSite(HouseClass* house,BuildingTypeClass* type);
    static void ReserveSite(HouseClass* house,BuildingTypeClass* type,const CellStruct& at);
    static void ResetSites(HouseClass* house);
    static bool AllowsSite(HouseClass* house,BuildingTypeClass* type,const CellStruct& at,bool reserving=false);
    static bool RepairReserved(FootClass* unit);
    static bool ChooseProduction(BuildingClass* producer,TechnoTypeClass*& candidate);
    static bool ProposeProduction(BuildingClass* producer, AIProductionOffer& offer);
    static unsigned long long CommitProduction(const AIProductionOffer& offer);
    static void OnExit(BuildingClass* producer,FootClass* product);
    static bool PaidPlacementExpired(HouseClass* house,unsigned product,bool defense);
    static void DeferPaid(HouseClass* house,int type);
    static bool PaidDeferred(HouseClass* house,int type);
    static void PointerGotInvalid(void* pointer,bool removed);
    static bool SaveGlobals(PhobosStreamWriter& stream);
    static bool LoadGlobals(PhobosStreamReader& stream);
};
