#include "AIPermanentDefense.h"
#include <Ext/House/Body.h>
#include <BuildingTypeClass.h>
#include <FactoryClass.h>
#include <CCINIClass.h>
#include <Utilities/Debug.h>
#include <array>

namespace
{
	bool Enabled = false;
	unsigned Details = 0;
	struct State { int Frame = -300, Type = -1, Selected = -999, SelectedFrame = -1; const char* Phase = nullptr; unsigned Product = 0; };
	std::array<State, 64> States {};
}
void AIPermanentDefense::LoadRules(CCINIClass* ini)
{
	Enabled = ini->ReadBool("AI", "AI.System.Diagnostics", Enabled);
	States = {}; Details = 0; HouseExt::ResetAIDefenseDispatch();
	Debug::Log("[AIPermanentDefense] revision=2 state=%s source=native-base-plan behavior=prepared-dispatch-with-planner nodes-per-frame=32 starts-per-frame=2 review-interval=8 frame=%d pid=%lu tick=%lu\n",
		Enabled ? "ready" : "disabled", Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
}
void AIPermanentDefense::Trace(HouseClass* owner, BuildingTypeClass* type, const char* phase)
{
	if (!Enabled || !owner || owner->IsControlledByHuman() || Details >= 192 || owner->ArrayIndex < 0 || owner->ArrayIndex >= int(States.size())) return;
	auto& last = States[owner->ArrayIndex];
	const auto ext = HouseExt::Fetch(owner);
	const auto factory = ext->AIDefenseFactory;
	const auto product = factory ? factory->Object : nullptr;
	const auto id = product ? unsigned(product->UniqueID) : 0;
	const int index = type ? type->ArrayIndex : -1;
	if (last.Type == index && last.Product == id && last.Phase && !strcmp(last.Phase, phase)) return;
	last.Type = index; last.Product = id; last.Phase = phase; ++Details;
	Debug::Log("[AIPermanentDefense] revision=2 phase=%s house=%d type=%s product=%u primary=%d owned-factory=%d attempts=%d money=%d main-order=%d frame=%d pid=%lu tick=%lu\n",
		phase, owner->ArrayIndex, type ? type->ID : "none", id, owner->Primary_ForDefenses != nullptr,
		factory != nullptr, ext->AIDefensePlaceAttempts, owner->Available_Money(), owner->ProducingBuildingTypeIndex, Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
}
void AIPermanentDefense::Snapshot(HouseClass* owner, const BaseNodeClass* selected)
{
	if (!Enabled || !owner || owner->IsControlledByHuman() || owner->ArrayIndex < 0 || owner->ArrayIndex >= int(States.size())) return;
	auto& state = States[owner->ArrayIndex];
	if (Unsorted::CurrentFrame < state.Frame) state = {};
	if (selected) { state.Selected = selected->BuildingTypeIndex; state.SelectedFrame = Unsorted::CurrentFrame; }
	if (Unsorted::CurrentFrame - state.Frame < 300) return;
	state.Frame = Unsorted::CurrentFrame;
	int markers = 0, combat = 0, placed = 0;
	for (const auto& node : owner->Base.BaseNodes)
	{
		if (node.BuildingTypeIndex == -2) break;
		if (node.BuildingTypeIndex == -1) ++markers;
		if (node.BuildingTypeIndex >= 0 && node.BuildingTypeIndex < BuildingTypeClass::Array.Count
			&& BuildingTypeClass::Array[node.BuildingTypeIndex]->BuildCat == BuildCat::Combat)
		{ ++combat; placed += node.Placed; }
	}
	const auto ext = HouseExt::Fetch(owner);
	Debug::Log("[AIPermanentDefense] revision=2 phase=plan-summary house=%d markers=%d combat-nodes=%d placed-flags=%d selected=%d selected-frame=%d main-order=%d defense-order=%d defense-factory=%d primary=%d frame=%d pid=%lu tick=%lu\n",
		owner->ArrayIndex, markers, combat, placed, state.Selected, state.SelectedFrame,
		owner->ProducingBuildingTypeIndex, ext->ProducingDefenseBuildingTypeIndex, ext->AIDefenseFactory != nullptr,
		owner->Primary_ForDefenses != nullptr, Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
}
