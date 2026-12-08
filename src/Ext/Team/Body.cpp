#include "Body.h"
#include <Misc/AIRetarget.h>
#include <Misc/AITriggerScheduler.h>

TeamExt::ExtContainer TeamExt::ExtMap;

// =============================
// load / save

template <typename T>
void TeamExt::Serialize(T& Stm)
{
	Stm
		.Process(this->SchedulerTrigger)
		.Process(this->SchedulerTimeout)
		.Process(this->SchedulerCancelling)
		.Process(this->RetargetNextReview)
		.Process(this->RetargetLastSwitch)
		.Process(this->AssaultUntil)
		.Process(this->PressureBuilding)
		.Process(this->KiteTarget)
		.Process(this->KiteSince)
		.Process(this->KiteDistance)
		.Process(this->KiteCell)
		.Process(this->StrategyReview)
		.Process(this->RaidTarget)
		.Process(this->RaidUntil)
		.Process(this->RetargetFocusID)
		.Process(this->RetargetScriptID)
		.Process(this->RetargetLine)
		.Process(this->RetargetPaused)
		.Process(this->RetargetDispatch)
		.Process(this->RetargetDispatchFrame)
		.Process(this->RetargetDispatchBlocked)
		.Process(this->RetargetSupportDispatch)
		.Process(this->WaitNoTargetAttempts)
		.Process(this->NextSuccessWeightAward)
		.Process(this->IdxSelectedObjectFromAIList)
		.Process(this->CloseEnough)
		.Process(this->Countdown_RegroupAtLeader)
		.Process(this->MoveMissionEndMode)
		.Process(this->WaitNoTargetCounter)
		.Process(this->WaitNoTargetTimer)
		.Process(this->ForceJump_Countdown)
		.Process(this->ForceJump_InitialCountdown)
		.Process(this->ForceJump_RepeatMode)
		.Process(this->TeamLeader)
		.Process(this->PreviousScriptList)
		;
}

void TeamExt::LoadFromStream(PhobosStreamReader& Stm)
{
	AbstractExt::LoadFromStream(Stm);
	this->Serialize(Stm);
	for (auto& area : this->StrayAreas)
	{
		area.Frame = -1;
		area.Samples.clear();
	}
}

void TeamExt::SaveToStream(PhobosStreamWriter& Stm)
{
	AbstractExt::SaveToStream(Stm);
	this->Serialize(Stm);
}

void TeamExt::OnDetach(FootClass* pTarget, bool removed)
{
	if (removed)
		AnnounceInvalidPointer(this->TeamLeader, pTarget);
}

// =============================
// container

TeamExt::ExtContainer::ExtContainer() : Container("TeamClass") { }
TeamExt::ExtContainer::~ExtContainer() = default;

// =============================
// container hooks

//Everything InitEd beside the Vector below this address
DEFINE_HOOK(0x6E8B46, TeamClass_CTOR, 0x7)
{
	GET(TeamClass*, pThis, ESI);

	TeamExt::ExtMap.TryAllocate(pThis);
	AITriggerScheduler::Created(pThis);

	return 0;
}

//before `test` i hope not crash the game ,..
DEFINE_HOOK(0x6E8EC6, TeamClass_DTOR, 0x9)
{
	GET(TeamClass*, pThis, ESI);

	AIRetarget::Forget(pThis);
	TeamExt::ExtMap.Remove(pThis);

	return 0;
}

