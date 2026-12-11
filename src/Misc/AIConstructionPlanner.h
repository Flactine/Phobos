#pragma once
#include <GeneralStructures.h>
#include <array>
class HouseClass;
class BuildingTypeClass;
class BaseNodeClass;
namespace AIConstructionPlanner {
enum class SiteResult { Native, Pending, Found, Deferred };
// Derived search cursors contain no game pointers and are rebuilt on load.
struct Search {
    int Type=-1, Stage=0, Anchor=0, Offset=0, Radius=0, Ring=0, Checked=0;
    int Buildings=-1, Boundary=-1;
    CellStruct Center=CellStruct::Empty;
    CellStruct RetryCell=CellStruct::Empty;
    int RetryFrame=0;
    SiteResult Result=SiteResult::Native;
    bool LocalOnly=false;
    int OreScan=0, OreCandidate=0, FirstLegal=-1, BestDistance=0x7FFFFFFF, BestSpacing=0;
    CellStruct BestCell=CellStruct::Empty;
    std::array<CellStruct,64> Ore{};
};
bool Enabled(HouseClass* house);
bool Manages(HouseClass* house,BuildingTypeClass* type);
bool Searching(HouseClass* house,int type);
bool DefenseSiteReady(HouseClass*, BuildingTypeClass*, CellStruct, bool allowClearance = false);
bool RelocateDefense(HouseClass*, BuildingTypeClass*, CellStruct anchor, int attempt, CellStruct& out);
bool PrerequisitesReady(HouseClass* house,BuildingTypeClass* type);
bool Deferred(HouseClass* house,int type);
void Defer(HouseClass* house,int type,const char* reason,CellStruct retry=CellStruct::Empty);
BaseNodeClass* Select(HouseClass* house,bool(*eligible)(HouseClass*,int));
SiteResult FindSite(HouseClass* house,BuildingTypeClass* type,CellStruct& result);
// Ares-owned cell lists remain the authority for custom footprints.
bool IsAreaFree(HouseClass*,BuildingTypeClass*,CellStruct,int spacing=0,bool bib=false);
bool Overlaps(BuildingTypeClass*,CellStruct,BuildingTypeClass*,CellStruct,bool bib=false);
bool ContainsCell(BuildingTypeClass*,CellStruct,CellStruct);
bool OverlapsRect(BuildingTypeClass*,CellStruct,const RectangleStruct&);
void ResetFootprints();
void ReportConfig();
}
