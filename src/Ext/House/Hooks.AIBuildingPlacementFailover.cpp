#include "Body.h"
#include <Ext/Rules/Body.h>
#include <Ext/BuildingType/Body.h>
#include <BuildingClass.h>
#include <FactoryClass.h>
#include <MapClass.h>
#include <Utilities/Debug.h>
#include <algorithm>
#include <cmath>

namespace {
BaseNodeClass* ProductNode(HouseClass* house, BuildingClass* product) {
    // Same lookup as native KickOutUnit 444F62, ArrayIndex, not the first node.
    return product ? reinterpret_cast<BaseNodeClass*(__thiscall*)(BaseClass*, int)>(0x42EB20)
        (&house->Base, product->Type->ArrayIndex) : nullptr;
}
bool FailureEnabled(HouseClass* house) {
    return house && !house->IsControlledByHuman() && RulesExt::Global()->AIBuildingPlacementFailureLimit > 0;
}
void RemoveNode(HouseClass* house, BaseNodeClass* node) {
    auto& nodes = house->Base.BaseNodes;
    for (int i = 0; i < nodes.Count; ++i)
        if (&nodes.Items[i] == node) {
            static unsigned reports = 0;
            if (reports++ < 32)
                Debug::Log("[AIProduction] revision=2 phase=placement-abandoned house=%d type=%d attempts=%d pid=%lu tick=%lu\n",
                    house->ArrayIndex, node->BuildingTypeIndex, node->Attempts, GetCurrentProcessId(), GetTickCount());
            nodes.RemoveItem(i); return;
        }
}
bool FallbackEnabled(HouseClass* house) {
    return house && !house->IsControlledByHuman() && RulesExt::Global()->AIPlacementFallbackSearch;
}
bool CanPlaceAt(HouseClass* house, BuildingTypeClass* type, CellStruct cell,
    int spacing, int level, int width, int height) {
    RectangleStruct rect {cell.X - spacing, cell.Y - spacing, width + 2 * spacing, height + 2 * spacing};
    using Buildable = bool(__thiscall*)(MapClass*, RectangleStruct*, int);
    using Spacer = bool(__thiscall*)(HouseClass*, BuildingTypeClass*, CellStruct*);
    // Exact native GetCoordFromBaseCenter acceptance sequence 5069CD..506A38.
    // 50B750 is NOT this function: it is a bare RET in another function and
    // cannot pop these two arguments. IsBaseSpacer starts at 50B760 (RET 8).
    if (!reinterpret_cast<Buildable>(0x586780)(&MapClass::Instance, &rect, house->ArrayIndex)
        || !type->CanCreateHere(cell, house)) return false;
    const auto* target = MapClass::Instance.TryGetCellAt(cell);
    return target && std::abs(level - int(target->Level)) < 3
        && reinterpret_cast<Spacer>(0x50B760)(house, type, &cell);
}
bool FindFallback(BuildingClass* builder, BuildingTypeClass* type, CellStruct& out) {
    auto* house = builder->Owner;
    if (!FallbackEnabled(house) || !type || type->Naval || type->PowersUpBuilding[0]
        || !BuildingTypeExt::Fetch(type)->PowersUp_Buildings.empty()) return false;
    auto center = house->Base.Center;
    if (center == CellStruct::Empty) center = builder->GetMapCoords();
    const auto* centerCell = MapClass::Instance.TryGetCellAt(center);
    if (!centerCell) return false;
    const int width = type->GetFoundationWidth(), height = type->GetFoundationHeight(false);
    const int spacing = RulesClass::Instance->AIBaseSpacing + int(type->ProtectWithWall || type->WantsExtraSpace);
    const int radius = Math::clamp(RulesExt::Global()->AIPlacementFallbackSearchRadius.Get(), 1, 32);
    for (int pass = 0; pass < (spacing == 0 ? 1 : 2); ++pass)
        for (int r = 0; r <= radius; ++r)
            for (int side = 0; side < (r ? 4 : 1); ++side)
                for (int k = 0; k < (r ? 2 * r : 1); ++k) {
                    const int dx = !r ? 0 : side == 0 ? -r + k : side == 1 ? r : side == 2 ? r - k : -r;
                    const int dy = !r ? 0 : side == 0 ? -r : side == 1 ? -r + k : side == 2 ? r : r - k;
                    const CellStruct cell {short(center.X + dx), short(center.Y + dy)};
                    if (CanPlaceAt(house, type, cell, pass ? 0 : spacing, centerCell->Level, width, height)) {
                        out = cell; return true;
                    }
                }
    return false;
}
void StoreFallback(REGISTERS* R, const CellStruct& cell) {
    // Native local var_114 is at current ESP+2C. Keep full 32-bit leptons.
    auto& coord = R->ref_Stack<CoordStruct>(0x2C);
    coord = CellClass::Cell2Coord(cell);
    R->EAX(coord.X); R->EBP(coord.Y);
}
}

// Replay complete MOV EDX,[EDI] / MOV ECX,EDI / CALL [EDX+2C] (7 bytes).
DEFINE_HOOK(0x4501FF, BuildingClass_UpdateFactory_FailedPlacement, 0x7)
{
    auto* builder = R->ESI<BuildingClass*>();
    auto* house = builder->Owner;
    if (FailureEnabled(house))
        if (auto* node = ProductNode(house, abstract_cast<BuildingClass*>(R->EDI<TechnoClass*>()));
            node && house->Base.FailedToPlaceNode(node) > RulesExt::Global()->AIBuildingPlacementFailureLimit)
            RemoveNode(house, node);
    return 0; // Native AbandonProduction + virtual destruction owns cleanup.
}

// Native MOV EAX,[RulesClass::Instance], before any x87 timer calculation.
DEFINE_HOOK(0x4501CB, BuildingClass_UpdateFactory_BusyPlacement, 0x5)
{
    auto* builder = R->ESI<BuildingClass*>();
    auto* house = builder->Owner;
    if (!FailureEnabled(house)) return 0;
    auto* product = abstract_cast<BuildingClass*>(R->EDI<TechnoClass*>());
    // Kaleidoscope's accepted construction site returns Busy while already on
    // the map. It is not a failed placement; never abandon that live site.
    if (!product || !product->InLimbo) return 0;
    // Native FlushForPlacement==1 already incremented Attempts at 445244.
    // Counting here again both halves the limit and can hit a different node
    // after native code has removed the old node. Only observe the saved count.
    if (auto* node = ProductNode(house, product);
        node && node->Attempts > RulesExt::Global()->AIBuildingPlacementFailureLimit) {
        RemoveNode(house, node);
        return 0x450226;
    }
    return 0;
}

// MOV EDX,[ESP+1C] / MOV AL,[EDX+E88] are 10 complete bytes. This path
// starts before native failure/upgrade cleanup; failed/disabled replay it.
DEFINE_HOOK(0x445614, BuildingClass_KickOutUnit_PlacementFallback_Search, 0xA)
{
    CellStruct cell;
    if (!FindFallback(R->ESI<BuildingClass*>(), R->Stack<BuildingTypeClass*>(0x1C), cell)) return 0;
    StoreFallback(R, cell);
    return 0x445151; // Node reload/writeback starts here, NOT at 445150.
}

// Hook the MOV EAX,[CoordStruct::Empty.Z] / TEST EAX,EAX before the JE,
// leaving the native relative branch in place on failure/disabled paths.
DEFINE_HOOK(0x44501E, BuildingClass_KickOutUnit_PlacementFallback_Rescan, 0x7)
{
    if (CoordStruct::Empty.Z != 0) return 0;
    CellStruct cell;
    if (!FindFallback(R->ESI<BuildingClass*>(), R->Stack<BuildingTypeClass*>(0x1C), cell)) return 0;
    StoreFallback(R, cell);
    return 0x445151;
}
