#include "Body.h"
#include <Misc/AIProduction.h>
#include <Ext/Rules/Body.h>
#include <AircraftClass.h>
#include <BuildingClass.h>
#include <FactoryClass.h>
#include <Utilities/Debug.h>
#include <algorithm>
#include <cstdint>
#include <vector>

namespace {
struct DockPool {
    BuildingTypeClass* Type;
    std::int64_t Capacity;
    std::vector<size_t> Assigned;
};
bool NeedsDock(const AircraftTypeClass* type) {
    return type && type->AirportBound && type->Dock.Count > 0;
}
}

bool AIProduction::CanStartAircraft(HouseClass* house, AircraftTypeClass* type, FactoryClass* current)
{
    if (!house || house->IsControlledByHuman() || !RulesExt::Global()->AIAircraftDockGate || !NeedsDock(type))
        return true;
    // Continuing an accepted product does not reserve a second slot. Capacity
    // losses must not destroy that product or refund its queue from this query.
    if (current && current->Owner == house && current->Object && current->Object->GetTechnoType() == type)
        return true;

    std::vector<DockPool> pools;
    for (auto* building : house->Buildings) {
        if (!building || !building->IsAlive || building->Health <= 0 || building->InLimbo
            || building->Type->NumberOfDocks <= 0 || building->CurrentMission == Mission::Construction
            || building->CurrentMission == Mission::Selling)
            continue;
        auto found = std::find_if(pools.begin(), pools.end(), [&](const auto& pool) { return pool.Type == building->Type; });
        if (found == pools.end()) pools.push_back({building->Type, building->Type->NumberOfDocks, {}});
        else found->Capacity += building->Type->NumberOfDocks;
    }
    // Count demand, not just parked aircraft: aircraft on missions must have a
    // return slot, and products/queues already accepted reserve slots as well.
    std::vector<AircraftTypeClass*> demand;
    for (auto* aircraft : AircraftClass::Array)
        if (aircraft && aircraft->Owner == house && aircraft->IsAlive && aircraft->Health > 0
            && !aircraft->InLimbo && !aircraft->Airstrike && !aircraft->IsALoaner && NeedsDock(aircraft->Type))
            demand.push_back(aircraft->Type);
    // FactoryClass::Array visits each factory once, including when multiple
    // airfields share the same factory. Do not double-count the on-map object.
    for (auto* factory : FactoryClass::Array) {
        if (!factory || factory->Owner != house) continue;
        if (auto* aircraft = abstract_cast<AircraftClass*>(factory->Object);
            aircraft && aircraft->InLimbo && NeedsDock(aircraft->Type))
            demand.push_back(aircraft->Type);
        for (auto* queued : factory->QueuedObjects)
            if (auto* aircraft = abstract_cast<AircraftTypeClass*>(queued); NeedsDock(aircraft))
                demand.push_back(aircraft);
    }
    const size_t existing = demand.size();
    demand.push_back(type);
    std::vector<std::vector<size_t>> compatible(demand.size());
    for (size_t i = 0; i < demand.size(); ++i)
        for (size_t p = 0; p < pools.size(); ++p)
            if (demand[i]->Dock.FindItemIndex(pools[p].Type) >= 0) compatible[i].push_back(p);

    // Capacitated matching avoids charging a flexible A/B aircraft against
    // both airfield pools, or rejecting A-only aircraft while a B slot is free.
    // Pool storage depends on actual aircraft count, never NumberOfDocks.
    std::vector<bool> visited(pools.size());
    const auto assign = [&](auto&& self, size_t plane) -> bool {
        for (size_t p : compatible[plane]) {
            if (visited[p]) continue;
            visited[p] = true;
            auto& pool = pools[p];
            if (static_cast<std::int64_t>(pool.Assigned.size()) < pool.Capacity) {
                pool.Assigned.push_back(plane); return true;
            }
            for (size_t slot = 0; slot < pool.Assigned.size(); ++slot)
                if (self(self, pool.Assigned[slot])) { pool.Assigned[slot] = plane; return true; }
        }
        return false;
    };
    for (size_t plane = 0; plane < existing; ++plane) {
        std::fill(visited.begin(), visited.end(), false);
        assign(assign, plane);
    }
    std::fill(visited.begin(), visited.end(), false);
    const bool allowed = assign(assign, existing);
    static unsigned reports = 0;
    if (!allowed && reports < 48) {
        ++reports;
        Debug::Log("[AIProduction] revision=2 phase=dock-blocked house=%d type=%s pools=%u reserved=%u pid=%lu tick=%lu\n",
            house->ArrayIndex, type->ID, unsigned(pools.size()), unsigned(existing), GetCurrentProcessId(), GetTickCount());
    }
    return allowed;
}

// Native MOV ECX,[AircraftTypeClass::Array.Items] is SIX complete bytes.
// EDI=house, ESI=candidate index. Reject at the existing next-candidate tail;
// allow/disabled returns 0 and replays the complete MOV through Syringe.
DEFINE_HOOK(0x4FF41A, HouseClass_AIAircraftProduction_DockGate, 0x6)
{
    auto* type = AircraftTypeClass::Array.GetItemOrDefault(R->ESI<int>());
    return type && !AIProduction::CanStartAircraft(R->EDI<HouseClass*>(), type) ? 0x4FF489 : 0;
}
