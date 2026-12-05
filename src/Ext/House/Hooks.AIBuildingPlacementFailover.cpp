#include <Misc/AIReactiveDefense.h>
#include "Body.h"
#include <Ext/Rules/Body.h>
#include <Ext/BuildingType/Body.h>
#include <BuildingClass.h>
#include <FactoryClass.h>
#include <MapClass.h>
#include <Unsorted.h>
#include <Utilities/Debug.h>
#include <Misc/AIProduction.h>
#include <Misc/AIConstructionPlanner.h>
#include <Misc/AIMapAdaptation.h>
#include <Interop/Construction.h>
#include <map>
#include <algorithm>
#include <cmath>

void AIProduction::TracePlacement(BuildingClass* builder, BuildingClass* product,
    const BaseNodeClass* node, const CellStruct& cell, const char* phase) {
    if (!builder || !product || builder->Owner->IsControlledByHuman()) return;
    // Only real placement attempts, capped for the process; no per-frame scan.
    static unsigned normal=0, failures=0;
    static std::map<unsigned,unsigned> busy;
    const bool waiting=strcmp(phase,"factory-busy")==0;
    const bool critical=strstr(phase,"fail") || strstr(phase,"retry") || strstr(phase,"abandon") || strstr(phase,"defer") || strstr(phase,"timeout");
    if(waiting && busy[product->UniqueID]++>=2)return;
    if(critical) {if(failures++>=256)return;}else if(normal++>=512)return;
    if(busy.size()>128)busy.erase(busy.begin());
    auto* house = builder->Owner;
    int nodeIndex = -1;
    const auto& nodes = house->Base.BaseNodes;
    for (int i = 0; node && i < nodes.Count; ++i)
        if (&nodes.Items[i] == node) { nodeIndex = i; break; }
    Debug::Log("[AIProduction] revision=4 phase=%s house=%d product=%d type=%s builder=%d cell=%d,%d node=%d nodes=%d placed=%d attempts=%d limbo=%d frame=%d pid=%lu tick=%lu\n",
        phase, house->ArrayIndex, product->UniqueID, product->Type->ID, builder->UniqueID,
        int(cell.X), int(cell.Y), nodeIndex, nodes.Count,
        nodeIndex >= 0 ? int(node->Placed) : -1, nodeIndex >= 0 ? node->Attempts : -1,
        int(product->InLimbo), Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
}

namespace {
bool FailureEnabled(HouseClass* house) {
    return house && !house->IsControlledByHuman() && RulesExt::Global()->AIBuildingPlacementFailureLimit > 0;
}
DWORD FailedSearch(REGISTERS* R) {
    auto* builder = R->ESI<BuildingClass*>();
    auto* house = builder->Owner;
    if (!FailureEnabled(house)) return 0;
    auto* node = R->Stack<BaseNodeClass*>(0x14);
    // The exact node is still live here. After KickOutUnit returns it may
    // already be removed, and a lookup by type can resolve the NEXT refinery.
    for (const auto& live : house->Base.BaseNodes)
        if (&live == node) {
            R->EBX(node);
            return 0x4454E6; // Native failure setup, then unified handling below.
        }
    return 0;
}
bool FallbackEnabled(HouseClass* house) {
    return house && !house->IsControlledByHuman() && RulesExt::Global()->AIPlacementFallbackSearch;
}
bool CanPlaceAt(HouseClass* house, BuildingTypeClass* type, CellStruct cell,
    int spacing, int level, int width, int height) {
    if(cell==CellStruct::Empty || !MapClass::Instance.IsWithinUsableArea(cell,false))return false;
    if(!AIReactiveDefense::AllowsSite(house,type,cell))return false;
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
bool FindFallback(BuildingClass* builder, BuildingTypeClass* type, CellStruct& out,
    AIConstructionPlanner::SiteResult* adaptive=nullptr) {
    auto* house = builder->Owner;
    const auto status=AIConstructionPlanner::FindSite(house,type,out);
    if(adaptive)*adaptive=status;
    if(status==AIConstructionPlanner::SiteResult::Found)return true;
    if(status!=AIConstructionPlanner::SiteResult::Native)return false;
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
DWORD AdaptiveResult(REGISTERS* R,AIConstructionPlanner::SiteResult result) {
    using Result=AIConstructionPlanner::SiteResult;
    if(result!=Result::Pending && result!=Result::Deferred)return 0;
    auto* builder=R->ESI<BuildingClass*>();
    auto* product=R->EDI<BuildingClass*>();
    auto* house=builder->Owner;
    if(result==Result::Pending) {
        if(builder->Factory && builder->Factory->Object==product)
            house->ProducingBuildingTypeIndex=product->Type->ArrayIndex;
        return 0x4452C5; // Busy: resumable search, no failure increment.
    }
    const auto* node=R->Stack<BaseNodeClass*>(0x14);
    for(auto& live:house->Base.BaseNodes)if(&live==node) {
        if(AIMapAdaptation::PaidDeferred(house,product->Type->ArrayIndex))AIMapAdaptation::DeferPaid(house,live.BuildingTypeIndex);
        if(live.BuildingTypeIndex!=product->Type->ArrayIndex)
            AIConstructionPlanner::Defer(house,live.BuildingTypeIndex,"variant-demand-deferred",live.MapCoords);
        live.MapCoords=CellStruct::Empty;live.Attempts=0;break;
    }
    // Native factory cancellation refunds once. Preserve the demand node;
    // the planner will review it after its cooldown or a layout change.
    return 0x445696;
}
}

unsigned long AIProduction::PrepareBuildingPlacement(REGISTERS* R) {
    auto* builder=R->ESI<BuildingClass*>();
    if(builder->Owner->IsControlledByHuman())return 0;
    auto* type=R->EDI<BuildingClass*>()->Type;
    if(type->PowersUpBuilding[0] || !BuildingTypeExt::Fetch(type)->PowersUp_Buildings.empty()
        || type->Wall || type->ToOverlay)return 0;
    const auto cell=R->EDX<CellStruct>();
    auto* product=R->EDI<BuildingClass*>();
    auto* defense=HouseExt::Fetch(builder->Owner)->AIDefenseFactory;
    const bool defenseProduct=defense && defense->Object==product;
    auto* factory=defenseProduct?defense:builder->Factory;
    if(product->InLimbo && AIConstructionPlanner::Manages(builder->Owner,type)
        && ConstructionInterop::FactoryState(factory)!=2
        && AIMapAdaptation::PaidPlacementExpired(builder->Owner,product->UniqueID,defenseProduct)) {
        AIMapAdaptation::DeferPaid(builder->Owner,type->ArrayIndex);
        AIConstructionPlanner::Defer(builder->Owner,type->ArrayIndex,"paid-placement-timeout");
        TracePlacement(builder,product,R->Stack<BaseNodeClass*>(0x14),cell,"paid-placement-timeout");
        return AdaptiveResult(R,AIConstructionPlanner::SiteResult::Deferred);
    }
    if(cell!=CellStruct::Empty && MapClass::Instance.IsWithinUsableArea(cell,false)
        && AIMapAdaptation::AllowsSite(builder->Owner,type,cell))return 0;
    CellStruct fallback;
    AIConstructionPlanner::SiteResult status;
    if(FindFallback(builder,R->EDI<BuildingClass*>()->Type,fallback,&status)) {
        TracePlacement(builder,R->EDI<BuildingClass*>(),R->EBX<BaseNodeClass*>(),fallback,"invalid-site-fallback");
        StoreFallback(R,fallback);
        return 0x445151;
    }
    if(const auto redirect=AdaptiveResult(R,status))return redirect;
    // Invalid (0,0) cells can reach this point without passing the native
    // CoordStruct::Empty branch. Never attempt Unlimbo at that sentinel.
    return FailedSearch(R);
}

// Native permanent-failure path, before it clears coordinates. Ordinary
// building failures used to leave Attempts=0 and repeatedly repurchase the
// same order. Keep the paid product while retrying; drop the exact node once
// the configured limit is exceeded. No lookup by type after node deletion.
DEFINE_HOOK(0x4454F0, BuildingClass_KickOutUnit_ExactPlacementFailure, 0x6)
{
    auto* builder=R->ESI<BuildingClass*>();
    auto* product=R->EDI<BuildingClass*>();
    auto* house=builder->Owner;
    auto* node=R->EBX<BaseNodeClass*>();
    const bool adaptive=AIConstructionPlanner::Manages(house,product->Type);
    if((!FailureEnabled(house) && !adaptive) || !product->InLimbo || product->Type->PowersUpBuilding[0]
        || !BuildingTypeExt::Fetch(product->Type)->PowersUp_Buildings.empty()
        || product->Type->Wall || product->Type->ToOverlay)return 0;
    auto& nodes=house->Base.BaseNodes;
    for(int i=0;i<nodes.Count;++i)if(&nodes.Items[i]==node) {
        const int limit=adaptive?std::max(1,RulesExt::Global()->AIBuildingPlacementFailureLimit.Get())
            :RulesExt::Global()->AIBuildingPlacementFailureLimit.Get();
        const int attempts=node->Attempts>limit
            ? node->Attempts : house->Base.FailedToPlaceNode(node);
        AIProduction::TracePlacement(builder,product,node,node->MapCoords,
            attempts>limit?(adaptive?"demand-deferred":"placement-abandoned"):"placement-retry");
        if(attempts>limit) {
            if(adaptive) {
                AIConstructionPlanner::Defer(house,node->BuildingTypeIndex,"paid-demand-deferred",node->MapCoords);
                node->MapCoords=CellStruct::Empty;node->Attempts=0;
                return 0x445696;
            }
            nodes.RemoveItem(i);
            return 0x445696; // Failed -> native factory cancellation/destruction.
        }
        node->MapCoords=CellStruct::Empty;
        // The native main queue must finish retrying this order before the
        // scheduler chooses another. Independent defense queues own their slot.
        if(builder->Factory && builder->Factory->Object==product)
            house->ProducingBuildingTypeIndex=product->Type->ArrayIndex;
        return 0x4452C5; // Busy epilogue; Attempts was incremented exactly once.
    }
    return 0;
}

// Native FlushForPlacement==1 has already incremented this node at 445244.
// Intercept the complete MOV ECX,[Session] before the old node-removal path.
// New strategy retains the demand and lets native Abandon refund its product.
DEFINE_HOOK(0x445249,BuildingClass_AdaptivePlacementBusyDemand,0x6)
{
    auto* builder=R->ESI<BuildingClass*>();
    auto* product=R->EDI<BuildingClass*>();
    auto* house=builder->Owner;
    if(!product->InLimbo || !AIConstructionPlanner::Manages(house,product->Type))return 0;
    auto* node=R->EBX<BaseNodeClass*>();
    for(auto& live:house->Base.BaseNodes)if(&live==node) {
        const int configured=RulesExt::Global()->AIBuildingPlacementFailureLimit.Get();
        const int limit=std::max(1,configured>0?configured:RulesClass::Instance->MaximumBuildingPlacementFailures);
        if(live.Attempts>limit) {
            AIConstructionPlanner::Defer(house,live.BuildingTypeIndex,"clearing-demand-deferred",live.MapCoords);
            live.Attempts=0;live.MapCoords=CellStruct::Empty;
            return 0x445696;
        }
        if(builder->Factory && builder->Factory->Object==product)
            house->ProducingBuildingTypeIndex=product->Type->ArrayIndex;
        return 0x4452C5;
    }
    return 0;
}

// Replay complete MOV EDX,[EDI] / MOV ECX,EDI / CALL [EDX+2C] (7 bytes).
DEFINE_HOOK(0x4501FF, BuildingClass_UpdateFactory_FailedPlacement, 0x7)
{
    auto* builder = R->ESI<BuildingClass*>();
    auto* product = abstract_cast<BuildingClass*>(R->EDI<TechnoClass*>());
    AIProduction::TracePlacement(builder, product, nullptr, CellStruct::Empty, "factory-failed");
    return 0; // Native AbandonProduction + virtual destruction owns cleanup.
}

// Native MOV EAX,[RulesClass::Instance], before any x87 timer calculation.
DEFINE_HOOK(0x4501CB, BuildingClass_UpdateFactory_BusyPlacement, 0x5)
{
    auto* builder = R->ESI<BuildingClass*>();
    auto* house = builder->Owner;
    auto* product = abstract_cast<BuildingClass*>(R->EDI<TechnoClass*>());
    if (FailureEnabled(house))
        AIProduction::TracePlacement(builder, product, nullptr, CellStruct::Empty, "factory-busy");
    // Kaleidoscope's accepted construction site returns Busy while already on
    // the map. It is not a failed placement; never abandon that live site.
    if (!product || !product->InLimbo) return 0;
    // A resumable search can return Busy from 44501E/445614 without ever
    // reaching 4451F8. Start/check the SAME product deadline at this common
    // retry exit too, otherwise the advertised placement timeout misses it.
    // Do not cancel an accepted PlaceFirst site or a dispatched Core.
    auto* factory=builder->Factory;
    if(factory && factory->Object==product && factory->IsDone()
        && AIConstructionPlanner::Manages(house,product->Type)
        && ConstructionInterop::FactoryState(factory)!=2
        && AIMapAdaptation::PaidPlacementExpired(house,product->UniqueID,false)) {
        const int type=product->Type->ArrayIndex;
        AIMapAdaptation::DeferPaid(house,type);
        AIConstructionPlanner::Defer(house,type,"factory-retry-placement-timeout");
        AIProduction::TracePlacement(builder,product,nullptr,CellStruct::Empty,"factory-retry-placement-timeout");
        if(house->ProducingBuildingTypeIndex==type)house->ProducingBuildingTypeIndex=-1;
        // 4501FF is the original Failed branch: AbandonProduction refunds,
        // destroys the limbo product and retires this exact factory once.
        // EDI still holds the product here, before native code reuses it for
        // the retry timer. No post-call node lookup or live-site teardown.
        return 0x4501FF;
    }
    return 0;
}

// MOV EDX,[ESP+1C] / MOV AL,[EDX+E88] are 10 complete bytes. This path
// starts before native failure/upgrade cleanup; failed/disabled replay it.
DEFINE_HOOK(0x445614, BuildingClass_KickOutUnit_PlacementFallback_Search, 0xA)
{
    CellStruct cell;
    AIConstructionPlanner::SiteResult status;
    const bool found = FindFallback(R->ESI<BuildingClass*>(), R->Stack<BuildingTypeClass*>(0x1C), cell,&status);
    AIProduction::TracePlacement(R->ESI<BuildingClass*>(), R->EDI<BuildingClass*>(),
        R->Stack<BaseNodeClass*>(0x14), found ? cell : CellStruct::Empty,
        found ? "fallback-found" : "fallback-empty");
    if (!found) {
        if(const auto redirect=AdaptiveResult(R,status))return redirect;
        return FailedSearch(R);
    }
    StoreFallback(R, cell);
    return 0x445151; // Node reload/writeback starts here, NOT at 445150.
}

// Hook the MOV EAX,[CoordStruct::Empty.Z] / TEST EAX,EAX before the JE,
// leaving the native relative branch in place on failure/disabled paths.
DEFINE_HOOK(0x44501E, BuildingClass_KickOutUnit_PlacementFallback_Rescan, 0x7)
{
    if (CoordStruct::Empty.Z != 0) return 0;
    CellStruct cell;
    AIConstructionPlanner::SiteResult status;
    if (!FindFallback(R->ESI<BuildingClass*>(), R->Stack<BuildingTypeClass*>(0x1C), cell,&status)) {
        if(const auto redirect=AdaptiveResult(R,status))return redirect;
        return FailedSearch(R);
    }
    StoreFallback(R, cell);
    return 0x445151;
}
