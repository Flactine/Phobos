#include <UnitClass.h>
#include <BuildingClass.h>
#include <HouseClass.h>
#include <Ext/BuildingType/Body.h>
#include <Utilities/Macro.h>

namespace
{
    // Only the wounded, idle, AI-owned Unit::Update call below opts into this
    // filter. Other callers (including explicit/script repair) stay native.
    unsigned AutomaticRepairDepth = 0;
    BuildingClass* __fastcall FindAutomaticRepair(HouseClass* house, UnitClass* unit)
    {
        struct Scope
        {
            Scope() { ++AutomaticRepairDepth; }
            ~Scope() { --AutomaticRepairDepth; }
        } scope;
        return reinterpret_cast<BuildingClass*(__fastcall*)(HouseClass*, UnitClass*)>(0x455DD0)(house, unit);
    }
}

// ECX=owner House, EDX=wounded Unit. CALL has no stack arguments or cleanup.
// The native 16-frame cadence, Guard/AreaGuard and human/harvester gates precede it.
DEFINE_FUNCTION_JUMP(CALL, 0x7367AC, FindAutomaticRepair);

// Native QueryCanEnter succeeded. ESI=candidate Building, EDI=Unit. Full ADD
// EDI,9Ch (six bytes). Rejected candidates continue the ORIGINAL search loop;
// do not reject only its final nearest result and overlook allowed alternatives.
DEFINE_HOOK(0x455E5D, BuildingClass_AutomaticRepairFacility, 0x6)
{
    if (AutomaticRepairDepth)
    {
        const auto* facility = R->ESI<BuildingClass*>();
        if (!BuildingTypeExt::Fetch(facility->Type)->AI_AutoRepair)
            return 0x455EDE;
    }
    return 0;
}
