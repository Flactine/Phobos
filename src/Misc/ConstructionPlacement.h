#pragma once
#include <HouseClass.h>
#include <Windows.h>
namespace ConstructionPlacement {
inline unsigned Policy(const HouseClass* owner) {
    using Query=unsigned(__stdcall*)(const HouseClass*);
    static Query query=[](){
        auto module=GetModuleHandleW(L"Kaleidoscope.dll");
        return module?reinterpret_cast<Query>(GetProcAddress(module,"_Kaleidoscope_ConstructionPlacementPolicy@4")):nullptr;
    }();
    return query?query(owner):0;
}
}
