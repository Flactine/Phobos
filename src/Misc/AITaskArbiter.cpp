#include "AITaskArbiter.h"
#include "AIBaseGrowth.h"
#include "AIGarrisonDefense.h"
#include "AIMapAdaptation.h"
#include <Phobos.h>
#include <BuildingClass.h>
#include <FactoryClass.h>
#include <FootClass.h>
#include <UnitTypeClass.h>
#include <SessionClass.h>
#include <CCINIClass.h>
#include <Utilities/Debug.h>
#include <Utilities/SavegameDef.h>
#include <algorithm>
#include <array>
#include <list>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

namespace
{
	using ID = AITaskRegistry::ID;
	using Kind = AITaskRegistry::Kind;
	constexpr size_t MaxProducers = 1024, MaxPromises = 256, MaxSamples = 4096;
	bool Setting = false, Diagnostics = false, Restoring = false;
	int Interval = 8, CandidateBudget = 12, SubmitBudget = 2, SampleBudget = 4;
	int ReserveMoney = 2000, AgeStep = 300, AgeLimit = 200;
	int Frame = -1, TickFrame = -1, UsedCandidates = 0, UsedSubmits = 0, SummaryFrame = 0;
	size_t FactoryCursor = 0;
	unsigned long long Probed = 0, Submitted = 0, FundsDenied = 0, Throttled = 0, Invalid = 0;
	unsigned long long Sampled = 0, Rejected = 0, Dropped = 0, WorkTicks = 0, PeakTicks = 0;
	struct Timer
	{
		LARGE_INTEGER Start {};
		Timer() { if (Diagnostics) QueryPerformanceCounter(&Start); }
		~Timer() { if (Start.QuadPart) { LARGE_INTEGER end; QueryPerformanceCounter(&end); const auto n = end.QuadPart - Start.QuadPart; WorkTicks += n; PeakTicks = std::max(PeakTicks, static_cast<unsigned long long>(n)); } }
	};
	int Now() { return Unsorted::CurrentFrame; }
	struct Wait
	{
		BuildingClass* Target = nullptr;
		TechnoTypeClass* Type = nullptr;
		ID Task = 0;
		int Since = 0;
		template<class S> bool Serialize(S& s, bool ptr) { return s.Process(Target, ptr).Process(Type, ptr).Process(Task).Process(Since).Success(); }
		bool Load(PhobosStreamReader& s, bool) { return Serialize(s, true); }
		bool Save(PhobosStreamWriter& s) const { return const_cast<Wait*>(this)->Serialize(s, false); }
	};
	struct Producer
	{
		HouseClass* Owner = nullptr;
		BuildingClass* Building = nullptr;
		std::array<Wait, 3> Waiting {};
		int LastSeen = 0, NextProbe = 0, LastReason = -1, LastReport = -300;
		std::list<unsigned>::iterator Position;
		template<class S> bool Serialize(S& s, bool ptr)
		{
			return s.Process(Owner, ptr).Process(Building, ptr).Process(Waiting, ptr).Process(LastSeen).Process(NextProbe).Success();
		}
		bool Load(PhobosStreamReader& s, bool) { return Serialize(s, true); }
		bool Save(PhobosStreamWriter& s) const { return const_cast<Producer*>(this)->Serialize(s, false); }
	};
	struct Promise
	{
		ID Task = 0;
		HouseClass* Owner = nullptr;
		BuildingClass* Producer = nullptr;
		TechnoTypeClass* Type = nullptr;
		long long Purchase = 0, Startup = 0;
		template<class S> bool Serialize(S& s, bool ptr)
		{
			return s.Process(Task).Process(Owner, ptr).Process(Producer, ptr).Process(Type, ptr).Process(Purchase).Process(Startup).Success();
		}
		bool Load(PhobosStreamReader& s, bool) { return Serialize(s, true); }
		bool Save(PhobosStreamWriter& s) const { return const_cast<Promise*>(this)->Serialize(s, false); }
	};
	struct FactorySample { FactoryClass* Factory; HouseClass* Owner; TechnoClass* Product; long long Unpaid; };
	struct Wallet { long long Unpaid = 0, Promised = 0; };
	std::map<unsigned, Producer> Producers;
	std::list<unsigned> Rotation;
	std::map<ID, Promise> Promises;
	std::map<unsigned, FactorySample> Samples;
	std::unordered_map<HouseClass*, Wallet> Wallets;
	// Tagged keys keep invalidation proportional to affected records. No native
	// calls, logging or allocation is performed by removal/invalidation.
	using Ref = std::pair<int, ID>; // 0 producer, 1 promise, 2 factory sample
	std::unordered_map<void*, std::set<Ref>> References;
	std::vector<Producer> LoadedProducers;
	std::vector<Promise> LoadedPromises;
	ID ReviewPromise = 0;
	AIProductionOffer* CurrentOffers = nullptr;
	std::array<bool, 3> OfferAlive {};
	struct Event
	{
		ID Task; unsigned Producer, Target; int Source, Reason, Score, Age, Frame;
		long long Money, Unpaid, Promised, Floor, Cost, Credit;
		char Type[32];
	};
	std::array<Event, 128> Events {};
	unsigned EventHead = 0, EventCount = 0, Details = 0;
	void ResetFrame()
	{
		if (Frame == Now()) return;
		Frame = Now(); UsedCandidates = UsedSubmits = 0;
	}
	void Link(void* p, Ref key) { if (p) References[p].insert(key); }
	void Unlink(void* p, Ref key)
	{
		const auto it = References.find(p);
		if (it == References.end()) return;
		it->second.erase(key); if (it->second.empty()) References.erase(it);
	}
	void ProducerRefs(unsigned id, const Producer& p, bool add)
	{
		const auto update = [&](void* object) { if (add) Link(object, {0, id}); else Unlink(object, {0, id}); };
		update(p.Owner); update(p.Building);
		for (const auto& w : p.Waiting) { update(w.Target); update(w.Type); }
	}
	void DropProducer(unsigned id)
	{
		const auto it = Producers.find(id); if (it == Producers.end()) return;
		ProducerRefs(id, it->second, false); Rotation.erase(it->second.Position); Producers.erase(it);
	}
	void DropPromise(ID id)
	{
		const auto it = Promises.find(id); if (it == Promises.end()) return;
		const auto& p = it->second;
		const auto wallet = Wallets.find(p.Owner);
		if (wallet != Wallets.end()) wallet->second.Promised -= p.Purchase + p.Startup;
		Unlink(p.Owner, {1, id}); Unlink(p.Producer, {1, id}); Unlink(p.Type, {1, id});
		Promises.erase(it);
	}
	void DropSample(unsigned id)
	{
		const auto it = Samples.find(id); if (it == Samples.end()) return;
		const auto& p = it->second;
		const auto wallet = Wallets.find(p.Owner);
		if (wallet != Wallets.end()) wallet->second.Unpaid -= p.Unpaid;
		Unlink(p.Factory, {2, id}); Unlink(p.Owner, {2, id}); Unlink(p.Product, {2, id});
		Samples.erase(it);
	}
	bool SampleFactory(FactoryClass* factory)
	{
		if (!factory) return false;
		const auto id = factory->UniqueID;
		const auto old = Samples.find(id);
		if (old != Samples.end() && old->second.Factory == factory && old->second.Owner == factory->Owner && old->second.Product == factory->Object && factory->Object)
		{
			const auto unpaid = static_cast<long long>(std::max(0, factory->Balance));
			Wallets[old->second.Owner].Unpaid += unpaid - old->second.Unpaid; old->second.Unpaid = unpaid; ++Sampled; return true;
		}
		DropSample(id);
		if (!factory->Owner || !factory->Object) return false;
		if (Samples.size() >= MaxSamples) { ++Rejected; return false; }
		const FactorySample sample {factory, factory->Owner, factory->Object, std::max(0, factory->Balance)};
		Samples.emplace(id, sample); Wallets[sample.Owner].Unpaid += sample.Unpaid;
		Link(factory, {2, id}); Link(sample.Owner, {2, id}); Link(sample.Product, {2, id}); ++Sampled;
		return true;
	}
	void SetPromise(ID task, const AIProductionOffer& offer, long long cost)
	{
		DropPromise(task);
		Promise p {task, offer.Owner, offer.Producer, offer.Type, cost, offer.Startup};
		Promises.emplace(task, p); Wallets[p.Owner].Promised += cost + p.Startup;
		Link(p.Owner, {1, task}); Link(p.Producer, {1, task}); Link(p.Type, {1, task});
	}
	void ReleasePurchase(Promise& p)
	{
		const auto wallet = Wallets.find(p.Owner);
		if (wallet != Wallets.end()) wallet->second.Promised -= p.Purchase;
		p.Purchase = 0;
		Unlink(p.Producer, {1, p.Task}); p.Producer = nullptr;
	}
	void ReviewPromises()
	{
		const auto work = std::min<size_t>(2, Promises.size());
		for (size_t n = 0; n < work && !Promises.empty(); ++n)
		{
			auto it = Promises.upper_bound(ReviewPromise); if (it == Promises.end()) it = Promises.begin();
			ReviewPromise = it->first; auto& p = it->second;
			if (!AITaskRegistry::Valid(p.Task) || !p.Owner || p.Owner->Defeated || (p.Producer && p.Producer->Owner != p.Owner))
			{ DropPromise(p.Task); continue; }
			if (!p.Purchase) { if (!p.Startup) DropPromise(p.Task); continue; }
			if (!p.Producer) { ReleasePurchase(p); continue; }
			auto* factory = p.Producer->Factory;
			if (factory && factory->Owner == p.Owner && factory->Object && factory->Object->GetType() == p.Type)
			{
				// Transfer once: native cash already accounts for paid portions;
				// only this factory's remaining Balance is a future commitment.
				if (SampleFactory(factory)) ReleasePurchase(p);
			}
			else if (!AITaskRegistry::OwnsProducer(p.Task, p.Producer))
			{
				ReleasePurchase(p);
			}
		}
	}
	bool Live(HouseClass* owner)
	{
		return owner && !owner->Defeated && !owner->IsControlledByHuman() && !owner->Type->MultiplayPassive && !SessionClass::IsCampaign();
	}
	void Report(Producer& p, const AIProductionOffer* o, int reason, int score, int age, long long cost, long long floor, long long money)
	{
		if (!Diagnostics) return;
		if (EventCount == Events.size() || Details >= 128) { ++Dropped; return; }
		if (p.LastReason == reason && Now() - p.LastReport < 300) return;
		p.LastReason = reason; p.LastReport = Now();
		const auto wallet = Wallets.find(p.Owner); const Wallet value = wallet == Wallets.end() ? Wallet{} : wallet->second;
		const auto old = o ? Promises.find(o->Task) : Promises.end();
		auto& event = Events[(EventHead + EventCount++) % Events.size()];
		event = {o ? o->Task : 0, p.Building->UniqueID,
			o && o->Target ? o->Target->UniqueID : 0, o ? int(o->Source) : -1, reason, score, age, Now(),
			money, value.Unpaid, value.Promised, floor, cost, old == Promises.end() ? 0 : old->second.Purchase + old->second.Startup, {}};
		strncpy_s(event.Type, o && o->Type ? o->Type->ID : "none", _TRUNCATE);
	}
}

bool AITaskArbiter::Enabled() { return Setting && AITaskRegistry::Assisted(); }
void AITaskArbiter::TaskEnded(ID task) { DropPromise(task); }
void AITaskArbiter::ProductBound(ID task, FootClass* unit)
{
	if (!Enabled() || Restoring || !unit) return;
	const auto it = Promises.find(task);
	if (it == Promises.end() || !it->second.Purchase) return;
	auto& p = it->second;
	if (unit->Owner != p.Owner || unit->GetType() != p.Type) return;
	auto* factory = p.Producer ? p.Producer->Factory : nullptr;
	// Acceptance is an existing actor event. Update just this factory before
	// transferring the promise; never wait for a whole rolling sample sweep.
	if (factory && factory->Object == unit)
	{
		if (SampleFactory(factory)) ReleasePurchase(p);
	}
	else ReleasePurchase(p); // existing actor has already observed delivery
}

TechnoTypeClass* AITaskArbiter::Select(BuildingClass* producer, TechnoTypeClass* ordinary)
{
	if (!Enabled() || Restoring || Phobos::IsLoadingSaveGame || !producer || !Live(producer->Owner)) return ordinary;
	const auto kind = producer->Type->Factory;
	if (kind != AbstractType::Infantry && kind != AbstractType::InfantryType && kind != AbstractType::Unit && kind != AbstractType::UnitType) return ordinary;
	Timer timer; ResetFrame(); const auto id = producer->UniqueID;
	auto entry = Producers.find(id);
	if (entry != Producers.end() && (entry->second.Building != producer || entry->second.Owner != producer->Owner)) { DropProducer(id); entry = Producers.end(); }
	if (entry == Producers.end())
	{
		if (Producers.size() >= MaxProducers) { ++Rejected; return ordinary; }
		Producer p; p.Owner = producer->Owner; p.Building = producer;
		Rotation.push_back(id); p.Position = std::prev(Rotation.end());
		entry = Producers.emplace(id, p).first; ProducerRefs(id, entry->second, true);
	}
	auto& state = entry->second; state.LastSeen = Now();
	if (Rotation.front() != id) return ordinary;
	Rotation.splice(Rotation.end(), Rotation, state.Position);
	// Never replace a running factory product. Only new managed requests enter
	// this arbitration; ordinary native choices retain the native host contract.
	if ((producer->Factory && producer->Factory->Object) || AITaskRegistry::ProducerHeld(producer)) return ordinary;
	if (ordinary && ordinary->WhatAmI() == AbstractType::UnitType)
	{
		const auto* unit = static_cast<UnitTypeClass*>(ordinary);
		if (unit->Harvester || unit->Weeder) return ordinary;
	}
	if (state.NextProbe > Now() || UsedCandidates + 3 > CandidateBudget) { ++Throttled; return ordinary; }
	state.NextProbe = Now() + Interval; UsedCandidates += 3; ++Probed;
	std::array<AIProductionOffer, 3> offers {};
	CurrentOffers = offers.data(); OfferAlive.fill(true);
	std::array<bool, 3> ready {};
	ready[0] = AIMapAdaptation::ProposeProduction(producer, offers[0]);
	if (Producers.contains(id)) ready[1] = AIBaseGrowth::ProposeProduction(producer, offers[1]);
	if (Producers.contains(id)) ready[2] = AIGarrisonDefense::ProposeProduction(producer, ordinary, offers[2]);
	CurrentOffers = nullptr;
	// Qualification uses native semantic predicates in the original modules.
	// An invalidating callback can remove this scheduling entry during a query.
	entry = Producers.find(id); if (entry == Producers.end()) { ++Invalid; return ordinary; }
	const auto money = static_cast<long long>(producer->Owner->Available_Money());
	const bool fragile = !producer->Owner->HasFullPower() || producer->Owner->CountResourceDestinations <= 0 || producer->Owner->CountResourceGatherers <= 0;
	const long long floor = static_cast<long long>(ReserveMoney) * (fragile ? 2 : 1);
	auto& p = entry->second;
	int winner = -1, best = -1, bestAge = 0; long long bestCost = 0;
	bool denied = false;
	for (int n = 0; n < 3; ++n)
	{
		if (!ready[n] || !OfferAlive[n])
		{
			if (p.Waiting[n].Type && !offers[n].YieldOrdinary)
			{ ProducerRefs(id, p, false); p.Waiting[n] = {}; ProducerRefs(id, p, true); }
			continue;
		}
		auto& offer = offers[n]; auto& wait = p.Waiting[n];
		if (wait.Target != offer.Target || wait.Type != offer.Type || wait.Task != offer.Task)
		{
			ProducerRefs(id, p, false); wait = {offer.Target, offer.Type, offer.Task, Now()}; ProducerRefs(id, p, true);
		}
		const int age = std::max(0, Now() - wait.Since);
		const int score = offer.Priority + int(std::min<long long>(AgeLimit, 50LL * age / AgeStep));
		const auto cost = static_cast<long long>(std::max(0, offer.Type->GetActualCost(offer.Owner)));
		const auto old = Promises.find(offer.Task);
		const auto credit = old == Promises.end() ? 0 : old->second.Purchase + old->second.Startup;
		const auto& wallet = Wallets[offer.Owner];
		// Replacing an old intention releases its old promise first. Recheck
		// the entire resulting budget; a stale credit is not actual bank money.
		const auto need = cost + offer.Startup;
		const auto free = money - wallet.Unpaid - wallet.Promised + credit - (offer.EconomicRecovery ? 0 : floor);
		if (need > 0 && free < need)
		{ denied = true; ++FundsDenied; Report(p, &offer, 1, score, age, cost + offer.Startup, offer.EconomicRecovery ? 0 : floor, money); continue; }
		if (winner < 0 || score > best || (score == best && (age > bestAge || (age == bestAge && int(offer.Source) < int(offers[winner].Source)))))
		{ winner = n; best = score; bestAge = age; bestCost = cost; }
	}
	if (winner >= 0 && UsedSubmits < SubmitBudget && (Promises.size() < MaxPromises || Promises.contains(offers[winner].Task)))
	{
		auto offer = offers[winner]; ID task = 0;
		switch (offer.Source)
		{
		case Kind::Repair: task = AIMapAdaptation::CommitProduction(offer); break;
		case Kind::Expansion: task = AIBaseGrowth::CommitProduction(offer); break;
		case Kind::Garrison: task = AIGarrisonDefense::CommitProduction(offer); break;
		default: break;
		}
		if (task)
		{
			++UsedSubmits; ++Submitted;
			offer.Task = task;
			entry = Producers.find(id);
			if (entry != Producers.end())
			{
				Report(entry->second, &offer, 0, best, bestAge, bestCost + offer.Startup, offer.EconomicRecovery ? 0 : floor, money);
				ProducerRefs(id, entry->second, false); entry->second.Waiting[winner] = {}; ProducerRefs(id, entry->second, true);
			}
			SetPromise(task, offer, bestCost);
			return offer.Type;
		}
		++Invalid;
	}
	else if (winner >= 0) { ++Throttled; Report(p, &offers[winner], 2, best, bestAge, bestCost, floor, money); }
	else if (!denied) Report(p, nullptr, 3, 0, 0, 0, floor, money);
	if (offers[2].YieldOrdinary) AIGarrisonDefense::AcceptOrdinaryTurn(producer);
	return ordinary;
}

void AITaskArbiter::Tick()
{
	if (!Enabled() || Restoring || Phobos::IsLoadingSaveGame || TickFrame == Now()) return;
	TickFrame = Now(); Timer timer; ResetFrame();
	for (int n = 0, count = std::min(SampleBudget, FactoryClass::Array.Count); n < count; ++n)
		SampleFactory(FactoryClass::Array[int(FactoryCursor++ % FactoryClass::Array.Count)]);
	ReviewPromises();
	// Two queue maintenance items/frame; no full producer/task traversal.
	for (int n = 0; n < 2 && !Rotation.empty(); ++n)
	{
		const auto id = Rotation.front(); auto& p = Producers.at(id);
		if (Now() - p.LastSeen > 90 || !p.Owner || p.Owner->Defeated) DropProducer(id);
		else if ((p.Building->Factory && p.Building->Factory->Object) || p.NextProbe > Now()) Rotation.splice(Rotation.end(), Rotation, p.Position);
		else break;
	}
	if (Diagnostics && EventCount && Details < 128)
	{
		const auto e = Events[EventHead]; EventHead = (EventHead + 1) % Events.size(); --EventCount; ++Details;
		const char* reasons[] {"submitted", "soft-budget", "submit-budget", "no-qualified-offer"};
		Debug::Log("[AITaskArbiter] revision=1 event=%s task=%llu source=%d type=%s producer=%u target=%u score=%d waited=%d money=%lld known-unpaid=%lld promised=%lld floor=%lld cost=%lld credit=%lld event-frame=%d frame=%d pid=%lu tick=%lu\n",
			reasons[e.Reason], e.Task, e.Source, e.Type, e.Producer, e.Target, e.Score, e.Age, e.Money, e.Unpaid, e.Promised, e.Floor, e.Cost, e.Credit, e.Frame, Now(), GetCurrentProcessId(), GetTickCount());
	}
	if (Diagnostics && Now() - SummaryFrame >= 300)
	{
		SummaryFrame = Now(); LARGE_INTEGER frequency; QueryPerformanceFrequency(&frequency);
		Debug::Log("[AITaskArbiter] revision=1 event=summary producers=%u promises=%u cached-products=%u factory-array-count=%d probes=%llu submitted=%llu funds-denied=%llu throttled=%llu invalid=%llu samples=%llu rejected=%llu dropped=%llu work-ticks=%llu peak-ticks=%llu frequency=%lld coverage=rolling-nonatomic frame=%d pid=%lu tick=%lu\n",
			unsigned(Producers.size()), unsigned(Promises.size()), unsigned(Samples.size()), FactoryClass::Array.Count, Probed, Submitted, FundsDenied, Throttled, Invalid, Sampled, Rejected, Dropped, WorkTicks, PeakTicks, frequency.QuadPart, Now(), GetCurrentProcessId(), GetTickCount());
	}
}

void AITaskArbiter::PointerGotInvalid(void* object, bool removed)
{
	if (!removed || !object) return;
	if (CurrentOffers)
		for (int n = 0; n < 3; ++n)
			if (CurrentOffers[n].Owner == object || CurrentOffers[n].Producer == object || CurrentOffers[n].Target == object || CurrentOffers[n].Type == object) OfferAlive[n] = false;
	if (Restoring)
	{
		for (auto& p : LoadedProducers)
		{
			if (p.Owner == object || p.Building == object) p.Building = nullptr;
			for (auto& w : p.Waiting) if (w.Target == object || w.Type == object) w.Type = nullptr;
		}
		for (auto& p : LoadedPromises) if (p.Owner == object || p.Producer == object || p.Type == object) p.Owner = nullptr;
		return;
	}
	for (;;)
	{
		const auto it = References.find(object); if (it == References.end()) break;
		const auto key = *it->second.begin();
		if (key.first == 0) DropProducer(unsigned(key.second));
		else if (key.first == 1)
		{
			const auto promise = Promises.find(key.second);
			if (promise != Promises.end() && promise->second.Producer == object && promise->second.Startup)
				ReleasePurchase(promise->second);
			else DropPromise(key.second);
		}
		else DropSample(unsigned(key.second));
	}
	Wallets.erase(static_cast<HouseClass*>(object));
}

void AITaskArbiter::AfterLoad()
{
	if (!Restoring) return; Restoring = false;
	for (auto& p : LoadedProducers)
	{
		if (!p.Owner || !p.Building) continue;
		const auto id = p.Building->UniqueID;
		if (Producers.contains(id)) continue;
		Rotation.push_back(id); p.Position = std::prev(Rotation.end()); Producers.emplace(id, p); ProducerRefs(id, p, true);
	}
	for (const auto& p : LoadedPromises)
	{
		if (!p.Owner || (!p.Producer && p.Purchase) || !p.Type || !AITaskRegistry::Valid(p.Task)) continue;
		if (!Promises.emplace(p.Task, p).second) continue;
		Wallets[p.Owner].Promised += p.Purchase + p.Startup;
		Link(p.Owner, {1, p.Task}); Link(p.Producer, {1, p.Task}); Link(p.Type, {1, p.Task});
	}
	LoadedProducers.clear(); LoadedPromises.clear();
	Debug::Log("[AITaskArbiter] revision=1 state=%s phase=post-swizzle producers=%u promises=%u coverage=warming frame=%d pid=%lu tick=%lu\n",
		Enabled() ? "ready" : "disabled", unsigned(Producers.size()), unsigned(Promises.size()), Now(), GetCurrentProcessId(), GetTickCount());
}

void AITaskArbiter::LoadRules(CCINIClass* ini)
{
	if (ini->Exists("AI", "AI.System.Arbitration")) Setting = ini->ReadBool("AI", "AI.System.Arbitration", Setting);
	if (ini->Exists("AI", "AI.System.Diagnostics")) Diagnostics = ini->ReadBool("AI", "AI.System.Diagnostics", Diagnostics);
	const auto read = [&](const char* key, int& value, int lo, int hi) { if (ini->Exists("AI", key)) value = std::clamp(ini->ReadInteger("AI", key, value), lo, hi); };
	read("AI.System.Arbitration.Interval", Interval, 1, 300);
	read("AI.System.Arbitration.CandidateBudget", CandidateBudget, 3, 96);
	read("AI.System.Arbitration.SubmitBudget", SubmitBudget, 1, 8);
	read("AI.System.Arbitration.FactoryBudget", SampleBudget, 1, 32);
	read("AI.System.ReserveMoney", ReserveMoney, 0, 1000000);
	read("AI.System.Arbitration.AgeStep", AgeStep, 1, 18000);
	read("AI.System.Arbitration.AgeLimit", AgeLimit, 0, 1000);
	Debug::Log("[AITaskArbiter] revision=1 state=%s interval=%d candidates-per-frame=%d submits-per-frame=%d factory-samples-per-frame=%d promise-reviews-per-frame=2 reserve=%d age-step=%d age-limit=%d billing=native scope=managed-new-production pid=%lu tick=%lu\n",
		Enabled() ? "ready" : Setting ? "blocked-mode" : "disabled", Interval, CandidateBudget, SubmitBudget, SampleBudget, ReserveMoney, AgeStep, AgeLimit, GetCurrentProcessId(), GetTickCount());
}

void AITaskArbiter::Clear()
{
	Setting = Diagnostics = Restoring = false; Interval = 8; CandidateBudget = 12; SubmitBudget = 2; SampleBudget = 4;
	ReserveMoney = 2000; AgeStep = 300; AgeLimit = 200; Frame = TickFrame = -1; UsedCandidates = UsedSubmits = SummaryFrame = 0;
	FactoryCursor = 0; ReviewPromise = 0; CurrentOffers = nullptr; OfferAlive.fill(false);
	Probed = Submitted = FundsDenied = Throttled = Invalid = Sampled = Rejected = Dropped = WorkTicks = PeakTicks = 0;
	Producers.clear(); Rotation.clear(); Promises.clear(); Samples.clear(); Wallets.clear(); References.clear();
	LoadedProducers.clear(); LoadedPromises.clear(); EventHead = EventCount = Details = 0;
}
bool AITaskArbiter::SaveGlobals(PhobosStreamWriter& s)
{
	std::vector<Producer> producers; std::vector<Promise> promises;
	if (Restoring) { producers = LoadedProducers; promises = LoadedPromises; }
	else { for (auto id : Rotation) producers.push_back(Producers.at(id)); for (const auto& [id, p] : Promises) promises.push_back(p); }
	const unsigned schema = 1;
	return s.Process(schema).Process(Setting).Process(Diagnostics).Process(Interval).Process(CandidateBudget).Process(SubmitBudget)
		.Process(SampleBudget).Process(ReserveMoney).Process(AgeStep).Process(AgeLimit).Process(producers).Process(promises).Success();
}
bool AITaskArbiter::LoadGlobals(PhobosStreamReader& s)
{
	Clear(); unsigned schema = 0;
	s.Process(schema).Process(Setting).Process(Diagnostics).Process(Interval).Process(CandidateBudget).Process(SubmitBudget)
		.Process(SampleBudget).Process(ReserveMoney).Process(AgeStep).Process(AgeLimit).Process(LoadedProducers, true).Process(LoadedPromises, true);
	if (!s.Success() || schema != 1 || LoadedProducers.size() > MaxProducers || LoadedPromises.size() > MaxPromises
		|| Interval < 1 || Interval > 300 || CandidateBudget < 3 || CandidateBudget > 96 || SubmitBudget < 1 || SubmitBudget > 8
		|| SampleBudget < 1 || SampleBudget > 32 || ReserveMoney < 0 || ReserveMoney > 1000000 || AgeStep < 1 || AgeStep > 18000 || AgeLimit < 0 || AgeLimit > 1000) return false;
	for (const auto& p : LoadedPromises) if (!p.Task || p.Purchase < 0 || p.Startup < 0 || p.Purchase > INT_MAX || p.Startup > 2LL * INT_MAX) return false;
	for (const auto& p : LoadedProducers)
	{
		if (p.LastSeen < 0 || p.NextProbe < 0) return false;
		for (const auto& w : p.Waiting) if (w.Since < 0) return false;
	}
	Restoring = true; return true;
}
