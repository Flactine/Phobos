#pragma once
#include <HouseClass.h>
#include <BuildingTypeClass.h>
#include <Windows.h>
#include <vector>
namespace ConstructionPlacement {
inline unsigned PreviewDepth = 0;
// Preserve the actual cursor placement context while a visual overlay asks
// the native placement checker about other locations.
class PreviewScope {
    std::vector<CellStruct> Cells;
    int Distance;
    bool Skip,Build,Exist,Mouse;
    CellClass* Cell;
    BuildingTypeClass* Type;
public:
    PreviewScope();
    ~PreviewScope();
    PreviewScope(const PreviewScope&)=delete;
    PreviewScope& operator=(const PreviewScope&)=delete;
};
inline unsigned Policy(const HouseClass* owner,const BuildingTypeClass* type) {
    using QueryType=unsigned(__stdcall*)(const HouseClass*,const BuildingTypeClass*);
    static QueryType queryType=[](){
        auto module=GetModuleHandleW(L"Kaleidoscope.dll");
        return module?reinterpret_cast<QueryType>(GetProcAddress(module,"_Kaleidoscope_ConstructionPlacementPolicyForType@8")):nullptr;
    }();
    if(queryType)return queryType(owner,type);
    using Query=unsigned(__stdcall*)(const HouseClass*);
    static Query query=[](){
        auto module=GetModuleHandleW(L"Kaleidoscope.dll");
        return module?reinterpret_cast<Query>(GetProcAddress(module,"_Kaleidoscope_ConstructionPlacementPolicy@4")):nullptr;
    }();
    return query?query(owner):0;
}
}
