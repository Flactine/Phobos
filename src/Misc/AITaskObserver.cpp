#include "AITaskObserver.h"
#include "AITaskRegistry.h"

#include <Phobos.h>
#include <FactoryClass.h>
#include <BuildingClass.h>
#include <TeamClass.h>
#include <ScriptClass.h>
#include <AITriggerTypeClass.h>
#include <SessionClass.h>
#include <Ext/Team/Body.h>
#include <Interop/Construction.h>
#include <Utilities/Debug.h>
#include <Utilities/SavegameDef.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
	using TaskID = unsigned long long;
	enum class Kind { Production, Team, Expansion, Count };
	constexpr size_t MaxTasks = 4096;
	constexpr unsigned Schema = 2;
	bool Enabled = false, Diagnostics = false, Restoring = false;
	int ScanBudget = 12, Interval = 8, Frame = -1, SummaryFrame = 0, EventFrame = -1;
	size_t FactoryCursor = 0, TeamCursor = 0;
	unsigned Lane = 0, Details = 0, EndDetails = 0, FrameDetails = 0;
	TaskID ReviewAfter = 0;
	unsigned long long Observed = 0, Ended = 0, Rejected = 0, Samples = 0;
	unsigned long long Suppressed = 0, WorkTicks = 0, PeakTicks = 0;
	int SummaryHouse = -1;

	struct Task
	{
		TaskID ID = 0, Parent = 0;
		Kind Source = Kind::Production;
		HouseClass* Owner = nullptr;
		void* Subject = nullptr;
		FactoryClass* Factory = nullptr;
		std::string Type, Origin, Phase, Script;
		CellStruct Cell = CellStruct::Empty;
		int HouseIndex = -1, FirstObserved = 0, LastObserved = 0, LastProgress = 0;
		int Progress = -1, Remaining = 0, Flags = 0, Members = 0;

		template <typename S> bool Serialize(S& stream, bool pointers)
		{
			return stream.Process(ID).Process(Parent).Process(Source).Process(Owner, pointers)
				.Process(Subject, pointers).Process(Factory, pointers)
				.Process(Type).Process(Origin).Process(Phase).Process(Script).Process(Cell)
				.Process(HouseIndex).Process(FirstObserved).Process(LastObserved).Process(LastProgress)
				.Process(Progress).Process(Remaining).Process(Flags).Process(Members).Success();
		}
		bool Load(PhobosStreamReader& stream, bool) { return Serialize(stream, true); }
		bool Save(PhobosStreamWriter& stream) const
		{
			return const_cast<Task*>(this)->Serialize(stream, false);
		}
	};

	std::map<TaskID, Task> Tasks;
	std::unordered_map<void*, TaskID> Indices[static_cast<size_t>(Kind::Count)];
	// Lookup only; pointer hashing never controls task order or gameplay.
	std::unordered_map<void*, std::set<TaskID>> References;
	struct Totals
	{
		HouseClass* Owner = nullptr;
		unsigned Production = 0, Teams = 0, Expansion = 0;
		long long Remaining = 0;
	};
	std::map<int, Totals> Houses;
	// Keep swizzle targets in stable vector elements until loading has finished.
	std::vector<Task> Loaded;

	int Now() { return Unsorted::CurrentFrame; }
	struct Timer
	{
		LARGE_INTEGER Start {};
		Timer() { if (Diagnostics) QueryPerformanceCounter(&Start); }
		~Timer()
		{
			if (!Start.QuadPart) return;
			LARGE_INTEGER end;
			QueryPerformanceCounter(&end);
			const auto elapsed = static_cast<unsigned long long>(end.QuadPart - Start.QuadPart);
			WorkTicks += elapsed;
			PeakTicks = std::max(PeakTicks, elapsed);
		}
	};
	void Aggregate(const Task& task, int delta)
	{
		auto& total = Houses[task.HouseIndex];
		if (delta > 0) total.Owner = task.Owner;
		switch (task.Source)
		{
		case Kind::Production:
			total.Production += delta;
			if (task.Factory) total.Remaining += static_cast<long long>(delta) * task.Remaining;
			break;
		case Kind::Team: total.Teams += delta; break;
		case Kind::Expansion: total.Expansion += delta; break;
		default: break;
		}
		if (!total.Production && !total.Teams && !total.Expansion) Houses.erase(task.HouseIndex);
	}
	void Unlink(void* object, TaskID id)
	{
		if (!object) return;
		const auto it = References.find(object);
		if (it == References.end()) return;
		it->second.erase(id);
		if (it->second.empty()) References.erase(it);
	}
	void Link(const Task& task)
	{
		if (task.Owner) References[task.Owner].insert(task.ID);
		if (task.Subject) References[task.Subject].insert(task.ID);
		if (task.Factory) References[task.Factory].insert(task.ID);
	}
	void SetFactory(Task& task, FactoryClass* factory)
	{
		if (task.Factory == factory) return;
		Houses.at(task.HouseIndex).Remaining += (factory ? static_cast<long long>(task.Remaining) : 0)
			- (task.Factory ? static_cast<long long>(task.Remaining) : 0);
		Unlink(task.Factory, task.ID);
		task.Factory = factory;
		if (factory) References[factory].insert(task.ID);
	}
	bool Active(HouseClass* owner)
	{
		return owner && !owner->Defeated && !owner->IsControlledByHuman()
			&& !owner->Type->MultiplayPassive && !SessionClass::IsCampaign();
	}
	const char* Name(Kind source)
	{
		switch (source)
		{
		case Kind::Production: return "production";
		case Kind::Team: return "team";
		case Kind::Expansion: return "expansion";
		default: return "unknown";
		}
	}
	void Trace(const Task& task, const char* event, bool ending = false)
	{
		auto& quota = ending ? EndDetails : Details;
		if (!Diagnostics || quota >= (ending ? 128u : 192u)) return;
		if (EventFrame != Now()) { EventFrame = Now(); FrameDetails = 0; }
		if (FrameDetails >= 2) { ++Suppressed; return; }
		++FrameDetails;
		++quota;
		Debug::Log("[AITask] revision=2 event=%s id=%llu parent=%llu house=%d source=%s type=%s origin=%s phase=%s progress=%d remaining=%d flags=%d members=%d script=%s cell=%d,%d first=%d last-progress=%d frame=%d pid=%lu tick=%lu\n",
			event, task.ID, task.Parent, task.HouseIndex, Name(task.Source),
			task.Type.c_str(), task.Origin.c_str(), task.Phase.c_str(), task.Progress,
			task.Remaining, task.Flags, task.Members, task.Script.c_str(), task.Cell.X, task.Cell.Y, task.FirstObserved,
			task.LastProgress, Now(), GetCurrentProcessId(), GetTickCount());
	}
	void Restore()
	{
		if (!Restoring) return;
		Restoring = false;
		for (auto& task : Loaded)
		{
			if (!task.Owner || !task.Subject || !AITaskRegistry::Valid(task.ID)) continue;
			auto& index = Indices[static_cast<size_t>(task.Source)];
			if (!index.emplace(task.Subject, task.ID).second) continue;
			Link(task);
			Aggregate(task, 1);
			Tasks.emplace(task.ID, std::move(task));
		}
		Loaded.clear();
	}
	void End(TaskID id, const char* reason, bool trace = true)
	{
		const auto it = Tasks.find(id);
		if (it == Tasks.end()) return;
		if (trace) Trace(it->second, reason, true);
		AITaskRegistry::FinishObservation(id, static_cast<AITaskRegistry::Kind>(it->second.Source),
			!std::strcmp(reason, "delivery-observed") || !std::strcmp(reason, "expansion-established")
				? AITaskRegistry::End::Completed : AITaskRegistry::End::Retired);
		Aggregate(it->second, -1);
		Unlink(it->second.Owner, id);
		Unlink(it->second.Subject, id);
		Unlink(it->second.Factory, id);
		Indices[static_cast<size_t>(it->second.Source)].erase(it->second.Subject);
		Tasks.erase(it);
		++Ended;
	}
	Task* Find(Kind source, void* subject)
	{
		const auto& index = Indices[static_cast<size_t>(source)];
		const auto it = index.find(subject);
		return it == index.end() ? nullptr : &Tasks.at(it->second);
	}
	Task* Observe(Kind source, HouseClass* owner, void* subject, const char* type)
	{
		if (!subject || !Active(owner)) return nullptr;
		if (auto* existing = Find(source, subject))
		{
			if (existing->Owner == owner) return existing;
			End(existing->ID, "owner-changed");
		}
		if (Tasks.size() >= MaxTasks)
		{
			++Rejected;
			return nullptr;
		}
		Task task;
		task.ID = AITaskRegistry::Begin(static_cast<AITaskRegistry::Kind>(source), owner, subject, nullptr, type);
		if (!task.ID) { ++Rejected; return nullptr; }
		task.Parent = AITaskRegistry::Parent(task.ID);
		task.Source = source;
		task.Owner = owner;
		task.HouseIndex = owner->ArrayIndex;
		task.Subject = subject;
		task.Type = type ? type : "none";
		task.Origin = "unattributed";
		task.FirstObserved = task.LastProgress = Now();
		task.LastObserved = -1;
		const auto id = task.ID;
		Indices[static_cast<size_t>(source)].emplace(subject, id);
		Link(task);
		Aggregate(task, 1);
		++Observed;
		return &Tasks.emplace(id, std::move(task)).first->second;
	}
	void Update(Task& task, const char* phase, int progress, int remaining, int flags, int members = 0)
	{
		const bool transition = task.Phase != phase;
		if (task.Source == Kind::Production && task.Factory)
			Houses.at(task.HouseIndex).Remaining += static_cast<long long>(remaining) - task.Remaining;
		if (transition || task.Progress != progress || task.Remaining != remaining || task.Flags != flags || task.Members != members)
			task.LastProgress = Now();
		task.Parent = AITaskRegistry::Parent(task.ID);
		task.LastObserved = Now();
		task.Phase = phase;
		task.Progress = progress;
		task.Remaining = remaining;
		task.Flags = flags;
		task.Members = members;
		if (transition) Trace(task, "observed-phase");
	}
	void SampleFactory(FactoryClass* factory)
	{
		if (!factory || !factory->Object || !Active(factory->Owner)) return;
		auto* product = factory->Object;
		if (product->Owner != factory->Owner) return;
		if (auto* task = Observe(Kind::Production, factory->Owner, product, product->GetTechnoType()->ID))
		{
			if (task->LastObserved == Now()) return;
			SetFactory(*task, factory);
            AITaskRegistry::SetObservationPhase(task->ID,AITaskRegistry::Kind::Production,AITaskRegistry::Phase::Producing);
			task->Origin = "native-factory";
			const char* phase = factory->Production.Value >= 54 ? "manufactured" : "manufacturing";
			if (product->IsOnMap && !product->InLimbo)
			{
				task->Cell = product->GetMapCoords();
				const bool pending = product->WhatAmI() == AbstractType::Building
					&& (product->CurrentMission == Mission::Construction || ConstructionInterop::BuildingPending(product));
				phase = pending ? "construction-pending" : "on-map";
			}
			Update(*task, phase,
				factory->Production.Value, factory->Balance,
				int(factory->OnHold) | (int(factory->IsSuspended) << 1));
		}
	}
	void SampleTeam(TeamClass* team)
	{
		if (!team || !team->Type || !Active(team->Owner)) return;
		auto* task = Observe(Kind::Team, team->Owner, team, team->Type->ID);
		if (!task) return;
		if (task->LastObserved == Now()) return;
		const auto* ext = TeamExt::TryFetch(team);
		if (ext && ext->SchedulerTrigger >= 0 && ext->SchedulerTrigger < AITriggerTypeClass::Array.Count)
			task->Origin = AITriggerTypeClass::Array[ext->SchedulerTrigger]->ID;
		AITaskRegistry::SetObservationPhase(task->ID,AITaskRegistry::Kind::Team,AITaskRegistry::Phase::Executing);
		const int line = team->CurrentScript ? team->CurrentScript->CurrentMission : -1;
		const char* script = team->CurrentScript && team->CurrentScript->Type ? team->CurrentScript->Type->ID : "none";
		if (task->Script != script) { task->Script = script; task->LastProgress = Now(); }
		const char* phase = ext && ext->SchedulerCancelling ? "preparation-cancelling"
			: team->IsReforming ? "reforming" : line >= 0 ? "script-started"
			: team->IsMoving ? "active" : "preparing";
		Update(*task, phase, line, 0,
			int(team->IsFullStrength) | (int(team->AchievedGreatSuccess) << 1), team->TotalObjects);
	}
	void Review(Task& task)
	{
		if (task.LastObserved == Now()) return;
		if (!Active(task.Owner)) { End(task.ID, "owner-inactive"); return; }
		if (task.Source == Kind::Team)
		{
			auto* team = static_cast<TeamClass*>(task.Subject);
			if (team->Owner != task.Owner) { End(task.ID, "owner-changed"); return; }
			SampleTeam(team);
			return;
		}
		if (task.Source != Kind::Production) return;
		auto* product = static_cast<TechnoClass*>(task.Subject);
		if (product->Owner != task.Owner) { End(task.ID, "owner-changed"); return; }
		const bool attached = task.Factory && task.Factory->Object == product;
		if (!attached) SetFactory(task, nullptr);
		else { SampleFactory(task.Factory); return; }
		if (product->IsOnMap && !product->InLimbo)
		{
			task.Cell = product->GetMapCoords();
			const bool pending = product->WhatAmI() == AbstractType::Building
				&& (product->CurrentMission == Mission::Construction || ConstructionInterop::BuildingPending(product));
			Update(task, pending ? "construction-pending" : "on-map", task.Progress,
				task.Remaining, task.Flags);
			if (!pending) End(task.ID, "delivery-observed");
		}
		else Update(task, "detached-unresolved", task.Progress, task.Remaining, task.Flags);
	}
	void Summary()
	{
		if (!Diagnostics || Now() - SummaryFrame < 300) return;
		SummaryFrame = Now();
		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		Debug::Log("[AITask] revision=2 event=summary active=%u observed=%llu ended=%llu rejected=%llu samples=%llu suppressed=%llu budget=%d interval=%d work-ticks=%llu peak-ticks=%llu frequency=%lld frame=%d pid=%lu tick=%lu\n",
			unsigned(Tasks.size()), Observed, Ended, Rejected, Samples, Suppressed, ScanBudget, Interval,
			WorkTicks, PeakTicks, frequency.QuadPart, Now(), GetCurrentProcessId(), GetTickCount());
		// Cached totals avoid a periodic whole-task spike. Rotate one house per
		// summary instead of emitting all houses' log lines in one frame.
		if (!Houses.empty())
		{
			auto it = Houses.upper_bound(SummaryHouse);
			if (it == Houses.end()) it = Houses.begin();
			const auto& [house, total] = *it;
			SummaryHouse = house;
			Debug::Log("[AITask] revision=2 event=house-summary house=%d production=%u teams=%u expansion=%u sampled-unpaid=%lld money=%d power-surplus=%lld frame=%d\n",
				house, total.Production, total.Teams, total.Expansion, total.Remaining,
				total.Owner->Available_Money(), static_cast<long long>(total.Owner->PowerOutput) - total.Owner->PowerDrain, Now());
		}
	}
}

void AITaskObserver::Tick()
{
	if (!Enabled || Phobos::IsLoadingSaveGame || Frame == Now()) return;
	Frame = Now();
	if (Now() % Interval) return;
	Timer timer;
	Restore();
	// Three bounded lanes: discover factories, discover teams, review known tasks.
	// Native arrays can change between frames, so these are observations, not an
	// atomic snapshot. Objects created and retired between visits can be missed.
	size_t available[] { size_t(FactoryClass::Array.Count), size_t(TeamClass::Array.Count), Tasks.size() };
	int work = 0;
	for (int attempt = 0; attempt < ScanBudget * 3 && work < ScanBudget; ++attempt)
	{
		const auto lane = Lane++ % 3;
		if (!available[lane]) continue;
		--available[lane]; ++work; ++Samples;
		if (lane == 0) SampleFactory(FactoryClass::Array[int(FactoryCursor++ % FactoryClass::Array.Count)]);
		else if (lane == 1) SampleTeam(TeamClass::Array[int(TeamCursor++ % TeamClass::Array.Count)]);
		else if (!Tasks.empty())
		{
			auto it = Tasks.upper_bound(ReviewAfter);
			if (it == Tasks.end()) it = Tasks.begin();
			ReviewAfter = it->first;
			Review(it->second);
		}
	}
	Summary();
}

void AITaskObserver::ExpansionEvent(HouseClass* owner, const char* phase,
	const char* type, const CellStruct& cell, const char* reason)
{
	if (!Enabled || Phobos::IsLoadingSaveGame || !Active(owner)) return;
	const bool ending = !std::strcmp(phase, "expansion-deferred") || !std::strcmp(phase, "expansion-established");
	const bool relevant = ending || !std::strcmp(phase, "expansion-search")
		|| !std::strcmp(phase, "expansion-site-verified") || !std::strcmp(phase, "vehicle-dispatched")
		|| !std::strcmp(phase, "vehicle-produced")
		|| !std::strcmp(phase, "deploy-request") || !std::strcmp(phase, "yard-deployed");
	if (!relevant) return;
	Restore();
	auto* task = Find(Kind::Expansion, owner);
	if (!task && !std::strcmp(phase, "expansion-search")) task = Observe(Kind::Expansion, owner, owner, type);
	if (!task) return;
	task->Origin = "base-growth";
	task->Cell = cell;
	Update(*task, phase, 0, 0, 0);
	if (ending) End(task->ID, reason && std::strcmp(reason, "none") ? reason : phase);
}

void AITaskObserver::PointerGotInvalid(void* object, bool removed)
{
	if (!Enabled || !removed || !object) return;
	// Never call a host method or log by dereferencing an invalidating object.
	const auto invalidate = [=](Task& task)
	{
		if (task.Owner == object) task.Owner = nullptr;
		if (task.Subject == object) task.Subject = nullptr;
		if (task.Factory == object) task.Factory = nullptr;
	};
	if (Restoring)
	{
		for (auto& task : Loaded) invalidate(task);
		return;
	}
	const auto references = References.find(object);
	if (references == References.end()) return;
	while (true)
	{
		const auto current = References.find(object);
		if (current == References.end()) break;
		const auto id = *current->second.begin();
		current->second.erase(id);
		if (current->second.empty()) References.erase(current);
		const auto it = Tasks.find(id);
		if (it == Tasks.end()) continue;
		auto& task = it->second;
		if (task.Owner == object || task.Subject == object)
		{
			// Owner may already be inside its destructor. Omit its dereference.
			if (task.Owner == object) task.Owner = nullptr;
			End(id, "removed-outcome-unknown", false);
		}
		else if (task.Factory == object) SetFactory(task, nullptr);
	}
}

void AITaskObserver::AfterLoad()
{
	// Called by the existing post-swizzle dispatcher before simulation resumes.
	// Rebuild indices here rather than charging a whole restore to one game tick.
	Restore();
}

void AITaskObserver::LoadRules(CCINIClass* ini)
{
	if (ini->Exists("AI", "AI.System.Mode"))
	{
		char mode[64] {};
		ini->ReadString("AI", "AI.System.Mode", "Legacy", mode, sizeof(mode));
		Enabled = !_stricmp(mode, "Observe") || !_stricmp(mode, "Assisted");
		if (!Enabled && _stricmp(mode, "Legacy"))
			Debug::Log("[AITask] revision=2 event=config-error key=AI.System.Mode fallback=Legacy\n");
		if (!Enabled)
		{
			Tasks.clear(); Loaded.clear(); References.clear(); Houses.clear(); Restoring = false;
			for (auto& index : Indices) index.clear();
		}
	}
	if (ini->Exists("AI", "AI.System.Diagnostics"))
		Diagnostics = ini->ReadBool("AI", "AI.System.Diagnostics", Diagnostics);
	if (ini->Exists("AI", "AI.System.ScanBudget"))
		ScanBudget = std::clamp(ini->ReadInteger("AI", "AI.System.ScanBudget", ScanBudget), 3, 256);
	if (ini->Exists("AI", "AI.System.Interval"))
		Interval = std::clamp(ini->ReadInteger("AI", "AI.System.Interval", Interval), 1, 300);
	Debug::Log("[AITask] revision=2 event=config mode=%s diagnostics=%d budget=%d interval=%d scope=skirmish-ai max-tasks=4096 frame=%d pid=%lu tick=%lu\n",
		AITaskRegistry::Assisted() ? "Assisted" : Enabled ? "Observe" : "Legacy", int(Diagnostics), ScanBudget, Interval, Now(), GetCurrentProcessId(), GetTickCount());
}

void AITaskObserver::Clear()
{
	Enabled = Diagnostics = Restoring = false;
	ScanBudget = 12; Interval = 8; Frame = EventFrame = -1; SummaryFrame = 0; SummaryHouse = -1;
	FactoryCursor = TeamCursor = 0; Lane = Details = EndDetails = FrameDetails = 0;
	ReviewAfter = 0;
	Observed = Ended = Rejected = Samples = 0;
	Suppressed = WorkTicks = PeakTicks = 0;
	Tasks.clear(); Loaded.clear(); References.clear(); Houses.clear();
	for (auto& index : Indices) index.clear();
}

bool AITaskObserver::SaveGlobals(PhobosStreamWriter& stream)
{
	std::vector<Task> tasks;
	if (Restoring) tasks = Loaded;
	else
	{
		tasks.reserve(Tasks.size());
		for (const auto& [id, task] : Tasks) tasks.push_back(task);
	}
	const unsigned schema = Schema;
	return stream.Process(schema).Process(Enabled).Process(Diagnostics).Process(ScanBudget).Process(Interval)
		.Process(tasks).Success();
}

bool AITaskObserver::LoadGlobals(PhobosStreamReader& stream)
{
	Clear();
	unsigned schema = 0;
	stream.Process(schema).Process(Enabled).Process(Diagnostics).Process(ScanBudget).Process(Interval)
		.Process(Loaded, true);
	if (!stream.Success() || schema != Schema || ScanBudget < 3 || ScanBudget > 256
		|| Interval < 1 || Interval > 300 || Loaded.size() > MaxTasks || (!Enabled && !Loaded.empty())) return false;
	std::set<TaskID> ids;
	for (const auto& task : Loaded)
		if (task.ID == 0 || !ids.insert(task.ID).second
			|| task.Source < Kind::Production || task.Source >= Kind::Count || task.HouseIndex < 0
			|| task.Type.size() > 128 || task.Origin.size() > 128 || task.Phase.size() > 128 || task.Script.size() > 128) return false;
	Restoring = true;
	Debug::Log("[AITask] revision=2 event=loaded mode=%s active=%u counters=reset\n",
		AITaskRegistry::Assisted() ? "Assisted" : Enabled ? "Observe" : "Legacy", unsigned(Loaded.size()));
	return true;
}
