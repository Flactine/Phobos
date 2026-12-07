#pragma once
struct AIProductionOffer;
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
    // Role index: 0=air, 1=infantry, 2=armor. False preserves native values.
    static bool UsesPlanValues(HouseClass* house, BuildingTypeClass* type);
    static bool DefenseTypeValue(HouseClass* house, BuildingTypeClass* type, int role, int& value);
    static bool DefenseValue(BuildingClass* building, int role, int& value);
    static TechnoTypeClass* ChooseProduction(BuildingClass* producer, TechnoTypeClass* ordinary);
    static bool ProposeProduction(BuildingClass* producer, TechnoTypeClass* ordinary, AIProductionOffer& offer);
    static unsigned long long CommitProduction(const AIProductionOffer& offer);
    static void AcceptOrdinaryTurn(BuildingClass* producer);
    static void OnExit(BuildingClass* producer, FootClass* product);
    static bool Reserved(FootClass* unit);
    static void ObserveDamage(TechnoClass* target, TechnoClass* attacker, int damage);
    static void PointerGotInvalid(void* pointer, bool removed);
    static bool SaveGlobals(PhobosStreamWriter& stream);
    static bool LoadGlobals(PhobosStreamReader& stream);
};
