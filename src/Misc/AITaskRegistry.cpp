#include "AITaskRegistry.h"
#include "AITaskArbiter.h"

#include <Phobos.h>
#include <HouseClass.h>
#include <FootClass.h>
#include <BuildingClass.h>
#include <SessionClass.h>
#include <CCINIClass.h>
#include <Utilities/Debug.h>
#include <Utilities/SavegameDef.h>

#include <array>
#include <algorithm>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

namespace
{
	using ID = AITaskRegistry::ID;
	using Kind = AITaskRegistry::Kind;
	using Phase = AITaskRegistry::Phase;
	using End = AITaskRegistry::End;
	constexpr size_t TaskCapacity = 8192, ManagedHeadroom = 256;
	constexpr unsigned Schema = 1;
	int Mode = 0, LastFrame = -1, SummaryFrame = 0;
	bool Diagnostics = false, Restoring = false;
	ID NextID = 1;
	unsigned long long Created = 0, Ended = 0, Conflicts = 0, Rejected = 0, Dropped = 0;
	struct Task
	{
		ID Identity = 0, Parent = 0;
		Kind Source = Kind::Production;
		Phase State = Phase::Requested;
		HouseClass* Owner = nullptr;
		void* Subject = nullptr;
		BuildingClass *Target = nullptr, *Producer = nullptr;
		FootClass* Unit = nullptr;
		int House = -1;
		unsigned TargetID = 0, UnitID = 0, ProducerID = 0;
		bool Slot = false;
		char Type[32] {};
		template<class S> bool Serialize(S& s, bool pointers)
		{
			return s.Process(Identity).Process(Parent).Process(Source).Process(State)
				.Process(Owner, pointers).Process(Subject, pointers).Process(Target, pointers)
				.Process(Producer, pointers).Process(Unit, pointers).Process(House).Process(Slot).Process(Type)
				.Process(TargetID).Process(UnitID).Process(ProducerID).Success();
		}
		bool Load(PhobosStreamReader& s, bool) { return Serialize(s, true); }
		bool Save(PhobosStreamWriter& s) const { return const_cast<Task*>(this)->Serialize(s, false); }
	};
	std::map<ID, Task> Tasks;
	std::vector<Task> Loaded;
	// Pointer hashes are lookup indices only, never arbitration/iteration order.
	struct Claim
	{
		ID Identity;
		HouseClass* Owner;
		operator ID() const { return Identity; }
	};
	std::unordered_map<void*, ID> Subjects;
	std::unordered_map<void*, Claim> Units, Producers;
	std::unordered_map<void*, std::set<ID>> References;
	std::unordered_map<BuildingClass*, unsigned> TargetSlots;
	struct Event
	{
		ID Identity, Parent;
		Kind Source;
		End Reason;
		int House, Frame, Action, State;
		unsigned Target, Unit, Producer;
		char Type[32];
	};
	std::array<Event, 192> Events {};
	unsigned Head = 0, EventCount = 0, Details = 0;
	int Now() { return Unsorted::CurrentFrame; }
	bool Managed(Kind kind) { return kind == Kind::Garrison || kind == Kind::Repair || kind == Kind::Expansion || kind == Kind::Support; }
	void Queue(const Task& t, End reason, int action = 3)
	{
		if (!Diagnostics) return;
		if (EventCount == Events.size()) { ++Dropped; return; }
		auto& event = Events[(Head + EventCount++) % Events.size()];
		event = {t.Identity, t.Parent, t.Source, reason, t.House, Now(), action, int(t.State), t.TargetID, t.UnitID, t.ProducerID, {}};
		std::memcpy(event.Type, t.Type, sizeof(t.Type));
	}
	void Link(const Task& t)
	{
		for (void* p : {static_cast<void*>(t.Owner), t.Subject, static_cast<void*>(t.Target),
			static_cast<void*>(t.Producer), static_cast<void*>(t.Unit)})
			if (p) References[p].insert(t.Identity);
	}
	void Unlink(const Task& t)
	{
		for (void* p : {static_cast<void*>(t.Owner), t.Subject, static_cast<void*>(t.Target),
			static_cast<void*>(t.Producer), static_cast<void*>(t.Unit)})
		{
			const auto it = References.find(p);
			if (it == References.end()) continue;
			it->second.erase(t.Identity);
			if (it->second.empty()) References.erase(it);
		}
	}
	template<class T> void EraseClaim(std::unordered_map<void*, T>& index, void* p, ID id)
	{
		const auto it = index.find(p);
		if (it != index.end() && it->second == id) index.erase(it);
	}
	void Remove(ID id, End reason)
	{
		const auto it = Tasks.find(id);
		if (it == Tasks.end()) return;
		const auto& t = it->second;
		AITaskArbiter::TaskEnded(id);
		Queue(t, reason);
		Unlink(t);
		EraseClaim(Subjects, t.Subject, id);
		EraseClaim(Units, t.Unit, id);
		EraseClaim(Producers, t.Producer, id);
		if (t.Slot && t.Target)
		{
			const auto slot = TargetSlots.find(t.Target);
			if (slot != TargetSlots.end() && --slot->second == 0) TargetSlots.erase(slot);
		}
		Tasks.erase(it);
		++Ended;
	}
	template<class T> bool Collision(const std::unordered_map<void*, T>& index, void* p, ID id)
	{
		const auto it = index.find(p);
		return p && it != index.end() && it->second != id;
	}
}

bool AITaskRegistry::Enabled() { return Mode != 0; }
bool AITaskRegistry::Assisted() { return Mode == 2; }
bool AITaskRegistry::Valid(ID id) { return id && Tasks.contains(id); }
AITaskRegistry::ID AITaskRegistry::Parent(ID id)
{
	const auto it = Tasks.find(id);
	return it == Tasks.end() ? 0 : it->second.Parent;
}
bool AITaskRegistry::UnitHeld(FootClass* unit, ID except)
{
	if (!Assisted() || !unit) return false;
	const auto it = Units.find(unit);
	return it != Units.end() && it->second.Identity != except
		&& unit->Owner == it->second.Owner && !it->second.Owner->Defeated;
}
bool AITaskRegistry::ProducerHeld(BuildingClass* producer, ID except)
{
	if (!Assisted() || !producer) return false;
	const auto it = Producers.find(producer);
	return it != Producers.end() && it->second.Identity != except
		&& producer->Owner == it->second.Owner && !it->second.Owner->Defeated;
}
bool AITaskRegistry::OwnsProducer(ID task, BuildingClass* producer)
{
	const auto it = Producers.find(producer);
	return it != Producers.end() && it->second.Identity == task;
}

AITaskRegistry::ID AITaskRegistry::Begin(Kind kind, HouseClass* owner, void* subject,
	BuildingClass* target, const char* type, int targetLimit)
{
	if (!Enabled() || Restoring || Phobos::IsLoadingSaveGame || !owner || owner->Defeated
		|| owner->IsControlledByHuman() || owner->Type->MultiplayPassive || SessionClass::IsCampaign()) return 0;
	if (subject)
	{
		const auto found = Subjects.find(subject);
		if (found != Subjects.end())
		{
			const auto& old = Tasks.at(found->second);
			if (old.Owner == owner && (old.Source == kind || kind == Kind::Production)) return old.Identity;
			// The old identity belongs to a previous owner or a different task.
			// No pointer-address reuse can silently revive it.
			if (old.Owner != owner) Remove(old.Identity, End::Reassigned);
		}
	}
	const auto slot = TargetSlots.find(target);
	if (targetLimit >= 0 && target && slot != TargetSlots.end() && slot->second >= unsigned(targetLimit))
	{
		++Conflicts;
		if (Assisted()) return 0;
	}
	if (Assisted() && targetLimit == 0) { ++Conflicts; return 0; }
	const auto limit = Managed(kind) ? TaskCapacity : TaskCapacity - ManagedHeadroom;
	if (Tasks.size() >= limit || NextID == std::numeric_limits<ID>::max()) { ++Rejected; return 0; }
	Task t;
	t.Identity = NextID++;
	t.Source = kind;
	t.Owner = owner;
	t.House = owner->ArrayIndex;
	t.Subject = subject;
	t.Target = target;
	t.TargetID = target ? target->UniqueID : 0;
	t.Slot = kind == Kind::Garrison && target;
	if (type) strncpy_s(t.Type, type, _TRUNCATE);
	if (kind == Kind::Production && subject)
	{
		const auto parent = Units.find(subject);
		if (parent != Units.end()) t.Parent = parent->second;
	}
	const auto id = t.Identity;
	Tasks.emplace(id, t);
	if (subject) Subjects.emplace(subject, id);
	if (t.Slot) ++TargetSlots[target];
	Link(t);
	++Created;
	Queue(t, End::Retired, 0);
	return id;
}

bool AITaskRegistry::Reserve(ID id, FootClass* unit, BuildingClass* producer)
{
	const auto it = Tasks.find(id);
	if (it == Tasks.end()) return !Assisted();
	auto& t = it->second;
	// Ownership transfer wins over a previous owner's reservation. This only
	// retires ledger claims; the existing actor handles its native order.
	if (unit)
	{
		const auto old = Units.find(unit);
		if (old != Units.end() && old->second != id && unit->Owner == t.Owner
			&& Tasks.at(old->second).Owner != t.Owner) Remove(old->second, End::Reassigned);
	}
	if (producer)
	{
		const auto old = Producers.find(producer);
		if (old != Producers.end() && old->second != id && producer->Owner == t.Owner
			&& Tasks.at(old->second).Owner != t.Owner) Remove(old->second, End::Reassigned);
	}
	if (Collision(Units, unit, id) || Collision(Producers, producer, id))
	{
		++Conflicts;
		Queue(t, End::Cancelled, 2);
		if (Assisted()) return false;
	}
	if (t.Unit == unit && t.Producer == producer) return true;
	Unlink(t);
	EraseClaim(Units, t.Unit, id);
	EraseClaim(Producers, t.Producer, id);
	t.Unit = unit;
	t.Producer = producer;
	t.UnitID = unit ? unit->UniqueID : 0;
	t.ProducerID = producer ? producer->UniqueID : 0;
	if (unit) Units.emplace(unit, Claim{id, t.Owner});
	if (producer) Producers.emplace(producer, Claim{id, t.Owner});
	// Garrison staff remains one task from request through arrival. If factory
	// sampling saw the product earlier, retain that production child identity.
	if (unit && t.Source == Kind::Garrison && !t.Subject)
	{
		t.Subject = unit;
		const auto [found, inserted] = Subjects.emplace(unit, id);
		if (!inserted && found->second != id)
		{
			auto& child = Tasks.at(found->second);
			if (child.Source == Kind::Production) child.Parent = id;
		}
	}
	Link(t);
	Queue(t, End::Retired, 1);
	AITaskArbiter::ProductBound(id, unit);
	return true;
}

void AITaskRegistry::ReleaseProducer(ID id)
{
	const auto it = Tasks.find(id);
	if (it != Tasks.end() && it->second.Producer) Reserve(id, it->second.Unit);
}
void AITaskRegistry::SetObservationPhase(ID id, Kind source, Phase phase)
{
	const auto it = Tasks.find(id);
	if (it != Tasks.end() && it->second.Source == source) SetPhase(id, phase);
}
void AITaskRegistry::SetPhase(ID id, Phase phase)
{
	const auto it = Tasks.find(id);
	if (it != Tasks.end() && it->second.State != phase)
	{
		it->second.State = phase;
		Queue(it->second, End::Retired, 4);
	}
}
void AITaskRegistry::Finish(ID id, End reason) { Remove(id, reason); }
void AITaskRegistry::FinishObservation(ID id, Kind source, End reason)
{
	const auto it = Tasks.find(id);
	if (it != Tasks.end() && it->second.Source == source) Remove(id, reason);
}

void AITaskRegistry::PointerGotInvalid(void* object, bool removed)
{
	if (!removed || !object) return;
	if (Restoring)
	{
		for (auto& t : Loaded)
		{
			if (t.Owner == object) t.Owner = nullptr;
			if (t.Subject == object) t.Subject = nullptr;
			if (t.Target == object) t.Target = nullptr;
			if (t.Unit == object) t.Unit = nullptr;
			if (t.Producer == object) t.Producer = nullptr;
		}
		return;
	}
	// No host calls, allocation, formatting or I/O in invalidation. Work visits
	// only references of this object; fixed event storage records the outcome.
	for (;;)
	{
		const auto reference = References.find(object);
		if (reference == References.end()) break;
		const auto id = *reference->second.begin();
		auto& t = Tasks.at(id);
		if (t.Owner == object || t.Subject == object || t.Target == object
			|| (t.Source == Kind::Garrison && t.Producer == object && !t.Unit))
			Remove(id, End::Invalidated);
		else
		{
			// A producer can disappear after delivery; a deployed/consumed unit
			// can disappear while its expansion/repair root is still resolving.
			reference->second.erase(id);
			if (reference->second.empty()) References.erase(reference);
			if (t.Unit == object)
			{
				EraseClaim(Units, object, id); t.Unit = nullptr;
				// Native cancellation/consumption of a bound product also frees
				// that request's producer claim. Unlink without allocating.
				if (t.Producer)
				{
					auto* producer = t.Producer;
					EraseClaim(Producers, producer, id); t.Producer = nullptr;
					if (static_cast<void*>(t.Owner) != producer && t.Subject != producer && t.Target != producer)
					{
						const auto ref = References.find(producer);
						if (ref != References.end())
						{
							ref->second.erase(id);
							if (ref->second.empty()) References.erase(ref);
						}
					}
				}
			}
			if (t.Producer == object) { EraseClaim(Producers, object, id); t.Producer = nullptr; }
		}
	}
}

void AITaskRegistry::AfterLoad()
{
	if (!Restoring) return;
	Restoring = false;
	for (auto& t : Loaded)
	{
		if (!t.Owner) continue;
		// A garrison target removed during load must not leave an orphan claim.
		if (t.Slot && !t.Target) continue;
		if ((t.Source == Kind::Production || t.Source == Kind::Team) && !t.Subject) continue;
		if (t.Source == Kind::Repair && !t.Target) continue;
		if (t.Source == Kind::Garrison && !t.Unit && !t.Producer) continue;
		if (Assisted() && (Collision(Units, t.Unit, t.Identity) || Collision(Producers, t.Producer, t.Identity)))
		{
			++Rejected; Queue(t, End::Invalidated); continue;
		}
		Tasks.emplace(t.Identity, t);
		if (t.Subject) Subjects.emplace(t.Subject, t.Identity);
		if (t.Unit) Units.emplace(t.Unit, Claim{t.Identity, t.Owner});
		if (t.Producer) Producers.emplace(t.Producer, Claim{t.Identity, t.Owner});
		if (t.Slot) ++TargetSlots[t.Target];
		Link(t);
	}
	Loaded.clear();
	Debug::Log("[AITaskRegistry] revision=1 state=ready phase=post-swizzle active=%u mode=%d next-id=%llu frame=%d pid=%lu tick=%lu\n",
		unsigned(Tasks.size()), Mode, NextID, Now(), GetCurrentProcessId(), GetTickCount());
}

void AITaskRegistry::Tick()
{
	if (!Enabled() || Restoring || Phobos::IsLoadingSaveGame || LastFrame == Now()) return;
	LastFrame = Now();
	for (int n = 0; Diagnostics && n < 1 && EventCount && Details < 192; ++n)
	{
		const auto e = Events[Head];
		Head = (Head + 1) % Events.size(); --EventCount; ++Details;
		const char* action[] {"created", "reserved", "conflict", "ended", "phase"};
		const char* source[] {"production", "team", "expansion", "garrison", "repair", "support"};
		const char* reason[] {"completed", "cancelled", "reassigned", "invalidated", "inactive", "retired"};
		Debug::Log("[AITaskRegistry] revision=1 event=%s id=%llu parent=%llu source=%s state=%d reason=%s house=%d type=%s target=%u unit=%u producer=%u event-frame=%d frame=%d pid=%lu tick=%lu\n",
			action[e.Action], e.Identity, e.Parent, source[int(e.Source)], e.State,
			e.Action == 3 ? reason[int(e.Reason)] : e.Action == 2 ? "claim-conflict" : "none", e.House, e.Type,
			e.Target, e.Unit, e.Producer, e.Frame, Now(), GetCurrentProcessId(), GetTickCount());
	}
	if (!Diagnostics || Now() - SummaryFrame < 300) return;
	SummaryFrame = Now();
	Debug::Log("[AITaskRegistry] revision=1 event=summary mode=%d active=%u units=%u producers=%u targets=%u created=%llu ended=%llu conflicts=%llu rejected=%llu dropped=%llu frame=%d pid=%lu tick=%lu\n",
		Mode, unsigned(Tasks.size()), unsigned(Units.size()), unsigned(Producers.size()), unsigned(TargetSlots.size()),
		Created, Ended, Conflicts, Rejected, Dropped, Now(), GetCurrentProcessId(), GetTickCount());
}

void AITaskRegistry::LoadRules(CCINIClass* ini)
{
	if (ini->Exists("AI", "AI.System.Mode"))
	{
		char text[64] {};
		ini->ReadString("AI", "AI.System.Mode", "Legacy", text, sizeof(text));
		Mode = !_stricmp(text, "Assisted") ? 2 : !_stricmp(text, "Observe") ? 1 : 0;
	}
	if (ini->Exists("AI", "AI.System.Diagnostics")) Diagnostics = ini->ReadBool("AI", "AI.System.Diagnostics", Diagnostics);
	Debug::Log("[AITaskRegistry] revision=1 state=%s mode=%d capacity=8192 managed-headroom=256 billing=native member-ownership=native frame=%d pid=%lu tick=%lu\n",
		Enabled() ? "ready" : "disabled", Mode, Now(), GetCurrentProcessId(), GetTickCount());
}

void AITaskRegistry::Clear()
{
	Mode = 0; Diagnostics = Restoring = false; NextID = 1; LastFrame = -1; SummaryFrame = 0;
	Created = Ended = Conflicts = Rejected = Dropped = 0;
	Head = EventCount = Details = 0;
	Tasks.clear(); Loaded.clear(); Subjects.clear(); Units.clear(); Producers.clear(); References.clear(); TargetSlots.clear();
}
bool AITaskRegistry::SaveGlobals(PhobosStreamWriter& s)
{
	std::vector<Task> saved;
	if (Restoring) saved = Loaded;
	else { saved.reserve(Tasks.size()); for (const auto& [id, t] : Tasks) saved.push_back(t); }
	const unsigned schema = Schema;
	return s.Process(schema).Process(Mode).Process(Diagnostics).Process(NextID).Process(saved).Success();
}
bool AITaskRegistry::LoadGlobals(PhobosStreamReader& s)
{
	Clear(); unsigned schema = 0;
	s.Process(schema).Process(Mode).Process(Diagnostics).Process(NextID).Process(Loaded, true);
	if (!s.Success() || schema != Schema || Mode < 0 || Mode > 2 || !NextID || Loaded.size() > TaskCapacity) return false;
	std::set<ID> identities;
	std::set<void*> units, producers;
	for (const auto& t : Loaded)
	{
		if (!t.Identity || t.Identity >= NextID || !identities.insert(t.Identity).second || t.Parent >= NextID
			|| t.Parent == t.Identity
			|| t.Source < Kind::Production || t.Source >= Kind::Count || t.House < 0
			|| t.State < Phase::Requested || t.State > Phase::Executing || t.Type[31]) return false;
		if (Assisted() && ((t.Unit && !units.insert(t.Unit).second) || (t.Producer && !producers.insert(t.Producer).second))) return false;
	}
	Restoring = true;
	return true;
}
