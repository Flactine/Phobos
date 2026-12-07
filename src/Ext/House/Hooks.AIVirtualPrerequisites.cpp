#include "Body.h"
#include <Misc/AIProduction.h>
#include <Misc/AITechRoutes.h>
#include <Misc/PlaceBuildingIdentity.h>
#include <BuildingClass.h>
#include <BuildingTypeClass.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>
#include <algorithm>

namespace
{
    bool Refreshing = false;

    struct NativePlanBuffer
    {
        DynamicVectorClass<BaseNodeClass> Nodes;
        ~NativePlanBuffer()
        {
            // The generator uses the game's vector vtable and allocator.
            // Never let the DLL vector destructor free a game allocation.
            if (Nodes.IsAllocated) YRMemory::Deallocate(Nodes.Items);
            Nodes.IsAllocated = false;
            Nodes.Items = nullptr;
        }
    };

    // Match the thiscall ABI: ECX=house, three stack arguments, callee RET 0Ch.
    // Call through the public engine entry so Ares still evaluates its generic
    // and alternative prerequisite lists. Do not replace the Ares entry hook.
    bool __fastcall PlannedPrerequisites(HouseClass* house, void*, TechnoTypeClass* item,
        const DynamicVectorClass<BuildingTypeClass*>* planned, int count)
    {
        const auto& virtuals = HouseExt::Fetch(house)->OwnedLimboDeliveredBuildings;
        AITechRoutes::EnsureSelected(house);
        if (item->WhatAmI() == AbstractType::BuildingType
            && !AITechRoutes::Allows(house, static_cast<BuildingTypeClass*>(item))) return false;
        if (house->IsControlledByHuman() || virtuals.empty())
            return house->AllPrerequisitesAvailable(item, *planned, count);

        DynamicVectorClass<BuildingTypeClass*> available;
        for (int i = 0; i < count; ++i)
            available.AddItem(planned->Items[i]);
        for (auto* building : virtuals)
            if (building && building->Owner == house && building->IsAlive && building->Health > 0
                && std::find(available.begin(), available.end(), building->Type) == available.end())
                available.AddItem(building->Type);
        const bool result = house->AllPrerequisitesAvailable(item, available, available.Count);
        static unsigned reports = 0;
        if (result && available.Count > count && reports++ < 64)
            Debug::Log("[AIProduction] revision=3 phase=virtual-plan-prerequisite house=%d type=%s virtuals=%u pid=%lu tick=%lu\n",
                house->ArrayIndex, item->ID, unsigned(virtuals.size()), GetCurrentProcessId(), GetTickCount());
        return result;
    }
}

// Complete five-byte CALLs to House::AllPrerequisitesAvailable. Only the base
// planner and its three defense-candidate helpers use these wrappers.
DEFINE_FUNCTION_JUMP(CALL, 0x5058E0, PlannedPrerequisites);
DEFINE_FUNCTION_JUMP(CALL, 0x507C4C, PlannedPrerequisites);
DEFINE_FUNCTION_JUMP(CALL, 0x507E3C, PlannedPrerequisites);
DEFINE_FUNCTION_JUMP(CALL, 0x50802C, PlannedPrerequisites);

// Native planner's AIBuildThis load. Hidden forms of a buildable parent are
// placement alternatives, rather than extra independent base-plan orders.
DEFINE_HOOK(0x505576, HouseClass_GenerateAIBuildList_SkipHiddenForms, 0x6)
{
    auto* house = R->EBX<HouseClass*>();
    auto* type = R->ESI<BuildingTypeClass*>();
    AITechRoutes::EnsureSelected(house);
	// The native generator can seed its BuildConst prerequisite anchor only
	// from this candidate set. Keep an owned root even if rebuilding it is denied.
	// All actual order, CanBuild and final dispatch gates still use Allows().
	const bool routeAllowed = AITechRoutes::Allows(house,type)
		|| AITechRoutes::PreservesOwnedPlanningRoot(house,type);
	return !routeAllowed || PlaceBuildingIdentity::IsHiddenAIForm(type,house) ? 0x5056C1 : 0;
}

// GenerateAIBuildList has finished writing BaseNodes. The remaining code only
// frees local vectors. Record even types whose nodes will later be abandoned,
// so gaining an unrelated virtual building cannot resurrect failed old orders.
DEFINE_HOOK(0x505EC2, HouseClass_GenerateAIBuildList_RememberVirtualPlan, 0x6)
{
    auto* house = R->Stack<HouseClass*>(0x44);
    if (Refreshing || house->IsControlledByHuman()) return 0;
    auto* ext = HouseExt::Fetch(house);
    ext->AIVirtualPlanGenerated = true;
    ext->AIVirtualPlanKnownTypes.clear();
    for (const auto& node : house->Base.BaseNodes)
        if (node.BuildingTypeIndex >= 0)
            ext->AIVirtualPlanKnownTypes.push_back(node.BuildingTypeIndex);
    return 0;
}

void AIProduction::RefreshVirtualBuildingPlan(HouseClass* house)
{
    auto* ext = HouseExt::Fetch(house);
    if (house->IsControlledByHuman() || !ext->AIVirtualPlanPending || Refreshing) return;
    ext->AIVirtualPlanPending = false;
    // Scripted campaign/map plans which never used the native generator stay
    // scripted. The next normal native generation already sees owned virtuals.
    if (!ext->AIVirtualPlanGenerated || ext->OwnedLimboDeliveredBuildings.empty()) return;

    NativePlanBuffer storage;
    auto& generated = storage.Nodes;
    generated.Swap(house->Base.BaseNodes);
    Refreshing = true;
    // Verified 5054B0..505F72: writes only BaseNodes; Ares supplies counts and
    // ordering. Its synchronized RNG is used normally, never the local RNG.
    reinterpret_cast<void(__thiscall*)(HouseClass*)>(0x5054B0)(house);
    Refreshing = false;
    generated.Swap(house->Base.BaseNodes); // Restore all existing node state first.

    const int typeCount = BuildingTypeClass::Array.Count;
    std::vector<bool> known(typeCount, false);
    for (int index : ext->AIVirtualPlanKnownTypes)
        if (index >= 0 && index < typeCount) known[index] = true;
    for (const auto& node : house->Base.BaseNodes)
        if (node.BuildingTypeIndex >= 0 && node.BuildingTypeIndex < typeCount)
            known[node.BuildingTypeIndex] = true;

    // Snapshot before adding: keep the native AIBuildCounts multiplicity for
    // newly unlocked types, and subtract already owned instances.
    std::vector<int> owned(typeCount, 0);
    for (const auto& node : generated)
        if (node.BuildingTypeIndex >= 0 && node.BuildingTypeIndex < typeCount && !known[node.BuildingTypeIndex])
            owned[node.BuildingTypeIndex] = house->OwnedBuildingTypes.GetItemCount(node.BuildingTypeIndex);

    auto& nodes = house->Base.BaseNodes;
    int insertion = nodes.Count;
    for (int i = 0; i < nodes.Count; ++i)
        if (nodes.Items[i].BuildingTypeIndex == -2) { insertion = i; break; }
    int added = 0;
    for (const auto& node : generated)
    {
        const int index = node.BuildingTypeIndex;
        if (index < 0 || index >= typeCount || known[index]) continue;
        if (owned[index] > 0) { --owned[index]; continue; }
        if (!nodes.AddItem(node)) continue;
        std::rotate(nodes.begin() + insertion, nodes.end() - 1, nodes.end());
        ++insertion;
        ++added;
        Debug::Log("[AIProduction] revision=3 phase=virtual-plan-added house=%d type=%s pid=%lu tick=%lu\n",
            house->ArrayIndex, BuildingTypeClass::Array.Items[index]->ID, GetCurrentProcessId(), GetTickCount());
    }
    for (const auto& node : generated)
        if (node.BuildingTypeIndex >= 0 && node.BuildingTypeIndex < typeCount && !known[node.BuildingTypeIndex])
        {
            known[node.BuildingTypeIndex] = true;
            ext->AIVirtualPlanKnownTypes.push_back(node.BuildingTypeIndex);
        }
    Debug::Log("[AIProduction] revision=3 phase=virtual-plan-refreshed house=%d added=%d nodes=%d pid=%lu tick=%lu\n",
        house->ArrayIndex, added, nodes.Count, GetCurrentProcessId(), GetTickCount());
}
