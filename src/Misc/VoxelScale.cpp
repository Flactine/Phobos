#include "VoxelScale.h"
#include <Ext/Techno/Body.h>
#include <Ext/TechnoType/Body.h>
#include <Ext/WarheadType/Body.h>
#include <Utilities/Debug.h>
#include <algorithm>
#include <cmath>

namespace
{
	bool Supported(TechnoClass* object)
	{
		if (!object) return false;
		const auto kind = object->WhatAmI();
		return (kind == AbstractType::Unit || kind == AbstractType::Aircraft)
			&& object->GetTechnoType()->Voxel;
	}

	void Report(const char* phase, TechnoClass* object, double before, double after, int duration)
	{
		static unsigned reports = 0;
		if (reports < 64)
		{
			++reports;
			Debug::Log("VoxelScale: revision=2 phase=%s unit=%u before=%.6f after=%.6f duration=%d frame=%d pid=%lu tick=%lu.\n",
				phase, object->UniqueID, before, after, duration, Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
		}
	}

	void ReportDraw(TechnoClass* object, double scale, bool shadow)
	{
		static unsigned reports = 0;
		if (reports >= 24) return;
		++reports;
		Debug::Log("VoxelScale: revision=2 phase=draw unit=%u scale=%.6f shadow=%d frame=%d pid=%lu tick=%lu.\n",
			object->UniqueID, scale, shadow, Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
	}
}

double VoxelScaling::Get(TechnoClass* object)
{
	if (!Supported(object)) return 1.0;
	const auto ext = TechnoExt::Fetch(object);
	const double base = TechnoTypeExt::Fetch(object->GetTechnoType())->Voxel_Scale;
	return base * (ext->VoxelScaleTimer.InProgress() ? ext->VoxelScale : 1.0);
}

void VoxelScaling::Apply(WarheadTypeExt* warhead, HouseClass* house, TechnoClass* target)
{
	if (!Supported(target) || target->InLimbo || !target->IsAlive || target->Health <= 0
		|| target->IsSinking || target->IsBeingWarpedOut()
		|| !warhead->CanTargetHouse(house, target) || !warhead->CanAffectTarget(target))
		return;
	const auto ext = TechnoExt::Fetch(target);
	// Keep the temporary warhead factor relative to the art-defined baseline.
	// Using Get() here would compound that baseline again on every hit.
	const double before = ext->VoxelScaleTimer.InProgress() ? ext->VoxelScale : 1.0;
	// A larger minimum from another warhead must not enlarge an already smaller unit.
	const double after = std::min(before, std::max(warhead->VoxelScale_Min.Get(), before * warhead->VoxelScale_Factor.Get()));
	ext->VoxelScale = after;
	ext->VoxelScaleTimer.Start(warhead->VoxelScale_Duration);
	target->MarkForRedraw();
	Report("hit", target, before, after, warhead->VoxelScale_Duration);
}

void VoxelScaling::Update(TechnoExt* ext)
{
	if (ext->VoxelScale == 1.0 || !ext->VoxelScaleTimer.Completed()) return;
	const auto object = ext->OwnerObject();
	const double before = ext->VoxelScale;
	ext->VoxelScale = 1.0;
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
