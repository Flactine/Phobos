#include "AICombatSupport.h"
#include "AIRetarget.h"
#include "AITaskRegistry.h"
#include <FootClass.h>
#include <TeamClass.h>
#include <ScriptClass.h>
#include <SessionClass.h>
#include <WeaponTypeClass.h>
#include <BulletTypeClass.h>
#include <UnitTypeClass.h>
#include <BuildingTypeClass.h>
#include <AircraftClass.h>
#include <MapClass.h>
#include <Ext/Script/Body.h>
#include <Ext/Team/Body.h>
#include <Utilities/TargetEnvironment.h>
#include <Utilities/GeneralUtils.h>
#include <Utilities/SavegameDef.h>
#include <Phobos.h>
#include <algorithm>
#include <array>
#include <unordered_map>

namespace
{
	struct Configuration
	{
		bool Enabled = false, Diagnostics = false;
		int Interval = 4, ScanBudget = 32, PairBudget = 16, OrderBudget = 2, Radius = 20, Quiet = 180, Duration = 600, Responders = 4;
		int NavalRadius = 64;
		int ChaseRadius = 12, NavalChaseRadius = 64;
		template<class S> void Serialize(S& s)
		{
			s.Process(Enabled).Process(Diagnostics).Process(Interval).Process(ScanBudget).Process(PairBudget).Process(OrderBudget)
				.Process(Radius).Process(Quiet).Process(Duration).Process(Responders).Process(NavalRadius)
				.Process(ChaseRadius).Process(NavalChaseRadius);
		}
	} Config;
	struct Incident
	{
		HouseClass* Owner = nullptr;
		TechnoClass *Victim = nullptr, *Attacker = nullptr;
		unsigned Serial = 0;
		int LastDamage = 0;
		int Priority = 0; // 0: cross-domain mobile, 1: fleet/yard, 2: shore bombardment
		CoordStruct Anchor {};
		unsigned Source = 0;
		bool FromSpawn = false, Reported = false;
		template<class S> void Serialize(S& s, bool pointers)
		{
			s.Process(Owner, pointers).Process(Victim, pointers).Process(Attacker, pointers).Process(Serial).Process(LastDamage);
			s.Process(Priority).Process(Anchor).Process(Source).Process(FromSpawn);
		}
	};
	struct Order
	{
		HouseClass* Owner = nullptr;
		FootClass* Unit = nullptr;
		TechnoClass* Attacker = nullptr;
		TeamClass* Team = nullptr;
		AbstractClass* Previous = nullptr;
		ScriptClass* Script = nullptr;
		int Line = -1, Started = 0, Priority = 0, Role = 0;
		unsigned IncidentID = 0;
		AITaskRegistry::ID Task = 0;
		CoordStruct ProtectAt {}, ReturnAt {};
		bool Returning = false, ReturnStarted = false, SentReturn = false;
		FootClass* ReturnCursor = nullptr;
		int ReturnFrame = -1, ReturnSince = 0;
		template<class S> void Serialize(S& s, bool pointers)
		{
			s.Process(Owner, pointers).Process(Unit, pointers).Process(Attacker, pointers).Process(Team, pointers)
				.Process(Previous, pointers).Process(Script, pointers).Process(Line).Process(Started).Process(IncidentID).Process(Task);
			s.Process(Priority).Process(Role);
			s.Process(ProtectAt).Process(ReturnAt).Process(Returning).Process(ReturnStarted).Process(SentReturn)
				.Process(ReturnCursor, pointers).Process(ReturnSince);
		}
	};
	std::array<Incident, 32> Incidents {};
	std::array<Order, 64> Orders {};
	std::unordered_map<TeamClass*, size_t> TeamOrders;
	std::unordered_map<FootClass*, size_t> UnitOrders;
	FootClass* CommandUnit = nullptr;
	bool Restoring = false;
	int Frame = -1, Cursor = 0, Review = 0, Summary = 0;
	unsigned NextSerial = 1, Details = 0;
	unsigned long long Events = 0, Dropped = 0, Scans = 0, Eligible = 0, Assigned = 0, Released = 0;
	unsigned long long LeashStops = 0, LeashDenied = 0, ReturnCompleted = 0, ReturnExpired = 0;
	long long WorkTicks = 0, PeakTicks = 0;
	struct Measure
	{
		LARGE_INTEGER Start {};
		Measure() { if (Config.Diagnostics) QueryPerformanceCounter(&Start); }
		~Measure()
		{
			if (Start.QuadPart)
			{
				LARGE_INTEGER end {}; QueryPerformanceCounter(&end);
				const auto elapsed = end.QuadPart - Start.QuadPart;
				WorkTicks += elapsed; PeakTicks = std::max(PeakTicks, elapsed);
			}
		}
	};
	int Now() { return Unsorted::CurrentFrame; }
	bool Active(HouseClass* owner)
	{
		return owner && !owner->Defeated && !owner->IsControlledByHuman() && !owner->Type->MultiplayPassive && !SessionClass::IsCampaign();
	}
	bool Live(TechnoClass* object)
	{
		return ScriptExt::IsUnitAvailable(object, true);
	}
	bool Sea(TechnoClass* object)
	{
		return object && object->WhatAmI() == AbstractType::Unit && object->GetTechnoType()->Naval && !object->IsInAir();
	}
	int RoleOf(FootClass* unit)
	{
		return unit->WhatAmI() == AbstractType::Aircraft || unit->IsInAir() ? 1 : Sea(unit) ? 2 : 0;
	}
	TechnoClass* Platform(TechnoClass* source)
	{
		// SpawnManager sets this link on both spawned aircraft and missiles.
		// Follow a bounded chain only inside the same owning house. A dying
		// missile can still name its live platform at the damage entry point.
		for (int n = 0; source && n < 4; ++n)
		{
			const auto type = source->GetTechnoType();
			auto* parent = source->SpawnOwner;
			if ((!type->Spawned && !type->MissileSpawn) || !parent || parent == source || parent->Owner != source->Owner) break;
			source = parent;
		}
		return source;
	}
	CoordStruct Protect(const Incident& incident)
	{
		return incident.Anchor;
	}
	double Distance2(const CoordStruct& a, const CoordStruct& b)
	{
		const double x = double(a.X) - b.X, y = double(a.Y) - b.Y;
		return x * x + y * y;
	}
	bool Threat(const Incident& incident)
	{
		const auto owner = incident.Owner;
		const auto attacker = incident.Attacker;
		const double radius = (incident.Priority ? Config.NavalRadius : Config.Radius) * 256.0;
		const bool victim = incident.Priority ? (!Live(incident.Victim) || incident.Victim->Owner == owner)
			: Live(incident.Victim) && incident.Victim->Owner == owner;
		return incident.Serial && Active(owner) && victim
			&& Live(attacker) && attacker->Owner && !owner->IsAlliedWith(attacker->Owner)
			&& Now() - incident.LastDamage <= Config.Quiet
			&& (incident.Priority ? Sea(attacker) && attacker->DiscoveredByComputer : incident.Victim->IsInAir() != attacker->IsInAir())
			&& attacker->VisualCharacter(true, owner) != VisualType::Hidden
			&& Distance2(Protect(incident), attacker->Location) <= radius * radius;
	}
	bool AttackTeam(TeamClass* team, HouseClass* owner)
	{
		if (!team || team->Owner != owner || !team->Type || team->Type->Suicide || team->IsSuspended
			|| team->IsReforming || team->NeedsReGrouping || team->IsLeavingMap || team->StepCompleted
			|| !team->CurrentScript || !team->CurrentScript->Type) return false;
		if (TeamExt::Fetch(team)->RetargetSupportDispatch && !AICombatSupport::OwnsTeam(team)) return false;
		// A construction vehicle's deployment/escort group stays with its job.
		if (const auto force = team->Type->TaskForce)
			for (int i = 0; i < std::min(6, force->CountEntries); ++i)
				if (force->Entries[i].Type && force->Entries[i].Type->WhatAmI() == AbstractType::UnitType
					&& force->Entries[i].Type->DeploysInto) return false;
		const auto script = team->CurrentScript;
		const int line = script->CurrentMission;
		if (line < 0 || line >= script->Type->ActionsCount) return false;
		const auto action = script->Type->ScriptActions[line];
		// Native general attack only. Transport, deployment, special attack lists
		// and quarry 8 retain their own semantics and membership.
		return action.Action == 0 && action.Argument >= 1 && action.Argument <= 11 && action.Argument != 8;
	}
	bool BasicAvailable(FootClass* unit)
	{
		if (!Live(unit) || !Active(unit->Owner) || unit->Transporter || unit->BunkerLinkedItem || unit->SlaveOwner
			|| unit->ShouldEnterAbsorber || unit->ShouldEnterOccupiable || unit->ShouldGarrisonStructure
			|| unit->Deactivated || unit->IsBeingWarpedOut() || unit->SpawnOwner) return false;
		const auto type = unit->GetTechnoType();
		if (type->ResourceGatherer || type->Spawned || type->MissileSpawn) return false;
		if (type->WhatAmI() == AbstractType::UnitType)
		{
			const auto vehicle = static_cast<UnitTypeClass*>(type);
			if (vehicle->Harvester || vehicle->Weeder) return false;
		}
		return true;
	}
	Order* Current(FootClass* unit)
	{
		const auto team = TeamOrders.find(unit->Team);
		if (team != TeamOrders.end()) return &Orders[team->second];
		const auto stock = UnitOrders.find(unit);
		return stock == UnitOrders.end() ? nullptr : &Orders[stock->second];
	}
	bool Joined(FootClass* unit)
	{
		// Match ScriptExt::FindTheTeamLeader: aircraft do not require the
		// ground-member initiation flag to participate in their attack Team.
		return unit->IsInitiated || unit->WhatAmI() == AbstractType::Aircraft;
	}
	bool SameTeam(const Order& order);
	bool Available(FootClass* unit, const Incident& incident)
	{
		const int role = RoleOf(unit);
		if (incident.Priority ? role == 0 : role == 2) return false;
		if (const auto old = Current(unit))
		{
			if (incident.Priority <= old->Priority || old->Owner != unit->Owner || !AITaskRegistry::Valid(old->Task)) return false;
			if (AITaskRegistry::UnitHeld(unit, old->Task)) return false;
			if (unit->Team) return Joined(unit) && AttackTeam(unit->Team, unit->Owner) && SameTeam(*old);
			return !old->Team && unit->Target == old->Attacker && !unit->Transporter;
		}
		if (AITaskRegistry::UnitHeld(unit)) return false;
		if (unit->Team) return Joined(unit) && AttackTeam(unit->Team, unit->Owner) && !AICombatSupport::OwnsTeam(unit->Team);
		return !unit->Target && !unit->Destination && unit->QueuedMission == Mission::None
			&& (unit->CurrentMission == Mission::Guard || unit->CurrentMission == Mission::Area_Guard
				|| unit->CurrentMission == Mission::Sleep || unit->CurrentMission == Mission::Stop)
			&& unit->CanBeRecruited(unit->Owner);
	}
	bool CanFight(FootClass* unit, TechnoClass* enemy)
	{
		const int index = unit->SelectWeapon(enemy);
		const auto slot = index >= 0 ? unit->GetWeapon(index) : nullptr;
		const auto weapon = slot ? slot->WeaponType : nullptr;
		if (!weapon || !weapon->Projectile || !weapon->Warhead || (weapon->Damage <= 0 && !weapon->Spawner)
			|| (enemy->IsInAir() ? !weapon->Projectile->AA : !weapon->Projectile->AG)
			|| GeneralUtils::GetWarheadVersusArmor(weapon->Warhead, enemy, enemy->GetTechnoType()) <= 0
			|| TargetEnvironment::RejectWeapon(unit, enemy, weapon, index)) return false;
		// 6FC090 delegates to Can_Fire with range checking disabled. A distant
		// helper must be allowed to travel into range before it can shoot.
		const auto error = unit->GetFireErrorWithoutRange(enemy, index);
		return error == FireError::OK || error == FireError::REARM || error == FireError::FACING
			|| error == FireError::ROTATING || error == FireError::MOVING || error == FireError::CLOAKED
			|| error == FireError::MUST_DEPLOY;
	}
	void Trace(const char* phase, const Order& order)
	{
		if (!Config.Diagnostics || Details >= 128) return;
		++Details;
		Debug::Log("[AICombatSupport] revision=2 phase=%s id=%llu incident=%u priority=%d role=%d house=%d unit=%u team=%s enemy=%u frame=%d pid=%lu tick=%lu\n",
			phase, order.Task, order.IncidentID, order.Priority, order.Role, order.Owner ? order.Owner->ArrayIndex : -1,
			order.Unit ? order.Unit->UniqueID : 0, order.Team && order.Team->Type ? order.Team->Type->ID : "none",
			order.Attacker ? order.Attacker->UniqueID : 0, Now(), GetCurrentProcessId(), GetTickCount());
	}
	bool SameTeam(const Order& order)
	{
		return order.Team && order.Team->Owner == order.Owner && order.Team->CurrentScript == order.Script
			&& order.Script && order.Script->CurrentMission == order.Line && !order.Team->StepCompleted
			&& order.Team->Focus == order.Attacker;
	}
	bool InLeash(const Order& order)
	{
		const double radius = (order.Priority ? Config.NavalChaseRadius : Config.ChaseRadius) * 256.0;
		const double starting = Distance2(order.ProtectAt, order.ReturnAt);
		return Live(order.Attacker) && Live(order.Unit)
			&& (Distance2(order.ProtectAt, order.Attacker->Location) <= radius * radius || order.Unit->IsCloseEnoughToAttack(order.Attacker))
			&& Distance2(order.ProtectAt, order.Unit->Location) <= std::max(radius * radius, starting) + 512.0 * 512.0;
	}
	void Finish(Order& order, bool restore)
	{
		Trace(restore ? "support-ended" : "support-interrupted", order);
		TeamOrders.erase(order.Team);
		UnitOrders.erase(order.Unit);
		// Change native objects while the record is still registered: invalidation
		// can null these pointers synchronously during a virtual call.
		if (restore && Active(order.Owner) && order.Team && SameTeam(order)) AIRetarget::RedirectSupport(order.Team, order.Previous);
		else if (restore && !order.Team && Live(order.Unit) && order.Unit->Owner == order.Owner && !order.Unit->Team
			&& order.Attacker && order.Unit->Target == order.Attacker)
		{
			order.Unit->SetTarget(nullptr);
			if (order.Unit) order.Unit->SetDestination(nullptr, false);
			if (order.Unit) order.Unit->QueueMission(Mission::Guard, true);
		}
		AITaskRegistry::Finish(order.Task, restore ? AITaskRegistry::End::Completed : AITaskRegistry::End::Reassigned);
		order = {}; ++Released;
	}
	bool BeginReturn(Order& order)
	{
		++LeashStops;
		// Aircraft retain native airport return/attack ownership. The leash
		// still ends their support; ground and fleet responders withdraw first.
		if (order.Role == 1) { if(order.Previous==order.Attacker)order.Previous=nullptr; Finish(order, true); return false; }
		order.Returning = true; order.ReturnSince = Now();
		Trace("leash-return", order); return true;
	}
	bool ReturnWork(Order& order)
	{
		if (order.ReturnFrame == Now()) return true;
		order.ReturnFrame = Now();
		if (!Live(order.Unit) || order.Unit->Owner != order.Owner || !Active(order.Owner)
			|| !AITaskRegistry::Valid(order.Task)
			|| (order.Team && !SameTeam(order)) || (!order.Team && order.Unit->Team))
		{ Finish(order, false); return false; }
		if (Now() - order.ReturnSince >= 600)
		{
			++ReturnExpired; Trace("return-expired",order);
			if (order.Previous == order.Attacker) order.Previous = nullptr;
			Finish(order,true);return false;
		}
		const auto cell = CellClass::Coord2Cell(order.ReturnAt);
		auto* destination = MapClass::Instance.TryGetCellAt(cell);
		if (!destination || !MapClass::Instance.IsWithinUsableArea(cell, false)) { Finish(order, true); return false; }
		if (!order.ReturnStarted)
		{
			order.ReturnStarted = true;
			order.ReturnCursor = order.Team ? order.Team->FirstUnit : order.Unit;
		}
		if (order.ReturnCursor)
		{
			auto* member = order.ReturnCursor;
			if (!AIRetarget::TakeSupportOrderBudget()) return true;
			order.ReturnCursor = order.Team ? member->NextTeamMember : nullptr;
			if (Live(member) && member->Owner == order.Owner && member->Team == order.Team && !member->Transporter)
			{
				if (const auto aircraft = abstract_cast<AircraftClass*>(member); aircraft && aircraft->Type->AirportBound
					&& (aircraft->Ammo == 0 || aircraft->CurrentMission == Mission::Enter || aircraft->CurrentMission == Mission::Return))return true;
				CommandUnit = member;
				CommandUnit->SetTarget(nullptr);
				if (CommandUnit) CommandUnit->SetDestination(destination, false);
				if (CommandUnit) CommandUnit->QueueMission(Mission::Move, true);
				CommandUnit = nullptr;
			}
			order.SentReturn = true;
			return true;
		}
		if (Distance2(order.Unit->Location, order.ReturnAt) <= 768.0 * 768.0)
		{
			++ReturnCompleted;Trace("return-completed",order);
			// Do not immediately reinstall the same fleeing support target.
			if (order.Previous == order.Attacker) order.Previous = nullptr;
			if (!order.Team && !order.Unit->Target && AIRetarget::TakeSupportOrderBudget())
			{
				CommandUnit = order.Unit; CommandUnit->SetDestination(nullptr, false);
				if (CommandUnit) CommandUnit->QueueMission(Mission::Guard, true);
				CommandUnit = nullptr;
			}
			Finish(order, true); return false;
		}
		return true;
	}
	void ReviewOne()
	{
		auto& order = Orders[Review++ % Orders.size()];
		if (!order.Task) return;
		if (order.Returning) { ReturnWork(order); return; }
		const auto incident = std::find_if(Incidents.begin(), Incidents.end(), [&](const auto& i) { return i.Serial == order.IncidentID; });
		const bool valid = AITaskRegistry::Valid(order.Task) && Active(order.Owner) && Live(order.Unit)
			&& order.Unit->Owner == order.Owner && !order.Unit->Transporter
			&& (order.Team ? SameTeam(order) && order.Unit->Team == order.Team
				: !order.Unit->Team && order.Unit->Target == order.Attacker);
		if (valid && !InLeash(order)) { BeginReturn(order); return; }
		if (!valid || incident == Incidents.end() || !Threat(*incident) || Now() - order.Started >= Config.Duration)
			Finish(order, valid || (order.Team && SameTeam(order)));
	}
	int Responders(unsigned serial, int role = -1)
	{
		return int(std::count_if(Orders.begin(), Orders.end(), [&](const auto& o) { return o.Task && o.IncidentID == serial && (role < 0 || o.Role == role); }));
	}
	bool Assign(FootClass* unit, const Incident& incident)
	{
		auto* old = Current(unit);
		auto slot = std::find_if(Orders.begin(), Orders.end(), [](const auto& o) { return !o.Task; });
		if (old && slot == Orders.end()) slot = Orders.begin() + (old - Orders.data());
		if (slot == Orders.end() || !BasicAvailable(unit) || !Available(unit, incident) || !Threat(incident) || !CanFight(unit, incident.Attacker)) return false;
		const double leash = (incident.Priority ? Config.NavalChaseRadius : Config.ChaseRadius) * 256.0;
		if (Distance2(Protect(incident), incident.Attacker->Location) > leash * leash && !unit->IsCloseEnoughToAttack(incident.Attacker)) {++LeashDenied;return false;}
		const auto id = AITaskRegistry::Begin(AITaskRegistry::Kind::Support, incident.Owner, nullptr, nullptr, unit->GetTechnoType()->ID);
		if (!id) return false;
		const auto previous = old ? old->Previous : unit->Team ? unit->Team->Focus : nullptr;
		if (old) Finish(*old, false);
		if (!AITaskRegistry::Reserve(id, unit)) { AITaskRegistry::Finish(id, AITaskRegistry::End::Cancelled); return false; }
		auto& order = *slot;
		order.Owner = unit->Owner; order.Unit = unit; order.Attacker = incident.Attacker; order.Team = unit->Team;
		order.IncidentID = incident.Serial; order.Task = id; order.Started = Now();
		order.Priority = incident.Priority; order.Role = RoleOf(unit);
		order.ProtectAt = Protect(incident); order.ReturnAt = unit->Location;
		UnitOrders.emplace(unit, size_t(slot - Orders.begin()));
		if (order.Team)
		{
			TeamOrders.emplace(order.Team, size_t(slot - Orders.begin()));
			order.Previous = previous; order.Script = order.Team->CurrentScript; order.Line = order.Script->CurrentMission;
			AIRetarget::RedirectSupport(order.Team, order.Attacker);
		}
		else
		{
			order.Unit->SetDestination(nullptr, false);
			if (order.Unit && order.Attacker) order.Unit->SetTarget(order.Attacker);
			if (order.Unit) order.Unit->QueueMission(Mission::Attack, true);
		}
		AITaskRegistry::SetPhase(id, AITaskRegistry::Phase::Executing);
		++Assigned; Trace("support-assigned", order); return true;
	}
}

bool AICombatSupport::OwnsTeam(TeamClass* team)
{
	if (!Config.Enabled || Restoring || !AITaskRegistry::Assisted() || !team) return false;
	return TeamOrders.contains(team);
}

bool AICombatSupport::UpdateTeam(TeamClass* team)
{
	if (!Config.Enabled || Restoring || !AITaskRegistry::Assisted()) return false;
	const auto found = TeamOrders.find(team);
	if (found == TeamOrders.end()) return false;
	auto& order = Orders[found->second];
	if (order.Returning) return ReturnWork(order);
	const auto incident = std::find_if(Incidents.begin(), Incidents.end(), [&](const auto& i) { return i.Serial == order.IncidentID; });
	if (!SameTeam(order) || !Active(order.Owner) || !Live(order.Unit) || order.Unit->Owner != order.Owner
		|| order.Unit->Team != team || !AITaskRegistry::Valid(order.Task)
		|| incident == Incidents.end() || !Threat(*incident) || Now() - order.Started >= Config.Duration)
	{
		Finish(order, SameTeam(order)); return false;
	}
	if (!InLeash(order)) return BeginReturn(order);
	return true;
}

bool AICombatSupport::HoldingTeam(TeamClass* team)
{
	const auto found = TeamOrders.find(team);
	return found != TeamOrders.end() && Orders[found->second].Returning;
}

void AICombatSupport::ObserveDamage(TechnoClass* victim, TechnoClass* attacker, int damage)
{
	if (!Config.Enabled || Restoring || Phobos::IsLoadingSaveGame || !AITaskRegistry::Assisted()
		|| damage <= 0 || !Live(victim) || !attacker || !Active(victim->Owner) || !attacker->Owner
		|| victim->Owner->IsAlliedWith(attacker->Owner)) return;
	auto* root = Platform(attacker);
	const auto kind = victim->WhatAmI();
	int priority = 0;
	if (Live(root) && Sea(root))
	{
		if (kind == AbstractType::Building)
		{
			const auto type = victim->GetTechnoType();
			// Non-naval buildings attacked from sea are the highest emergency.
			if (!type->Naval) priority = 2;
			else if (static_cast<BuildingTypeClass*>(type)->Factory == AbstractType::UnitType) priority = 1;
		}
		else if (Sea(victim)) priority = 1;
	}
	if (!priority)
	{
		if ((kind != AbstractType::Unit && kind != AbstractType::Infantry && kind != AbstractType::Aircraft)
			|| victim->GetTechnoType()->Naval || !Live(attacker) || victim->IsInAir() == attacker->IsInAir()) return;
		root = attacker;
	}
	Incident* slot = nullptr;
	for (auto& i : Incidents) if (i.Serial && i.Owner == victim->Owner && i.Attacker == root)
	{
		++Events;
		// Fleet hits must not refresh an old shore priority forever. Keep its
		// protection point until its own recent-hit window has elapsed.
		if (priority < i.Priority && Now() - i.LastDamage <= Config.Quiet) return;
		if (priority != i.Priority || (root != attacker) != i.FromSpawn) i.Reported = false;
		// Keep a stable protection point while the incident is being refreshed.
		// Rebase only on a new protection context or after a quiet interval.
		if (i.Victim != victim || i.Priority != priority || Now() - i.LastDamage > Config.Quiet) i.Anchor = victim->Location;
		i.Victim = victim; i.LastDamage = Now(); i.Priority = priority;
		i.Source = attacker->UniqueID; i.FromSpawn = root != attacker; return;
	}
	for (auto& i : Incidents) if (!i.Serial || !i.Owner || !i.Attacker || (!i.Priority && !i.Victim) || Now() - i.LastDamage > Config.Quiet)
	{ slot = &i; break; }
	if (!slot)
	{
		for (auto& i : Incidents) if (i.Priority < priority
			&& (!slot || i.Priority < slot->Priority || (i.Priority == slot->Priority && i.LastDamage < slot->LastDamage))) slot = &i;
	}
	if (!slot || !NextSerial) { ++Dropped; return; }
	*slot = {}; slot->Owner = victim->Owner; slot->Victim = victim; slot->Attacker = root;
	slot->Serial = NextSerial++; slot->LastDamage = Now(); slot->Priority = priority; slot->Anchor = victim->Location;
	slot->Source = attacker->UniqueID; slot->FromSpawn = root != attacker; ++Events;
}

void AICombatSupport::Tick()
{
	if (!Config.Enabled || Restoring || Phobos::IsLoadingSaveGame || !AITaskRegistry::Assisted() || Frame == Now()) return;
	Frame = Now();
	const Measure measure;
	// Two bounded order reviews per frame, independent of new dispatch traffic.
	ReviewOne(); ReviewOne();
	if (Now() % Config.Interval != 0) return;
	std::array<bool, 32> active {};
	std::array<int, 32> responders {}, air {}, sea {};
	bool any = false;
	for (size_t n = 0; n < Incidents.size(); ++n)
	{
		active[n] = Threat(Incidents[n]); any |= active[n];
		if (Config.Diagnostics && Incidents[n].Serial && !Incidents[n].Reported && Details < 128)
		{
			auto& call = Incidents[n]; call.Reported = true; ++Details;
			Debug::Log("[AICombatSupport] revision=3 phase=incident incident=%u priority=%d source=%u platform=%u from-spawn=%d actionable=%d frame=%d pid=%lu tick=%lu\n",
				call.Serial, call.Priority, call.Source, call.Attacker ? call.Attacker->UniqueID : 0, call.FromSpawn, active[n], Now(), GetCurrentProcessId(), GetTickCount());
		}
	}
	int pairs = Config.PairBudget;
	if (any && FootClass::Array.Count > 0) for (int batch = 0; batch < Config.OrderBudget; ++batch)
	{
		// The preceding native order may have invalidated an incident pointer.
		for (size_t i = 0; i < Incidents.size(); ++i)
		{
			active[i] = Threat(Incidents[i]);
			responders[i] = Responders(Incidents[i].Serial);
			air[i] = Responders(Incidents[i].Serial, 1); sea[i] = Responders(Incidents[i].Serial, 2);
		}
		FootClass* best = nullptr; size_t incident = 0; double score = 1e30; int priority = -1, missing = -1;
		const int budget = Config.ScanBudget / Config.OrderBudget + (batch < Config.ScanBudget % Config.OrderBudget);
		for (int n = 0; n < budget; ++n)
		{
			if (Cursor >= FootClass::Array.Count) Cursor = 0;
			auto* unit = FootClass::Array[Cursor++]; ++Scans;
			if (!BasicAvailable(unit)) continue;
			const int role = RoleOf(unit);
			// Higher-priority incidents consume weapon-pair budget first.
			for (int rank = 2; rank >= 0; --rank) for (size_t i = 0; i < Incidents.size(); ++i)
			{
				const auto& call = Incidents[i]; const double radius = (call.Priority ? Config.NavalRadius : Config.Radius) * 256.0;
				if (call.Priority != rank || !active[i] || responders[i] >= Config.Responders || unit->Owner != call.Owner) continue;
				const double distance = Distance2(unit->Location, Protect(call));
				if (distance > radius * radius || pairs <= 0 || !Available(unit, call)) continue;
				const int deficit = call.Priority && ((role == 1 && !air[i]) || (role == 2 && !sea[i]));
				// Reserve capacity for one air and one fleet responder when the
				// limit permits it. No suitable force is manufactured by this code.
				if (call.Priority && Config.Responders >= 2 && responders[i] >= Config.Responders - 1
					&& ((role == 1 && !sea[i] && air[i]) || (role == 2 && !air[i] && sea[i]))) continue;
				if (rank < priority || (rank == priority && (deficit < missing || (deficit == missing && distance >= score)))) continue;
				--pairs;
				if (!CanFight(unit, call.Attacker)) continue;
				++Eligible; best = unit; incident = i; score = distance; priority = rank; missing = deficit;
			}
		}
		if (best) Assign(best, Incidents[incident]);
	}
	if (Config.Diagnostics && Now() - Summary >= 300)
	{
		Summary = Now();
		LARGE_INTEGER frequency {}; QueryPerformanceFrequency(&frequency);
		Debug::Log("[AICombatSupport] revision=3 phase=summary events=%llu dropped=%llu scans=%llu eligible=%llu assigned=%llu released=%llu leash-stops=%llu leash-denied=%llu return-completed=%llu return-expired=%llu work-us=%.2f peak-tick-us=%.2f frame=%d pid=%lu tick=%lu\n",
			Events, Dropped, Scans, Eligible, Assigned, Released, LeashStops, LeashDenied, ReturnCompleted, ReturnExpired,
			WorkTicks * 1e6 / frequency.QuadPart, PeakTicks * 1e6 / frequency.QuadPart, Now(), GetCurrentProcessId(), GetTickCount());
	}
}

void AICombatSupport::LoadRules(CCINIClass* ini)
{
	Config.Enabled = ini->ReadBool("AI", "AI.System.Support", Config.Enabled);
	Config.Diagnostics = ini->ReadBool("AI", "AI.System.Diagnostics", Config.Diagnostics);
	Config.Interval = std::clamp(ini->ReadInteger("AI", "AI.System.Support.Interval", Config.Interval), 1, 300);
	Config.ScanBudget = std::clamp(ini->ReadInteger("AI", "AI.System.Support.ScanBudget", Config.ScanBudget), 4, 128);
	Config.PairBudget = std::clamp(ini->ReadInteger("AI", "AI.System.Support.PairBudget", Config.PairBudget), 1, 64);
	Config.OrderBudget = std::clamp(ini->ReadInteger("AI", "AI.System.Support.OrderBudget", Config.OrderBudget), 1, 4);
	Config.Radius = std::clamp(ini->ReadInteger("AI", "AI.System.Support.Radius", Config.Radius), 4, 32);
	Config.Quiet = std::clamp(ini->ReadInteger("AI", "AI.System.Support.QuietFrames", Config.Quiet), 30, 900);
	Config.Duration = std::clamp(ini->ReadInteger("AI", "AI.System.Support.MaxDuration", Config.Duration), 60, 1800);
	Config.Responders = std::clamp(ini->ReadInteger("AI", "AI.System.Support.Responders", Config.Responders), 1, 8);
	Config.NavalRadius = std::clamp(ini->ReadInteger("AI", "AI.System.Support.NavalRadius", Config.NavalRadius), 8, 128);
	Config.ChaseRadius = std::clamp(ini->ReadInteger("AI", "AI.System.Support.ChaseRadius", Config.ChaseRadius), 2, 32);
	Config.NavalChaseRadius = std::clamp(ini->ReadInteger("AI", "AI.System.Support.NavalChaseRadius", Config.NavalChaseRadius), 8, 128);
	Debug::Log("[AICombatSupport] revision=3 state=%s assisted-required=1 interval=%d scan=%d pairs=%d orders=%d radius=%d naval-radius=%d quiet=%d duration=%d responders=%d incidents=32 loans=64 fixed-anchor=1 chase=%d naval-chase=%d frame=%d pid=%lu tick=%lu\n",
		!Config.Enabled ? "disabled" : AITaskRegistry::Assisted() ? "ready" : "blocked-mode", Config.Interval,
		Config.ScanBudget, Config.PairBudget, Config.OrderBudget, Config.Radius, Config.NavalRadius, Config.Quiet, Config.Duration, Config.Responders, Config.ChaseRadius, Config.NavalChaseRadius, Now(), GetCurrentProcessId(), GetTickCount());
}

void AICombatSupport::PointerGotInvalid(void* object, bool removed)
{
	if (!removed || !object || (!Config.Enabled && !Restoring)) return;
	// Fixed records only: no native calls, logging or allocation during detach.
	for (auto& i : Incidents)
	{
		if (i.Owner == object) i.Owner = nullptr;
		if (i.Victim == object) i.Victim = nullptr;
		if (i.Attacker == object) i.Attacker = nullptr;
	}
	for (auto& o : Orders)
	{
		if (o.Owner == object) o.Owner = nullptr;
		if (o.Unit == object) o.Unit = nullptr;
		if (o.Attacker == object) o.Attacker = nullptr;
		if (o.Team == object) o.Team = nullptr;
		if (o.Previous == object) o.Previous = nullptr;
		if (o.Script == object) o.Script = nullptr;
		if (o.ReturnCursor == object) { o.ReturnCursor = nullptr; o.ReturnStarted = false; }
	}
	if (CommandUnit == object) CommandUnit = nullptr;
	TeamOrders.erase(static_cast<TeamClass*>(object));
	UnitOrders.erase(static_cast<FootClass*>(object));
}

void AICombatSupport::AfterLoad()
{
	TeamOrders.clear(); UnitOrders.clear();
	for (size_t i = 0; i < Orders.size(); ++i) if (Orders[i].Task)
	{
		if (Orders[i].Team) TeamOrders.emplace(Orders[i].Team, i);
		if (Orders[i].Unit) UnitOrders.emplace(Orders[i].Unit, i);
	}
	Restoring = false;
}
void AICombatSupport::Clear()
{
	Config = {}; Incidents = {}; Orders = {}; TeamOrders.clear(); UnitOrders.clear(); Restoring = false; CommandUnit = nullptr;
	Frame = -1; Cursor = Review = Summary = 0; NextSerial = 1; Details = 0;
	Events = Dropped = Scans = Eligible = Assigned = Released = 0;
	LeashStops = LeashDenied = ReturnCompleted = ReturnExpired = 0;
	WorkTicks = PeakTicks = 0;
}
bool AICombatSupport::SaveGlobals(PhobosStreamWriter& stream)
{
	Config.Serialize(stream); stream.Process(NextSerial);
	for (auto& i : Incidents) i.Serialize(stream, false);
	for (auto& o : Orders) o.Serialize(stream, false);
	return stream.Success();
}
bool AICombatSupport::LoadGlobals(PhobosStreamReader& stream)
{
	Clear(); Restoring = true; Config.Serialize(stream); stream.Process(NextSerial);
	for (auto& i : Incidents) i.Serialize(stream, true);
	for (auto& o : Orders) o.Serialize(stream, true);
	for (const auto& i : Incidents) if (i.Priority < 0 || i.Priority > 2) return false;
	for (const auto& o : Orders) if (o.Priority < 0 || o.Priority > 2 || o.Role < 0 || o.Role > 2) return false;
	return stream.Success() && Config.Interval >= 1 && Config.Interval <= 300 && Config.ScanBudget >= 4 && Config.ScanBudget <= 128
		&& Config.PairBudget >= 1 && Config.PairBudget <= 64
		&& Config.OrderBudget >= 1 && Config.OrderBudget <= 4 && Config.Radius >= 4 && Config.Radius <= 32
		&& Config.Quiet >= 30 && Config.Quiet <= 900 && Config.Duration >= 60 && Config.Duration <= 1800
		&& Config.Responders >= 1 && Config.Responders <= 8 && Config.NavalRadius >= 8 && Config.NavalRadius <= 128
		&& Config.ChaseRadius >= 2 && Config.ChaseRadius <= 32 && Config.NavalChaseRadius >= 8 && Config.NavalChaseRadius <= 128;
}
