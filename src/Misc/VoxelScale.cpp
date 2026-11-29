#include "VoxelScale.h"
#include <Ext/Techno/Body.h>
#include <Ext/TechnoType/Body.h>
#include <Ext/WarheadType/Body.h>
#include <Utilities/Debug.h>
#include <limits>
#include <algorithm>
#include <cmath>

namespace
{
	double Blend(double from, double to, double elapsed, int frames)
	{
		if (frames <= 0 || elapsed >= frames) return to;
		const double t = std::clamp(elapsed / frames, 0.0, 1.0);
		return from + (to - from) * (t * t * (3.0 - 2.0 * t));
	}

	// A pure frame-based query: rendering and FLH never advance or mutate state.
	// Recovery is anchored to expiry, even if AI updates are skipped in limbo.
	double CurrentFactor(const TechnoExt* ext)
	{
		if (!ext->VoxelScaleTimer.HasStarted()) return 1.0;
		const double now = Unsorted::CurrentFrame;
		const double expiry = double(ext->VoxelScaleTimer.StartTime) + ext->VoxelScaleTimer.TimeLeft;
		const double start = ext->VoxelScaleTransitionTimer.StartTime;
		if (now < expiry)
			return Blend(ext->VoxelScaleFrom, ext->VoxelScale, now - start, ext->VoxelScaleTransitionFrames);
		const double atExpiry = Blend(ext->VoxelScaleFrom, ext->VoxelScale, expiry - start, ext->VoxelScaleTransitionFrames);
		return Blend(atExpiry, 1.0, now - expiry, ext->VoxelScaleTransitionFrames);
	}

	double CurrentAEFactor(const TechnoExt* ext)
	{
		if (!ext->VoxelScaleAETimer.IsTicking()) return ext->VoxelScaleAETarget;
		return Blend(ext->VoxelScaleAEFrom, ext->VoxelScaleAETarget,
			double(Unsorted::CurrentFrame) - ext->VoxelScaleAETimer.StartTime, ext->VoxelScaleAETimer.TimeLeft);
	}

	bool Supported(TechnoClass* object)
	{
		if (!object) return false;
		const auto kind = object->WhatAmI();
		return kind == AbstractType::Unit
			|| (kind == AbstractType::Aircraft && object->GetTechnoType()->Voxel);
	}

	void Report(const char* phase, TechnoClass* object, double before, double after, int duration)
	{
		static unsigned reports = 0;
		if (reports < 64)
		{
			++reports;
			const auto ext = TechnoExt::Fetch(object);
			Debug::Log("%s: revision=3 phase=%s unit=%u before=%.6f after=%.6f displayed=%.6f duration=%d transition=%d frame=%d pid=%lu tick=%lu.\n",
				object->GetTechnoType()->Voxel ? "VoxelScale" : "SHPScale",
				phase, object->UniqueID, before, after, CurrentFactor(ext), duration, ext->VoxelScaleTransitionFrames, Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
		}
	}

	void ReportDraw(TechnoClass* object, double scale, bool shadow)
	{
		static unsigned reports = 0;
		if (reports >= 24) return;
		++reports;
		Debug::Log("VoxelScale: revision=3 phase=draw unit=%u scale=%.6f shadow=%d frame=%d pid=%lu tick=%lu.\n",
			object->UniqueID, scale, shadow, Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
	}
}

double VoxelScaling::Get(TechnoClass* object)
{
	if (!Supported(object) || !object->GetTechnoType()->Voxel) return 1.0;
	const auto ext = TechnoExt::Fetch(object);
	const auto type = TechnoTypeExt::Fetch(object->GetTechnoType());
	const double scale = type->Voxel_Scale * CurrentFactor(ext) * CurrentAEFactor(ext);
	return type->Voxel_Scale_Max > 0.0 ? std::min(scale, type->Voxel_Scale_Max.Get()) : scale;
}

double SHPScaling::Get(TechnoClass* object)
{
	if (!object || object->WhatAmI() != AbstractType::Unit || object->GetTechnoType()->Voxel) return 1.0;
	const auto ext = TechnoExt::Fetch(object);
	const auto type = TechnoTypeExt::Fetch(object->GetTechnoType());
	const double scale = type->SHP_Scale * CurrentFactor(ext) * CurrentAEFactor(ext);
	return type->SHP_Scale_Max > 0.0 ? std::min(scale, type->SHP_Scale_Max.Get()) : scale;
}

void VoxelScaling::UpdateAttachEffects(TechnoExt* ext)
{
	if (!Supported(ext->OwnerObject())) return;
	const bool shape = !ext->OwnerObject()->GetTechnoType()->Voxel;
	if (ext->AttachedEffects.empty() && ext->VoxelScaleAETarget == 1.0) return;
	double product = 1.0;
	int transition = 0;
	for (const auto& effect : ext->AttachedEffects)
	{
		if (!effect->IsActive()) continue;
		const auto type = effect->GetType();
		const double multiplier = shape ? type->SHPScale_Multiplier.Get() : type->VoxelScale_Multiplier.Get();
		if (multiplier == 1.0) continue;
		product *= multiplier;
		transition = std::max(transition, shape ? type->SHPScale_Transition.Get() : type->VoxelScale_Transition.Get());
	}
	// Keep only the native renderer's representable positive float range.
	product = std::clamp(product, double(std::numeric_limits<float>::denorm_min()), double(std::numeric_limits<float>::max()));
	if (product != ext->VoxelScaleAETarget)
	{
		const double displayed = CurrentAEFactor(ext);
		const int frames = std::max(transition, ext->VoxelScaleAEActiveTransition);
		ext->VoxelScaleAEFrom = displayed;
		ext->VoxelScaleAETarget = product;
		ext->VoxelScaleAETimer.Start(frames);
		ext->OwnerObject()->MarkForRedraw();
		static unsigned reports = 0;
		if (reports < 64)
		{
			++reports;
			Debug::Log("%s: revision=4 phase=ae-change unit=%u displayed=%.6f target=%.6f transition=%d frame=%d pid=%lu tick=%lu.\n",
				shape ? "SHPScale" : "VoxelScale", ext->OwnerObject()->UniqueID, displayed, product, frames, Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
		}
	}
	ext->VoxelScaleAEActiveTransition = transition;
}

void VoxelScaling::Apply(WarheadTypeExt* warhead, HouseClass* house, TechnoClass* target)
{
	if (!Supported(target) || target->InLimbo || !target->IsAlive || target->Health <= 0
		|| target->IsSinking || target->IsBeingWarpedOut()
		|| !warhead->CanTargetHouse(house, target) || !warhead->CanAffectTarget(target))
		return;
	const bool shape = !target->GetTechnoType()->Voxel;
	const double factor = shape ? warhead->SHPScale_Factor.Get() : warhead->VoxelScale_Factor.Get();
	const double minimum = shape ? warhead->SHPScale_Min.Get() : warhead->VoxelScale_Min.Get();
	const int duration = shape ? warhead->SHPScale_Duration.Get() : warhead->VoxelScale_Duration.Get();
	const int transition = shape ? warhead->SHPScale_Transition.Get() : warhead->VoxelScale_Transition.Get();
	if (factor >= 1.0 || duration <= 0) return;
	const auto ext = TechnoExt::Fetch(target);
	// Keep the temporary warhead factor relative to the art-defined baseline.
	// Using Get() here would compound that baseline again on every hit.
	const double displayed = CurrentFactor(ext);
	// Stack against the previous target, so rapid hits still reach the same
	// minimum. A hit during recovery instead starts below the displayed size.
	const double before = ext->VoxelScaleTimer.InProgress() ? ext->VoxelScale : displayed;
	// A larger minimum from another warhead must not enlarge an already smaller unit.
	const double after = std::min(before, std::max(minimum, before * factor));
	if (after != ext->VoxelScale || !ext->VoxelScaleTimer.InProgress()
		|| ext->VoxelScaleTransitionFrames != transition)
	{
		ext->VoxelScaleFrom = displayed;
		ext->VoxelScaleTransitionFrames = transition;
		ext->VoxelScaleTransitionTimer.Start(ext->VoxelScaleTransitionFrames);
	}
	ext->VoxelScale = after;
	ext->VoxelScaleTimer.Start(duration);
	target->MarkForRedraw();
	Report("hit", target, before, after, duration);
}

void VoxelScaling::Update(TechnoExt* ext)
{
	if (ext->VoxelScaleAETimer.InProgress()) ext->OwnerObject()->MarkForRedraw();
	if (!ext->VoxelScaleTimer.HasStarted()) return;
	const auto object = ext->OwnerObject();
	const double expiry = double(ext->VoxelScaleTimer.StartTime) + ext->VoxelScaleTimer.TimeLeft;
	if (double(Unsorted::CurrentFrame) < expiry + ext->VoxelScaleTransitionFrames)
	{
		// Keep all drawn parts and the old/new bounds refreshed during transition.
		if (ext->VoxelScaleTransitionTimer.InProgress() || ext->VoxelScaleTimer.Completed())
			object->MarkForRedraw();
		return;
	}
	const double before = ext->VoxelScale;
	ext->VoxelScale = 1.0;
	ext->VoxelScaleFrom = 1.0;
	ext->VoxelScaleTransitionFrames = 0;
	ext->VoxelScaleTransitionTimer.Stop();
	ext->VoxelScaleTimer.Stop();
	object->MarkForRedraw();
	Report("restore", object, before, 1.0, 0);
}

// Native ten-argument DrawVoxelCached entry, before its prologue. Never read
// or populate the type-wide cache with a scaled image; alternate draw types
// can share this cache with objects using another art baseline.
DEFINE_HOOK(0x706640, TechnoClass_DrawVoxel_ScaleCache, 0x5)
{
	GET(TechnoClass*, object, ECX);
	if (VoxelScaling::Get(object) != 1.0)
	{
		R->Stack<int>(0xC, -1);
		R->Stack<void*>(0x10, nullptr);
	}
	return 0;
}

// Native shadow cache entry has the same key/cache argument offsets.
DEFINE_HOOK(0x706BD0, TechnoClass_DrawVoxelShadow_ScaleCache, 0x5)
{
	GET(TechnoClass*, object, ECX);
	if (VoxelScaling::Get(object) != 1.0)
	{
		R->Stack<int>(0xC, -1);
		R->Stack<void*>(0x10, nullptr);
	}
	return 0;
}

// SetupNormalLighting has finished. Scale only the two local geometry matrices
// (HVA/no-HVA paths), leaving normal lighting and shared VXL/HVA data intact.
DEFINE_HOOK(0x706F52, TechnoClass_RenderVoxel_ScaleGeometry, 0x5)
{
	GET(TechnoClass*, object, EBP);
	const auto scale = VoxelScaling::Get(object);
	if (scale != 1.0)
	{
		REF_STACK(Matrix3D, base, 0xAC);
		REF_STACK(Matrix3D, geometry, 0x7C);
		base.Scale(static_cast<float>(scale));
		geometry.Scale(static_cast<float>(scale));
		ReportDraw(object, scale, false);
	}
	return 0;
}

// Native/Phobos shadow HVA composition is complete here. The full local
// transform includes model animation and turret/barrel translations.
DEFINE_HOOK(0x707331, TechnoClass_RenderVoxelShadow_ScaleGeometry, 0x5)
{
	GET(TechnoClass*, object, EBX);
	const auto scale = VoxelScaling::Get(object);
	if (scale != 1.0)
	{
		REF_STACK(Matrix3D, geometry, 0x88);
		geometry.Scale(static_cast<float>(scale));
		ReportDraw(object, scale, true);
	}
	return 0;
}
