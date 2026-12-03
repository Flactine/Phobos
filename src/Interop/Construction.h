#pragma once
#include <windows.h>
#include <GeneralStructures.h>
class FactoryClass;
class HouseClass;
namespace ConstructionInterop
{
inline bool NodeReserved(const HouseClass* owner,int type,const CellStruct& cell)
{
    using Query=unsigned(__stdcall*)(const HouseClass*,int,const CellStruct*);
    static const auto query=[]() -> Query {
        const auto module=GetModuleHandleW(L"Kaleidoscope.dll");
        return module?reinterpret_cast<Query>(GetProcAddress(module,"_Kaleidoscope_ConstructionNodeReserved@12")):nullptr;
    }();
    return query && query(owner,type,&cell)!=0;
}
inline unsigned FactoryState(FactoryClass* factory)
{
    using Query=unsigned(__stdcall*)(FactoryClass*);
    static const auto query=[]() -> Query {
        const auto module=GetModuleHandleW(L"Kaleidoscope.dll");
        return module?reinterpret_cast<Query>(GetProcAddress(module,"_Kaleidoscope_ConstructionFactoryState@4")):nullptr;
    }();
    return query?query(factory):0;
}
}
