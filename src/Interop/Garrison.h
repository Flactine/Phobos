#pragma once
#include <windows.h>
class TechnoClass;
class WeaponTypeClass;

namespace GarrisonInterop
{
inline int RangeBonus(TechnoClass* actor, WeaponTypeClass* weapon)
{
    using Query = int(__cdecl*)(TechnoClass*, WeaponTypeClass*);
    static const auto query = []() -> Query
    {
        const auto module = GetModuleHandleA("Kaleidoscope.dll");
        if (!module) return nullptr;
        auto address = GetProcAddress(module, "Kaleidoscope_GetGarrisonRangeBonus");
        if (!address) address = GetProcAddress(module, "_Kaleidoscope_GetGarrisonRangeBonus");
        return reinterpret_cast<Query>(address);
    }();
    return query ? query(actor, weapon) : 0;
}
}
