#pragma once

#include "AITaskRegistry.h"

class CCINIClass;
class HouseClass;
class BuildingClass;
class TechnoTypeClass;
class PhobosStreamReader;
class PhobosStreamWriter;

// A qualified intention, not an accepted order. Modules revalidate their local
// state at commit; only their original dispatch callback can submit to the host.
struct AIProductionOffer
{
	AITaskRegistry::Kind Source = AITaskRegistry::Kind::Production;
	HouseClass* Owner = nullptr;
	BuildingClass *Producer = nullptr, *Target = nullptr;
	TechnoTypeClass* Type = nullptr;
	AITaskRegistry::ID Task = 0;
	long long Startup = 0;
	int Priority = 0, Detail = -1;
	bool EconomicRecovery = false, YieldOrdinary = false;
};

class AITaskArbiter final
{
public:
	static bool Enabled();
	static TechnoTypeClass* Select(BuildingClass* producer, TechnoTypeClass* ordinary);
	static void TaskEnded(AITaskRegistry::ID task);
	static void ProductBound(AITaskRegistry::ID task, FootClass* unit);
	static void Tick();
	static void AfterLoad();
	static void LoadRules(CCINIClass* ini);
	static void PointerGotInvalid(void* object, bool removed);
	static void Clear();
	static bool SaveGlobals(PhobosStreamWriter& stream);
	static bool LoadGlobals(PhobosStreamReader& stream);
};
