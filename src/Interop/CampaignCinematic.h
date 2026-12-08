#pragma once
#include <windows.h>

namespace CampaignCinematicInterop
{
    inline bool HideHud()
    {
        using Query = unsigned(__stdcall*)();
        static const auto query = []() -> Query {
            const auto module = GetModuleHandleW(L"Kaleidoscope.dll");
            return module ? reinterpret_cast<Query>(GetProcAddress(module, "_Kaleidoscope_Cinematic_HideHud@0")) : nullptr;
        }();
        return query && query();
    }

    inline bool ShowSubtitle(const char* label)
    {
        using Show = unsigned(__stdcall*)(const char*);
        static const auto show = []() -> Show {
            const auto module = GetModuleHandleW(L"Kaleidoscope.dll");
            return module ? reinterpret_cast<Show>(GetProcAddress(module, "_Kaleidoscope_Cinematic_ShowSubtitle@4")) : nullptr;
        }();
        return show && show(label);
    }
}
