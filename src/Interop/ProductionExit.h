#pragma once
#include <windows.h>

class BuildingClass;
class TechnoClass;

namespace ProductionExitInterop
{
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
