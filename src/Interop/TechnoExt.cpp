#include "TechnoExt.h"
#include "Experience.h"
#include <Ext/Techno/Body.h>
#include <Ext/AircraftType/Body.h>
#include <Ext/Rules/Body.h>
#include <Ext/TechnoType/Body.h>
#include <AircraftClass.h>
#include <Utilities/GeneralUtils.h>
#include <vector>

std::vector<CalculateExtraThreatCallback> TechnoExtInterop::CalculateExtraThreatCallbacks = {};
std::vector<CalculateSightCallback> TechnoExtInterop::CalculateSightCallbacks = {};

// Effective transport settings for hosts that own the landing or unloading phase.
DEFINE_EXPORT(HRESULT, Phobos_GetTransportQueueOptions, TechnoTypeClass* type, unsigned* options)
{
	if (!type || !options)
		return E_POINTER;
	*options = 0;
	if (type->WhatAmI() != AbstractType::UnitType)
		return S_FALSE;

	const auto* settings = TechnoTypeExt::TryFetch(type);
	const auto* rules = RulesExt::Global();
	if (!settings || !rules)
		return E_FAIL;
	if (settings->NoQueueUpToEnter.Get(rules->NoQueueUpToEnter))
		*options |= 1u;
	if (settings->NoQueueUpToUnload.Get(rules->NoQueueUpToUnload))
		*options |= 2u;
	return S_OK;
}

// Reuse the reinforcement placement calculation after a caller selects a lane.
// S_FALSE means the type has no override; zero/negative values remain meaningful.
DEFINE_EXPORT(HRESULT, Phobos_ApplyAircraftSpawnDistance, AircraftClass* aircraft,
	const CoordStruct* edge, const CoordStruct* target, CoordStruct* result)
{
	if (!aircraft || !aircraft->Type || !edge || !target || !result)
		return E_POINTER;
	auto const typeExt = AircraftTypeExt::TryFetch(aircraft->Type);
	if (!typeExt)
		return E_FAIL;
	*result = *edge;
	if (!typeExt->SpawnDistanceFromTarget.isset())
		return S_FALSE;
	*result = GeneralUtils::CalculateCoordsFromDistance(*edge, *target, typeExt->SpawnDistanceFromTarget.Get());
	return S_OK;
}

DEFINE_EXPORT(HRESULT, ConvertToType_Phobos, FootClass* pThis, TechnoTypeClass* toType)
{
	if (!pThis || !toType)
		return E_POINTER;

	if (!TechnoExt::ConvertToType(pThis, toType))
		return E_INVALIDARG;

	return S_OK;
}

DEFINE_EXPORT(HRESULT, RegisterCalculateExtraThreatCallback, CalculateExtraThreatCallback callback)
{
	if (!callback)
		return E_POINTER;

	TechnoExtInterop::CalculateExtraThreatCallbacks.push_back(callback);
	return S_OK;
}

DEFINE_EXPORT(HRESULT, RegisterCalculateSightCallback, CalculateSightCallback callback)
{
	if (!callback)
		return E_POINTER;

	TechnoExtInterop::CalculateSightCallbacks.push_back(callback);
	return S_OK;
}

// Semantic target classification support for optional water-state providers.
extern "C" __declspec(dllexport) unsigned __cdecl Phobos_GetTargetEnvironmentVersion() { return 2; }

namespace ExperienceBridge {
namespace {
AwardHandler AwardCallback=nullptr;
DisplayHandler DisplayCallback=nullptr;
}
bool __cdecl TryAward(TechnoClass* recipient,int cost,double points,std::uint32_t origin,TechnoClass* victim,TechnoClass* killer)
{
    if (!AwardCallback)
        return false;
    Award context;
    context.Origin=origin;
    context.Recipient=recipient;
    context.RecipientCost=cost;
    context.Points=points;
    context.Victim=victim;
    context.Killer=killer;
    return AwardCallback(&context)!=0;
}
bool __cdecl TryDisplay(TechnoClass* recipient,int* current,int* maximum)
{
    return DisplayCallback && DisplayCallback(recipient,current,maximum)!=0;
}
int RegisterHandlers(AwardHandler award,DisplayHandler display)
{
    // Idempotent registration; do not replace an existing consumer silently.
    if ((!award && !display) || (AwardCallback && AwardCallback!=award)
        || (DisplayCallback && DisplayCallback!=display))
        return 0;
    AwardCallback=award;
    DisplayCallback=display;
    return 1;
}
}
extern "C" __declspec(dllexport) unsigned __stdcall Phobos_GetExperienceBridgeVersion()
{
    return ExperienceBridge::Version;
}
extern "C" __declspec(dllexport) int __stdcall Phobos_SetExperienceHandlers(
    ExperienceBridge::AwardHandler award,ExperienceBridge::DisplayHandler display)
{
    return ExperienceBridge::RegisterHandlers(award,display);
}
