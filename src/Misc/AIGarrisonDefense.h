#pragma once
class CCINIClass;
class HouseClass;
class BuildingClass;
class BuildingTypeClass;
class TechnoClass;
class TechnoTypeClass;
class FootClass;
class PhobosStreamReader;
class PhobosStreamWriter;

// Simulation-only staffing reservations. Native factories own payment/products;
// native Capture/Enter missions own movement and admission.
class AIGarrisonDefense final
{
public:
    static void LoadRules(CCINIClass* ini);
    static void Clear();
    static void Tick();
    static bool CanStartBuilding(HouseClass* house, BuildingTypeClass* type);
    static TechnoTypeClass* ChooseProduction(BuildingClass* producer, TechnoTypeClass* ordinary);
    static void OnExit(BuildingClass* producer, FootClass* product);
    static bool Reserved(FootClass* unit);
    static void ObserveDamage(TechnoClass* target, TechnoClass* attacker, int damage);
    static void PointerGotInvalid(void* pointer, bool removed);
    static bool SaveGlobals(PhobosStreamWriter& stream);
    static bool LoadGlobals(PhobosStreamReader& stream);
};
