#pragma once

class CCINIClass;
class HouseClass;
class FootClass;
class BuildingClass;
class PhobosStreamReader;
class PhobosStreamWriter;

// Simulation ledger only. Native factories own billing, Team owns membership,
// and existing feature modules own qualification, missions and timeouts.
class AITaskRegistry final
{
public:
	using ID = unsigned long long;
	enum class Kind { Production, Team, Expansion, Garrison, Repair, Support, Count };
	enum class Phase { Requested, Producing, Assigned, Executing };
	enum class End { Completed, Cancelled, Reassigned, Invalidated, Inactive, Retired, Count };
	static bool Enabled();
	static bool Assisted();
	static ID Begin(Kind kind, HouseClass* owner, void* subject, BuildingClass* target,
		const char* type, int targetLimit = -1);
	static bool Reserve(ID id, FootClass* unit, BuildingClass* producer = nullptr);
	static void ReleaseProducer(ID id);
	static bool UnitHeld(FootClass* unit, ID except = 0);
	static bool ProducerHeld(BuildingClass* producer, ID except = 0);
	static bool OwnsProducer(ID task, BuildingClass* producer);
	static bool Valid(ID id);
	static ID Parent(ID id);
	static void SetPhase(ID id, Phase phase);
	static void SetObservationPhase(ID id, Kind source, Phase phase);
	static void Finish(ID id, End reason);
	static void FinishObservation(ID id, Kind source, End reason);
	static void LoadRules(CCINIClass* ini);
	static void Tick();
	static void AfterLoad();
	static void PointerGotInvalid(void* object, bool removed);
	static void Clear();
	static bool SaveGlobals(PhobosStreamWriter& stream);
	static bool LoadGlobals(PhobosStreamReader& stream);
};
