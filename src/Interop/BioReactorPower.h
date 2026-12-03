#pragma once
#include <BuildingClass.h>
#include <TechnoTypeClass.h>
#include <windows.h>

namespace BioReactorPowerInterop {
inline void PassengerChanged(TechnoClass* transport, TechnoTypeClass* passenger)
{
    if (!transport || transport->WhatAmI() != AbstractType::Building || !passenger)
        return;
    using Notify = void(__stdcall*)(BuildingClass*, TechnoTypeClass*);
    static const auto notify = []() -> Notify {
        const auto module = GetModuleHandleA("Kaleidoscope.dll");
        return module ? reinterpret_cast<Notify>(GetProcAddress(module, "_Kaleidoscope_BioReactorPassengerChanged@8")) : nullptr;
    }();
    if (notify)
        notify(static_cast<BuildingClass*>(transport), passenger);
}
}