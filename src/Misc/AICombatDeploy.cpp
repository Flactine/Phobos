#include "AICombatDeploy.h"
#include "AITaskRegistry.h"
#include <InfantryClass.h>
#include <InfantryTypeClass.h>
#include <BuildingClass.h>
#include <TeamClass.h>
#include <ScriptClass.h>
#include <SessionClass.h>
#include <MapClass.h>
#include <AircraftTrackerClass.h>
#include <Ext/Script/Body.h>
#include <Helpers/Enumerators.h>
#include <Ext/Techno/Body.h>
#include <Ext/WeaponType/Body.h>
#include <Ext/WarheadType/Body.h>
#include <Utilities/GeneralUtils.h>
#include <Utilities/SavegameDef.h>
#include <Phobos.h>
#include <array>
#include <algorithm>
#include <optional>
#include <unordered_set>

namespace
{
	bool Enabled = false, Diagnostics = false, Restoring = false;
	std::vector<InfantryTypeClass*> Types;
	std::unordered_set<InfantryTypeClass*> TypeIndex;
	struct State
	{
		InfantryClass* Unit = nullptr;
		HouseClass* Owner = nullptr;
		AbstractClass* Previous = nullptr;
		bool Owned = false;
		int Next = 0, Started = 0, Enemy = 0, Friend = 0;
		CellStruct At {};
		WeaponTypeClass* Weapon = nullptr;
		ObjectClass* Cursor = nullptr;
		bool Alt = false;
		int AirMinX = 0, AirMaxX = 0, AirX = 0, AirY = 0, AirMaxY = -1, AirItem = 0;
		std::optional<CellRangeEnumerator> Cells;
	};
	std::array<State, 64> States {};
	int Frame = -1, CellBudget = 0, ObjectBudget = 0;
	unsigned Details = 0;
	InfantryClass* Command = nullptr;
	int Now() { return Unsorted::CurrentFrame; }
	bool Live(TechnoClass* p) { return ScriptExt::IsUnitAvailable(p, true); }
	bool Forced(InfantryClass* p)
	{
		const auto script = p->Team ? p->Team->CurrentScript : nullptr;
		return script && script->Type && script->CurrentMission >= 0 && script->CurrentMission < script->Type->ActionsCount
			&& (script->Type->ScriptActions[script->CurrentMission].Action == 9
				|| (script->Type->ScriptActions[script->CurrentMission].Action == 11
					&& script->Type->ScriptActions[script->CurrentMission].Argument == int(Mission::Unload)));
	}
	void Report(const char* phase, const State& state)
	{
		if (!Diagnostics || Details >= 96) return;
		++Details;
		Debug::Log("[AICombatDeploy] revision=2 phase=%s unit=%u type=%s enemies=%d friend-risk=%d frame=%d pid=%lu tick=%lu\n",
			phase, state.Unit ? state.Unit->UniqueID : 0, state.Unit ? state.Unit->Type->ID : "none",
			state.Enemy, state.Friend, Now(), GetCurrentProcessId(), GetTickCount());
	}
	bool DamagePossible(InfantryClass* source, TechnoClass* target, WarheadTypeClass* wh, bool hasOwner, bool hasInvoker, bool radiation)
	{
		if (!wh || !Live(target) || target->TemporalTargetingMe || target->IsBeingWarpedOut()) return false;
		const auto type = target->GetTechnoType();
		if (type->Immune) return false;
		if (wh->Radiation && type->ImmuneToRadiation) return false;
		if (radiation && target->WhatAmI() != AbstractType::Building && target->IsInAir()) return false;
		if (TechnoExt::IsTypeImmune(target, type, hasInvoker ? source : nullptr)) return false;
		const auto ext = WarheadTypeExt::Fetch(wh);
		if (target->IsInAir() ? !ext->AffectsAir : !ext->AffectsGround) return false;
		return ext->CanTargetHouse(hasOwner || hasInvoker ? source->Owner : nullptr, target)
			&& ext->IsHealthInThreshold(target) && ext->IsVeterancyInThreshold(target)
			&& ext->IsInvokerAllowed(target, hasInvoker ? source : nullptr) && ext->CanAffectInvulnerable(target)
			&& GeneralUtils::GetWarheadVersusArmor(wh, target, type) > 0;
	}
	void Assess(State& s, TechnoClass* target, bool aerial = false)
	{
		if (!target || target == s.Unit || !target->Owner) return;
		const auto weapon = s.Weapon;
		if (aerial)
		{
			auto at = target->Location, origin = CellClass::Cell2Coord(s.At);
			origin.Z = s.Unit->Location.Z;
			if (WarheadTypeExt::Fetch(weapon->Warhead)->CellSpread_Cylinder) at.Z = origin.Z;
			const double radius = (weapon->Warhead->CellSpread + 0.5) * 256.0;
			if (at.DistanceFromSquared(origin) > radius * radius) return;
		}
		bool danger = DamagePossible(s.Unit, target, weapon->Warhead, true, true, false);
		const auto rad = WeaponTypeExt::Fetch(weapon)->RadType.Get();
		if (!danger && rad && weapon->RadLevel > 0
			&& (target->WhatAmI() != AbstractType::Building || rad->GetBuildingApplicationDelay() > 0))
			danger = DamagePossible(s.Unit, target, rad->GetWarhead(), rad->GetHasOwner(), rad->GetHasInvoker(), true);
		if (!danger) return;
		if (s.Unit->Owner->IsAlliedWith(target->Owner)) ++s.Friend;
		else if (!target->Owner->IsNeutral() && !target->Owner->Type->MultiplayPassive && target->GetTechnoType()->LegalTarget
			&& target->DiscoveredByComputer && target->VisualCharacter(true, s.Unit->Owner) != VisualType::Hidden) ++s.Enemy;
	}
	void Decide(State& s, bool safe, const char* reason = nullptr)
	{
		s.Cells.reset(); s.Cursor = nullptr; s.Next = Now() + 30;
		if (!safe)
		{
			Report(reason ? reason : s.Friend ? "friendly-risk" : s.Enemy ? "assessment-incomplete" : "no-effective-enemy", s);
			const bool owned = s.Owned; s.Owned = false;
			if (owned && Live(s.Unit) && s.Unit->CurrentMission == Mission::Unload && !Forced(s.Unit))
			{
				Command = s.Unit;
				Command->PlayAnim(Sequence::Undeploy, true);
				if (Command) Command->SetTarget(s.Previous);
				if (Command) Command->QueueMission(s.Previous ? Mission::Attack : Mission::Guard, true);
				Command = nullptr;
			}
			return;
		}
		if (s.Owned || s.Unit->IsDeployed()) return;
		int index = s.Unit->Type->DeployFireWeapon;
		if (index < 0) index = s.Unit->GetWeapon(0) && s.Unit->GetWeapon(0)->WeaponType == s.Weapon ? 0 : 1;
		const auto error = s.Unit->GetFireErrorWithoutRange(s.Unit->GetCell(), index);
		if (error != FireError::OK) { Report("weapon-not-ready", s); return; }
		s.Previous = s.Unit->Target; s.Owned = true;
		Report("automatic-deploy", s);
		Command = s.Unit; Command->SetDestination(nullptr, false);
		if (Command) Command->QueueMission(Mission::Unload, true);
		Command = nullptr;
	}
}

void AICombatDeploy::Update(InfantryClass* unit)
{
	if (!Enabled || Restoring || Phobos::IsLoadingSaveGame || !unit || !TypeIndex.contains(unit->Type)
		|| !AITaskRegistry::Assisted() || !Live(unit) || !unit->Owner) return;
	auto it = std::find_if(States.begin(), States.end(), [&](const auto& s) { return s.Unit == unit; });
	if (it != States.end() && it->Owner != unit->Owner) { *it = {}; it->Unit = unit; it->Owner = unit->Owner; }
	if (unit->Owner->Defeated || unit->Owner->IsControlledByHuman() || unit->Owner->Type->MultiplayPassive || SessionClass::IsCampaign()) return;
	if (Forced(unit))
	{
		if (it != States.end()) { it->Owned = false; it->Cells.reset(); it->Cursor = nullptr; }
		return; // Explicit action 9 always retains its forced meaning.
	}
	if (it != States.end() && it->Owned && !unit->IsDeployed()
		&& unit->CurrentMission != Mission::Unload && unit->QueuedMission != Mission::Unload)
	{
		it->Owned = false; it->Previous = nullptr;
	}
	if (it != States.end() && it->Owned && unit->Type->Ammo > 0 && unit->Ammo <= 0)
	{
		Decide(*it, false, "ammunition-spent");
		return;
	}
	if (unit->Destination || unit->GetCurrentSpeed() > 0 || unit->Deactivated || unit->IsBeingWarpedOut()
		|| unit->ShouldEnterAbsorber || unit->ShouldEnterOccupiable || unit->ShouldGarrisonStructure
		|| unit->BunkerLinkedItem || AITaskRegistry::UnitHeld(unit)) return;
	if (unit->CurrentMission != Mission::Attack && unit->CurrentMission != Mission::Guard
		&& unit->CurrentMission != Mission::Area_Guard && (it == States.end() || !it->Owned || unit->CurrentMission != Mission::Unload)) return;
	const auto slot = unit->GetDeployWeapon();
	const auto weapon = slot ? slot->WeaponType : nullptr;
	if (!unit->Type->Deployer || !unit->Type->DeployFire || !weapon || !weapon->Warhead || !weapon->AreaFire || weapon->RadLevel <= 0) return;
	const int spread = int(weapon->Warhead->CellSpread);
	if (spread < 0 || spread > 32) return;
	if (it == States.end())
	{
		it = std::find_if(States.begin(), States.end(), [](const auto& s) { return !s.Unit; });
		if (it == States.end()) return;
		*it = {}; it->Unit = unit; it->Owner = unit->Owner;
	}
	auto& s = *it;
	if (s.Owner != unit->Owner) { s = {}; s.Unit = unit; s.Owner = unit->Owner; }
	if (s.Next > Now()) return;
	if (!s.Cells || s.At != unit->GetMapCoords() || s.Weapon != weapon)
	{
		s.At = unit->GetMapCoords(); s.Weapon = weapon; s.Started = Now(); s.Cursor = nullptr;
		s.Enemy = s.Friend = 0; s.Cells.emplace(s.At, spread + 0.5);
		s.Alt = false; s.AirItem = 0;
		auto& tracker = AircraftTrackerClass::Instance;
		const int low = tracker.GetVectorIndex({short(s.At.X-spread-1),short(s.At.Y-spread-1)});
		const int high = tracker.GetVectorIndex({short(s.At.X+spread+1),short(s.At.Y+spread+1)});
		s.AirMinX = s.AirX = low % 20; s.AirY = low / 20; s.AirMaxX = high % 20; s.AirMaxY = high / 20;
	}
	if (Frame != Now()) { Frame = Now(); CellBudget = 32; ObjectBudget = 64; }
	while (ObjectBudget > 0 && CellBudget > 0 && s.Cells && *s.Cells)
	{
		if (s.Cursor)
		{
			auto* object = s.Cursor; s.Cursor = object->NextObject; --ObjectBudget;
			Assess(s, abstract_cast<TechnoClass*>(object));
			if (s.Friend) { Decide(s, false); return; }
			if (!s.Cursor && !s.Alt)
			{
				s.Alt = true; const auto cell = MapClass::Instance.TryGetCellAt(**s.Cells);
				s.Cursor = cell ? cell->AltObject : nullptr;
			}
			if (!s.Cursor) ++*s.Cells;
		}
		else
		{
			const auto at = **s.Cells; --CellBudget;
			const auto cell = MapClass::Instance.TryGetCellAt(at);
			s.Alt = false;
			s.Cursor = cell && cell->MapCoords == at ? cell->FirstObject : nullptr;
			if (!s.Cursor && cell) { s.Alt = true; s.Cursor = cell->AltObject; }
			if (!s.Cursor) ++*s.Cells;
		}
	}
	while (s.Cells && !*s.Cells && s.AirY <= s.AirMaxY && CellBudget > 0 && ObjectBudget > 0)
	{
		// Read native spatial bins without filling its mutable CurrentVector or
		// collecting an unbounded temporary list. Indices resume between frames.
		const auto& bin = AircraftTrackerClass::Instance.TrackerVectors[s.AirY][s.AirX];
		if (s.AirItem < bin.Count)
		{
			auto* target = bin[s.AirItem++]; --ObjectBudget; Assess(s, target, true);
			if (s.Friend) { Decide(s, false); return; }
		}
		else
		{
			--CellBudget; s.AirItem = 0;
			if (++s.AirX > s.AirMaxX) { s.AirX = s.AirMinX; ++s.AirY; }
		}
	}
	if (s.Cells && !*s.Cells && s.AirY > s.AirMaxY) Decide(s, s.Enemy > 0 && !s.Friend);
	else if (Now() - s.Started >= 120) { Report("assessment-budget-expired", s); Decide(s, false); }
}

void AICombatDeploy::LoadRules(CCINIClass* ini)
{
	Enabled = ini->ReadBool("AI", "AI.System.CombatDeploy", Enabled);
	Diagnostics = ini->ReadBool("AI", "AI.System.Diagnostics", Diagnostics);
	for (auto* type : InfantryTypeClass::Array) if (ini->Exists(type->ID, "AI.CombatDeploy"))
	{
		std::erase(Types, type);
		if (ini->ReadBool(type->ID, "AI.CombatDeploy", false)) Types.push_back(type);
	}
	TypeIndex.clear(); TypeIndex.insert(Types.begin(), Types.end());
	Debug::Log("[AICombatDeploy] revision=2 state=%s types=%u cell-budget=32 object-budget=64 script-action9=native assessments=64 frame=%d pid=%lu tick=%lu\n",
		Enabled ? AITaskRegistry::Assisted() ? "ready" : "blocked-mode" : "disabled", unsigned(Types.size()), Now(), GetCurrentProcessId(), GetTickCount());
}
void AICombatDeploy::AfterLoad() { TypeIndex.clear(); TypeIndex.insert(Types.begin(), Types.end()); Restoring = false; }
void AICombatDeploy::Clear() { Enabled = Diagnostics = Restoring = false; Types.clear(); TypeIndex.clear(); States = {}; Frame = -1; Details = 0; Command = nullptr; }
void AICombatDeploy::PointerGotInvalid(void* object, bool removed)
{
	if (!removed || !Enabled) return;
	for (auto& s : States)
	{
		if (s.Unit == object) { s = {}; continue; }
		if (s.Owner == object) s.Owner = nullptr;
		if (s.Previous == object) s.Previous = nullptr;
		if (s.Cursor == object) { s.Cursor = nullptr; s.Cells.reset(); }
	}
	if (Command == object) Command = nullptr;
}
bool AICombatDeploy::SaveGlobals(PhobosStreamWriter& s)
{
	s.Process(Enabled).Process(Diagnostics).Process(Types);
	for (const auto& state : States) s.Process(state.Unit).Process(state.Owner).Process(state.Previous).Process(state.Owned).Process(state.Next);
	return s.Success();
}
bool AICombatDeploy::LoadGlobals(PhobosStreamReader& s)
{
	Clear(); Restoring = true; s.Process(Enabled).Process(Diagnostics).Process(Types, true);
	for (auto& state : States) s.Process(state.Unit, true).Process(state.Owner, true).Process(state.Previous, true).Process(state.Owned).Process(state.Next);
	return s.Success() && Types.size() <= 65536;
}
