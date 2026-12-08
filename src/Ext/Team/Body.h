#pragma once
#include <TeamClass.h>

#include <Ext/TeamType/Body.h>

#include <Utilities/Container.h>
#include <Utilities/Detach.h>
#include <Utilities/TemplateDef.h>
#include <array>

class TeamExt final : public AbstractExt, public Detach::Listener<FootClass>
{
public:
	using base_type = TeamClass;

	// deprecated: the pre-rework nested data class is now the extension class itself
	using ExtData [[deprecated("use the extension class itself instead")]] = TeamExt;

	static constexpr DWORD Canary = 0x414B4B41;

public:
	struct StrayOccupancySample
	{
		double DistanceSquared;
		int Slots;
	};

	struct StrayAreaCache
	{
		int Frame { -1 };
		CellStruct Center { CellStruct::Empty };
		CoordStruct Origin {};
		int Radius { -1 };
		std::vector<StrayOccupancySample> Samples;
	};

	// Derived occupancy only: never streamed and never retains object pointers.
	std::array<StrayAreaCache, 2> StrayAreas;

	// typed owner accessor
	TeamClass* OwnerObject() const
	{
		return static_cast<TeamClass*>(this->GetAttachedObject());
	}

	int SchedulerTrigger { -1 };
	int SchedulerTimeout { 0 };
	bool SchedulerCancelling { false };
	int RetargetNextReview { 0 };
	int RetargetLastSwitch { 0 };
	int AssaultUntil = 0;
	int PressureBuilding = -1;
	int KiteTarget = -1;
	int KiteSince = 0;
	int KiteDistance = 0;
	CellStruct KiteCell {};
	int StrategyReview = 0;
	int RaidTarget = -1;
	int RaidIndex = -1; // Array lookup hint. The saved unique ID is authoritative.
	int RaidUntil = 0;

	int RetargetFocusID { -1 };
	int RetargetScriptID { -1 };
	int RetargetLine { -1 };
	bool RetargetPaused { false };
	bool RetargetDispatch { false };
	int RetargetDispatchFrame { -1 };
	bool RetargetDispatchBlocked { false };
	bool RetargetSupportDispatch { false };
	int WaitNoTargetAttempts;
	double NextSuccessWeightAward;
	int IdxSelectedObjectFromAIList;
	double CloseEnough;
	int Countdown_RegroupAtLeader;
	int MoveMissionEndMode;
	int WaitNoTargetCounter;
	CDTimerClass WaitNoTargetTimer;
	CDTimerClass ForceJump_Countdown;
	int ForceJump_InitialCountdown;
	bool ForceJump_RepeatMode;
	FootClass* TeamLeader;
	std::vector<ScriptClass*> PreviousScriptList;

	TeamExt(TeamClass* OwnerObject) : AbstractExt(OwnerObject)
		, WaitNoTargetAttempts { 0 }
		, NextSuccessWeightAward { 0 }
		, IdxSelectedObjectFromAIList { -1 }
		, CloseEnough { -1 }
		, Countdown_RegroupAtLeader { -1 }
		, MoveMissionEndMode { 0 }
		, WaitNoTargetCounter { 0 }
		, WaitNoTargetTimer { }
		, ForceJump_Countdown { }
		, ForceJump_InitialCountdown { -1 }
		, ForceJump_RepeatMode { false }
		, TeamLeader { nullptr }
		, PreviousScriptList { }
	{ }

	virtual ~TeamExt() = default;

	virtual void OnDetach(FootClass* pTarget, bool removed) override;

	virtual void LoadFromStream(PhobosStreamReader& Stm) override;
	virtual void SaveToStream(PhobosStreamWriter& Stm) override;

private:
	template <typename T>
	void Serialize(T& Stm);

public:
	class ExtContainer final : public Container<TeamExt>
	{
	public:
		ExtContainer();
		~ExtContainer();
	};

	static ExtContainer ExtMap;

	static TeamExt* Fetch(const TeamClass* pThis)
	{
		return AbstractExt::Fetch<TeamExt>(pThis);
	}

	static TeamExt* TryFetch(const TeamClass* pThis)
	{
		return AbstractExt::TryFetch<TeamExt>(pThis);
	}

};

