#include "Body.h"
#include <EventClass.h>
#include <FlyLocomotionClass.h>
#include <Interop/AircraftMission.h>
#include <Interop/RadiationPerformance.h>
#include <array>
#include <unordered_map>
#include <map>
#include <cstring>
#include <string_view>

#include <Ext/AircraftType/Body.h>
#include <Ext/Anim/Body.h>
#include <Ext/WeaponType/Body.h>
#include <Ext/BulletType/Body.h>
#include <Ext/Unit/Footprint.h>

#pragma region Mission_Attack

void AircraftMissionAttack_Retarget(AircraftClass*);

DEFINE_HOOK(0x417FF1, AircraftClass_Mission_Attack_StrafeShots, 0x6)
{
	GET(AircraftClass*, pThis, ESI);

	auto const pExt = AircraftExt::Fetch(pThis);
    AircraftMissionAttack_Retarget(pThis);
    if(AircraftMissionBridge::Call(pThis,AircraftMissionABI::Attack,nullptr,nullptr,
        pThis->MissionStatus==(int)AirAttackStatus::ReturnToBase)) {
        R->EAX(1);return 0x4183F8;
    }
	AirAttackStatus const state = (AirAttackStatus)pThis->MissionStatus;

	// Re-evaluate weapon choice due to potentially changing targeting conditions here
	// only when aircraft is adjusting position or picking attack location.
	// This choice is also re-evaluated again every time just before firing UNLESS mid strafing run.
	// See AircraftClass_SelectWeapon_Wrapper and the call redirects below for this.
	if (state > AirAttackStatus::ValidateAZ && state < AirAttackStatus::FireAtTarget)
		pExt->CurrentAircraftWeaponIndex = Math::max(pThis->SelectWeapon(pThis->Target), 0);

	if (state < AirAttackStatus::FireAtTarget2_Strafe
		|| state > AirAttackStatus::FireAtTarget5_Strafe)
	{
		pExt->Strafe_BombsDroppedThisRound = 0;
	}

	// No need to evaluate this before any strafing shots have been fired.
	if (pExt->Strafe_BombsDroppedThisRound)
	{
		auto const pWeapon = pThis->GetWeapon(pExt->CurrentAircraftWeaponIndex)->WeaponType;
		auto const pWeaponExt = WeaponTypeExt::Fetch(pWeapon);
		int const strafingShots = pWeaponExt->Strafing_Shots.Get(5);

		if (strafingShots > 5)
		{
			if (state == AirAttackStatus::FireAtTarget3_Strafe)
			{
				int const remainingShots = strafingShots - 3 - pExt->Strafe_BombsDroppedThisRound;

				if (remainingShots > 0)
					pThis->MissionStatus = (int)AirAttackStatus::FireAtTarget2_Strafe;
			}
		}
	}

	return 0;
}

DEFINE_HOOK(0x4197FC, AircraftClass_GetFireLocation_WeaponRange, 0x6)
{
	enum { SkipGameCode = 0x419808 };

	GET(AircraftClass*, pThis, EDI);

	auto const pExt = AircraftExt::Fetch(pThis);
	R->EAX(pThis->GetWeaponRange(pExt->CurrentAircraftWeaponIndex));

	return SkipGameCode;
}

// If strafing weapon target is in air, consider the cell it is on as the firing position instead of the object itself if can fire at it.
DEFINE_HOOK(0x4197F3, AircraftClass_GetFireLocation_Strafing, 0x5)
{
	GET(AircraftClass*, pThis, EDI);
	GET(AbstractClass*, pTarget, EAX);

	// pTarget can be nullptr
	auto const pObject = abstract_cast<ObjectClass*>(pTarget);

	if (!pObject || !pObject->IsInAir())
		return 0;

	auto const fireError = pThis->GetFireError(pTarget, AircraftExt::Fetch(pThis)->CurrentAircraftWeaponIndex, false);

	if (fireError == FireError::ILLEGAL || fireError == FireError::CANT)
		return 0;

	R->EAX(MapClass::Instance.GetCellAt(pObject->GetCoords()));

	return 0;
}

static long __stdcall AircraftClass_IFlyControl_IsStrafe(IFlyControl const* ifly)
{
	__assume(ifly != nullptr);

	auto const pThis = static_cast<AircraftClass const*>(ifly);
	auto const pExt = AircraftExt::Fetch(pThis);
	WeaponTypeClass* pWeapon = nullptr;

	pWeapon = pThis->GetWeapon(pExt->CurrentAircraftWeaponIndex)->WeaponType;

	if (pWeapon)
	{
		auto const pWeaponExt = WeaponTypeExt::Fetch(pWeapon);
		auto const pBulletType = pWeapon->Projectile;
		return pWeaponExt->Strafing.isset() ? pWeaponExt->Strafing.Get() : (pBulletType->ROT <= 1 && !pBulletType->Inviso && !BulletTypeExt::Fetch(pBulletType)->TrajectoryType);
	}

	return false;
}

DEFINE_FUNCTION_JUMP(VTABLE, 0x7E2268, AircraftClass_IFlyControl_IsStrafe);

DEFINE_HOOK(0x4180F4, AircraftClass_Mission_Attack_WeaponRange, 0x5)
{
	enum { SkipGameCode = 0x4180FF };

	GET(AircraftClass*, pThis, ESI);

	R->EAX(pThis->GetWeapon(AircraftExt::Fetch(pThis)->CurrentAircraftWeaponIndex));

	return SkipGameCode;
}

DEFINE_HOOK(0x418403, AircraftClass_Mission_Attack_FireAtTarget_BurstFix, 0x8)
{
	GET(AircraftClass*, pThis, ESI);

	pThis->ShouldLoseAmmo = pThis->Ammo > 0;

	AircraftExt::FireWeapon(pThis, pThis->Target);

	return 0x418478;
}

DEFINE_HOOK(0x4186B6, AircraftClass_Mission_Attack_FireAtTarget2_BurstFix, 0x8)
{
	GET(AircraftClass*, pThis, ESI);

	AircraftExt::FireWeapon(pThis, pThis->Target);

	return 0x4186D7;
}

DEFINE_HOOK(0x418805, AircraftClass_Mission_Attack_FireAtTarget2Strafe_BurstFix, 0x8)
{
	GET(AircraftClass*, pThis, ESI);

	AircraftExt::FireWeapon(pThis, pThis->Target);

	return 0x418826;
}

DEFINE_HOOK(0x418914, AircraftClass_Mission_Attack_FireAtTarget3Strafe_BurstFix, 0x8)
{
	GET(AircraftClass*, pThis, ESI);

	AircraftExt::FireWeapon(pThis, pThis->Target);

	return 0x418935;
}

DEFINE_HOOK(0x418A23, AircraftClass_Mission_Attack_FireAtTarget4Strafe_BurstFix, 0x8)
{
	GET(AircraftClass*, pThis, ESI);

	AircraftExt::FireWeapon(pThis, pThis->Target);

	return 0x418A44;
}

DEFINE_HOOK(0x418B1F, AircraftClass_Mission_Attack_FireAtTarget5Strafe_BurstFix, 0x8)
{
	GET(AircraftClass*, pThis, ESI);

	AircraftExt::FireWeapon(pThis, pThis->Target);

	return 0x418B40;
}

static int __fastcall AircraftClass_SelectWeapon_Wrapper(AircraftClass* pThis, void* _, AbstractClass* pTarget)
{
	auto const pExt = AircraftExt::Fetch(pThis);

	// Re-evaluate weapon selection only if not mid-strafing run before firing.
	if (!pExt->Strafe_BombsDroppedThisRound)
		pExt->CurrentAircraftWeaponIndex = Math::max(pThis->SelectWeapon(pTarget), 0);

	return pExt->CurrentAircraftWeaponIndex;
}

DEFINE_FUNCTION_JUMP(CALL6, 0x41831E, AircraftClass_SelectWeapon_Wrapper);
DEFINE_FUNCTION_JUMP(CALL6, 0x4185F5, AircraftClass_SelectWeapon_Wrapper);
DEFINE_FUNCTION_JUMP(CALL6, 0x4187C4, AircraftClass_SelectWeapon_Wrapper);
DEFINE_FUNCTION_JUMP(CALL6, 0x4188D3, AircraftClass_SelectWeapon_Wrapper);
DEFINE_FUNCTION_JUMP(CALL6, 0x4189E2, AircraftClass_SelectWeapon_Wrapper);
DEFINE_FUNCTION_JUMP(CALL6, 0x418AF1, AircraftClass_SelectWeapon_Wrapper);

DEFINE_HOOK_AGAIN(0x41874E, AircraftClass_Mission_Attack_StrafingDestinationFix, 0x6)
DEFINE_HOOK(0x418544, AircraftClass_Mission_Attack_StrafingDestinationFix, 0x6)
{
	GET(const FireError, fireError, EAX);
	GET(AircraftClass*, pThis, ESI);

	// The aircraft managed by the spawn manager will not update destination after changing target
	if (fireError == FireError::RANGE && pThis->Is_Strafe())
		pThis->SetDestination(pThis->Target, true);

	return 0;
}

#pragma region After_Shot_Delays

static inline int GetDelay(AircraftClass* pThis, bool isLastShot)
{
	auto const pExt = AircraftExt::Fetch(pThis);
	auto const pWeapon = pThis->GetWeapon(pExt->CurrentAircraftWeaponIndex)->WeaponType;
	auto const pWeaponExt = WeaponTypeExt::Fetch(pWeapon);
	int delay = pWeapon->ROF;

	if (isLastShot || pExt->Strafe_BombsDroppedThisRound == pWeaponExt->Strafing_Shots.Get(5)
		|| (pWeaponExt->Strafing_UseAmmoPerShot.Get(RulesExt::Global()->Strafing_UseAmmoPerShot) && !pThis->Ammo))
	{
		pExt->Strafe_TargetCell = nullptr;
		pThis->MissionStatus = (int)AirAttackStatus::FlyToPosition;
		delay = pWeaponExt->Strafing_EndDelay.isset() ? pWeaponExt->Strafing_EndDelay.Get() : ((pWeapon->Range + (Unsorted::LeptonsPerCell * 4)) / pThis->Type->Speed);
	}

	return delay;
}

DEFINE_HOOK(0x4184CC, AircraftClass_Mission_Attack_Delay1A, 0x6)
{
	GET(AircraftClass*, pThis, ESI);

	auto const pExt = AircraftExt::Fetch(pThis);

	if (WeaponTypeExt::Fetch(pThis->GetWeapon(pExt->CurrentAircraftWeaponIndex)->WeaponType)->Strafing_TargetCell.Get(RulesExt::Global()->Strafing_TargetCell))
		pExt->Strafe_TargetCell = MapClass::Instance.GetCellAt(pThis->Target->GetCoords());

	pThis->IsLocked = true;
	pThis->MissionStatus = (int)AirAttackStatus::FireAtTarget2_Strafe;
	R->EAX(GetDelay(pThis, false));

	return 0x4184F1;
}

DEFINE_HOOK(0x418506, AircraftClass_Mission_Attack_Delay1B, 0x6)
{
	GET(AircraftClass*, pThis, ESI);

	pThis->IsLocked = true;
	pThis->MissionStatus = (pThis->Ammo > 0 || pThis->Ammo == -1)
		? (int)AirAttackStatus::PickAttackLocation
		: (int)AirAttackStatus::ReturnToBase;
	R->EAX(GetDelay(pThis, false));

	return 0x418539;
}

DEFINE_HOOK(0x418883, AircraftClass_Mission_Attack_Delay2, 0x6)
{
	GET(AircraftClass*, pThis, ESI);

	pThis->MissionStatus = (int)AirAttackStatus::FireAtTarget3_Strafe;
	R->EAX(GetDelay(pThis, false));

	return 0x4188A1;
}

DEFINE_HOOK(0x418992, AircraftClass_Mission_Attack_Delay3, 0x6)
{
	GET(AircraftClass*, pThis, ESI);

	pThis->MissionStatus = (int)AirAttackStatus::FireAtTarget4_Strafe;
	R->EAX(GetDelay(pThis, false));

	return 0x4189B0;
}

DEFINE_HOOK(0x418AA1, AircraftClass_Mission_Attack_Delay4, 0x6)
{
	GET(AircraftClass*, pThis, ESI);

	pThis->MissionStatus = (int)AirAttackStatus::FireAtTarget5_Strafe;
	R->EAX(GetDelay(pThis, false));

	return 0x418ABF;
}

DEFINE_HOOK(0x418B8A, AircraftClass_Mission_Attack_Delay5, 0x6)
{
	GET(AircraftClass*, pThis, ESI);

	R->EAX(GetDelay(pThis, true));

	return 0x418BBA;
}

#pragma endregion

#pragma region StrafeCell

DEFINE_HOOK_AGAIN(0x4188AC, AircraftClass_Mission_Attack_StrafeCell, 0x6)
DEFINE_HOOK_AGAIN(0x4189BB, AircraftClass_Mission_Attack_StrafeCell, 0x6)
DEFINE_HOOK_AGAIN(0x418ACA, AircraftClass_Mission_Attack_StrafeCell, 0x6)
DEFINE_HOOK(0x41879D, AircraftClass_Mission_Attack_StrafeCell, 0x6)
{
	enum { CannotFireNow = 0x418BC5, SkipGameCode = 0x418BBA };

	GET(AircraftClass*, pThis, ESI);

	const auto pExt = AircraftExt::Fetch(pThis);

	if (const auto pTargetCell = pExt->Strafe_TargetCell)
	{
		switch (pThis->GetFireError(pTargetCell, pExt->CurrentAircraftWeaponIndex, true))
		{
		case FireError::OK:
		case FireError::FACING:
		case FireError::CLOAKED:
		case FireError::RANGE:
			break;
		default:
			return CannotFireNow;
		}

		AircraftExt::FireWeapon(pThis, pTargetCell);

		if (AircraftTypeExt::Fetch(pThis->Type)->FiringForceScatter.Get(RulesExt::Global()->AircraftFiringForceScatter))
			pTargetCell->ScatterContent(pThis->Location, true, false, false);

		pThis->SetDestination(pTargetCell, true);
		pThis->MissionStatus++;

		R->EAX(GetDelay(pThis, pThis->MissionStatus > static_cast<int>(AirAttackStatus::FireAtTarget5_Strafe)));
		return SkipGameCode;
	}

	return 0;
}

#pragma endregion

#pragma region ScatterCell

DEFINE_HOOK_AGAIN(0x41882C, AircraftClass_MissionAttack_ScatterCell1, 0x6)
DEFINE_HOOK_AGAIN(0x41893B, AircraftClass_MissionAttack_ScatterCell1, 0x6)
DEFINE_HOOK_AGAIN(0x418A4A, AircraftClass_MissionAttack_ScatterCell1, 0x6)
DEFINE_HOOK_AGAIN(0x418B46, AircraftClass_MissionAttack_ScatterCell1, 0x6)
DEFINE_HOOK(0x41847E, AircraftClass_MissionAttack_ScatterCell1, 0x6)
{
	GET(AircraftClass*, pThis, ESI);
	return AircraftTypeExt::Fetch(pThis->Type)->FiringForceScatter.Get(RulesExt::Global()->AircraftFiringForceScatter) ? 0 : (R->Origin() + 0x44);
}

DEFINE_HOOK(0x4186DD, AircraftClass_MissionAttack_ScatterCell2, 0x5)
{
	GET(AircraftClass*, pThis, ESI);
	return AircraftTypeExt::Fetch(pThis->Type)->FiringForceScatter.Get(RulesExt::Global()->AircraftFiringForceScatter) ? 0 : (R->Origin() + 0x43);
}

#pragma endregion

DEFINE_HOOK(0x414F10, AircraftClass_AI_Trailer, 0x5)
{
	enum { SkipGameCode = 0x414F47 };

	GET(AircraftClass*, pThis, ESI);
	REF_STACK(const CoordStruct, coords, STACK_OFFSET(0x40, -0xC));

	// Carrier payloads are moved by SetLocation while following the moving
	// ship. The engine would otherwise treat that as real flight and spawn a
	// contrail under parked aircraft. Runway roll/alignment enables the trailer
	// explicitly while InAir is still false.
	const bool runwayTrail = Footprint::IsCarrierPayloadRunwayTrailEnabled(pThis);

	if (Footprint::GetCarrierPayloadOwner(pThis) && !runwayTrail
		&& (!pThis->InAir || Footprint::IsCarrierPayloadParked(pThis)))
		return SkipGameCode;

	auto const pTrailerAnim = GameCreate<AnimClass>(pThis->Type->Trailer, coords, 1, 1);
	auto const pTrailerAnimExt = AnimExt::Fetch(pTrailerAnim);
	AnimExt::SetAnimOwnerHouseKind(pTrailerAnim, pThis->Owner, nullptr, false, true);
	pTrailerAnimExt->SetInvoker(pThis);
	pTrailerAnimExt->IsTechnoTrailerAnim = true;

	return SkipGameCode;
}

DEFINE_HOOK(0x414C0B, AircraftClass_ChronoSparkleDelay, 0x5)
{
	R->ECX(RulesExt::Global()->ChronoSparkleDisplayDelay);
	return 0x414C10;
}

#pragma region LandingDir

DEFINE_HOOK(0x4CF31C, FlyLocomotionClass_FlightUpdate_LandingDir, 0x9)
{
	enum { SkipGameCode = 0x4CF3D0, SetSecondaryFacing = 0x4CF351 };

	GET(FootClass** const, pFootPtr, ESI);
	GET_STACK(IFlyControl* const, iFly, STACK_OFFSET(0x48, -0x38));
	REF_STACK(unsigned int, dir, STACK_OFFSET(0x48, 0x8));

	const auto pFoot = *pFootPtr;
	dir = 0;

	// Manual carrier runway states set their own facing; do not let the
	// landing-direction update restore PoseDir over it.
	if (Footprint::IsCarrierPayloadRunwayControlled(pFoot))
		return SkipGameCode;

	if (!iFly)
		return SetSecondaryFacing;

	if (iFly->Is_Locked())
		return SkipGameCode;

	if (const auto pAircraft = abstract_cast<AircraftClass*, true>(pFoot))
		dir = DirStruct(AircraftExt::GetLandingDir(pAircraft)).Raw;
	else
		dir = (iFly->Landing_Direction() << 13);

	return SetSecondaryFacing;
}

namespace SeparateAircraftTemp
{
	BuildingClass* pBuilding = nullptr;
}

DEFINE_HOOK(0x446F57, BuildingClass_GrandOpening_PoseDir_SetContext, 0x6)
{
	GET(BuildingClass*, pThis, EBP);

	SeparateAircraftTemp::pBuilding = pThis;

	return 0;
}

static DirType __fastcall AircraftClass_PoseDir_Wrapper(AircraftClass* pThis)
{
	return AircraftExt::GetLandingDir(pThis, SeparateAircraftTemp::pBuilding, true);
}
DEFINE_FUNCTION_JUMP(CALL, 0x446F67, AircraftClass_PoseDir_Wrapper); // BuildingClass_GrandOpening

DEFINE_HOOK(0x443FC7, BuildingClass_ExitObject_PoseDir1, 0x8)
{
	GET(BuildingClass*, pThis, ESI);
	GET(AircraftClass*, pAircraft, EBP);

	R->EAX(AircraftExt::GetLandingDir(pAircraft, pThis));

	return 0;
}

DEFINE_HOOK(0x44402E, BuildingClass_ExitObject_PoseDir2, 0x5)
{
	GET(BuildingClass*, pThis, ESI);
	GET(AircraftClass*, pAircraft, EBP);

	auto const dir = DirStruct(AircraftExt::GetLandingDir(pAircraft, pThis, true));

	if (AircraftTypeExt::Fetch(pAircraft->Type)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions))
		pAircraft->PrimaryFacing.SetCurrent(dir);

	pAircraft->SecondaryFacing.SetCurrent(dir);

	return 0;
}

#pragma endregion

DEFINE_HOOK(0x415EEE, AircraftClass_Fire_KickOutPassengers, 0x6)
{
	enum { SkipKickOutPassengers = 0x415F08 };

	GET(AircraftClass*, pThis, EDI);
	GET_BASE(const int, weaponIdx, 0xC);

	auto const pWeapon = pThis->GetWeapon(weaponIdx)->WeaponType;

	if (!pWeapon)
		return 0;

	auto const pWeaponExt = WeaponTypeExt::Fetch(pWeapon);

	if (pWeaponExt->KickOutPassengers.Get(RulesExt::Global()->AircraftWeapon_KickOutPassengers))
		return 0;

	return SkipKickOutPassengers;
}

// Aircraft mission hard code are all disposable that no ammo, target died or arrived destination all will call the aircraft return airbase
#pragma region ExtendedAircraftMissions

namespace
{
	std::array<unsigned, 64> LandingReportedIDs {};
	unsigned LandingReports = 0;
	int LandingWindowFrame = 0;
	struct LandingTrace {
		int Started=0,LastHeight=0,MinHeight=0,MaxHeight=0,Sign=0,Reversals=0,FacingChanges=0;
		unsigned Facing=0;bool Warned=false;
		char TypeID[0x19]{}; // Native ID has 24 bytes; keep a separate terminator.
		int Mission=0,Status=0;bool Dock=false;
		unsigned LinkLosses=0,LandingFrames=0,TakeoffFrames=0;bool Linked=false;
		int Parked=-1;bool PostWarned=false;
		CoordStruct ParkPosition {};
		unsigned ParkFacing = 0;
		int MaxParkXY = 0, ParkTurns = 0;
		bool IdleReported = false;
		bool TeamMoveReported = false;
		bool RearmReported = false;
        int PostMin=0,PostMax=0,PostSign=0,PostReversals=0,Transitions=0;
	};
	std::unordered_map<unsigned,LandingTrace> LandingTraces;
	std::unordered_map<unsigned,unsigned> LandingCycles;
	std::map<std::string,unsigned> LandingTypeReports;

	// The detailed probe is independent of the normal approach quota. A plane
	// can oscillate before touchdown or after losing DockNowHeadingTo.
	bool FocusLandingEnabled = false;
	int FocusLandingWindow = -1;
	unsigned FocusLandingReports = 0, FocusLandingSuppressed = 0;
	struct AirportState
	{
		Mission Current, Queued;
		int Status;
		unsigned Dock, Destination, Target;
		bool operator==(const AirportState&) const = default;
	};
	struct AirportSample
	{
		AirportState State {};
		CoordStruct Location {}, MoveDestination {};
		int Frame = 0, Height = 0, FlightLevel = 0, Ammo = 0;
		unsigned FlightFlags = 0;
		double Speed = 0.0, TargetSpeed = 0.0;
	};
	struct AirportOrder
	{
		const char* Action = nullptr;
		DWORD Caller = 0;
		unsigned Target = 0, Count = 0;
		int First = 0, Last = 0;
	};
	struct AirportFocus
	{
		unsigned SampleCount = 0, OrderCount = 0;
		int Since = -1, LastProgress = 0, NextReport = 0, LastHeight = 0, Direction = 0, Reversals = 0;
		int ProgressHeight = 0;
		CoordStruct Anchor {}, ProgressLocation {};
		std::array<AirportSample, 12> Samples {};
		std::array<AirportOrder, 12> Orders {};
	};
	std::unordered_map<unsigned, AirportFocus> FocusLanding;

	bool IsLandingFocus(const AircraftClass* aircraft)
	{
		return FocusLandingEnabled && aircraft->Type && aircraft->IsAlive && !aircraft->InLimbo;
	}
	void RecordAirportRequest(AircraftClass* aircraft, const char* action, DWORD caller, unsigned target)
	{
		if (!IsLandingFocus(aircraft))
			return;
		auto& entry = FocusLanding[aircraft->UniqueID];
		const int frame = Unsorted::CurrentFrame;
		if (entry.OrderCount)
		{
			auto& last = entry.Orders[(entry.OrderCount - 1) % entry.Orders.size()];
			if (last.Action == action && last.Caller == caller && last.Target == target && frame - last.Last <= 16)
			{
				last.Last = frame;
				++last.Count;
				return;
			}
		}
		entry.Orders[entry.OrderCount++ % entry.Orders.size()] = { action, caller, target, 1, frame, frame };
	}
	void ObserveAirportFocus(AircraftClass* aircraft)
	{
		if (!IsLandingFocus(aircraft))
			return;
		const auto id = aircraft->UniqueID;
		auto& entry = FocusLanding[id];
		const auto location = aircraft->Location;
		const int frame = Unsorted::CurrentFrame, height = aircraft->GetHeight();
		const auto distance = [](const CoordStruct& a, const CoordStruct& b) {
			return std::max(std::abs(a.X - b.X), std::abs(a.Y - b.Y));
		};
		if (frame < entry.Since)
			entry = {};
		if (entry.Since < 0 || frame - entry.Since >= 360 || distance(location, entry.Anchor) > 768)
		{
			entry.Since = entry.LastProgress = frame;
			entry.Anchor = entry.ProgressLocation = location;
			entry.ProgressHeight = entry.LastHeight = height;
			entry.Direction = entry.Reversals = 0;
		}
		if (distance(location, entry.ProgressLocation) >= 64 || std::abs(height - entry.ProgressHeight) >= 32)
		{
			entry.LastProgress = frame;
			entry.ProgressLocation = location;
			entry.ProgressHeight = height;
		}
		const int direction = (height > entry.LastHeight) - (height < entry.LastHeight);
		const bool reversed = direction && entry.Direction && direction != entry.Direction;
		if (reversed) ++entry.Reversals;
		if (direction) entry.Direction = direction;
		entry.LastHeight = height;
		const auto dock = aircraft->DockNowHeadingTo;
		const AirportState state { aircraft->CurrentMission, aircraft->QueuedMission, aircraft->MissionStatus,
			dock ? dock->UniqueID : 0, aircraft->Destination ? aircraft->Destination->UniqueID : 0,
			aircraft->Target ? aircraft->Target->UniqueID : 0 };
		const auto returning = [](Mission m) { return m == Mission::Enter || m == Mission::Return; };
		const bool stalled = frame - entry.LastProgress >= 180 && (returning(state.Current) || returning(state.Queued))
			&& height > aircraft->Landing_Altitude();
		const bool oscillating = entry.Reversals >= 3;
		const bool report = frame >= entry.NextReport && (stalled || oscillating);
		const auto* last = entry.SampleCount ? &entry.Samples[(entry.SampleCount - 1) % entry.Samples.size()] : nullptr;
		const unsigned links = (dock && aircraft->ContainsLink(dock) ? 8u : 0u)
			| (dock && dock->ContainsLink(aircraft) ? 16u : 0u) | (aircraft->Team ? 32u : 0u);
		if (report || reversed || !last || !(state == last->State) || links != (last->FlightFlags & 0x38u)
			|| frame - last->Frame >= 16)
		{
			const auto fly = locomotion_cast<FlyLocomotionClass*>(aircraft->Locomotor);
			const unsigned flags = (fly && fly->IsLanding ? 1u : 0u) | (fly && fly->IsTakingOff ? 2u : 0u)
				| (fly && fly->IsElevating ? 4u : 0u) | links;
			entry.Samples[entry.SampleCount++ % entry.Samples.size()] = { state, location,
				fly ? fly->MovingDestination : CoordStruct::Empty, frame, height, fly ? fly->FlightLevel : -1, aircraft->Ammo,
				flags, fly ? fly->CurrentSpeed : 0.0, fly ? fly->TargetSpeed : 0.0 };
		}
		if (!report)
			return;
		entry.NextReport = frame + 300;
		entry.Reversals = 0;
		if (FocusLandingWindow < 0 || frame < FocusLandingWindow || frame - FocusLandingWindow >= 3600)
		{
			if (FocusLandingSuppressed)
				Debug::Log("[AircraftLandingFocus] phase=summary first=%d frame=%d reported=%u suppressed=%u pid=%lu\n",
					FocusLandingWindow, frame, FocusLandingReports, FocusLandingSuppressed, GetCurrentProcessId());
			FocusLandingWindow = frame;
			FocusLandingReports = FocusLandingSuppressed = 0;
		}
		if (FocusLandingReports >= 24)
		{
			++FocusLandingSuppressed;
			return;
		}
		++FocusLandingReports;
		Debug::Log("[AircraftLandingFocus] phase=%s id=%u type=%s house=%d frame=%d window-start=%d quiet-frames=%d pid=%lu\n",
			oscillating ? "local-altitude-reversal" : "descent-stalled", id, aircraft->Type->ID,
			aircraft->Owner->ArrayIndex, frame, entry.Since, frame - entry.LastProgress, GetCurrentProcessId());
		for (auto i = entry.SampleCount > entry.Samples.size() ? entry.SampleCount - entry.Samples.size() : 0u;
			i < entry.SampleCount; ++i)
		{
			const auto& s = entry.Samples[i % entry.Samples.size()];
			Debug::Log("[AircraftLandingFocus] phase=sample id=%u frame=%d mission=%d queued=%d status=%d dock=%u dest=%u target=%u ammo=%d height=%d level=%d flags=%02X speed=%.5f target-speed=%.5f at=%d,%d,%d move=%d,%d,%d\n",
				id, s.Frame, int(s.State.Current), int(s.State.Queued), s.State.Status, s.State.Dock, s.State.Destination,
				s.State.Target, s.Ammo, s.Height, s.FlightLevel, s.FlightFlags, s.Speed, s.TargetSpeed,
				s.Location.X, s.Location.Y, s.Location.Z,
				s.MoveDestination.X, s.MoveDestination.Y, s.MoveDestination.Z);
		}
		for (auto i = entry.OrderCount > entry.Orders.size() ? entry.OrderCount - entry.Orders.size() : 0u;
			i < entry.OrderCount; ++i)
		{
			const auto& o = entry.Orders[i % entry.Orders.size()];
			if (frame - o.Last > 360)
				continue;
			MEMORY_BASIC_INFORMATION region {};
			VirtualQuery(reinterpret_cast<const void*>(o.Caller), &region, sizeof(region));
			const auto base = region.AllocationBase;
			const char* module = base && base == GetModuleHandleA(nullptr) ? "gamemd.exe"
				: base && base == GetModuleHandleA("Phobos.dll") ? "Phobos.dll"
				: base && base == GetModuleHandleA("Ares.dll") ? "Ares.dll"
				: base && base == GetModuleHandleA("Kaleidoscope.dll") ? "Kaleidoscope.dll" : "other";
			Debug::Log("[AircraftLandingFocus] phase=request id=%u first=%d last=%d count=%u action=%s target=%u caller=%s caller-rva=%08lX\n",
				id, o.First, o.Last, o.Count, o.Action, o.Target, module,
				base ? o.Caller - reinterpret_cast<DWORD>(base) : 0);
		}
	}
	void ReportLandingHandoff(AircraftClass* aircraft, FlyLocomotionClass* loco, int distance)
	{
		const auto* collector = RadiationPerformance::Backend;
		if (!collector || !*collector->Enabled) return;
		if (Unsorted::CurrentFrame-LandingWindowFrame>=3600) {
			LandingWindowFrame=Unsorted::CurrentFrame;LandingReports=0;LandingCycles.clear();LandingTypeReports.clear();
		}
		if (LandingReports == LandingReportedIDs.size()) return;
		// Match native Nearing_Target's last three cells, not the entire return
		// flight. Distant turning/climbing is not evidence of a failed touchdown.
		if (distance >= 768 && !loco->IsLanding && !loco->IsTakingOff) return;
		const auto id = aircraft->UniqueID;
		const auto cycle=LandingCycles.find(id);
		if(LandingTraces.contains(id) || (cycle!=LandingCycles.end() && cycle->second>=4))return;
		auto& quota=LandingTypeReports[aircraft->Type->ID];
		if(quota>=16)return;++quota;++LandingCycles[id];
		LandingReportedIDs[LandingReports++] = id;
		const int height=aircraft->GetHeight();
		LandingTrace trace{Unsorted::CurrentFrame,height,height,height,0,0,0,unsigned(aircraft->PrimaryFacing.Current().Raw),false};
		static_assert(sizeof(trace.TypeID)==sizeof(aircraft->Type->ID)+1);
		std::memcpy(trace.TypeID,aircraft->Type->ID,sizeof(aircraft->Type->ID));
		trace.TypeID[sizeof(trace.TypeID)-1]='\0';
		trace.Mission=int(aircraft->CurrentMission);trace.Status=aircraft->MissionStatus;trace.Dock=aircraft->DockNowHeadingTo!=nullptr;
		trace.Linked=aircraft->DockNowHeadingTo && aircraft->ContainsLink(aircraft->DockNowHeadingTo);
		if(!loco->IsTakingOff && !loco->IsLanding && loco->CurrentSpeed==0 && height==aircraft->Landing_Altitude() &&
			(aircraft->CurrentMission==Mission::Guard || aircraft->CurrentMission==Mission::Sleep || aircraft->CurrentMission==Mission::Area_Guard)) {trace.Parked=Unsorted::CurrentFrame;trace.PostMin=trace.PostMax=height;}
		trace.ParkPosition = aircraft->Location;
		trace.ParkFacing = aircraft->SecondaryFacing.Current().Raw;
		LandingTraces.emplace(id,trace);
		Debug::Log("[AircraftLanding] revision=11 phase=native-final-approach id=%u type=%s frame=%d mission=%d queued=%d status=%d height=%d flight-level=%d distance=%d speed=%.5f landing=%d taking-off=%d elevating=%d team=%d linked=%d pid=%lu tick=%lu\n",
			id, aircraft->Type->ID, Unsorted::CurrentFrame, int(aircraft->CurrentMission), int(aircraft->QueuedMission),
			aircraft->MissionStatus, aircraft->GetHeight(), loco->FlightLevel, distance, loco->CurrentSpeed,
			loco->IsLanding, loco->IsTakingOff, loco->IsElevating, aircraft->Team != nullptr,
			trace.Linked,
			GetCurrentProcessId(), GetTickCount());
	}
}

DEFINE_HOOK(0x4176F0, AircraftClass_EnterIdleMode_TraceAirportRequest, 0x5)
{
	GET(AircraftClass*, aircraft, ECX);
	RecordAirportRequest(aircraft, "enter-idle", R->Stack<DWORD>(0), 0);
	return 0;
}

// Use the existing 41AA91 aircraft-destination hook. The 41AA80 SyncLog
// entrance is stripped in normal games.
void AircraftLandingTraceDestinationRequest(AircraftClass* aircraft, AbstractClass* destination, DWORD caller)
{
	if (FocusLandingEnabled)
		RecordAirportRequest(aircraft, destination ? "assign-destination" : "clear-destination", caller,
			destination ? destination->UniqueID : 0);
}

DEFINE_HOOK(0x41ADAC, AircraftClass_AssignDestination_TraceAirportClear, 0x6)
{
	GET(AircraftClass*, aircraft, ESI);
	if (FocusLandingEnabled && !R->EDI<AbstractClass*>())
		AircraftLandingTraceDestinationRequest(aircraft, nullptr, R->Stack<DWORD>(0xC));
	return 0;
}

// Coordinate_Move can replace Enter with Move while leaving the airport as
// the destination. Wait for the native docking mission to finish first.
DEFINE_HOOK(0x6EBDDC, TeamClass_CoordinateMove_KeepAirportReturn, 0x9)
{
	enum { NextMember = 0x6EBF17 };
	GET(FootClass* const, member, ESI);
	if (member->CurrentMission != Mission::Enter || !member->Destination)
		return 0;
	const auto aircraft = abstract_cast<AircraftClass*>(member);
	if (!aircraft || !aircraft->Type->AirportBound || aircraft->Type->Carryall
		|| aircraft->SpawnOwner || aircraft->Airstrike || aircraft->IsALoaner
		|| aircraft->Owner->IsControlledByHuman())
		return 0;
	const auto dock = aircraft->DockNowHeadingTo;
	if (!dock || aircraft->Destination != dock || !dock->IsAlive || dock->Health <= 0 || dock->InLimbo
		|| dock->Owner != aircraft->Owner || dock->CurrentMission == Mission::Selling
		|| !aircraft->ContainsLink(dock) || !dock->ContainsLink(aircraft))
		return 0;

	const auto it = LandingTraces.find(aircraft->UniqueID);
	if (it != LandingTraces.end() && !it->second.TeamMoveReported)
	{
		it->second.TeamMoveReported = true;
		Debug::Log("[AircraftLanding] revision=11 phase=team-move-deferred id=%u type=%s frame=%d status=%d height=%d ammo=%d dock-id=%u\n",
			aircraft->UniqueID, aircraft->Type->ID, Unsorted::CurrentFrame, aircraft->MissionStatus,
			aircraft->GetHeight(), aircraft->Ammo, dock->UniqueID);
	}

	// The moving team is still waiting for this member. Others can keep moving.
	R->Stack<bool>(0x12, false);
	return NextMember;
}

void AircraftLandingRulesLoaded(CCINIClass* ini)
{
	FocusLandingEnabled = ini->ReadBool("AI", "AI.AircraftLanding.Diagnostics",
		ini != CCINIClass::INI_Rules && FocusLandingEnabled);
	FocusLanding.clear();
	FocusLandingWindow = -1;
	FocusLandingReports = FocusLandingSuppressed = 0;
	Debug::Log("[AircraftLandingFocus] revision=2 state=%s scope=all-aircraft budget=24/3600 history=12 pid=%lu tick=%lu\n",
		FocusLandingEnabled ? "ready" : "disabled", GetCurrentProcessId(), GetTickCount());
	LandingReports = 0;LandingWindowFrame=Unsorted::CurrentFrame;
	LandingTraces.clear();LandingCycles.clear();LandingTypeReports.clear();
	Debug::Log("[AircraftLanding] revision=11 state=ready final-approach=native ai-team-move=defer-linked-airport-return ai-empty-pad=wait-for-rearm low-pad-trace=move+attack handoff=enter-dock-and-move-to-own-airport trace-start=last-three-cells-or-landing post-touchdown-window=1200 parked-probe=sleep-guard-area-guard-enter-return parked-motion=xy+voxel-facing every=16 minimum-descent-step=20 diagnostics=performance-collector limit-per-3600-frames=64 quota-per-type=16 cycles-per-aircraft=4 outcomes=1 removal-state=last-live-sample pid=%lu tick=%lu\n",
		GetCurrentProcessId(), GetTickCount());
}

// Waypoint: enable and smooth moving action
void AircraftLandingObserve(AircraftClass* aircraft,bool removed=false)
{
	if(!aircraft)return;
	if(removed)
	{
		if(!FocusLanding.empty())FocusLanding.erase(aircraft->UniqueID);
		if(LandingTraces.empty())return;
	}
	else if(FocusLandingEnabled)
		ObserveAirportFocus(aircraft);
	const auto* collector=RadiationPerformance::Backend;
	if(!collector || !*collector->Enabled){LandingTraces.clear();return;}
	if(!removed && !LandingTraces.contains(aircraft->UniqueID)
		&& ((Unsorted::CurrentFrame+aircraft->UniqueID)&15)==0
		&& aircraft->IsAlive && aircraft->Health>0 && aircraft->Type->AirportBound
        && (aircraft->CurrentMission==Mission::Guard || aircraft->CurrentMission==Mission::Sleep || aircraft->CurrentMission==Mission::Area_Guard
            || aircraft->CurrentMission==Mission::Enter || aircraft->CurrentMission==Mission::Return)
        && aircraft->DockNowHeadingTo)
	{
		// A stall may begin AFTER touchdown, outside Enter/Nearing_Target.
		// Sample the existing aircraft update, never scan the aircraft array.
		if(const auto fly=locomotion_cast<FlyLocomotionClass*>(aircraft->Locomotor);
			fly && (fly->IsLanding || fly->IsTakingOff || aircraft->GetHeight()!=aircraft->Landing_Altitude())
            && Point2D{aircraft->Location.X,aircraft->Location.Y}.DistanceFrom(
                Point2D{aircraft->DockNowHeadingTo->Location.X,aircraft->DockNowHeadingTo->Location.Y})<768)
			ReportLandingHandoff(aircraft,fly,0);
	}
	const auto it=LandingTraces.find(aircraft->UniqueID);if(it==LandingTraces.end())return;
	auto& t=it->second;const int elapsed=Unsorted::CurrentFrame-t.Started;
	if(removed) {
		// Native Aircraft::~AircraftClass clears Type before BOTH late DTOR
		// hooks (4141FA/41426D). Only the still-live base object's ID was read
		// above; do not call GetHeight/locomotion/type APIs during teardown.
		Debug::Log("[AircraftLanding] revision=11 phase=removed id=%u type=%s elapsed=%d height=%d min-height=%d max-height=%d height-reversals=%d facing-changes=%d mission=%d status=%d dock=%d frame=%d removal-state=last-live-sample pid=%lu tick=%lu\n",
			it->first,t.TypeID,elapsed,t.LastHeight,t.MinHeight,t.MaxHeight,t.Reversals,t.FacingChanges,t.Mission,t.Status,int(t.Dock),
			Unsorted::CurrentFrame,GetCurrentProcessId(),GetTickCount());
		LandingTraces.erase(it);return;
	}
	const int height=aircraft->GetHeight(),delta=height-t.LastHeight;
	const int sign=(delta>0)-(delta<0);
	if(sign && t.Sign && sign!=t.Sign)++t.Reversals;
	if(sign)t.Sign=sign;t.LastHeight=height;t.MinHeight=std::min(t.MinHeight,height);t.MaxHeight=std::max(t.MaxHeight,height);
	const auto facing=unsigned(aircraft->PrimaryFacing.Current().Raw);if(facing!=t.Facing)++t.FacingChanges;t.Facing=facing;
	const bool changed=t.Mission!=int(aircraft->CurrentMission) || t.Status!=aircraft->MissionStatus;
    t.Mission=int(aircraft->CurrentMission);t.Status=aircraft->MissionStatus;t.Dock=aircraft->DockNowHeadingTo!=nullptr;
    if(t.Parked>=0) {
        const int xy = std::max(std::abs(aircraft->Location.X - t.ParkPosition.X),
            std::abs(aircraft->Location.Y - t.ParkPosition.Y));
        t.MaxParkXY = std::max(t.MaxParkXY, xy);
        const unsigned dir = aircraft->SecondaryFacing.Current().Raw;
        if (t.ParkFacing != dir) ++t.ParkTurns;
        t.ParkFacing = dir;
        t.PostMin=std::min(t.PostMin,height);t.PostMax=std::max(t.PostMax,height);
        if(sign && t.PostSign && sign!=t.PostSign)++t.PostReversals;
        if(sign)t.PostSign=sign;
    }
	const auto loco=locomotion_cast<FlyLocomotionClass*>(aircraft->Locomotor);
	const bool linked=aircraft->DockNowHeadingTo && aircraft->ContainsLink(aircraft->DockNowHeadingTo);
	const bool linkChanged=t.Linked!=linked;
	if(t.Linked && !linked)++t.LinkLosses;t.Linked=linked;
	if(loco){t.LandingFrames+=unsigned(loco->IsLanding);t.TakeoffFrames+=unsigned(loco->IsTakingOff);}
	const bool nearDock=aircraft->DockNowHeadingTo && Point2D{aircraft->Location.X,aircraft->Location.Y}.DistanceFrom(
        Point2D{aircraft->DockNowHeadingTo->Location.X,aircraft->DockNowHeadingTo->Location.Y})<768;
    // A new Move/Attack can break the radio link before a stalled aircraft
    // actually leaves the pad. Keep observing while it still hovers locally.
    const bool lowAtPad = t.Parked >= 0 && t.MaxParkXY < 768
        && std::abs(height - aircraft->Landing_Altitude()) < Unsorted::LeptonsPerCell;
    const bool parkedMission=aircraft->CurrentMission==Mission::Sleep || aircraft->CurrentMission==Mission::Guard
        || aircraft->CurrentMission==Mission::Area_Guard || aircraft->CurrentMission==Mission::Enter
        || aircraft->CurrentMission==Mission::Return || (aircraft->CurrentMission==Mission::Move && (!aircraft->Target && nearDock || lowAtPad))
        || (aircraft->CurrentMission==Mission::Attack && lowAtPad);
    const char* phase=nullptr;bool terminal=true;
	if(t.Parked<0 && loco && !loco->IsLanding && !loco->IsTakingOff && loco->CurrentSpeed==0
        && height==aircraft->Landing_Altitude() && !aircraft->Destination){phase="touchdown";t.Parked=Unsorted::CurrentFrame;t.PostMin=t.PostMax=height;t.PostSign=t.PostReversals=0;terminal=false;}
	else if(t.Parked>=0 && t.PostReversals>=4 && !t.PostWarned){phase="post-touchdown-oscillation";t.PostWarned=true;terminal=false;}
	else if(aircraft->CurrentMission!=Mission::Enter && aircraft->QueuedMission!=Mission::Enter
		&& !(parkedMission && (t.Parked>=0 || nearDock)))phase="mission-changed";
	else if(t.Parked>=0 && Unsorted::CurrentFrame-t.Parked>=1200)phase="post-touchdown-window-end";
	else if(t.Parked<0 && elapsed>=1800)phase="approach-timeout";
	else if(t.Parked<0 && elapsed>=600 && !t.Warned) {phase="approach-still-active";t.Warned=true;terminal=false;}
    if(!phase && t.Parked>=0 && (changed || linkChanged) && t.Transitions<8) {phase="parked-state-transition";++t.Transitions;terminal=false;}
    if(!phase)return;
	if (t.Parked == Unsorted::CurrentFrame) {
		t.ParkPosition = aircraft->Location;
		t.ParkFacing = aircraft->SecondaryFacing.Current().Raw;
	}
	if (terminal && t.Parked >= 0)
		Debug::Log("[AircraftLanding] revision=11 phase=parked-motion id=%u type=%s frame=%d max-xy-leptons=%d voxel-facing-changes=%d post-min=%d post-max=%d\n",
			it->first,t.TypeID,Unsorted::CurrentFrame,t.MaxParkXY,t.ParkTurns,t.PostMin,t.PostMax);
	if (linkChanged || phase==std::string_view{"approach-still-active"})
		Debug::Log("[AircraftLanding] phase=handoff-detail id=%u frame=%d mission=%d queued=%d link=%d reciprocal=%d elevating=%d target-speed=%.5f locked=%d\n",
			it->first,Unsorted::CurrentFrame,t.Mission,int(aircraft->QueuedMission),int(linked),
			int(aircraft->DockNowHeadingTo && aircraft->DockNowHeadingTo->ContainsLink(aircraft)),
			loco?int(loco->IsElevating):0,loco?loco->TargetSpeed:0.0,int(aircraft->IsLocked));
	Debug::Log("[AircraftLanding] revision=11 phase=%s id=%u type=%s elapsed=%d height=%d min-height=%d max-height=%d height-reversals=%d facing-changes=%d mission=%d status=%d dock=%d frame=%d linked=%d link-losses=%u landing-frames=%u takeoff-frames=%u flight-level=%d speed=%.5f landing=%d taking-off=%d ammo=%d target=%u destination=%u dock-id=%u post-min=%d post-max=%d post-reversals=%d move-dest=%d,%d,%d pid=%lu tick=%lu\n",
		phase,it->first,t.TypeID,elapsed,height,t.MinHeight,t.MaxHeight,t.Reversals,t.FacingChanges,t.Mission,t.Status,
		int(t.Dock),Unsorted::CurrentFrame,int(t.Linked),t.LinkLosses,t.LandingFrames,t.TakeoffFrames,
		loco?loco->FlightLevel:-1,loco?loco->CurrentSpeed:0.0,loco?int(loco->IsLanding):0,loco?int(loco->IsTakingOff):0,
        aircraft->Ammo,aircraft->Target?aircraft->Target->UniqueID:0,aircraft->Destination?aircraft->Destination->UniqueID:0,
        aircraft->DockNowHeadingTo?aircraft->DockNowHeadingTo->UniqueID:0,t.PostMin,t.PostMax,t.PostReversals,
        loco?loco->MovingDestination.X:0,loco?loco->MovingDestination.Y:0,loco?loco->MovingDestination.Z:0,
		GetCurrentProcessId(),GetTickCount());
	if(terminal)LandingTraces.erase(it);
}

static bool __fastcall AircraftTypeClass_CanUseWaypoint(AircraftTypeClass* pThis)
{
	return AircraftTypeExt::Fetch(pThis)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions);
}
DEFINE_FUNCTION_JUMP(VTABLE, 0x7E2908, AircraftTypeClass_CanUseWaypoint)

int AircraftMissionTurningRadius(AircraftClass* pThis)
{
	constexpr double epsilon = 1e-10;
	constexpr double raw2Radian = Math::TwoPi / 65536;
	// GetRadian<65536>() is an incorrect method
	const double rotRadian = std::abs(static_cast<double>(pThis->PrimaryFacing.ROT.Raw) * raw2Radian);
	return rotRadian > epsilon ? static_cast<int>(static_cast<double>(pThis->Type->Speed) / rotRadian) : 0;
}

// Move: smooth the planning paths and returning route
DEFINE_HOOK_AGAIN(0x4168C7, AircraftClass_Mission_Move_SmoothMoving, 0x5)
DEFINE_HOOK(0x416A0A, AircraftClass_Mission_Move_SmoothMoving, 0x5)
{
	enum { EnterIdleAndReturn = 0x416AC0, ContinueMoving1 = 0x416908, ContinueMoving2 = 0x416A47 };

	GET(AircraftClass* const, pThis, ESI);
	GET(CoordStruct const* const, pCoords, EAX);

	if (pThis->Team || pThis->Airstrike || pThis->IsALoaner)
		return 0;

	const auto pType = pThis->Type;

	const bool external=AircraftMissionBridge::Call(pThis,AircraftMissionABI::Enabled)!=0;
	if (!pType->AirportBound && !external)
		return 0;

	const bool extendedMissions = AircraftTypeExt::Fetch(pType)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions);

	if (!external && !AircraftTypeExt::Fetch(pType)->ExtendedAircraftMissions_SmoothMoving.Get(extendedMissions))
		return 0;

	const int distance = static_cast<int>(Point2D { pCoords->X, pCoords->Y }.DistanceFrom(Point2D { pThis->Location.X, pThis->Location.Y }));

	// When the horizontal distance between the aircraft and its destination is greater than half of its deceleration distance
	// or its turning radius, continue to move forward, otherwise return to airbase or execute the next planning waypoint
	const int turningRadius = AircraftMissionTurningRadius(pThis);

	if (distance > std::max((pType->SlowdownDistance / 2), turningRadius))
		return (R->Origin() == 0x4168C7 ? ContinueMoving1 : ContinueMoving2);

    if(external) {
        if(pThis->TryNextPlanningTokenNode())return EnterIdleAndReturn;
        if(!AircraftMissionBridge::Call(pThis,AircraftMissionABI::Arrival,pCoords))pThis->EnterIdleMode(false,true);
        return EnterIdleAndReturn;
    }
	// Try next planning waypoint first, then return to air base if it does not exist or cannot be taken
	if (!extendedMissions || (!pThis->TryNextPlanningTokenNode() && pThis->QueuedMission != Mission::Area_Guard))
		pThis->EnterIdleMode(false, true);

	return EnterIdleAndReturn;
}

DEFINE_HOOK(0x4DDD66, FootClass_IsLandZoneClear_ReplaceHardcode, 0x6) // To avoid that the aircraft cannot fly towards the water surface normally
{
	enum { SkipGameCode = 0x4DDD8A };

	GET(FootClass* const, pThis, EBP);
	GET_STACK(const CellStruct, cell, STACK_OFFSET(0x20, 0x4));

	const auto pType = pThis->GetTechnoType();

	// In vanilla, only aircrafts or `foots with fly locomotion` will call this virtual function
	// So I don't know why WW use hard-coded `SpeedType::Track` and `MovementZone::Normal` to check this
	R->AL(MapClass::Instance.GetCellAt(cell)->IsClearToMove(pType->SpeedType, false, false, -1, pType->MovementZone, -1, true));
	return SkipGameCode;
}

// Skip duplicated aircraft check
DEFINE_PATCH(0x4CF033, 0x8B, 0x06, 0xEB, 0x18); // mov eax, [esi] ; jmp short loc_4CF04F ;
DEFINE_JUMP(LJMP, 0x4179E2, 0x417B44);

bool AircraftExt::IsParkedAtAirport(AircraftClass* aircraft)
{
	const auto dock = aircraft->DockNowHeadingTo;
	if (!dock || !aircraft->ContainsLink(dock) || !dock->ContainsLink(aircraft)
		|| aircraft->GetHeight() != aircraft->Landing_Altitude())
		return false;
	const auto fly = locomotion_cast<FlyLocomotionClass*>(aircraft->Locomotor);
	if (!fly || fly->IsLanding || fly->IsTakingOff || fly->CurrentSpeed != 0.0)
		return false;
	const auto pad = dock->GetDockCoords(aircraft);
	return Point2D{pad.X, pad.Y}.DistanceFrom(Point2D{aircraft->Location.X, aircraft->Location.Y}) <= 128;
}

// Enter_Idle_Mode has picked an idle mission, but HasAnyLink can send a
// stationary aircraft through TRAVEL/LANDING a second time.
DEFINE_HOOK(0x417B3F, AircraftClass_Idle_KeepServicedPad, 0x5)
{
	GET(AircraftClass*, aircraft, ESI);
	GET(Mission, idle, EDI);
	auto* dock = aircraft->DockNowHeadingTo;
	if ((idle != Mission::Guard && idle != Mission::Area_Guard) || !dock || !aircraft->Type->AirportBound
		|| aircraft->Type->Carryall || aircraft->SpawnOwner || aircraft->Airstrike || aircraft->IsALoaner
		|| aircraft->Destination || aircraft->QueuedMission != Mission::None)
		return 0;
	const bool rearm = aircraft->Ammo == 0 && aircraft->Type->Ammo > 0
		&& !aircraft->Owner->IsControlledByHuman() && dock->Owner == aircraft->Owner
		&& dock->IsAlive && dock->Health > 0 && !dock->InLimbo && dock->CurrentMission != Mission::Selling
		&& dock->Type->UnitReload;
	if ((!rearm && (aircraft->Target || aircraft->Ammo < aircraft->Type->Ammo || aircraft->Health < aircraft->Type->Strength))
		|| !AircraftExt::IsParkedAtAirport(aircraft))
		return 0;
	// The airport's reload mission services a docked aircraft in Sleep.
	if (rearm)
		R->EDI(static_cast<DWORD>(Mission::Sleep));
	const auto it = LandingTraces.find(aircraft->UniqueID);
	if (it != LandingTraces.end())
	{
		auto& reported = rearm ? it->second.RearmReported : it->second.IdleReported;
		if (!reported)
		{
			reported = true;
			Debug::Log("[AircraftLanding] revision=11 phase=%s id=%u type=%s frame=%d ammo=%d dock-id=%u\n",
				rearm ? "parked-wait-rearm" : "parked-idle-preserved", aircraft->UniqueID,
				aircraft->Type->ID, Unsorted::CurrentFrame, aircraft->Ammo, dock->UniqueID);
		}
	}
	return 0x417B44; // The native mission queue and Commence follow.
}

// Fix enter mission
DEFINE_HOOK(0x419EF6, AircraftClass_Mission_Enter_FixNotCarryall, 0x7)
{
	enum { SkipGameCode = 0x419EFD };

	GET(AircraftClass* const, pThis, ESI);

	return pThis->Type->Carryall ? 0 : SkipGameCode;
}

// AircraftClass::Mission_Enter asks FootClass::FindDock (0x70D8F0) twice
// whether a building airfield is available. A carrier payload with
// AircraftCarrier.Attached=yes must never pick one: returning false here makes
// the engine treat the aircraft as having no airfield, and the deck controller
// in Footprint::UpdateCarrierPayload then sends it back to its carrier.
static bool __fastcall AircraftClass_MissionEnter_FindDock_Attached(FootClass* pThis, void*)
{
	if (pThis && pThis->WhatAmI() == AbstractType::Aircraft)
	{
		auto const pAircraft = static_cast<AircraftClass*>(pThis);

		if (auto const pCarrier = Footprint::GetCarrierPayloadOwner(pAircraft))
		{
			if (auto const pTypeExt = TechnoTypeExt::ExtMap.Find(pCarrier->GetTechnoType());
				pTypeExt && pTypeExt->AircraftCarrier_Attached)
			{
				return false;
			}
		}
	}

	using FindDockFunc = bool(__fastcall*)(FootClass*, void*);
	return reinterpret_cast<FindDockFunc>(0x70D8F0)(pThis, nullptr);
}

DEFINE_FUNCTION_JUMP(CALL, 0x419D86, AircraftClass_MissionEnter_FindDock_Attached);
DEFINE_FUNCTION_JUMP(CALL, 0x419E1B, AircraftClass_MissionEnter_FindDock_Attached);

// Skip set chaotic ArchiveTarget
static void __fastcall AircraftClass_SetArchiveTarget_Wrapper(AircraftClass* pThis, void* _, AbstractClass* pTarget)
{
	if (!AircraftTypeExt::Fetch(pThis->Type)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions))
		pThis->SetArchiveTarget(pTarget);
}
DEFINE_FUNCTION_JUMP(CALL, 0x41AB09, AircraftClass_SetArchiveTarget_Wrapper);
DEFINE_FUNCTION_JUMP(CALL, 0x41AC0A, AircraftClass_SetArchiveTarget_Wrapper);
DEFINE_FUNCTION_JUMP(CALL, 0x41AC2E, AircraftClass_SetArchiveTarget_Wrapper);
DEFINE_FUNCTION_JUMP(CALL, 0x41AC45, AircraftClass_SetArchiveTarget_Wrapper);
DEFINE_FUNCTION_JUMP(CALL, 0x41AC68, AircraftClass_SetArchiveTarget_Wrapper);
DEFINE_FUNCTION_JUMP(CALL, 0x41ACB9, AircraftClass_SetArchiveTarget_Wrapper);

DEFINE_HOOK(0x4CF190, FlyLocomotionClass_FlightUpdate_SetPrimaryFacing, 0x6) // Make aircraft not to fly directly to the airport before starting to land
{
	enum { SkipGameCode = 0x4CF29A };

	GET(IFlyControl* const, iFly, EAX);

	// Carrier taxi/roll/descent are flown manually. The vanilla flight update
	// keeps turning the nose toward its stale destination (or toward PoseDir
	// when the destination is its own cell), which fights the manual facing and
	// makes a landed aircraft shiver and slide sideways during takeoff taxi.
	if (auto const ppFoot = reinterpret_cast<FootClass**>(R->ESI()))
	{
		if (Footprint::IsCarrierPayloadRunwayControlled(*ppFoot))
			return SkipGameCode;
	}

	if (!iFly || !iFly->Is_Locked())
	{
		GET(FootClass** const, pFootPtr, ESI);
		// No const because it also need to be used by SecondaryFacing
		REF_STACK(CoordStruct, destination, STACK_OFFSET(0x48, 0x8));

		auto horizontalDistance = [&destination](const CoordStruct& location)
		{
			const auto delta = Point2D { location.X, location.Y } - Point2D { destination.X, destination.Y };
			return static_cast<int>(delta.Magnitude());
		};

		const auto pFoot = *pFootPtr;
		const auto pAircraft = abstract_cast<AircraftClass*, true>(pFoot);

		// Rewrite vanilla implement
		if (!pAircraft || !AircraftTypeExt::Fetch(pAircraft->Type)->ExtendedAircraftMissions_RearApproach
			.Get(AircraftTypeExt::Fetch(pAircraft->Type)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions)))
		{
			const auto footCoords = pFoot->GetCoords();
			const auto desired = DirStruct(Math::atan2(footCoords.Y - destination.Y, destination.X - footCoords.X));

			if (!iFly || !iFly->Is_Strafe() || horizontalDistance(footCoords) > 768 // I don't know why it's 3 cells' length, but its vanilla, keep it
				|| std::abs(static_cast<short>(static_cast<short>(desired.Raw) - static_cast<short>(pFoot->PrimaryFacing.Current().Raw))) <= 8192)
			{
				pFoot->PrimaryFacing.SetDesired(desired);
			}
		}
		else
		{
			const auto footCoords = pAircraft->GetCoords();
			const auto landingDir = DirStruct(AircraftExt::GetLandingDir(pAircraft));

			// Try to land from the rear
			if (pAircraft->Destination && (pAircraft->DockNowHeadingTo == pAircraft->Destination || pAircraft->SpawnOwner == pAircraft->Destination))
			{
				// Like smooth moving
				const int turningRadius = AircraftMissionTurningRadius(pAircraft);

				// diameter = 2 * radius
				const int cellCounts = Math::max((pAircraft->Type->SlowdownDistance / Unsorted::LeptonsPerCell), (turningRadius / 128));

				// The direction of the airport
				const auto currentDir = DirStruct(Math::atan2(footCoords.Y - destination.Y, destination.X - footCoords.X));

				// Included angle's raw
				const short difference = static_cast<short>(static_cast<short>(currentDir.Raw) - static_cast<short>(landingDir.Raw));

				// Land from this direction of the airport
				const auto landingFace = landingDir.GetFacing<8>(4);
				auto cellOffset = Unsorted::AdjacentCoord[landingFace];

				// When the direction is opposite, moving to the side first, then automatically shorten based on the current distance
				if (std::abs(difference) >= 12288) // 12288 -> 3/16 * 65536 (1/8 < 3/16 < 1/4, so the landing can begin at the appropriate location)
					cellOffset = (cellOffset + Unsorted::AdjacentCoord[((difference > 0) ? (landingFace + 2) : (landingFace - 2)) & 7]) * cellCounts;
				else // 724 -> 512 * (2^0.5)
					cellOffset *= Math::min(cellCounts, ((landingFace & 1) ? (horizontalDistance(footCoords) / 724) : (horizontalDistance(footCoords) / 512)));

				// On the way back, increase the offset value of the destination so that it looks like a real airplane
				destination.X += cellOffset.X;
				destination.Y += cellOffset.Y;
			}

			if (footCoords.Y != destination.Y || footCoords.X != destination.X)
				pAircraft->PrimaryFacing.SetDesired(DirStruct(Math::atan2(footCoords.Y - destination.Y, destination.X - footCoords.X)));
			else
				pAircraft->PrimaryFacing.SetDesired(landingDir);
		}
	}

	return SkipGameCode;
}

DEFINE_HOOK(0x4CF3D0, FlyLocomotionClass_FlightUpdate_SetFlightLevel, 0x7) // Make aircraft not have to fly directly above the airport before starting to descend
{
	GET(FootClass** const, pFootPtr, ESI);

	const auto pAircraft = abstract_cast<AircraftClass*, true>(*pFootPtr);

	if (!pAircraft)
		return 0;

	const auto pType = pAircraft->Type;

	// Ares hook
	if (pType->HunterSeeker)
		return 0;

	const auto pTypeExt = AircraftTypeExt::Fetch(pType);
	const bool extendedMissions = pTypeExt->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions);

	if (!pTypeExt->ExtendedAircraftMissions_EarlyDescend.Get(extendedMissions))
		return 0;

	enum { SkipGameCode = 0x4CF4D2 };

	GET_STACK(FlyLocomotionClass* const, pThis, STACK_OFFSET(0x48, -0x28));
	GET(const int, distance, EBX);
	const auto* dock = pAircraft->DockNowHeadingTo;
	if (dock && pAircraft->Destination == dock)
	{
		// Team orders can leave Move active while retaining the same airport.
		// Early descent then changes FlightLevel with every small XY correction
		// at the pad, keeping the aircraft in the Move/Idle wait for its locomotor.
		const bool movingToOwnedAirport = pAircraft->CurrentMission == Mission::Move
			&& pType->AirportBound && !pType->Carryall && !pAircraft->SpawnOwner
			&& !pAircraft->Airstrike && !pAircraft->IsALoaner
			&& dock->Owner == pAircraft->Owner && dock->IsAlive && !dock->InLimbo;
		if (pAircraft->CurrentMission == Mission::Enter || movingToOwnedAirport)
		{
			// Keep native altitude, braking and landing so Move can finish
			// and Enter can still renegotiate a lost radio link.
			ReportLandingHandoff(pAircraft, pThis, distance);
			return 0;
		}
	}

	// Restore skipped code
	R->EBP(pThis);

	// Same as vanilla
	if (pThis->IsElevating && distance < 768)
	{
		// Fast descent
		const auto floorHeight = MapClass::Instance.GetCellFloorHeight(pThis->MovingDestination);
		pThis->FlightLevel = pThis->MovingDestination.Z - floorHeight;

		// Bug fix
		if (MapClass::Instance.GetCellAt(pAircraft->Location)->ContainsBridge() && pThis->FlightLevel >= CellClass::BridgeHeight)
			pThis->FlightLevel -= CellClass::BridgeHeight;

		return SkipGameCode;
	}

	const auto flightLevel = pType->GetFlightLevel();

	// Check returning actions
	if (distance < pType->SlowdownDistance && pAircraft->Destination
		&& (pAircraft->DockNowHeadingTo == pAircraft->Destination || pAircraft->SpawnOwner == pAircraft->Destination)
		&& (!pTypeExt->ExtendedAircraftMissions_RearApproach.Get(extendedMissions)
			|| std::abs(static_cast<short>(static_cast<short>(DirStruct(AircraftExt::GetLandingDir(pAircraft)).Raw) - static_cast<short>(pAircraft->PrimaryFacing.Current().Raw))) < 16384))
	{
		// Slow descent
		const auto floorHeight = MapClass::Instance.GetCellFloorHeight(pThis->MovingDestination);
		const auto destinationHeight = pThis->MovingDestination.Z - floorHeight + 1;
		pThis->FlightLevel = static_cast<int>((flightLevel - destinationHeight) * (static_cast<double>(distance) / pType->SlowdownDistance)) + destinationHeight;
	}
	else
	{
		// Horizontal flight
		pThis->FlightLevel = flightLevel;
	}

	return SkipGameCode;
}

DEFINE_HOOK(0x4CE42A, FlyLocomotionClass_StateUpdate_NoLanding, 0x6) // Prevent aircraft from hovering due to cyclic enter Guard and AreaGuard missions when above buildings
{
	enum { SkipGameCode = 0x4CE441 };

	GET(FootClass* const, pLinkTo, EAX);

	const auto pAircraft = abstract_cast<AircraftClass*, true>(pLinkTo);

	if (!pAircraft || (!AircraftMissionBridge::Call(pAircraft,AircraftMissionABI::Enabled) && !AircraftTypeExt::Fetch(pAircraft->Type)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions)))
		return 0;

	if (pAircraft->Team || pAircraft->Airstrike || pAircraft->IsALoaner || pAircraft->GetCurrentMission() == Mission::Enter)
		return 0;

	return SkipGameCode;
}

DEFINE_HOOK(0x414DA8, AircraftClass_Update_UnlandableDamage, 0x6) // After FootClass_Update
{
	GET(AircraftClass* const, pThis, ESI);
	if (pThis->Ammo <= 0)
	{
		// The native update consumes pending ammo without checking the unlimited sentinel.
		pThis->ShouldLoseAmmo = false;
		if (pThis->Ammo < -1 && pThis->Type->Ammo == -1)
			pThis->Ammo = -1;
	}
	AircraftLandingObserve(pThis);

	// Carrier payloads use a custom deck (no native airport). Handle their
	// launch/park/rearm/return state here and keep the vanilla dock search out
	// of the picture entirely.
	if (Footprint::GetCarrierPayloadOwner(pThis))
	{
		const bool dying = !pThis->IsAlive || pThis->Health <= 0;

		if (!dying)
		{
			Footprint::UpdateCarrierPayload(pThis);
		}
		else
		{
			// Never let the engine run the crash/landing update for a dying
			// payload: that is the visible deck spin. Queue an immediate
			// explosion + removal for the next global logic tick instead.
			Footprint::HandleDyingCarrierPayload(pThis);
			return 0x4151B0;
		}

		// A parked payload must not run the rest of AircraftClass::Update: its
		// airport/landing logic keeps moving the aircraft and fights the deck
		// pin every frame (visible jitter). Jump straight to the epilogue.
		if (Footprint::IsCarrierPayloadParked(pThis)
			|| Footprint::IsCarrierPayloadLanding(pThis)
			|| Footprint::IsCarrierPayloadRunwayControlled(pThis)
			|| Footprint::IsCarrierPayloadLandingSequence(pThis))
		{
			return 0x4151B0;
		}

		// The hook replaced `mov al, [esi + 0x90]`; restore the original value
		// so the vanilla IsAlive branch does not depend on leftover AL.
		R->AL(pThis->IsAlive);
		return 0;
	}

	const auto pType = pThis->Type;

    if(AircraftMissionBridge::Call(pThis,AircraftMissionABI::Update))return 0;

	if (pThis->IsAlive && pThis->Health > 0 && pType->AirportBound && !pThis->Airstrike && !pThis->IsALoaner)
	{
		const bool extendedMissions = AircraftTypeExt::Fetch(pType)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions);

		if (extendedMissions)
		{
			// Check area guard range
			if (const auto pArchive = pThis->ArchiveTarget)
			{
				if (pThis->Target && !pThis->IsFiring && !pThis->IsLocked
					&& pThis->DistanceFrom3D(pArchive) > static_cast<int>(pThis->GetGuardRange(1) * 1.1))
				{
					pThis->SetTarget(nullptr);
					pThis->SetDestination(pArchive, true);
				}
			}

			// Native Enter owns radio reservation/retry; a parked aircraft also
			// retains its docking state. TryNearestDockBuilding is a MUTATING
			// radio query (41BBD0), not an observational airport lookup.
			if (pThis->CurrentMission!=Mission::Enter && pThis->CurrentMission!=Mission::Return && pThis->IsInAir())
				pThis->TryNearestDockBuilding(&pType->Dock, 0, 0);
		}

		if (pThis->DockNowHeadingTo)
		{
			// Exit the aimless hovering state and return to the new airport
			if (pThis->GetCurrentMission() == Mission::Area_Guard && pThis->MissionStatus)
			{
				pThis->SetArchiveTarget(nullptr);
				pThis->EnterIdleMode(false, true);
			}
		}
		else if (pThis->IsInAir())
		{
			int damage = AircraftTypeExt::Fetch(pType)->ExtendedAircraftMissions_UnlandDamage.Get(RulesExt::Global()->ExtendedAircraftMissions_UnlandDamage);

			if (damage > 0)
			{
				if (!extendedMissions && !pThis->unknown_bool_6B3 && pThis->TryNearestDockBuilding(&pType->Dock, 0, 0))
					return 0;

				// Injury every four frames
				if (!((Unsorted::CurrentFrame - pThis->LastFireBulletFrame + pThis->UniqueID) & 0x3))
					pThis->ReceiveDamage(&damage, 0, RulesClass::Instance->C4Warhead, nullptr, true, false, nullptr);
			}
			else if (damage < 0)
			{
				// Avoid using circular movement paths to prevent the aircraft from crashing
				if (extendedMissions)
					pThis->Crash(nullptr);
			}
		}
	}

	return 0;
}

// Guard: restart area guard
DEFINE_HOOK(0x41A5C7, AircraftClass_Mission_Guard_StartAreaGuard, 0x6)
{
	enum { SkipGameCode = 0x41A6AC };

	GET(AircraftClass* const, pThis, ESI);

    if(AircraftMissionBridge::Call(pThis,AircraftMissionABI::Guard))return SkipGameCode;
	if (!AircraftTypeExt::Fetch(pThis->Type)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions)
		|| pThis->Team || !pThis->IsArmed() || pThis->Airstrike || pThis->IsALoaner)
	{
		return 0;
	}

	const auto pArchive = pThis->ArchiveTarget;

	if (!pArchive || !pThis->Ammo)
		return 0;

	pThis->SetDestination(pArchive, true);
	pThis->QueueMission(Mission::Area_Guard, false);
	return SkipGameCode;
}

// AreaGuard: Hover over to guard, or return when no ammo
DEFINE_HOOK_AGAIN(0x41A982, AircraftClass_Mission_AreaGuard, 0x6)
DEFINE_HOOK(0x41A96C, AircraftClass_Mission_AreaGuard, 0x6)
{
	enum { SkipGameCode = 0x41A9DA };

	GET(AircraftClass* const, pThis, ESI);

    if(AircraftMissionBridge::Call(pThis,AircraftMissionABI::Patrol)){R->EAX(1);return SkipGameCode;}
	if (!AircraftTypeExt::Fetch(pThis->Type)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions)
		|| pThis->Team || !pThis->IsArmed() || pThis->Airstrike || pThis->IsALoaner)
	{
		return 0;
	}

	auto enterIdleMode = [pThis]() -> bool
	{
		// Avoid duplicate checks in Update
		if (pThis->MissionStatus)
			return false;

		pThis->EnterIdleMode(false, true);

		if (pThis->DockNowHeadingTo)
			return true;

		// Hovering state without any airport
		pThis->MissionStatus = 1;
		return false;
	};
	auto hoverOverArchive = [pThis](const CoordStruct& coords, AbstractClass* pDest)
	{
		const auto& location = pThis->Location;
		const int turningRadius = AircraftMissionTurningRadius(pThis);
		const double distance = Math::max(1.0, Point2D { coords.X, coords.Y }.DistanceFrom(Point2D { location.X, location.Y }));

		// Random hovering direction
		const double ratio = (((pThis->LastFireBulletFrame + pThis->UniqueID) & 1) ? turningRadius : -turningRadius) / distance;

		// Fly sideways towards the target, and extend the distance to ensure no deceleration
		const CoordStruct destination
		{
			(static_cast<int>(coords.X - ratio * (location.Y - coords.Y)) - location.X) * 4 + location.X,
			(static_cast<int>(coords.Y + ratio * (location.X - coords.X)) - location.Y) * 4 + location.Y,
			coords.Z
		};

		pThis->Locomotor->Move_To(destination);
		pThis->IsLocked = distance < turningRadius;
	};

	if (const auto pArchive = pThis->ArchiveTarget)
	{
		if (pThis->Ammo)
		{
			auto coords = pArchive->GetCoords();

			if (!pThis->TargetingTimer.HasTimeLeft() && pThis->TargetAndEstimateDamage(coords, ThreatType::Area))
			{
				// Without an airport, there is no need to record the previous location
				if (pThis->MissionStatus)
					pThis->SetArchiveTarget(nullptr);

				pThis->QueueMission(Mission::Attack, false);
			}
			else
			{
				// Check dock building
				if (!pThis->MissionStatus && !pThis->TryNearestDockBuilding(&pThis->Type->Dock, 0, 0))
					pThis->MissionStatus = 1;

				hoverOverArchive(coords, pArchive);
			}
		}
		else if (!enterIdleMode() && pThis->IsAlive && pThis->Health > 0)
		{
			// continue circling
			hoverOverArchive(pArchive->GetCoords(), pArchive);
		}
	}
	else if (!pThis->Destination)
	{
		enterIdleMode();
	}

	R->EAX(1);
	return SkipGameCode;
}

DEFINE_HOOK(0x7001B0, TechnoClass_MouseOverObject_EnableGuardObject, 0x7)
{
	enum { SkipCheckCanGuard = 0x7001E9, ContinueCheckCanGuard = 0x7001BC };

	GET(TechnoClass* const, pThis, ESI);

	return pThis->WhatAmI() == AbstractType::Aircraft
		&& !static_cast<AircraftExt*>(TechnoExt::Fetch(pThis))->GetTypeExtData()->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions)
		? SkipCheckCanGuard : ContinueCheckCanGuard;
}

// Sleep: return to airbase if in incorrect sleep status
static int __fastcall AircraftClass_Mission_Sleep(AircraftClass* pThis)
{
	// Carrier payloads under deck control must never enter AircraftClass's
	// idle/return bookkeeping. A carrier has no native airport, so
	// EnterIdleMode re-assigns a destination every frame and the engine then
	// resets the aircraft's Z/facing while the runway controller is trying to
	// taxi or line up. The deck controller owns those states.
	if (Footprint::IsCarrierPayloadDeckControlled(pThis))
		return 450;

	if (!pThis->Destination || pThis->Destination == pThis->DockNowHeadingTo)
		return 450; // Vanilla MissionClass_Mission_Sleep value

	pThis->EnterIdleMode(false, true);
	return 1;
}
DEFINE_FUNCTION_JUMP(VTABLE, 0x7E24A8, AircraftClass_Mission_Sleep)

// AircraftClass::EnterIdleMode (0x4176F0) can also be reached from other
// engine paths (auto-acquire, unlandable damage, scripted idle). Block it for
// carrier payloads whose movement is owned by the deck controller, otherwise
// it keeps re-arming a return destination behind the controller's back.
bool __fastcall AircraftClass_EnterIdleMode_Wrapper(
	AircraftClass* pThis, void* _, bool initial, bool unused)
{
	if (Footprint::IsCarrierPayloadDeckControlled(pThis))
		return false;

	using EnterIdleModeFn = bool(__thiscall*)(AircraftClass*, bool, bool);
	return reinterpret_cast<EnterIdleModeFn>(0x4176F0)(pThis, initial, unused);
}
DEFINE_FUNCTION_JUMP(VTABLE, 0x7E2728, AircraftClass_EnterIdleMode_Wrapper)


// AttackMove: return when no ammo or arrived destination
static bool __fastcall AircraftTypeClass_CanAttackMove(AircraftTypeClass* pThis)
{
	return AircraftTypeExt::Fetch(pThis)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions);
}
DEFINE_FUNCTION_JUMP(VTABLE, 0x7E290C, AircraftTypeClass_CanAttackMove)

DEFINE_HOOK(0x6FA68B, TechnoClass_Update_AttackMovePaused, 0xA) // To make aircrafts not search for targets while resting at the airport, this is designed to adapt to loop waypoint
{
	enum { SkipGameCode = 0x6FA6F5 };

	GET(TechnoClass* const, pThis, ESI);

	const bool skip = pThis->WhatAmI() == AbstractType::Aircraft
		&& static_cast<AircraftExt*>(TechnoExt::Fetch(pThis))->GetTypeExtData()->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions)
		&& (!pThis->Ammo || !pThis->IsInAir());

	return skip ? SkipGameCode : 0;
}

DEFINE_HOOK(0x4DF3BA, FootClass_UpdateAttackMove_AircraftHoldAttackMoveTarget1, 0x6) // When it have MegaDestination
{
	enum { LoseTarget = 0x4DF3D3, HoldTarget = 0x4DF4AB };

	GET(FootClass* const, pThis, ESI);

	// The aircraft is constantly moving, which may cause its target to constantly enter and leave its range, so it is fixed to hold the target.
	if (pThis->WhatAmI() == AbstractType::Aircraft
		&& static_cast<AircraftExt*>(TechnoExt::Fetch(pThis))->GetTypeExtData()->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions))
	{
		return HoldTarget;
	}

	return pThis->InAuxiliarySearchRange(pThis->Target) ? HoldTarget : LoseTarget;
}

DEFINE_HOOK(0x4DF42A, FootClass_UpdateAttackMove_AircraftHoldAttackMoveTarget2, 0x6) // When it have MegaTarget
{
	enum { ContinueCheck = 0x4DF462, HoldTarget = 0x4DF4AB };

	GET(FootClass* const, pThis, ESI);

	// Although if the target selected by CS is an object rather than cell.
	return (pThis->WhatAmI() == AbstractType::Aircraft
		&& static_cast<AircraftExt*>(TechnoExt::Fetch(pThis))->GetTypeExtData()->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions))
		? HoldTarget : ContinueCheck;
}

DEFINE_HOOK(0x418CD1, AircraftClass_Mission_Attack_ContinueFlyToDestination, 0x6)
{
	enum { Continue = 0x418C43, Return = 0x418CE8 };

	GET(AircraftClass* const, pThis, ESI);

	if (!pThis->Target)
	{
		if (!AircraftTypeExt::Fetch(pThis->Type)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions) || pThis->Airstrike || pThis->IsALoaner)
			return Continue;

		if (pThis->MegaMissionIsAttackMove() && pThis->MegaDestination)
		{
			pThis->SetArchiveTarget(nullptr);
			pThis->SetDestination(pThis->MegaDestination, false);
			pThis->QueueMission(Mission::Move, false);
			pThis->HaveAttackMoveTarget = false;
		}
		else if (!pThis->Team && pThis->ArchiveTarget)
		{
			pThis->SetDestination(pThis->ArchiveTarget, true);
			pThis->QueueMission(Mission::Area_Guard, false);
		}
		else
		{
			return Continue;
		}
	}
	else
	{
		pThis->MissionStatus = 1;
	}

	R->EAX(1);
	return Return;
}

// Jun 10, 2025 - Starkku: This is a bandaid fix to AI scripting problem that causes more issues than it solves so I have disabled it.
/*
// Idle: clear the target if no ammo
DEFINE_HOOK(0x414D4D, AircraftClass_Update_ClearTargetIfNoAmmo, 0x6)
{
	enum { ClearTarget = 0x414D3F };

	GET(AircraftClass* const, pThis, ESI);

	if (AircraftTypeExt::Fetch(pThis->Type)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions)
		&& !pThis->Ammo && !pThis->Airstrike && !pThis->IsALoaner)
	{
		if (!SessionClass::IsCampaign()) // To avoid AI's aircrafts team repeatedly attempting to attack the target when no ammo
		{
			if (const auto pTeam = pThis->Team)
				pTeam->LiberateMember(pThis);
		}

		return ClearTarget;
	}

	return 0;
}*/

// Idle: should not crash immediately
DEFINE_HOOK_AGAIN(0x417B82, AircraftClass_EnterIdleMode_NoCrash, 0x6)
DEFINE_HOOK(0x4179F7, AircraftClass_EnterIdleMode_NoCrash, 0x6)
{
	enum { SkipGameCode = 0x417B69 };

	GET(AircraftClass* const, pThis, ESI);

	if (pThis->Airstrike || pThis->IsALoaner)
		return 0;

	if (AircraftTypeExt::Fetch(pThis->Type)->ExtendedAircraftMissions_UnlandDamage.Get(RulesExt::Global()->ExtendedAircraftMissions_UnlandDamage) < 0)
		return 0;

	if (!pThis->Team && (pThis->CurrentMission != Mission::Area_Guard || !pThis->ArchiveTarget))
	{
		const auto pCell = reinterpret_cast<CellClass*(__thiscall*)(AircraftClass*)>(0x41A160)(pThis);
		pThis->SetDestination(pCell, true);
		pThis->SetArchiveTarget(pCell);
		pThis->QueueMission(Mission::Area_Guard, true);
	}
	else if (!pThis->Destination)
	{
		const auto pCell = reinterpret_cast<CellClass*(__thiscall*)(AircraftClass*)>(0x41A160)(pThis);
		pThis->SetDestination(pCell, true);
	}

	return SkipGameCode;
}

// Stop: clear the mega mission and return to airbase immediately
// (StopEventFix's DEFINE_HOOK(0x4C75DA, EventClass_RespondToEvent_Stop, 0x6) in Hooks.BugFixes.cpp)

// TakeOff: Emergency takeoff when the airport is destroyed
DEFINE_HOOK(0x4425B6, BuildingClass_ReceiveDamage_NoDestroyLink, 0xA)
{
	enum { LetTakeOff = 0x44259D };

	GET(BuildingClass* const, pThis, ESI);
	GET(TechnoClass* const, pTechno, EDI);

	if (!pThis->Type->Helipad)
		return 0;

	const auto pAircraft = abstract_cast<AircraftClass*, true>(pTechno);

	if (!pAircraft)
		return 0;

	const auto pTypeExt = AircraftTypeExt::Fetch(pAircraft->Type);
	const bool extendedMissions = pTypeExt->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions);

	if (!pTypeExt->ExtendedAircraftMissions_FastScramble.Get(extendedMissions))
		return 0;

	return LetTakeOff;
}

// GreatestThreat: for all the mission that should let the aircraft auto select a target
static AbstractClass* __fastcall AircraftClass_GreatestThreat(AircraftClass* pThis, void* _, ThreatType threatType, CoordStruct* pSelectCoords, bool onlyTargetHouseEnemy)
{
	if ((AircraftMissionBridge::Call(pThis,AircraftMissionABI::Enabled) || AircraftTypeExt::Fetch(pThis->Type)->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions))
		&& !pThis->Team && pThis->Ammo && !pThis->Airstrike && !pThis->IsALoaner)
	{
		if (const auto pPrimaryWeapon = pThis->GetWeapon(0)->WeaponType)
			threatType |= pPrimaryWeapon->AllowedThreats();

		if (const auto pSecondaryWeapon = pThis->GetWeapon(1)->WeaponType)
			threatType |= pSecondaryWeapon->AllowedThreats();
	}

	return pThis->FootClass::GreatestThreat(threatType, pSelectCoords, onlyTargetHouseEnemy);
}
DEFINE_FUNCTION_JUMP(VTABLE, 0x7E2668, AircraftClass_GreatestThreat)

// Handle assigning area guard mission to aircraft.
DEFINE_HOOK(0x4C7403, EventClass_Execute_AircraftAreaGuard, 0x6)
{
	enum { SkipGameCode = 0x4C7426 };

	GET(EventClass* const, pThis, ESI);
	GET(TechnoClass* const, pTechno, EDI);

	if (pTechno->WhatAmI() == AbstractType::Aircraft
		&& static_cast<AircraftExt*>(TechnoExt::Fetch(pTechno))->GetTypeExtData()->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions)
		&& !pTechno->Ammo)
	{
		// Skip assigning destination / target here.
		R->ESI(&pThis->MegaMission.Target);
		return SkipGameCode;
	}

	return 0;
}

// Do not untether aircraft when assigning area guard mission by default.
DEFINE_HOOK(0x4C72F2, EventClass_Execute_AircraftAreaGuard_Unlink, 0x6)
{
	enum { SkipGameCode = 0x4C7349 };

	GET(EventClass* const, pThis, ESI);
	GET(TechnoClass* const, pTechno, EDI);

	if (pTechno->WhatAmI() == AbstractType::Aircraft
		&& static_cast<AircraftExt*>(TechnoExt::Fetch(pTechno))->GetTypeExtData()->ExtendedAircraftMissions.Get(RulesExt::Global()->ExtendedAircraftMissions)
		&& pThis->MegaMission.Mission == (char)Mission::Area_Guard
		&& !pTechno->Ammo)
	{
		// If we're on dock reloading but have ammo, untether from dock and try to scan for targets.
		return SkipGameCode;
	}

	return 0;
}

// Accepted orders after both native tether/unlink paths; forward facts only.
DEFINE_HOOK(0x4C7349, EventClass_Execute_AircraftMissionBridge, 0x6)
{
    auto event=R->ESI<EventClass*>();
    if(auto aircraft=abstract_cast<AircraftClass*>(R->EDI<TechnoClass*>())) {
        const bool formation=event->Type==EventType::MegaMissionF;
        auto target=formation?event->MegaMissionF.Target.As_Abstract():event->MegaMission.Target.As_Abstract();
        auto destination=formation?event->MegaMissionF.Destination.As_Abstract():event->MegaMission.Destination.As_Abstract();
        auto origin=target?target:destination;
        const auto point=origin?origin->GetCoords():aircraft->Location;
        const int mission=formation?event->MegaMissionF.Mission:event->MegaMission.Mission;
        AircraftMissionBridge::Call(aircraft,AircraftMissionABI::Order,&point,target,mission);
    }
    return 0;
}

DEFINE_HOOK(0x418CF3, AircraftClass_Mission_Attack_PlanningFix, 0x5)
{
	enum { SkipIdle = 0x418D00 };

	GET(AircraftClass*, pThis, ESI);

	return (pThis->Ammo <= 0) || !pThis->TryNextPlanningTokenNode() ? 0 : SkipIdle;
}

#pragma endregion

#pragma region AircraftFlight

DEFINE_HOOK(0x4CDF84, FlyLocomotionClass_UpdateLoaction_FlightCrash, 0x5)
{
	GET(FootClass* const, pLinkedTo, EAX);

	const int crashSpeed = TechnoTypeExt::Fetch(pLinkedTo->GetTechnoType())->FlightCrash;

	if (crashSpeed >= 0)
		R->ECX(crashSpeed);

	return 0;
}

DEFINE_HOOK(0x4CDE96, FlyLocomotionClass_UpdateLoaction_FlightClimb, 0x6)
{
	GET(int, vZ, EAX);
	GET(const int, height, EDI);
	GET(FlyLocomotionClass* const, pThis, ESI);
	GET(FootClass* const, pLinkedTo, ECX);

	const int climbSpeed = TechnoTypeExt::Fetch(pLinkedTo->GetTechnoType())->FlightClimb;

	if (climbSpeed >= 0)
		vZ = climbSpeed;

	R->EAX(Math::min(vZ, (pThis->FlightLevel - height)));
	return 0;
}

#pragma endregion

static __forceinline bool CheckSpyPlaneCameraCount(AircraftClass* pThis)
{
	auto const pWeaponExt = WeaponTypeExt::Fetch(pThis->GetWeapon(0)->WeaponType);

	if (!pWeaponExt->Strafing_Shots.isset())
		return true;

	auto const pExt = AircraftExt::Fetch(pThis);

	if (pExt->Strafe_BombsDroppedThisRound >= pWeaponExt->Strafing_Shots)
		return false;

	pExt->Strafe_BombsDroppedThisRound++;

	return true;
}

DEFINE_HOOK(0x415666, AircraftClass_Mission_SpyPlaneApproach_MaxCount, 0x6)
{
	enum { Skip = 0x41570C };

	GET(AircraftClass*, pThis, ESI);

	if (!CheckSpyPlaneCameraCount(pThis))
		return Skip;

	return 0;
}

DEFINE_HOOK(0x4157EB, AircraftClass_Mission_SpyPlaneOverfly_MaxCount, 0x6)
{
	enum { Skip = 0x415863 };

	GET(AircraftClass*, pThis, ESI);

	if (!CheckSpyPlaneCameraCount(pThis))
		return Skip;

	return 0;
}

#pragma region Rocket
/*
DEFINE_HOOK(0x66295A, RocketLocomotionClass_Process_IsHighEnoughForCruise, 0x8)
{
	GET(AircraftClass*, pLinkedTo, ECX);
	GET(ILocomotion*, pThis, ESI);

	const auto pLoco = locomotion_cast<RocketLocomotionClass*>(pThis);
	const int heightThis = pLinkedTo->GetHeight();
	int heightTarget = pLinkedTo->Location.Z - pLoco->MovingDestination.Z;

	if (MapClass::Instance.GetCellAt(pLoco->MovingDestination)->ContainsBridge())
		heightTarget -= CellClass::BridgeHeight;

	R->EAX(Math::min(heightThis, heightTarget));
	//R->EAX(pLinkedTo->GetHeight()); Vanilla behavior

	return R->Origin() + 0x8;
}
*/
#pragma endregion

#pragma region CurleyShuffle

DEFINE_HOOK(0x4183C3, AircraftClass_CurleyShuffle_FireAtTarget, 0x6)
{
	GET(AircraftClass*, pThis, ESI);
	const auto pTypeExt = AircraftTypeExt::Fetch(pThis->Type);
	R->DL(pTypeExt->CurleyShuffle.Get(RulesClass::Instance->CurleyShuffle));
	return 0x4183C9;
}

DEFINE_HOOK(0x418671, AircraftClass_CurleyShuffle_FireOk, 0x6)
{
	GET(AircraftClass*, pThis, ESI);
	const auto pTypeExt = AircraftTypeExt::Fetch(pThis->Type);
	R->AL(pTypeExt->CurleyShuffle.Get(RulesClass::Instance->CurleyShuffle));
	return 0x418677;
}

DEFINE_HOOK(0x418733, AircraftClass_CurleyShuffle_FireFacing, 0x6)
{
	GET(AircraftClass*, pThis, ESI);
	const auto pTypeExt = AircraftTypeExt::Fetch(pThis->Type);
	R->CL(pTypeExt->CurleyShuffle.Get(RulesClass::Instance->CurleyShuffle));
	return 0x418739;
}

DEFINE_HOOK(0x418782, AircraftClass_CurleyShuffle_Default, 0x6)
{
	GET(AircraftClass*, pThis, ESI);
	const auto pTypeExt = AircraftTypeExt::Fetch(pThis->Type);
	R->DL(pTypeExt->CurleyShuffle.Get(RulesClass::Instance->CurleyShuffle));
	return 0x418788;
}

#pragma endregion

#pragma region ParadropDelay

DEFINE_HOOK(0x415A00, AircraftClass_Mission_Paradrop_Overfly_Delay, 0x5)
{
	GET(AircraftClass*, pThis, ESI);

	const auto pTypeExt = AircraftTypeExt::Fetch(pThis->Type);
	int delay;

	if (pThis->Passengers.NumPassengers > 0)
	{
		delay = pTypeExt->ParadropDelay.Get(RulesExt::Global()->ParadropDelay);
	}
	else
	{
		delay = pTypeExt->ParadropEndDelay.Get(RulesExt::Global()->ParadropEndDelay);

		if (delay < 0)
			delay = INT32_MAX;
	}

	R->EAX(delay);
	return 0x415A05;
}

// Allow edge of the map processing on Paradrop_Overfly mission if paradrop end delay is infinite.
DEFINE_HOOK(0x4CD54C, FlyLocomotionClass_EdgeOfTheWorldAI_Paradrop, 0x8)
{
	enum { Continue = 0x4CD55D, ReturnFromFunction = 0x4CD5F7 };

	GET(AircraftClass*, pLinkedTo, ECX);

	if (pLinkedTo->CurrentMission == Mission::Retreat || (pLinkedTo->CurrentMission == Mission::ParadropOverfly
		&& AircraftTypeExt::Fetch(pLinkedTo->Type)->ParadropEndDelay.Get(RulesExt::Global()->ParadropEndDelay) < 0
		&& pLinkedTo->Passengers.NumPassengers <= 0))
	{
		return Continue;
	}

	return ReturnFromFunction;
}

#pragma endregion

#pragma region CargoPlane

DEFINE_HOOK(0x4143A8, AircraftClass_UnLimbo_CargoPlane, 0x6)
{
	enum { SkipGameCode = 0x4143F2 };

	GET(AircraftClass*, pThis, ESI);

	auto const pType = pThis->Type;
	auto const pTypeExt = AircraftTypeExt::Fetch(pType);

	if (pTypeExt->IsALoaner.isset())
	{
		pThis->IsALoaner = pTypeExt->IsALoaner.Get();
		return SkipGameCode;
	}

	return 0;
}

#pragma endregion
