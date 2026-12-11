#include "AIStrategy.h"
#include "AIBaseGrowth.h"
#include "AICombatSupport.h"
#include "AIRetarget.h"
#include "AITaskRegistry.h"
#include <Ext/Team/Body.h>
#include <Ext/Techno/Body.h>
#include <Ext/WeaponType/Body.h>
#include <AircraftClass.h>
#include <BuildingClass.h>
#include <InfantryClass.h>
#include <UnitClass.h>
#include <RulesClass.h>
#include <Phobos.h>
#include <MapClass.h>
#include <ScenarioClass.h>
#include <SessionClass.h>
#include <CCINIClass.h>
#include <ScriptClass.h>
#include <TaskForceClass.h>
#include <Utilities/SavegameDef.h>
#include <Utilities/Debug.h>
#include <Utilities/TargetEnvironment.h>
#include <Utilities/GeneralUtils.h>
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace
{
	struct Options
	{
		bool Opening = false, Outposts = false, Raids = false, Rescue = false, Avoid = false;
		int Assault = 0, SellHealth = 0, Chase = 0, Budget = 12;
		template <class S> void Stream(S& s)
		{
			s.Process(Opening)
				.Process(Outposts)
				.Process(Raids)
				.Process(Rescue)
				.Process(Avoid)
				.Process(Assault)
				.Process(SellHealth)
				.Process(Chase)
				.Process(Budget);
		}
	} Config;
	int Cursor = 0, Frame = -1, SaleFrame = -1;
	unsigned AssaultReports = 0, OtherReports = 0;
	bool Diagnostics = false;
	std::vector<TechnoClass*> RouteThreats;
	std::unordered_set<const TechnoTypeClass*> AssaultRoster;
	int RosterTaskForceCount = -1;
	int Now()
	{
		return Unsorted::CurrentFrame;
	}
	bool Active(HouseClass* h)
	{
		return h && !h->Defeated && !h->IsControlledByHuman() && !h->Type->MultiplayPassive &&
			   AITaskRegistry::Assisted() && !SessionClass::IsCampaign();
	}
	bool Live(TechnoClass* t)
	{
		return t && t->IsAlive && t->Health > 0 && t->IsOnMap && !t->InLimbo;
	}
	bool Enemy(HouseClass* h, TechnoClass* t)
	{
		return Live(t) && t->Owner && !h->IsAlliedWith(t->Owner) &&
			   (t->CloakState != CloakState::Cloaked || t->IsSensorVisibleToHouse(h));
	}
	HouseClass* Opponent(HouseClass* h)
	{
		const int i = h->EnemyHouseIndex;
		auto* enemy = i >= 0 && i < HouseClass::Array.Count ? HouseClass::Array[i] : nullptr;
		return enemy && !enemy->Defeated && !h->IsAlliedWith(enemy) ? enemy : nullptr;
	}
	void Trace(const char* action, HouseClass* h, TechnoClass* actor)
	{
		auto& reports = !strcmp(action, "assault") ? AssaultReports : OtherReports;
		if (Diagnostics && reports < 96)
		{
			++reports;
			Debug::Log("[AIStrategy] phase=%s house=%d type=%s frame=%d unit=%u\n", action, h->ArrayIndex,
					   actor ? actor->GetTechnoType()->ID : "none", Now(), actor ? actor->UniqueID : 0u);
		}
	}
	int Dist(CellStruct a, CellStruct b)
	{
		const int x = a.X - b.X, y = a.Y - b.Y;
		return x * x + y * y;
	}
	WeaponTypeClass* Weapon(TechnoClass* unit, TechnoClass* target)
	{
		const int slot = unit->SelectWeapon(target);
		if (slot < 0)
			return nullptr;
		auto* w = unit->GetWeapon(slot);
		if (!w || !w->WeaponType || !w->WeaponType->Projectile || !w->WeaponType->Warhead ||
			TargetEnvironment::RejectWeapon(unit, target, w->WeaponType, slot))
			return nullptr;
		const auto error = unit->GetFireErrorWithoutRange(target, slot);
		return error == FireError::ILLEGAL || error == FireError::CANT || error == FireError::AMMO ? nullptr
																								   : w->WeaponType;
	}
	BuildingClass* Objective(FootClass* unit, HouseClass* enemy, const BuildingClass* exclude = nullptr)
	{
		if (!enemy)
			return nullptr;
		auto& buildings = enemy->Buildings;
		const int count = buildings.Count;
		int best = INT_MAX;
		BuildingClass* selected = nullptr;
		const unsigned start = unsigned(unit->UniqueID) + unsigned(Now() / 30) * 23u;
		for (int i = 0; i < std::min(count, 24); ++i)
		{
			auto* b = buildings[(start + i) % count];
			if (b == exclude || !Enemy(unit->Owner, b) || !b->DiscoveredByComputer || b->Owner != enemy || !Weapon(unit, b))
				continue;
			const int score = Dist(unit->GetMapCoords(), b->GetMapCoords());
			if (score < best)
			{
				best = score;
				selected = b;
			}
		}
		return selected;
	}
	void Attack(FootClass* unit, TechnoClass* target)
	{
		if (unit->Target == target && unit->CurrentMission == Mission::Attack)
			return;
		unit->SetDestination(nullptr, false);
		unit->SetTarget(target);
		unit->QueueMission(Mission::Attack, true);
	}
	bool AttackLine(TeamClass* team)
	{
		if (!team || !team->CurrentScript || team->StepCompleted || team->IsLeavingMap || team->IsSuspended)
			return false;
		auto* script = team->CurrentScript;
		if (!script->Type || script->CurrentMission < 0 || script->CurrentMission >= script->Type->ActionsCount)
			return false;
		const int action = script->Type->ScriptActions[script->CurrentMission].Action;
		return action == 0 || (action >= 10000 && action <= 10017) || action == 46;
	}
	bool Walkable(FootClass* unit, CellStruct at);
	bool HasSortieMission(FootClass* unit, const TechnoExt* ext)
	{
		auto* root = ext->ParentAttachment ? TechnoExt::GetTopLevelParent(unit) : unit;
		const auto aircraft = abstract_cast<AircraftClass*>(root);
		return aircraft && (aircraft->Airstrike || aircraft->IsALoaner || aircraft->Type->Spawned);
	}

	bool AssaultEligible(FootClass* unit)
	{
		const auto type = unit->GetTechnoType();
		if (!unit->IsArmed() || type->ResourceGatherer || type->Speed <= 0 || unit->SpawnOwner)
			return false;
		if (type->Ammo > 0 && unit->Ammo == 0
			&& (unit->WhatAmI() == AbstractType::Aircraft || type->ConsideredAircraft))
			return false;
		if (const auto vehicle = abstract_cast<UnitClass*, true>(unit))
		{
			const auto& bases = RulesClass::Instance->BaseUnit;
			if (vehicle->Type->Harvester || vehicle->Type->DeploysInto || vehicle->Passengers.NumPassengers
				|| std::find(bases.begin(), bases.end(), vehicle->Type) != bases.end())
				return false;
		}
		if (const auto infantry = abstract_cast<InfantryClass*, true>(unit); infantry && infantry->Type->Engineer)
			return false;
		if (RosterTaskForceCount != TaskForceClass::Array.Count)
		{
			AssaultRoster.clear();
			for (const auto force : TaskForceClass::Array)
			{
				if (!force)
					continue;
				const auto count = std::clamp(force->CountEntries, 0, static_cast<int>(std::size(force->Entries)));
				for (int i = 0; i < count; ++i)
					if (const auto& entry = force->Entries[i]; entry.Type && entry.Amount > 0)
						AssaultRoster.insert(entry.Type);
			}
			RosterTaskForceCount = TaskForceClass::Array.Count;
		}
		return AssaultRoster.contains(type);
	}

	void Assault(FootClass* u, TechnoExt* ext)
	{
		auto* house = u->Owner;
		auto* enemy = Opponent(house);
		if (!enemy || !house->Production || u->IsUnderEMP() || u->Transporter || u->Deactivated || u->BunkerLinkedItem)
			return;
		// One distinct, synchronized offset per period and house. No global RNG consumption.
		const int epoch = Now() / Config.Assault;
		unsigned hash = unsigned(epoch) * 2654435761u + unsigned(house->ArrayIndex) * 2246822519u;
		hash ^= hash >> 16;
		const int start = Config.Assault / 4 + int(hash % unsigned(Config.Assault / 2));
		const int elapsed = Now() % Config.Assault - start;
		if (elapsed < 0 || elapsed > std::max(90, TechnoClass::Array.Count / Config.Budget + 2) ||
			ext->AssaultEpoch == epoch)
			return;
		if (!AssaultEligible(u) || AITaskRegistry::UnitHeld(u) || AICombatSupport::OwnsTeam(u->Team))
			return;
		if (u->Team && !u->Team->Type->IsBaseDefense && !AttackLine(u->Team))
			return;
		auto* target = Objective(u, enemy);
		if (!target && enemy->GetBaseCenter() == CellStruct::Empty)
			return;
		ext->AssaultEpoch = epoch;
		if (u->Team && !u->Team->Type->IsBaseDefense)
		{
			if (target && !Enemy(house, abstract_cast<TechnoClass*>(u->Team->Focus)))
			{
				// A shared team focus also reaches members that were not mobilized.
				for (auto* member = u->Team->FirstUnit; member; member = member->NextTeamMember)
					if (Live(member) && (!AssaultEligible(member) || HasSortieMission(member, TechnoExt::Fetch(member))))
						return;
				AIRetarget::RedirectSupport(u->Team, target);
			}
			return;
		}
		if (u->Team)
			TeamExt::Fetch(u->Team)->AssaultUntil =
				epoch * Config.Assault + start + std::max(600, TechnoClass::Array.Count / Config.Budget + 300);
		if (target && Config.Outposts)
		{
			auto* yard = AIBaseGrowth::ForwardYard(house);
			if (yard && Dist(u->GetMapCoords(), yard->GetMapCoords()) > 14 * 14 &&
				Dist(yard->GetMapCoords(), target->GetMapCoords()) <
					Dist(u->GetMapCoords(), target->GetMapCoords()))
			{
				auto at = yard->GetMapCoords();
				at.X -= 2;
				at.Y -= 2;
				if (Walkable(u, at))
				{
					ext->RallyAt = at;
					ext->RallyUntil = Now() + 360;
					u->SetTarget(nullptr);
					u->SetDestination(MapClass::Instance.GetCellAt(at), true);
					u->QueueMission(Mission::Move, true);
					return;
				}
			}
		}
		if (target)
			Attack(u, target);
		else if (auto* at = MapClass::Instance.TryGetCellAt(enemy->GetBaseCenter()))
		{
			u->SetDestination(at, true);
			u->QueueMission(Mission::AttackMove, true);
		}
		Trace("assault", house, u);
	}
	void ReviewSale(BuildingClass* b, TechnoExt* ext)
	{
		if (SaleFrame == Now() || Now() - ext->LastSiegeHit > 90 || ext->SiegeReview > Now() ||
			b->Health * 100LL > b->Type->Strength * static_cast<long long>(Config.SellHealth) ||
			b->Type->Unsellable || !b->AI_Sellable || b->GetCurrentMission() == Mission::Selling || b->QueuedMission == Mission::Selling ||
			!b->ActuallyPlacedOnMap || b->GetCurrentMission() == Mission::Construction || b->IsMindControlled())
			return;
		SaleFrame = Now();
		ext->SiegeReview = Now() + 45;
		double incoming = 0, defense = 0, enemyHealth = 0;
		int enemies = 0;
		TechnoClass* representative = nullptr;
		std::vector<TechnoClass*> nearby;
		const auto origin = b->GetMapCoords();
		for (int y = -8; y <= 8; ++y)
			for (int x = -8; x <= 8; ++x)
			{
				if (x * x + y * y > 64)
					continue;
				auto* cell = MapClass::Instance.TryGetCellAt(CellStruct{short(origin.X + x), short(origin.Y + y)});
				if (!cell)
					continue;
				for (auto* obj = cell->GetContent(); obj; obj = obj->NextObject)
				{
					auto* t = abstract_cast<TechnoClass*>(obj);
					if (!Live(t) || std::find(nearby.begin(), nearby.end(), t) != nearby.end())
						continue;
					nearby.push_back(t);
					if (!Enemy(b->Owner, t) || !t->IsCloseEnoughToAttack(b))
						continue;
					const double damage = AIRetarget::DamagePerFrame(t, b);
					if (damage <= 0)
						continue;
					incoming += damage;
					enemyHealth += t->Health;
					++enemies;
					if (!representative)
						representative = t;
				}
			}
		if (enemies < 2 || incoming <= 0)
			return;
		for (auto* t : nearby)
			if (b->Owner->IsAlliedWith(t->Owner) && t->IsCloseEnoughToAttack(representative))
			{
				defense += AIRetarget::DamagePerFrame(t, representative);
			}
		if (b->Health / incoming <= 90 && enemyHealth / std::max(0.01, defense) > b->Health / incoming)
		{
			if (b->Type->UndeploysInto)
			{
				using Query = unsigned(__stdcall*)(BuildingClass*);
				static const auto prefersRetreat = []() -> Query {
					auto* module = GetModuleHandleW(L"Kaleidoscope.dll");
					return module ? reinterpret_cast<Query>(GetProcAddress(module, "_Kaleidoscope_PrefersAutoRetreat@4")) : nullptr;
				}();
				if (prefersRetreat && prefersRetreat(b))
				{
					if (Diagnostics) Debug::Log("[AIStrategy] phase=yield-to-retreat building=%u type=%s frame=%d\n",
						unsigned(b->UniqueID), b->Type->ID, Now());
					return;
				}
			}
			if (Diagnostics && b->Type->ConstructionYard)
				Debug::Log("[AIStrategy] phase=yard-sale-request building=%u type=%s health=%d frame=%d\n",
					unsigned(b->UniqueID), b->Type->ID, b->Health, Now());
			Trace("sell-under-fire", b->Owner, b);
			if (b->Type->ConstructionYard) b->SetArchiveTarget(nullptr);
			b->Sell(1);
		}
	}
	bool Walkable(FootClass* unit, CellStruct at)
	{
		auto& map = MapClass::Instance;
		auto* cell = map.TryGetCellAt(at);
		if (!cell || !map.IsWithinUsableArea(at, false))
			return false;
		auto* t = unit->GetTechnoType();
		const auto zone = map.GetMovementZoneType(unit->GetMapCoords(), t->MovementZone, unit->OnBridge);
		if (unit->IsInAir())
			return true;
		return zone > 0 && map.GetMovementZoneType(at, t->MovementZone, cell->ContainsBridge()) == zone &&
			   cell->IsClearToMove(t->SpeedType, true, true, -1, t->MovementZone, -1, cell->ContainsBridge());
	}
	double SegmentDistance(CellStruct a, CellStruct b, CellStruct p)
	{
		const double dx = b.X - a.X, dy = b.Y - a.Y;
		const double t =
			std::clamp(((p.X - a.X) * dx + (p.Y - a.Y) * dy) / std::max(1.0, dx * dx + dy * dy), 0.0, 1.0);
		return std::hypot(a.X + t * dx - p.X, a.Y + t * dy - p.Y);
	}
	bool RouteExposed(FootClass* u, CellStruct goal, CellStruct center, double radius)
	{
		auto at = u->GetMapCoords();
		bool hasPath = false;
		if (!u->IsInAir())
		{
			for (int i = 0; i < 12; ++i)
			{
				const int direction = u->PathDirections[i];
				if (direction < 0 || direction > 7)
					break;
				auto* cell = MapClass::Instance.TryGetCellAt(at);
				auto* next = cell ? cell->GetNeighbourCell(static_cast<FacingType>(direction)) : nullptr;
				if (!next)
					break;
				if (SegmentDistance(at, next->MapCoords, center) <= radius)
					return true;
				at = next->MapCoords;
				hasPath = true;
				if (at == goal)
					break;
			}
		}
		return !hasPath && SegmentDistance(at, goal, center) <= radius;
	}
	bool OccupiedPosition(BuildingClass* b)
	{
		return b && (b->Occupants.Count > 0 || (b->Type->Bunker && b->BunkerLinkedItem));
	}

	int __cdecl OccupantRange(BuildingClass* b, TechnoClass* victim, WeaponTypeClass* weapon)
	{
		if (!weapon->Projectile || !weapon->Projectile->AG || !weapon->Warhead
			|| TargetEnvironment::RejectWeapon(b, victim, weapon, 0)
			|| weapon->Damage * GeneralUtils::GetWarheadVersusArmor(weapon->Warhead, victim, victim->GetTechnoType()) <= 0)
			return 0;
		if (weapon->Range == -512) return 32768;
		return WeaponTypeExt::GetRangeWithModifiers(weapon, b, weapon->Range)
			+ b->GetOccupyRangeBonus() * Unsorted::LeptonsPerCell;
	}

	int RouteThreatRange(TechnoClass* c, BuildingClass* garrison, FootClass* victim)
	{
		if (garrison && garrison->Occupants.Count)
		{
			using Query = int (__cdecl*)(BuildingClass*, TechnoClass*, decltype(&OccupantRange));
			static const auto query = []() -> Query {
				const auto module = GetModuleHandleW(L"Kaleidoscope.dll");
				if (!module) return nullptr;
				auto proc = GetProcAddress(module, "Kaleidoscope_QueryGarrisonThreat");
				if (!proc) proc = GetProcAddress(module, "_Kaleidoscope_QueryGarrisonThreat");
				return reinterpret_cast<Query>(proc);
			}();
			if (query)
			{
				const int range = query(garrison, victim, OccupantRange);
				if (range >= 0) return range;
			}
		}
		auto* firer = garrison && garrison->Type->Bunker && garrison->BunkerLinkedItem
			? garrison->BunkerLinkedItem : c;
		auto* threat = Weapon(firer, victim);
		if (!threat) return 0;
		if (garrison) {
			if (!threat->Projectile->AG || threat->Damage *
				GeneralUtils::GetWarheadVersusArmor(threat->Warhead, victim, victim->GetTechnoType()) <= 0.0)
				return 0;
		}
		else if (!threat->Warhead->MindControl) return 0;
		const int range = WeaponTypeExt::GetRangeWithModifiers(threat, firer);
		if (range < 0) return 32768;
		if (firer != c) return range + RulesClass::Instance->BunkerWeaponRangeBonus * Unsorted::LeptonsPerCell;
		return range + (garrison ? garrison->GetOccupyRangeBonus() * Unsorted::LeptonsPerCell : 0);
	}

	void ReviewRoute(FootClass* u, TechnoExt* ext)
	{
		if (u->IsMindControlled() || u->Transporter || u->Deactivated ||
			!u->IsArmed() || AITaskRegistry::UnitHeld(u) || AICombatSupport::OwnsTeam(u->Team))
			return;
		auto* dest = u->Destination;
		auto* target = abstract_cast<TechnoClass*>(u->Target);
		const auto from = u->GetMapCoords();
		if (ext->BypassUntil > Now() && target && target == ext->BypassTarget
			&& u->CurrentMission == Mission::Attack && OccupiedPosition(abstract_cast<BuildingClass*>(target))
			&& Enemy(u->Owner, target))
			return;
		if (ext->BypassUntil)
		{
			const bool moving = u->CurrentMission == Mission::Move || u->QueuedMission == Mission::Move;
			const bool detouring = moving && dest && dest->WhatAmI() == AbstractType::Cell
				&& CellClass::Coord2Cell(dest->GetCoords()) == ext->BypassCell;
			const bool arrived = !target && !dest && Dist(from, ext->BypassCell) <= 2;
			if (detouring && Now() < ext->BypassUntil && from != ext->BypassCell)
				return;
			auto* resume = ext->BypassTarget;
			ext->BypassUntil = 0;
			ext->BypassTarget = nullptr;
			if (detouring || arrived)
			{
				if (Enemy(u->Owner, resume) && Weapon(u, resume))
					Attack(u, resume);
				else if (auto* cell = MapClass::Instance.TryGetCellAt(ext->BypassGoal))
				{
					u->SetDestination(cell, true);
					u->QueueMission(Mission::Move, true);
				}
				// The host must build the resumed path before RouteExposed reads
				// PathDirections again. They can still describe the detour here.
				Trace("bypass-resumed", u->Owner, u);
				return;
			}
		}
		if ((!target && !dest) || (u->CurrentMission != Mission::Attack && u->CurrentMission != Mission::Move &&
								   u->CurrentMission != Mission::AttackMove && u->CurrentMission != Mission::Hunt))
			return;
		const auto goal = target ? target->GetMapCoords() : CellClass::Coord2Cell(dest->GetCoords());
		const double dx = goal.X - from.X, dy = goal.Y - from.Y;
		const double length = std::max(1.0, std::hypot(dx, dy));
		const unsigned start = unsigned(u->UniqueID) + unsigned(Now() / 15) * 7;
		for (size_t i = 0; i < std::min<size_t>(RouteThreats.size(), 16); ++i)
		{
			auto* c = RouteThreats[(start + i) % RouteThreats.size()];
			if (!Live(c) || c->Deactivated)
				continue;
			const auto center = c->GetMapCoords();
			if (Dist(center, from) > 64 * 64 || !Enemy(u->Owner, c) || !c->DiscoveredByComputer ||
				c->VisualCharacter(true, u->Owner) == VisualType::Hidden)
				continue;
			auto* building = abstract_cast<BuildingClass*>(c);
			const bool garrison = OccupiedPosition(building) && !u->IsInAir() && !u->GetTechnoType()->Naval
				&& (u->WhatAmI() == AbstractType::Infantry || u->WhatAmI() == AbstractType::Unit);
			if (!garrison && (!Config.Avoid || !c->CaptureManager || u->GetTechnoType()->ImmuneToPsionics))
				continue;
			const int range = RouteThreatRange(c, garrison ? building : nullptr, u);
			if (range <= 0) continue;
			const double radius = range / 256.0 + 1;
			if (std::hypot(center.X - from.X, center.Y - from.Y) > radius + 12 ||
				!RouteExposed(u, goal, center, radius))
				continue;
			auto* own = Weapon(u, c);
			const int ownRange = own ? WeaponTypeExt::GetRangeWithModifiers(own, u) : 0;
			if (own && (ownRange < 0 || (garrison ? ownRange > range : ownRange >= range))
				&& (!garrison || (own->Projectile->AG && own->Damage *
					GeneralUtils::GetWarheadVersusArmor(own->Warhead, c, c->GetTechnoType()) > 0.0)))
			{
				if (u->Target != c)
				{
					Attack(u, c);
					if (garrison) Trace("engage-garrison", u->Owner, u);
				}
				if (garrison) {
					ext->BypassTarget = c;
					ext->BypassUntil = Now() + 60;
				}
				return;
			}
			// Team members prefer the same flank, with the other flank as a fallback.
			const unsigned group = u->Team ? u->Team->UniqueID : u->UniqueID;
			const int sign = ((group ^ c->UniqueID) & 1u) ? 1 : -1;
			// If the original order was to storm the garrison itself, resuming
			// that order at the flank would send short-range units straight back in.
			const bool storming = garrison && (target == c || (!target && goal == center));
			auto* resume = storming ? Objective(u, Opponent(u->Owner), building) : target;
			const auto rememberGoal = [&](CellStruct waypoint) {
				ext->BypassTarget = resume;
				ext->BypassGoal = storming ? (resume ? resume->GetMapCoords() : waypoint) : goal;
				ext->BypassCell = waypoint;
			};
			for (int side : {sign, -sign})
			{
				CellStruct at{short(std::lround(center.X - side * dy / length * (radius + 3))),
							  short(std::lround(center.Y + side * dx / length * (radius + 3)))};
				if (Dist(from, at) < 3 || !Walkable(u, at) ||
					SegmentDistance(from, at, center) + 0.5 <
						std::min(radius, std::hypot(from.X - center.X, from.Y - center.Y)))
					continue;
				rememberGoal(at);
				ext->BypassUntil = Now() + 120;
				if (garrison) Trace("bypass-garrison", u->Owner, u);
				u->SetTarget(nullptr);
				u->SetDestination(MapClass::Instance.GetCellAt(at), true);
				u->QueueMission(Mission::Move, true);
				return;
			}
			// If both flanks are closed, fall back a few cells towards the approach side.
			const double away = std::max(1.0, std::hypot(from.X - center.X, from.Y - center.Y));
			const CellStruct retreat{short(std::lround(center.X + (from.X - center.X) * (radius + 3) / away)),
									 short(std::lround(center.Y + (from.Y - center.Y) * (radius + 3) / away))};
			if (Dist(from, retreat) > 2 && Walkable(u, retreat))
			{
				rememberGoal(retreat);
				ext->BypassUntil = Now() + 90;
				u->SetTarget(nullptr);
				u->SetDestination(MapClass::Instance.GetCellAt(retreat), true);
				u->QueueMission(Mission::Move, true);
			}
			return;
		}
	}
} // namespace

bool AIStrategy::BarracksFirst(HouseClass* h)
{
	return Config.Opening && Active(h);
}
bool AIStrategy::ForwardBases(HouseClass* h)
{
	return Config.Outposts && Active(h);
}
bool AIStrategy::CaptureBases(HouseClass* h)
{
	return Config.Raids && Active(h);
}
bool AIStrategy::Detouring(FootClass* u)
{
	const auto* ext = TechnoExt::Fetch(u);
	if (ext->BypassUntil <= Now() || !Active(u->Owner)) return false;
	if (u->CurrentMission == Mission::Move || u->QueuedMission == Mission::Move) return true;
	return u->Target && u->Target == ext->BypassTarget && Enemy(u->Owner, ext->BypassTarget)
		&& OccupiedPosition(abstract_cast<BuildingClass*>(ext->BypassTarget));
}
void AIStrategy::Damage(TechnoClass* t, TechnoClass* attacker, int damage)
{
	if (Config.SellHealth && damage > 0 && t->WhatAmI() == AbstractType::Building && Active(t->Owner) &&
		attacker && !t->Owner->IsAlliedWith(attacker->Owner))
		TechnoExt::Fetch(t)->LastSiegeHit = Now();
}
void AIStrategy::Tick()
{
	if (Frame == Now() || Phobos::IsLoadingSaveGame || !AITaskRegistry::Assisted() ||
		SessionClass::IsCampaign())
		return;
	Frame = Now();
	for (int i = 0; i < std::min(Config.Budget, TechnoClass::Array.Count); ++i)
	{
		if (Cursor >= TechnoClass::Array.Count)
			Cursor = 0;
		auto* t = TechnoClass::Array[Cursor++];
		if (!Live(t))
			continue;
		// Use the existing rolling scan and serialized threat list. No second map scan.
		auto* structure = abstract_cast<BuildingClass*>(t);
		if ((Config.Avoid && t->CaptureManager) || OccupiedPosition(structure))
		{
			if (std::find(RouteThreats.begin(), RouteThreats.end(), t) == RouteThreats.end())
				RouteThreats.push_back(t);
		}
		else if (structure && (structure->Type->CanBeOccupied || structure->Type->Bunker))
			std::erase(RouteThreats, t);
		if (!Active(t->Owner))
			continue;
		auto* ext = TechnoExt::Fetch(t);
		if (auto* b = abstract_cast<BuildingClass*, true>(t))
		{
			if (Config.SellHealth)
				ReviewSale(b, ext);
		}
		else if (auto* unit = abstract_cast<FootClass*>(t))
		{
			// Temporary sorties and the weapons mounted on them already have an owner
			// for their mission. A field order can discard their scripted attack point.
			if (HasSortieMission(unit, ext))
				continue;
			if (Config.Assault)
				Assault(unit, ext);
			if (Config.Outposts && ext->RallyUntil &&
				(Now() >= ext->RallyUntil || !unit->Destination || Dist(unit->GetMapCoords(), ext->RallyAt) <= 9))
			{
				ext->RallyUntil = 0;
				if ((!unit->Team || unit->Team->Type->IsBaseDefense) && !AITaskRegistry::UnitHeld(unit) &&
					(unit->CurrentMission == Mission::Move || unit->CurrentMission == Mission::Guard))
					if (auto* target = Objective(unit, Opponent(unit->Owner)))
						Attack(unit, target);
			}
			if (Config.Outposts && !ext->RallyUntil && unit->QueuedMission == Mission::None)
				AIBaseGrowth::GuardForwardYard(unit);
			if (!RouteThreats.empty() || ext->BypassUntil)
				ReviewRoute(unit, ext);
		}
	}
}
AbstractClass* AIStrategy::ResolveTarget(TechnoClass* u, AbstractClass* target)
{
	if (!Config.Rescue || !target)
		return target;
	auto* foot = abstract_cast<FootClass*>(u);
	if (!foot || !foot->Team)
		return target;
	auto* victim = abstract_cast<TechnoClass*>(target);
	if (!victim || !victim->MindControlledBy || !victim->MindControlledBy->CaptureManager || !Active(u->Owner) ||
		!u->Owner->IsAlliedWith(victim->GetOriginalOwner()))
		return target;
	auto* controller = victim->MindControlledBy;
	return Enemy(u->Owner, controller) ? controller : nullptr;
}
void AIStrategy::Rescue(TeamClass* team, TechnoClass* controller)
{
	if (!Config.Rescue || !Active(team->Owner) || !Enemy(team->Owner, controller))
		return;
	TeamExt::Fetch(team)->AssaultUntil = 0;
	AIRetarget::RedirectSupport(team, controller);
	for (auto* u = team->FirstUnit; u; u = u->NextTeamMember)
	{
		if (!Live(u) || u->Owner != team->Owner)
			continue;
		if (Weapon(u,controller))
			Attack(u,controller);
		else if (u->Target && ResolveTarget(u,u->Target)!=u->Target)
			u->SetTarget(nullptr);
	}
	Trace("rescue", team->Owner, controller);
}
bool AIStrategy::Mobilized(TeamClass* team)
{
	if (!Config.Assault || !team->Type->IsBaseDefense || !Active(team->Owner))
		return false;
	auto* ext = TeamExt::Fetch(team);
	if (ext->AssaultUntil > Now())
		return !AICombatSupport::OwnsTeam(team);
	if (ext->AssaultUntil)
	{
		ext->AssaultUntil = 0;
		for (auto* u = team->FirstUnit; u; u = u->NextTeamMember)
			if (Live(u) && u->Owner == team->Owner && TechnoExt::Fetch(u)->AssaultEpoch >= 0 && AssaultEligible(u) &&
				!AITaskRegistry::UnitHeld(u))
			{
				u->SetTarget(nullptr);
				u->SetDestination(nullptr, false);
				u->QueueMission(Mission::Guard, true);
			}
	}
	return false;
}
void AIStrategy::ReviewTeam(TeamClass* team)
{
	if (!Config.Chase || !Active(team->Owner) || !AttackLine(team) || AICombatSupport::OwnsTeam(team))
		return;
	auto* ext = TeamExt::Fetch(team);
	if (ext->StrategyReview > Now())
		return;
	ext->StrategyReview = Now() + 30;
	auto* lead = team->FetchALeader();
	if (lead && ext->PressureBuilding >= 0)
	{
		auto* b = abstract_cast<BuildingClass*>(team->Focus);
		if (!b || int(b->UniqueID) != ext->PressureBuilding)
			ext->PressureBuilding = -1;
		else
		{
			const auto at = lead->GetMapCoords();
			for (int y = -6; y <= 6; ++y)
				for (int x = -6; x <= 6; ++x)
				{
					auto* cell = MapClass::Instance.TryGetCellAt(CellStruct{short(at.X + x), short(at.Y + y)});
					if (!cell)
						continue;
					for (auto* obj = cell->GetContent(); obj; obj = obj->NextObject)
					{
						auto* defender = abstract_cast<FootClass*>(obj);
						if (!Enemy(team->Owner, defender) || !lead->IsCloseEnoughToAttack(defender) ||
							(int(defender->UniqueID) != ext->KiteTarget &&
							 (!defender->Target ||
							  !team->Owner->IsAlliedWith(abstract_cast<TechnoClass*>(defender->Target)))))
							continue;
						if (!Weapon(lead, defender))
							continue;
						AIRetarget::RedirectSupport(team, defender);
						ext->PressureBuilding = -1;
						ext->KiteTarget = -1;
						return;
					}
				}
			return;
		}
	}
	auto* quarry = abstract_cast<FootClass*>(team->Focus);
	if (!lead || !Enemy(team->Owner, quarry) || lead->IsCloseEnoughToAttack(quarry))
	{
		ext->KiteTarget = -1;
		return;
	}
	const auto at = quarry->GetMapCoords();
	const int distance = lead->DistanceFrom(quarry);
	if (ext->KiteTarget != int(quarry->UniqueID) || distance + 256 < ext->KiteDistance)
	{
		ext->KiteTarget = quarry->UniqueID;
		ext->KiteDistance = distance;
		ext->KiteSince = Now();
		ext->KiteCell = at;
		return;
	}
	if (Now() - ext->KiteSince < Config.Chase)
		return;
	const bool moved = Dist(at, ext->KiteCell) >= 4;
	ext->KiteSince = Now();
	ext->KiteDistance = distance;
	ext->KiteCell = at;
	if (!moved)
		return;
	if (auto* building = Objective(lead, quarry->Owner))
	{
		ext->PressureBuilding = building->UniqueID;
		AIRetarget::RedirectSupport(team, building);
		Trace("pursuit-to-building", team->Owner, building);
	}
}
void AIStrategy::Raid(TeamClass* team, bool capture)
{
	auto* h = team->Owner;
	if (!CaptureBases(h))
	{
		team->StepCompleted = true;
		return;
	}
	auto* ext = TeamExt::Fetch(team);
	if (capture && ext->RaidTarget < 0)
	{
		team->StepCompleted = true;
		return;
	}
	if (!ext->RaidUntil)
		ext->RaidUntil = Now() + 1200;
	if (Now() >= ext->RaidUntil)
	{
		ext->RaidUntil = 0;
		ext->RaidTarget = -1;
		team->StepCompleted = true;
		return;
	}
	if (Now() < ext->StrategyReview)
		return;
	ext->StrategyReview = Now() + 20;
	auto* enemy = Opponent(h);
	auto* leader = team->FetchALeader();
	if (!enemy || !leader)
	{
		team->StepCompleted = true;
		ext->RaidUntil = 0;
		ext->RaidTarget = -1;
		return;
	}
	auto& list = BuildingClass::Array;
	BuildingClass* target = nullptr;
	if (ext->RaidTarget != -1)
	{
		const auto hint = ext->RaidIndex;
		if (hint >= 0 && hint < list.Count && int(list[hint]->UniqueID) == ext->RaidTarget)
			target = list[hint];
		else
			for (auto* b : list)
				if (int(b->UniqueID) == ext->RaidTarget)
				{
					target = b;
					ext->RaidIndex = list.FindItemIndex(b);
					break;
				}
		if (!Live(target) || h->IsAlliedWith(target->Owner))
		{
			if (capture)
			{
				team->StepCompleted = true;
				ext->RaidUntil = 0;
				ext->RaidTarget = -1;
				return;
			}
			target = nullptr;
			ext->RaidTarget = -1;
		}
	}
	if (!target)
	{
		int best = INT_MAX;
		const unsigned start = unsigned(team->CreationFrame) + unsigned(Now() / 20) * 31;
		for (int i = 0; i < std::min(48, list.Count); ++i)
		{
			auto* b = list[(start + i) % list.Count];
			if (!Live(b) || !b->DiscoveredByComputer || !b->Type->Capturable || h->IsAlliedWith(b->Owner) ||
				b->MindControlledBy)
				continue;
			const int distance = Dist(b->GetMapCoords(), enemy->GetBaseCenter());
			if (distance > 32 * 32 ||
				(b->Owner != enemy && !b->Owner->IsNeutral() && !b->Owner->Type->MultiplayPassive))
				continue;
			if (b->Type->Factory == AbstractType::None &&
				RulesClass::Instance->NeutralTechBuildings.FindItemIndex(b->Type) < 0)
				continue;
			const int score = distance + Dist(leader->GetMapCoords(), b->GetMapCoords()) / 8;
			if (score < best && (leader->IsInAir() || leader->IsLandZoneClear(b)))
			{
				best = score;
				target = b;
				ext->RaidIndex = (start + i) % list.Count;
			}
		}
		if (!target)
			return;
		ext->RaidTarget = target->UniqueID;
		Trace("raid-objective", h, target);
	}
	bool waiting = false, engineer = false;
	for (auto* u = team->FirstUnit; u; u = u->NextTeamMember)
	{
		if (!Live(u) || u->Transporter || u->Owner != h)
			continue;
		if (capture)
		{
			auto* inf = abstract_cast<InfantryClass*, true>(u);
			if (!inf || !inf->Type->Engineer || Dist(inf->GetMapCoords(), target->GetMapCoords()) > 12 * 12)
				continue;
			engineer = true;
			if (inf->Destination != target && inf->Target != target)
			{
				inf->SetDestination(target, true);
				inf->QueueMission(Mission::Capture, true);
			}
		}
		else if (u->Passengers.NumPassengers > 0 && Dist(u->GetMapCoords(), target->GetMapCoords()) > 25)
		{
			waiting = true;
			// Route to a navigable neighbor, keeping the structure's occupied cell out of the path.
			int best = INT_MAX;
			CellClass* exit = nullptr;
			const auto center = target->GetMapCoords();
			for (int x = -3; x <= 3; ++x)
				for (int y = -3; y <= 3; ++y)
				{
					CellStruct at{short(center.X + x), short(center.Y + y)};
					const int d = Dist(u->GetMapCoords(), at);
					if (d < best && (u->IsInAir() || Walkable(u, at)) &&
						MapClass::Instance.IsWithinUsableArea(at, false))
					{
						best = d;
						exit = MapClass::Instance.GetCellAt(at);
					}
				}
			if (exit && u->Destination != exit)
			{
				u->SetDestination(exit, true);
				u->QueueMission(Mission::Move, true);
			}
		}
	}
	if ((capture && !engineer) || (!capture && !waiting))
	{
		ext->RaidUntil = 0;
		if (capture)
			ext->RaidTarget = -1;
		team->StepCompleted = true;
	}
}
void AIStrategy::LoadRules(CCINIClass* ini)
{
	AssaultRoster.clear();
	RosterTaskForceCount = -1;
	auto boolean = [&](const char* key, bool& v) { v = ini->ReadBool("AI", key, v); };
	boolean("AI.Strategy.BarracksFirst", Config.Opening);
	boolean("AI.Strategy.ForwardBases", Config.Outposts);
	boolean("AI.Strategy.CaptureRaids", Config.Raids);
	boolean("AI.Strategy.RescueControlled", Config.Rescue);
	boolean("AI.Strategy.AvoidControl", Config.Avoid);
	boolean("AI.System.Diagnostics", Diagnostics);
	Config.Assault = std::clamp(ini->ReadInteger("AI", "AI.Strategy.AssaultPeriod", Config.Assault), 0, 180000);
	if (Config.Assault > 0)
		Config.Assault = std::max(600, Config.Assault);
	Config.Chase = std::clamp(ini->ReadInteger("AI", "AI.Strategy.ChaseFrames", Config.Chase), 0, 3600);
	Config.SellHealth =
		std::clamp(ini->ReadInteger("AI", "AI.Strategy.SellHealthPercent", Config.SellHealth), 0, 100);
	Config.Budget = std::clamp(ini->ReadInteger("AI", "AI.Strategy.ScanBudget", Config.Budget), 1, 64);
}
void AIStrategy::PointerGotInvalid(void* p, bool removed)
{
	if (removed && !RouteThreats.empty())
		std::erase(RouteThreats, static_cast<TechnoClass*>(p));
}
void AIStrategy::Clear()
{
	Config = {};
	Cursor = 0;
	Frame = SaleFrame = -1;
	RouteThreats.clear();
	AssaultRoster.clear();
	RosterTaskForceCount = -1;
	AssaultReports = OtherReports = 0;
	Diagnostics = false;
}
bool AIStrategy::SaveGlobals(PhobosStreamWriter& s)
{
	Config.Stream(s);
	return s.Process(Cursor).Process(RouteThreats).Process(Diagnostics).Success();
}
bool AIStrategy::LoadGlobals(PhobosStreamReader& s)
{
	Clear();
	Config.Stream(s);
	return s.Process(Cursor).Process(RouteThreats, true).Process(Diagnostics).Success();
}
