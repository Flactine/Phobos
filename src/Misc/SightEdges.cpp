#include "SightEdges.h"
#include <BuildingClass.h>
#include <BuildingTypeClass.h>
#include <CellClass.h>
#include <HouseClass.h>
#include <Surface.h>
#include <MapClass.h>
#include <ScenarioClass.h>
#include <TacticalClass.h>
#include <Unsorted.h>
#include <Utilities/Debug.h>
#include <algorithm>
#include <bitset>
#include <vector>

namespace
{
	// Coordinates, rather than object pointers, survive until the render flush.
	std::bitset<MapClass::MaxCells> Queued;
	std::vector<unsigned> Pending;
	unsigned Reports = 0;
	unsigned CaptureReports = 0;

	CellClass* RealCell(int x, int y)
	{
		if (x < 0 || x >= 512 || y < 0 || y >= 512)
			return nullptr;
		const CellStruct at { static_cast<short>(x), static_cast<short>(y) };
		auto* cell = MapClass::Instance.TryGetCellAt(at);
		return cell && cell->MapCoords == at ? cell : nullptr;
	}
}

void SightEdges::Queue(CellClass* cell)
{
	if (!cell || RealCell(cell->MapCoords.X, cell->MapCoords.Y) != cell)
		return;
	const auto at = cell->MapCoords;
	// Native GetOcclusion reads exactly this 3x3 neighbourhood. Changing a
	// reveal flag can invalidate the cached edge frame of any neighbour.
	for (int y = at.Y - 1; y <= at.Y + 1; ++y)
		for (int x = at.X - 1; x <= at.X + 1; ++x)
		{
			if (x < 0 || x >= 512 || y < 0 || y >= 512)
				continue;
			const unsigned index = unsigned(y * 512 + x);
			if (!Queued.test(index))
			{
				Queued.set(index);
				Pending.push_back(index);
			}
		}
}

void SightEdges::Flush()
{
	if (Pending.empty() || !TacticalClass::Instance || !ScenarioClass::Instance)
		return;
	const bool fog = ScenarioClass::Instance->SpecialFlags.FogOfWar;
	unsigned shroudChanges = 0, fogChanges = 0, repainted = 0;
	const auto view = DSurface::ViewBounds;
	int left = view.Width, top = view.Height, right = 0, bottom = 0;
	const int visibleCells = TacticalClass::Instance->VisibleCellCount;
	for (unsigned index : Pending)
	{
		Queued.reset(index);
		auto* cell = RealCell(index & 511, index >> 9);
		if (!cell)
			continue;
		const auto at = cell->MapCoords;
		const char visibility = TacticalClass::Instance->GetOcclusion(at, false);
		const char foggedness = fog ? TacticalClass::Instance->GetOcclusion(at, true) : cell->Foggedness;
		const bool shroudChanged = visibility != cell->Visibility;
		const bool fogChanged = foggedness != cell->Foggedness;
		shroudChanges += shroudChanged;
		fogChanges += fogChanged;
		if (shroudChanged || fogChanged)
		{
			cell->Visibility = visibility;
			cell->Foggedness = foggedness;
			cell->VisibilityChanged = true;
		}
		// Preserve terrain/overlay geometric invalidation. This API uses a
		// false dirty-region flag and does NOT request shroud mask rebuilding;
		// the combined true region below supplies that separate operation.
		cell->MarkForRedraw();
		// The shroud mask is projected on the Z=0 plane, separately from the
		// terrain image. Match the native 6D3693..6D3716 cell rectangle rather
		// than the height-adjusted terrain bounds used by MarkForRedraw.
		const CoordStruct coords { at.X * 256 + 128, at.Y * 256 + 128, 0 };
		const auto point = TacticalClass::CoordsToScreen(coords) - TacticalClass::Instance->TacticalPos;
		const int x = point.X - 30, y = point.Y - 15;
		if (x < view.Width && x + 60 > 0 && y < view.Height && y + 30 > 0)
		{
			left = std::min(left, std::max(x, 0));
			top = std::min(top, std::max(y, 0));
			right = std::max(right, std::min(x + 60, view.Width));
			bottom = std::max(bottom, std::min(y + 30, view.Height));
		}
		++repainted;
	}
	const bool maskDirty = right > left && bottom > top;
	if (maskDirty)
	{
		// Native 6D380C tests the dirty region's +10 flag. With false (as in
		// Cell::MarkForRedraw), it skips BOTH the A-buffer reset and 6D71E0
		// DrawShroud. A geometric repaint alone leaves stale full-black mask
		// cells behind. One bounded region avoids the 799-cell incremental list
		// limit and clears/rebuilds the mask through the native draw pipeline.
		TacticalClass::Instance->RegisterDirtyArea({ left, top, right - left, bottom - top }, true);
	}
	if (Reports < 24 && repainted)
	{
		++Reports;
		Debug::Log("[SightEdges] revision=2 phase=flush pid=%lu tick=%lu frame=%d queued=%u shroud=%u fog=%u repainted=%u native-visible=%d mask-dirty=%d mask-width=%d mask-height=%d\n",
			GetCurrentProcessId(), GetTickCount(), Unsorted::CurrentFrame,
			unsigned(Pending.size()), shroudChanges, fogChanges, repainted,
			visibleCells, int(maskDirty), maskDirty ? right - left : 0, maskDirty ? bottom - top : 0);
	}
	Pending.clear();
}

void SightEdges::Clear()
{
	Pending.clear();
	Queued.reset();
	Reports = 0;
	CaptureReports = 0;
}

void SightEdges::ReportConfiguration()
{
	Debug::Log("[SightEdges] revision=3 state=ready backend=native-final-edges-mask capture-local=1 pid=%lu tick=%lu\n",
		GetCurrentProcessId(), GetTickCount());
}

// BuildingClass::Captured has already run UpdateSight. Change only the
// argument to the native redraw call. Zero still wakes tactical rendering.
DEFINE_HOOK(0x448D90, BuildingClass_Captured_LocalRedraw, 0x5)
{
	auto* building = R->ESI<BuildingClass*>();
	auto* tactical = TacticalClass::Instance;
	if (!Unsorted::ScenarioStarted || !tactical || !building->IsOnMap || building->InLimbo
		|| building->Owner != HouseClass::CurrentPlayer || MapClass::Instance.Bitfield
		|| tactical->TacticalPos != tactical->LastTacticalPos
		|| tactical->VisibleCellCount >= 799 || Pending.size() >= 799)
		return 0;

	const auto* type = building->Type;
	// These buildings can change visibility or linked object art outside the
	// building's own bounds during capture. Keep their tactical redraw.
	if (type->SpySat || type->GapGenerator || type->CloakGenerator || type->ConstructionYard
		|| type->LaserFencePost || type->WeaponsFactory || building->BunkerLinkedItem)
		return 0;

	RectangleStruct bounds {};
	building->GetRenderDimensions(&bounds);
	if (bounds.Width <= 0 || bounds.Height <= 0)
		return 0;

	// The owner's art uses the building's native render rectangle. The reveal
	// callbacks queue changed cells and their shroud/fog edges for Flush().
	tactical->RegisterDirtyArea(bounds, true);
	R->Stack<unsigned>(0x0, 0u);
	if (CaptureReports < 24)
	{
		++CaptureReports;
		Debug::Log("[SightEdges] revision=3 phase=capture-local building=%u queued=%u bounds=%d,%d,%d,%d frame=%d pid=%lu tick=%lu\n",
			building->UniqueID, unsigned(Pending.size()), bounds.X, bounds.Y, bounds.Width, bounds.Height,
			Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
	}
	return 0;
}
