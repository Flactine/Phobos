#pragma once
#include <windows.h>

class BuildingClass;
class TechnoClass;
class TechnoTypeClass;

namespace ProductionExitInterop
{
inline unsigned AirportJumpjetRoute(BuildingClass* producer,const TechnoTypeClass* product)
{
    using Query=unsigned(__stdcall*)(BuildingClass*,const TechnoTypeClass*);
    static const auto query=[]()->Query {auto module=GetModuleHandleW(L"Kaleidoscope.dll");
        return module?reinterpret_cast<Query>(GetProcAddress(module,"_Kaleidoscope_AirportJumpjetRoute@8")):nullptr;}();
    return query?query(producer,product):0;
}
inline bool UsesAirportJumpjetExit(BuildingClass* producer,TechnoClass* product)
{
    using Query=HRESULT(__stdcall*)(BuildingClass*,TechnoClass*);
    static const auto query=[]()->Query {auto module=GetModuleHandleW(L"Kaleidoscope.dll");
        return module?reinterpret_cast<Query>(GetProcAddress(module,"_Kaleidoscope_UsesAirportJumpjetExit@8")):nullptr;}();
    return query && query(producer,product)==S_OK;
}
inline bool UsesMixedInfantryExit(BuildingClass* producer, TechnoClass* product)
{
    using Query = HRESULT(__stdcall*)(BuildingClass*, TechnoClass*);
    static HMODULE observed = nullptr;
    static Query query = nullptr;
    const auto module = GetModuleHandleA("Kaleidoscope.dll");
    if (module != observed)
    {
        observed = module;
        query = module ? reinterpret_cast<Query>(GetProcAddress(module,
            "_Kaleidoscope_UsesMixedInfantryExit@8")) : nullptr;
    }
    return query && query(producer, product) == S_OK;
}
}
