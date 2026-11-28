#pragma once
#include <windows.h>
class FootClass;

namespace CarryallInterop
{
inline double SpeedRate(FootClass* unit)
{
    using Query = double(__cdecl*)(FootClass*);
    static const auto query = []() -> Query
    {
        const auto module = GetModuleHandleA("Kaleidoscope.dll");
        if (!module) return nullptr;
        auto address = GetProcAddress(module, "Kaleidoscope_GetCarryallSpeedRate");
        if (!address) address = GetProcAddress(module, "_Kaleidoscope_GetCarryallSpeedRate");
        return reinterpret_cast<Query>(address);
    }();
    return query ? query(unit) : 1.0;
}
}
