#pragma once

class CCINIClass;
class HouseClass;
class BuildingTypeClass;
class PhobosStreamReader;
class PhobosStreamWriter;

class AITechRoutes final
{
public:
    static void LoadRules(CCINIClass* ini);
    // Only simulation-owned entry points may draw the synchronized RNG.
    static void EnsureSelected(HouseClass* house);
    // Pure qualification queries: never select a route or draw random numbers.
    static bool Allows(HouseClass* house, const BuildingTypeClass* type);
    static bool Matches(HouseClass* house, const char* route);
    static bool Registered(const char* route);
    static void Clear();
    static bool LoadGlobals(PhobosStreamReader& stream);
    static bool SaveGlobals(PhobosStreamWriter& stream);
};
