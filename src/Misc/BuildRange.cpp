// BuildRange.Fill ported from IronShock/Phobos-Global-Crisis.
// Reference: 40052229e48e68a80808ab736f37293b30a6ee86 (GPL-3.0).
// Keep native placement queries; local optimizations are documented in
// integration/build-range/README.md.
#include "BuildRange.h"
#include <Ext/BuildingType/Body.h>
#include <Ext/Rules/Body.h>
#include <Ext/Scenario/Body.h>
#include <Ext/Techno/Body.h>
#include <Misc/ConstructionPlacement.h>
#include <TacticalClass.h>
#include <DisplayClass.h>
#include <CellClass.h>
#include <MapClass.h>
#include <BuildingClass.h>
#include <HouseClass.h>
#include <ScenarioClass.h>
#include <Surface.h>
#include <Drawing.h>
#include <Unsorted.h>
#include <Utilities/Debug.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace
{
	enum class BuildRangeCellType : BYTE
	{
		None = 0,
		Legal = 1,
		Blocked = 2,
		Occupied = 3
	};

	struct BuildRangeEdge
	{
		CellStruct A;
		CellStruct B;
		int Z = 0;
	};

	struct BuildRangeCellEdges
	{
		BuildRangeEdge Edges[4] {};
		BYTE Count = 0;
	};

	struct BuildRangeData
	{
		int MinX = 0;
		int MinY = 0;
		int Width = 0;
		int Height = 0;
		std::vector<BuildRangeCellType> Cells;
		std::vector<int> Heights;
		std::vector<BuildRangeEdge> Edges;
		std::vector<BuildRangeCellEdges> CellEdges;
		std::vector<BYTE> HoleMask;
		std::vector<int> ChangedCells;
	};

	struct BuildRangeCandidate
	{
		size_t Variant = 0;
		CellStruct Anchor;
		bool Valid = false;
	};

	struct BuildRangeCellSnapshot
	{
		bool Exists = false;
		bool Visible = false;
		int IsoTileTypeIndex = -1;
		int OverlayTypeIndex = -1;
		int SmudgeTypeIndex = -1;
		int WallOwnerIndex = -1;
		int InfantryOwnerIndex = -1;
		int AltInfantryOwnerIndex = -1;
		int LandType = 0;
		int Level = 0;
		BYTE SlopeIndex = 0;
		BYTE OverlayData = 0;
		BYTE SmudgeData = 0;
		BYTE Height = 0;
		BYTE BlockedNeighbours = 0;
		DWORD Passability = 0;
		DWORD OccupationFlags = 0;
		DWORD AltOccupationFlags = 0;
		DWORD Flags = 0;
		DWORD AltFlags = 0;
		DWORD BaseSpacerOfHouses = 0;
		DWORD GapsCoveringThisCell = 0;
		ObjectClass* FirstObject = nullptr;
		ObjectClass* AltObject = nullptr;
		FootClass* Jumpjet = nullptr;
		BuildingTypeClass* Rubble = nullptr;
		CellClass* BridgeOwnerCell = nullptr;

		bool operator==(const BuildRangeCellSnapshot& other) const
		{
			return Exists == other.Exists && Visible == other.Visible
				&& IsoTileTypeIndex == other.IsoTileTypeIndex
				&& OverlayTypeIndex == other.OverlayTypeIndex
				&& SmudgeTypeIndex == other.SmudgeTypeIndex
				&& WallOwnerIndex == other.WallOwnerIndex
				&& InfantryOwnerIndex == other.InfantryOwnerIndex
				&& AltInfantryOwnerIndex == other.AltInfantryOwnerIndex
				&& LandType == other.LandType
				&& Level == other.Level
				&& SlopeIndex == other.SlopeIndex
				&& OverlayData == other.OverlayData
				&& SmudgeData == other.SmudgeData
				&& Height == other.Height
				&& BlockedNeighbours == other.BlockedNeighbours
				&& Passability == other.Passability
				&& OccupationFlags == other.OccupationFlags
				&& AltOccupationFlags == other.AltOccupationFlags
				&& Flags == other.Flags
				&& AltFlags == other.AltFlags
				&& BaseSpacerOfHouses == other.BaseSpacerOfHouses
				&& GapsCoveringThisCell == other.GapsCoveringThisCell
				&& FirstObject == other.FirstObject
				&& AltObject == other.AltObject
				&& Jumpjet == other.Jumpjet
				&& Rubble == other.Rubble
				&& BridgeOwnerCell == other.BridgeOwnerCell;
		}

		bool operator!=(const BuildRangeCellSnapshot& other) const
		{
			return !(*this == other);
		}
	};

	struct BuildRangeVariant
	{
		BuildingTypeClass* Type = nullptr;
		std::vector<CellStruct> Foundation;
		std::vector<CellStruct> FoundationData;
		CellStruct CenterOffset {};
		std::vector<BYTE> Blocked;
	};

	struct BuildRangeStatic
	{
		int MinX = 0;
		int MinY = 0;
		int Width = 0;
		int Height = 0;
		std::vector<BYTE> Range;
		std::vector<BYTE> Red;
		std::vector<std::uint32_t> LegalCount;
		std::vector<BuildRangeVariant> Variants;
		size_t LandVariant = 0, WaterVariant = 0;
		std::vector<BuildRangeCandidate> Candidates;
		std::vector<std::vector<std::uint32_t>> CellCandidates;
		std::vector<BuildRangeCellSnapshot> Snapshots;
	};

	struct BuildRangeJob
	{
		BuildRangeStatic Static;
		BuildRangeData Data;
		size_t Cursor = 0;
		int Stage = 0;
		bool Pending = false;
		DWORD Started = 0;
		unsigned Slices = 0;
		unsigned MaxSliceUs = 0;
	};

	struct BuildRangeFillRect
	{
		int X;
		int Y;
		int Width;
		int Height;
		BYTE Type;
	};

	struct BuildRangeFillCache
	{
		std::vector<BuildRangeFillRect> Rects;
		std::vector<BYTE> Mask;
		int MaskWidth = 0;
		int MaskHeight = 0;
		unsigned int Revision = 0;
		Point2D TacticalPos {};
		RectangleStruct View {};
		bool Valid = false;
	};

	struct BuildRangeScreenEdge
	{
		Point2D A;
		Point2D B;
	};

	struct BuildRangeOutlineCache
	{
		std::vector<BuildRangeScreenEdge> Edges;
		unsigned int Revision = 0;
		Point2D TacticalPos {};
		RectangleStruct View {};
		bool Valid = false;
	};

	struct BuildRangeLutCache
	{
		// 32 + 64 + 32 channel entries per colour, rather than a full
		// 65536-pixel table (including an unused fourth colour).
		WORD Red[3][32] {};
		WORD Green[3][64] {};
		WORD Blue[3][32] {};
		ColorStruct Colors[4] {};
		int Opacity = -1;
		bool Valid = false;
	};

	BuildRangeJob PendingBuildRange;
	BuildRangeData CachedBuildRangeData;
	BuildRangeStatic CachedBuildRangeStatic;
	BuildingTypeClass* CachedBuildRangeType = nullptr;
	HouseClass* CachedBuildRangeOwner = nullptr;
	unsigned int CachedBuildRangeFrame = 0;
	unsigned CachedBuildRangePolicy = 0;
	Point2D CachedBuildRangeWindowPos {};
	RectangleStruct CachedBuildRangeWindowView {};
	std::uint64_t CachedBuildRangeBaseSignature = 0;
	std::uint64_t CachedBuildRangeFoundationHash = 0;
	unsigned int CachedBuildRangeRevision = 0;
	unsigned int CachedBuildRangeEdgeRevision = 0;
	BuildRangeFillCache CachedBuildRangeFill;
	BuildRangeOutlineCache CachedBuildRangeOutline;
	BuildRangeLutCache CachedBuildRangeLut;

	bool IsFoundationSentinel(const CellStruct& cell)
	{
		return cell.X == 0x7FFF && cell.Y == 0x7FFF;
	}

	void MergeBuildRangeEdges(std::vector<BuildRangeEdge>& edges)
	{
		struct Segment
		{
			int Line;
			int Start;
			int End;
			int Z;
			bool Vertical;
		};

		std::vector<Segment> segments;
		segments.reserve(edges.size());

		for (auto const& edge : edges)
		{
			if (edge.A.Y == edge.B.Y)
			{
				segments.push_back({
					edge.A.Y,
					std::min(edge.A.X, edge.B.X),
					std::max(edge.A.X, edge.B.X),
					edge.Z,
					false
				});
			}
			else if (edge.A.X == edge.B.X)
			{
				segments.push_back({
					edge.A.X,
					std::min(edge.A.Y, edge.B.Y),
					std::max(edge.A.Y, edge.B.Y),
					edge.Z,
					true
				});
			}
		}

		std::sort(segments.begin(), segments.end(), [](const Segment& a, const Segment& b)
		{
			if (a.Vertical != b.Vertical)
				return a.Vertical < b.Vertical;

			if (a.Line != b.Line)
				return a.Line < b.Line;

			if (a.Z != b.Z)
				return a.Z < b.Z;

			return a.Start < b.Start;
		});

		edges.clear();

		for (auto const& segment : segments)
		{
			if (!edges.empty())
			{
				auto& last = edges.back();
				const bool sameVertical = last.A.X == last.B.X;

				if (sameVertical == segment.Vertical)
				{
					const int lastLine = sameVertical ? last.A.X : last.A.Y;
					const int lastStart = sameVertical
						? std::min(last.A.Y, last.B.Y)
						: std::min(last.A.X, last.B.X);
					const int lastEnd = sameVertical
						? std::max(last.A.Y, last.B.Y)
						: std::max(last.A.X, last.B.X);

					if (lastLine == segment.Line && last.Z == segment.Z
						&& segment.Start <= lastEnd)
					{
						if (sameVertical)
						{
							last.A.Y = static_cast<short>(lastStart);
							last.B.Y = static_cast<short>(std::max(lastEnd, segment.End));
						}
						else
						{
							last.A.X = static_cast<short>(lastStart);
							last.B.X = static_cast<short>(std::max(lastEnd, segment.End));
						}

						continue;
					}
				}
			}

			BuildRangeEdge edge {};

			if (segment.Vertical)
			{
				edge.A = { static_cast<short>(segment.Line), static_cast<short>(segment.Start) };
				edge.B = { static_cast<short>(segment.Line), static_cast<short>(segment.End) };
			}
			else
			{
				edge.A = { static_cast<short>(segment.Start), static_cast<short>(segment.Line) };
				edge.B = { static_cast<short>(segment.End), static_cast<short>(segment.Line) };
			}

			edge.Z = segment.Z;
			edges.push_back(edge);
		}
	}

	static int BuildRangeIndex(const BuildRangeData& data, int x, int y)
	{
		return (y - data.MinY) * data.Width + (x - data.MinX);
	}

	static int BuildRangeIndex(const BuildRangeStatic& data, int x, int y)
	{
		return (y - data.MinY) * data.Width + (x - data.MinX);
	}

	void RebuildBuildRangeEdges(BuildRangeData& result);

	static bool IsBuildRangeCellBlocked(
		CellClass* pCell,
		BuildingTypeClass* pType,
		HouseClass* pOwner)
	{
		if (!pCell)
			return true;

		// Use the engine's cell-level rule for every building type. The old
		// hand-written naval shortcut omitted constraints such as WaterBound,
		// foundation placement, bridges and shoreline rules, which made some
		// actually invalid cells appear as legal range.
		const SpeedType buildSpeed = pType->SpeedType;
		return !pCell->CanThisExistHere(buildSpeed, pType, pOwner);
	}

	static BuildRangeCellSnapshot CaptureBuildRangeCellSnapshot(CellClass* pCell)
	{
		BuildRangeCellSnapshot snapshot;

		if (!pCell)
			return snapshot;

		snapshot.Exists = true;
		// Match the native placement shroud query. Foggedness is a rendered
		// fog-edge frame, not the engine's permission to place on this cell.
		snapshot.Visible = !pCell->IsShrouded();
		snapshot.IsoTileTypeIndex = pCell->IsoTileTypeIndex;
		snapshot.OverlayTypeIndex = pCell->OverlayTypeIndex;
		snapshot.SmudgeTypeIndex = pCell->SmudgeTypeIndex;
		snapshot.WallOwnerIndex = pCell->WallOwnerIndex;
		snapshot.InfantryOwnerIndex = pCell->InfantryOwnerIndex;
		snapshot.AltInfantryOwnerIndex = pCell->AltInfantryOwnerIndex;
		snapshot.LandType = static_cast<int>(pCell->LandType);
		snapshot.Level = static_cast<int>(pCell->Level);
		snapshot.SlopeIndex = pCell->SlopeIndex;
		snapshot.OverlayData = pCell->OverlayData;
		snapshot.SmudgeData = pCell->SmudgeData;
		snapshot.Height = static_cast<BYTE>(pCell->Height);
		snapshot.BlockedNeighbours = pCell->BlockedNeighbours;
		snapshot.Passability = static_cast<DWORD>(pCell->Passability);
		snapshot.OccupationFlags = pCell->OccupationFlags;
		snapshot.AltOccupationFlags = pCell->AltOccupationFlags;
		snapshot.Flags = static_cast<DWORD>(pCell->Flags);
		snapshot.AltFlags = static_cast<DWORD>(pCell->AltFlags);
		snapshot.BaseSpacerOfHouses = pCell->BaseSpacerOfHouses;
		snapshot.GapsCoveringThisCell = pCell->GapsCoveringThisCell;
		snapshot.FirstObject = pCell->FirstObject;
		snapshot.AltObject = pCell->AltObject;
		snapshot.Jumpjet = pCell->Jumpjet;
		snapshot.Rubble = pCell->Rubble;
		snapshot.BridgeOwnerCell = pCell->BridgeOwnerCell;

		return snapshot;
	}

	static BuildRangeCellType GetBuildRangeDisplayType(
		bool range,
		bool red,
		std::uint32_t legalCount,
		bool disableRed,
		bool disableYellow)
	{
		if (!range)
			return BuildRangeCellType::None;
		if (disableRed)
			return range ? BuildRangeCellType::Legal : BuildRangeCellType::None;

		if (red)
			return BuildRangeCellType::Occupied;

		if (legalCount > 0)
			return BuildRangeCellType::Legal;

		if (!range)
			return BuildRangeCellType::None;

		return disableYellow
			? BuildRangeCellType::Occupied
			: BuildRangeCellType::Blocked;
	}

	static bool ValidateBuildRangeCandidate(
		BuildingTypeClass* pType,
		HouseClass* pOwner,
		const CellStruct& anchor,
		const std::vector<CellStruct>& foundation)
	{
		// Reject candidates with a blocked foundation cell before paying for
		// the full engine placement check. This is the common case when a unit
		// or building moves into one cell of the foundation.
		for (auto const& offset : foundation)
		{
			const CellStruct cell {
				static_cast<short>(anchor.X + offset.X),
				static_cast<short>(anchor.Y + offset.Y)
			};

			if (!MapClass::Instance.CellExists(cell)
				|| IsBuildRangeCellBlocked(
					MapClass::Instance.TryGetCellAt(cell), pType, pOwner))
			{
				return false;
			}
		}

		CellStruct candidate = anchor;
		return pType->CanPlaceHere(&candidate, pOwner);
	}

	static std::uint64_t HashBuildRangeFoundation(const CellStruct* pData)
	{
		std::uint64_t hash = 1469598103934665603ull;
		auto mix = [&hash](std::uint64_t value)
		{
			hash ^= value;
			hash *= 1099511628211ull;
		};

		if (pData)
		{
			for (; !IsFoundationSentinel(*pData); ++pData)
			{
				mix(static_cast<std::uint64_t>(static_cast<std::uint16_t>(pData->X)));
				mix(static_cast<std::uint64_t>(static_cast<std::uint16_t>(pData->Y)));
			}
		}

		mix(0x7FFFull);
		mix(0x7FFFull);

		return hash;
	}

	template<typename F>
	void ForEachRangeBuilding(HouseClass* owner, F visit)
	{
		for (auto* house : HouseClass::Array)
		{
			if (house != owner && !(RulesClass::Instance->BuildOffAlly && house->IsAlliedWith(owner)))
				continue;
			for (auto* building : house->Buildings)
				if (building && !building->InLimbo && building->Type)
					visit(building);
		}
	}

	static std::uint64_t HashBuildRangeBaseSignature(HouseClass* owner, unsigned policy)
	{
		std::uint64_t hash = 1469598103934665603ull;
		auto mix = [&](std::uint64_t value) { hash = (hash ^ value) * 1099511628211ull; };
		const auto& bounds = MapClass::Instance.MapRect;
		mix(bounds.X); mix(bounds.Y); mix(bounds.Width); mix(bounds.Height); mix(MapClass::Instance.MaxLevel);
		if (policy & 2) return hash;
		ForEachRangeBuilding(owner, [&](BuildingClass* building)
		{
			const auto at = building->GetMapCoords();
			mix(building->UniqueID); mix(at.X); mix(at.Y);
			mix(reinterpret_cast<std::uintptr_t>(building->Type));
			mix(building->Owner->ArrayIndex); mix(building->Type->Adjacent);
			mix(static_cast<unsigned>(building->CurrentMission));
		});
		if (RulesExt::Global()->CheckExtraBaseNormal)
			for (auto* extra : ScenarioExt::Global()->BaseNormalTechnos)
			{
				auto* unit = extra->OwnerObject();
				if (!unit || (unit->Owner != owner && !(RulesClass::Instance->BuildOffAlly && unit->Owner->IsAlliedWith(owner))))
					continue;
				const auto at = unit->GetMapCoords();
				mix(unit->UniqueID); mix(at.X); mix(at.Y); mix(TechnoExt::IsActive(unit));
			}
		return hash;
	}

	// Invert the native isometric projection over the viewport and native map
	// elevation range. Include foundations and shore dependencies outside the
	// viewport so clipping the work cannot remove visible legal coverage.
	void UnlimitedRangeBounds(int& minX, int& minY, int& maxX, int& maxY, int margin)
	{
		const auto view = DSurface::ViewBounds;
		const auto pos = TacticalClass::Instance->TacticalPos;
		const int maxZ = (std::max(0, MapClass::Instance.MaxLevel) + 1) * Unsorted::LevelHeight + CellClass::BridgeHeight;
		const int dz = TacticalClass::AdjustForZ(maxZ);
		minX = minY = std::numeric_limits<int>::max();
		maxX = maxY = std::numeric_limits<int>::min();
		for (int z : { 0, dz })
			for (int x : { view.X, view.X + view.Width })
				for (int y : { view.Y, view.Y + view.Height })
				{
					const double px = double(x + pos.X) / Unsorted::CellWidthInPixels;
					const double py = double(y + pos.Y + z) / Unsorted::CellHeightInPixels;
					const int cx = static_cast<int>(std::floor(py + px));
					const int cy = static_cast<int>(std::floor(py - px));
					minX = std::min(minX, cx); maxX = std::max(maxX, cx);
					minY = std::min(minY, cy); maxY = std::max(maxY, cy);
				}
		minX = std::max(0, minX - margin); minY = std::max(0, minY - margin);
		maxX = std::min(511, maxX + margin); maxY = std::min(511, maxY + margin);
	}

	// Select both terrain forms for the current orientation. A missing list
	// inherits the main, just like the placement cursor.
	std::vector<BuildingTypeClass*> RangeForms(BuildingTypeClass* main, size_t direction)
	{
		auto* ext = BuildingTypeExt::Fetch(main);
		auto land = ext->PlaceBuilding_Extra ? ext->GetAnotherPlacingType(direction, false) : nullptr;
		auto water = ext->PlaceBuilding_Extra ? ext->GetAnotherPlacingType(direction, true) : nullptr;
		return { land ? land : main, water ? water : main };
	}

	size_t RangeVariantAt(const BuildRangeStatic& data, CellStruct center)
	{
		auto* cell = MapClass::Instance.TryGetCellAt(center);
		return cell && cell->LandType == LandType::Water ? data.WaterVariant : data.LandVariant;
	}

	bool CandidateTerrainMatches(const BuildRangeStatic& data, const BuildRangeCandidate& candidate)
	{
		return candidate.Variant == RangeVariantAt(data,
			candidate.Anchor + data.Variants[candidate.Variant].CenterOffset);
	}

	void BeginBuildRange(BuildingTypeClass* main, HouseClass* owner, size_t direction)
	{
		PendingBuildRange = {};
		auto& job = PendingBuildRange;
		auto& result = job.Data;
		auto& data = job.Static;
		job.Pending = true;
		job.Started = GetTickCount();
		const auto forms = RangeForms(main, direction);
		for (size_t i = 0; i < forms.size(); ++i)
		{
			if (i && forms[i] == forms[0])
				continue;
			BuildRangeVariant variant;
			variant.Type = forms[i];
			const auto* cells = forms[i]->GetFoundationData(true);
			if (!cells) continue;
			for (; !IsFoundationSentinel(*cells); ++cells)
				variant.Foundation.push_back(*cells);
			if (variant.Foundation.empty()) continue;
			variant.FoundationData = variant.Foundation;
			variant.FoundationData.push_back({0x7FFF, 0x7FFF});
			// Same native bounds query and integer centering as 4A8BF0.
			const auto size = DisplayClass::Instance.FoundationBoundsSize(variant.FoundationData.data());
			variant.CenterOffset = { static_cast<short>((size.X - 1) / 2), static_cast<short>((size.Y - 1) / 2) };
			data.Variants.push_back(std::move(variant));
		}
		if (data.Variants.empty()) { job.Pending = false; return; }
		data.WaterVariant = data.Variants.size() - 1;
		int margin = 2;
		int minX = 512, minY = 512, maxX = -1, maxY = -1;
		for (const auto& variant : data.Variants)
		{
			auto* type = variant.Type;
			const auto policy = ConstructionPlacement::Policy(owner, type);
			const int width = std::max(1, int(type->GetFoundationWidth()));
			const int height = std::max(1, int(type->GetFoundationHeight(false)));
			margin = std::max(margin, width + height + 2);
			if (policy & 2) { minX = minY = 0; maxX = maxY = 511; continue; }
			auto addBounds = [&](CellStruct at, int w, int h, int radius)
			{
				const auto pad = static_cast<long long>(std::max(0, radius)) + width + height + w + h + 2;
				minX = std::min(minX, int(std::max(0ll, at.X - pad)));
				minY = std::min(minY, int(std::max(0ll, at.Y - pad)));
				maxX = std::max(maxX, int(std::min(511ll, at.X + w + pad)));
				maxY = std::max(maxY, int(std::min(511ll, at.Y + h + pad)));
			};
			ForEachRangeBuilding(owner, [&](BuildingClass* building)
			{
				static unsigned auditCount = 0;
				if (auditCount < 64)
				{
					++auditCount;
					const auto at = building->GetMapCoords();
					Debug::Log("[ConstructionRange] revision=3 phase=provider-input pid=%lu tick=%lu owner=%d side=%d policy=%u target=%s provider=%s uid=%u at=%d,%d adjacent=%d base-normal=%d\n",
						GetCurrentProcessId(), GetTickCount(), owner->ArrayIndex, owner->SideIndex, policy,
						type->ID, building->Type->ID, building->UniqueID, at.X, at.Y,
						building->Type->Adjacent, building->Type->BaseNormal);
				}
				// Match ConstructionProviderProximity: disabled providers add no
				// work bounds either. Ordinary target-based Adjacent is unchanged.
				if ((policy & 1) && static_cast<long long>(building->Type->Adjacent) + 1 <= 0)
					return;
				addBounds(building->GetMapCoords(), building->Type->GetFoundationWidth(),
					building->Type->GetFoundationHeight(false), policy & 1 ? building->Type->Adjacent : type->Adjacent);
			});
			if (RulesExt::Global()->CheckExtraBaseNormal)
				for (auto* extra : ScenarioExt::Global()->BaseNormalTechnos)
				{
					auto* unit = extra->OwnerObject();
					if (unit && (unit->Owner == owner || (RulesClass::Instance->BuildOffAlly && unit->Owner->IsAlliedWith(owner))))
						addBounds(unit->GetMapCoords(), 1, 1, type->Adjacent);
				}
		}
		// Clip computation, not the displayed range. The halo includes every
		// foundation that can cover a visible cell, plus shore dependencies.
		int vx, vy, ex, ey;
		UnlimitedRangeBounds(vx, vy, ex, ey, margin);
		minX = std::max(minX, vx); minY = std::max(minY, vy);
		maxX = std::min(maxX, ex); maxY = std::min(maxY, ey);
		if (minX > maxX || minY > maxY) { job.Pending = false; return; }
		result.MinX = data.MinX = minX; result.MinY = data.MinY = minY;
		result.Width = data.Width = maxX - minX + 1;
		result.Height = data.Height = maxY - minY + 1;
		const size_t count = size_t(result.Width) * result.Height;
		data.Range.assign(count, 0); data.Red.assign(count, 0);
		data.LegalCount.assign(count, 0); data.CellCandidates.resize(count); data.Snapshots.resize(count);
		for (auto& variant : data.Variants) variant.Blocked.assign(count, 1);
		result.Cells.assign(count, BuildRangeCellType::None); result.Heights.assign(count, 0);
	}

	bool ContinueBuildRange(HouseClass* owner)
	{
		auto& job = PendingBuildRange;
		if (!job.Pending) return true;
		auto& data = job.Static;
		auto& result = job.Data;
		const size_t count = result.Cells.size();
		LARGE_INTEGER start, now;
		static const LONGLONG frequency = [] { LARGE_INTEGER value; QueryPerformanceFrequency(&value); return value.QuadPart; }();
		QueryPerformanceCounter(&start);
		++job.Slices;
		auto recordSlice = [&] {
			QueryPerformanceCounter(&now);
			job.MaxSliceUs = std::max(job.MaxSliceUs,
				static_cast<unsigned>((now.QuadPart - start.QuadPart) * 1000000 / frequency));
		};
		auto inside = [&](CellStruct at) { return at.X >= data.MinX && at.Y >= data.MinY
			&& at.X < data.MinX + data.Width && at.Y < data.MinY + data.Height; };
		do
		{
			const size_t index = job.Cursor % count;
			const CellStruct at { short(data.MinX + index % data.Width), short(data.MinY + index / data.Width) };
			if (job.Stage == 0)
			{
				auto* cell = MapClass::Instance.TryGetCellAt(at);
				data.Snapshots[index] = CaptureBuildRangeCellSnapshot(cell);
				if (cell) result.Heights[index] = cell->GetCellCoords().Z;
				for (auto& variant : data.Variants)
					variant.Blocked[index] = IsBuildRangeCellBlocked(cell, variant.Type, owner);
				data.Red[index] = data.Variants[RangeVariantAt(data, at)].Blocked[index];
				if (++job.Cursor == count) { job.Cursor = 0; ++job.Stage; }
			}
			else if (job.Stage == 1)
			{
				bool range = MapClass::Instance.CellExists(at);
				for (const auto& variant : data.Variants)
				{
					CellStruct single[] = {{0, 0}, {0x7FFF, 0x7FFF}};
					auto anchor = at;
					if (range && !DisplayClass::Instance.PassesProximityCheck(variant.Type, owner->ArrayIndex, single, &anchor)) range = false;
				}
				data.Range[index] = range;
				if (++job.Cursor == count) { job.Cursor = 0; ++job.Stage; }
			}
			else if (job.Stage == 2)
			{
				const size_t variantIndex = job.Cursor / count;
				auto& variant = data.Variants[variantIndex];
				const auto center = at + variant.CenterOffset;
				bool inBounds = true;
				for (const auto& offset : variant.Foundation)
					if (!inside(at + offset) || !MapClass::Instance.CellExists(at + offset)) { inBounds = false; break; }
				bool inRange = inBounds;
				for (auto& form : data.Variants)
				{
					auto anchor = center - form.CenterOffset;
					if (inRange && !DisplayClass::Instance.PassesProximityCheck(form.Type, owner->ArrayIndex, form.FoundationData.data(), &anchor)) inRange = false;
				}
				if (inRange)
				{
					BuildRangeCandidate candidate;
					candidate.Anchor = at; candidate.Variant = variantIndex;
					bool clear = CandidateTerrainMatches(data, candidate);
					for (const auto& offset : variant.Foundation)
						if (variant.Blocked[BuildRangeIndex(data, at.X + offset.X, at.Y + offset.Y)]) { clear = false; break; }
					auto anchor = at;
					candidate.Valid = clear && variant.Type->CanPlaceHere(&anchor, owner);
					const auto candidateIndex = static_cast<std::uint32_t>(data.Candidates.size());
					data.Candidates.push_back(candidate);
					for (const auto& offset : variant.Foundation)
					{
						const auto cell = at + offset;
						const int covered = BuildRangeIndex(data, cell.X, cell.Y);
						// Both forms passed the distance check at this center.
						data.Range[covered] = 1;
						if (candidate.Valid) ++data.LegalCount[covered];
						for (int dy = -1; dy <= 1; ++dy)
							for (int dx = -1; dx <= 1; ++dx)
							{
								const CellStruct neighbour { short(cell.X + dx), short(cell.Y + dy) };
								if (inside(neighbour)) data.CellCandidates[BuildRangeIndex(data, neighbour.X, neighbour.Y)].push_back(candidateIndex);
							}
					}
					// Selection uses the center cell, which can be outside an
					// irregular foundation. Track it as a dependency too.
					if (inside(center)) data.CellCandidates[BuildRangeIndex(data, center.X, center.Y)].push_back(candidateIndex);
				}
				if (++job.Cursor == count * data.Variants.size()) { job.Cursor = 0; ++job.Stage; }
			}
			else
			{
				const auto* rules = RulesExt::Global();
				result.Cells[index] = !data.Snapshots[index].Visible ? BuildRangeCellType::None : GetBuildRangeDisplayType(
					data.Range[index] != 0, data.Red[index] != 0, data.LegalCount[index], rules->BuildRange_DisableRed, rules->BuildRange_DisableYellow);
				// Avoid duplicate candidate notifications for overlapping 3x3 dependencies.
				auto& dependencies = data.CellCandidates[index];
				std::sort(dependencies.begin(), dependencies.end());
				dependencies.erase(std::unique(dependencies.begin(), dependencies.end()), dependencies.end());
				if (++job.Cursor == count)
				{
					RebuildBuildRangeEdges(result);
					recordSlice();
					job.Pending = false;
					return true;
				}
			}
			QueryPerformanceCounter(&now);
		} while (now.QuadPart - start.QuadPart < frequency / 500); // ~2 ms per rendered frame, between native queries.
		recordSlice();
		return false;
	}

	void RebuildBuildRangeEdges(BuildRangeData& result)
	{
		result.Edges.clear();

		const size_t cellCount = static_cast<size_t>(result.Width)
			* static_cast<size_t>(result.Height);
		result.CellEdges.assign(cellCount, {});
		result.HoleMask.assign(cellCount, 0);

		// The white outline follows the green legal set. Non-green cells that
		// are enclosed by the green set are holes: their inner edges are not
		// part of the outer contour and are deliberately not drawn.
		const int holeWidth = result.Width + 2;
		const int holeHeight = result.Height + 2;
		std::vector<BYTE> exterior(static_cast<size_t>(holeWidth) * holeHeight, 0);
		std::vector<int> queue;
		queue.reserve(static_cast<size_t>(holeWidth) * holeHeight);

		auto isGreen = [&](int x, int y)
		{
			if (x < result.MinX || x >= result.MinX + result.Width
				|| y < result.MinY || y >= result.MinY + result.Height)
			{
				return false;
			}

			const int index = BuildRangeIndex(result, x, y);
			return result.Cells[index] == BuildRangeCellType::Legal;
		};

		auto pushExterior = [&](int hx, int hy)
		{
			if (hx < 0 || hx >= holeWidth || hy < 0 || hy >= holeHeight)
				return;

			const int x = result.MinX + hx - 1;
			const int y = result.MinY + hy - 1;

			if (isGreen(x, y))
				return;

			const int index = hy * holeWidth + hx;

			if (exterior[index])
				return;

			exterior[index] = 1;
			queue.push_back(index);
		};

		for (int x = 0; x < holeWidth; ++x)
		{
			pushExterior(x, 0);
			pushExterior(x, holeHeight - 1);
		}

		for (int y = 0; y < holeHeight; ++y)
		{
			pushExterior(0, y);
			pushExterior(holeWidth - 1, y);
		}

		for (size_t i = 0; i < queue.size(); ++i)
		{
			const int index = queue[i];
			const int hx = index % holeWidth;
			const int hy = index / holeWidth;

			pushExterior(hx - 1, hy);
			pushExterior(hx + 1, hy);
			pushExterior(hx, hy - 1);
			pushExterior(hx, hy + 1);
		}

		auto isHole = [&](int x, int y)
		{
			if (x < result.MinX || x >= result.MinX + result.Width
				|| y < result.MinY || y >= result.MinY + result.Height)
			{
				return false;
			}

			const int index = BuildRangeIndex(result, x, y);

			if (result.Cells[index] == BuildRangeCellType::Legal)
				return false;

			return !exterior[(y - result.MinY + 1) * holeWidth + (x - result.MinX + 1)];
		};

		auto isColoredNonGreen = [&](int x, int y)
		{
			if (x < result.MinX || x >= result.MinX + result.Width
				|| y < result.MinY || y >= result.MinY + result.Height)
			{
				return false;
			}

			const auto value = result.Cells[BuildRangeIndex(result, x, y)];

			return value == BuildRangeCellType::Blocked
				|| value == BuildRangeCellType::Occupied;
		};

		for (int y = result.MinY; y < result.MinY + result.Height; ++y)
		{
			for (int x = result.MinX; x < result.MinX + result.Width; ++x)
			{
				if (isHole(x, y))
					result.HoleMask[BuildRangeIndex(result, x, y)] = 1;
			}
		}

		static constexpr CellStruct neighbours[] = {
			{ 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 }
		};

		auto addEdge = [&](int x, int y, const BuildRangeEdge& edge)
		{
			result.Edges.push_back(edge);

			auto& cellEdges = result.CellEdges[BuildRangeIndex(result, x, y)];

			if (cellEdges.Count < 4)
				cellEdges.Edges[cellEdges.Count++] = edge;
		};

		for (int y = result.MinY; y < result.MinY + result.Height; ++y)
		{
			for (int x = result.MinX; x < result.MinX + result.Width; ++x)
			{
				if (!isGreen(x, y))
					continue;

				const int cellZ = result.Heights[BuildRangeIndex(result, x, y)];

				for (auto const& offset : neighbours)
				{
					const int nx = x + offset.X;
					const int ny = y + offset.Y;

					if (isGreen(nx, ny))
						continue;

					// Keep the outer contour and draw the colour boundaries
					// between green and red/yellow. Edges around empty enclosed
					// holes remain hidden.
					if (!isColoredNonGreen(nx, ny) && isHole(nx, ny))
						continue;

					BuildRangeEdge edge {};

					if (offset.Y < 0)
					{
						edge.A = { static_cast<short>(x), static_cast<short>(y) };
						edge.B = { static_cast<short>(x + 1), static_cast<short>(y) };
					}
					else if (offset.X > 0)
					{
						edge.A = { static_cast<short>(x + 1), static_cast<short>(y) };
						edge.B = { static_cast<short>(x + 1), static_cast<short>(y + 1) };
					}
					else if (offset.Y > 0)
					{
						edge.A = { static_cast<short>(x), static_cast<short>(y + 1) };
						edge.B = { static_cast<short>(x + 1), static_cast<short>(y + 1) };
					}
					else
					{
						edge.A = { static_cast<short>(x), static_cast<short>(y) };
						edge.B = { static_cast<short>(x), static_cast<short>(y + 1) };
					}

					edge.Z = cellZ;
					addEdge(x, y, edge);
				}
			}
		}

		MergeBuildRangeEdges(result.Edges);
	}

	static void RebuildBuildRangeCellEdges(BuildRangeData& result, int x, int y)
	{
		if (x < result.MinX || x >= result.MinX + result.Width
			|| y < result.MinY || y >= result.MinY + result.Height)
		{
			return;
		}

		const int index = BuildRangeIndex(result, x, y);
		auto& cellEdges = result.CellEdges[index];
		cellEdges.Count = 0;

		if (result.Cells[index] != BuildRangeCellType::Legal)
			return;

		auto isGreen = [&](int nx, int ny)
		{
			if (nx < result.MinX || nx >= result.MinX + result.Width
				|| ny < result.MinY || ny >= result.MinY + result.Height)
			{
				return false;
			}

			return result.Cells[BuildRangeIndex(result, nx, ny)]
				== BuildRangeCellType::Legal;
		};

		auto isColoredNonGreen = [&](int nx, int ny)
		{
			if (nx < result.MinX || nx >= result.MinX + result.Width
				|| ny < result.MinY || ny >= result.MinY + result.Height)
			{
				return false;
			}

			const auto value = result.Cells[BuildRangeIndex(result, nx, ny)];
			return value == BuildRangeCellType::Blocked
				|| value == BuildRangeCellType::Occupied;
		};

		auto isHole = [&](int nx, int ny)
		{
			if (nx < result.MinX || nx >= result.MinX + result.Width
				|| ny < result.MinY || ny >= result.MinY + result.Height)
			{
				return false;
			}

			return result.HoleMask[BuildRangeIndex(result, nx, ny)] != 0;
		};

		static constexpr CellStruct neighbours[] = {
			{ 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 }
		};

		const int cellZ = result.Heights[index];

		for (auto const& offset : neighbours)
		{
			const int nx = x + offset.X;
			const int ny = y + offset.Y;

			if (isGreen(nx, ny))
				continue;

			if (!isColoredNonGreen(nx, ny) && isHole(nx, ny))
				continue;

			BuildRangeEdge edge {};

			if (offset.Y < 0)
			{
				edge.A = { static_cast<short>(x), static_cast<short>(y) };
				edge.B = { static_cast<short>(x + 1), static_cast<short>(y) };
			}
			else if (offset.X > 0)
			{
				edge.A = { static_cast<short>(x + 1), static_cast<short>(y) };
				edge.B = { static_cast<short>(x + 1), static_cast<short>(y + 1) };
			}
			else if (offset.Y > 0)
			{
				edge.A = { static_cast<short>(x), static_cast<short>(y + 1) };
				edge.B = { static_cast<short>(x + 1), static_cast<short>(y + 1) };
			}
			else
			{
				edge.A = { static_cast<short>(x), static_cast<short>(y) };
				edge.B = { static_cast<short>(x), static_cast<short>(y + 1) };
			}

			edge.Z = cellZ;

			if (cellEdges.Count < 4)
				cellEdges.Edges[cellEdges.Count++] = edge;
		}
	}

	static void RebuildBuildRangeEdgesLocal(
		BuildRangeData& result,
		const std::vector<int>& dirtyCells)
	{
		const size_t cellCount = static_cast<size_t>(result.Width)
			* static_cast<size_t>(result.Height);

		if (result.CellEdges.size() != cellCount
			|| result.HoleMask.size() != cellCount
			|| dirtyCells.empty())
		{
			RebuildBuildRangeEdges(result);
			return;
		}

		std::vector<BYTE> dirty(cellCount, 0);

		for (auto const index : dirtyCells)
		{
			if (index < 0 || static_cast<size_t>(index) >= cellCount)
				continue;

			const int x = result.MinX + index % result.Width;
			const int y = result.MinY + index / result.Width;

			for (int dy = -1; dy <= 1; ++dy)
			{
				for (int dx = -1; dx <= 1; ++dx)
				{
					const int nx = x + dx;
					const int ny = y + dy;

					if (nx < result.MinX || nx >= result.MinX + result.Width
						|| ny < result.MinY || ny >= result.MinY + result.Height)
					{
						continue;
					}

					dirty[BuildRangeIndex(result, nx, ny)] = 1;
				}
			}
		}

		for (int y = result.MinY; y < result.MinY + result.Height; ++y)
		{
			for (int x = result.MinX; x < result.MinX + result.Width; ++x)
			{
				if (dirty[BuildRangeIndex(result, x, y)])
					RebuildBuildRangeCellEdges(result, x, y);
			}
		}

		result.Edges.clear();

		for (auto const& cellEdges : result.CellEdges)
		{
			for (BYTE i = 0; i < cellEdges.Count; ++i)
				result.Edges.push_back(cellEdges.Edges[i]);
		}

		MergeBuildRangeEdges(result.Edges);
	}

	bool RefreshBuildRangeData(
		BuildingTypeClass* pType,
		HouseClass* pOwner,
		BuildRangeStatic& rangeStatic,
		BuildRangeData& rangeData)
	{
		if (!pType || !pOwner
			|| rangeStatic.Width <= 0 || rangeStatic.Height <= 0)
		{
			return false;
		}

		const size_t cellCount = static_cast<size_t>(rangeStatic.Width)
			* static_cast<size_t>(rangeStatic.Height);

		if (rangeStatic.Range.size() != cellCount
			|| rangeStatic.Red.size() != cellCount
			|| rangeStatic.LegalCount.size() != cellCount
			|| rangeStatic.Snapshots.size() != cellCount
			|| rangeData.Cells.size() != cellCount
			|| rangeData.Heights.size() != cellCount)
		{
			return false;
		}

		std::vector<BYTE> cellChanged(cellCount, 0);
		std::vector<BYTE> candidateDirty(rangeStatic.Candidates.size(), 0);
		std::vector<std::uint32_t> dirtyCandidates;
		dirtyCandidates.reserve(64);
		rangeData.ChangedCells.clear();

		bool visualChanged = false;
		bool greenChanged = false;
		std::vector<int> edgeDirtyCells;
		auto touchesGreen = [&](int index)
		{
			if (rangeData.Cells[index] == BuildRangeCellType::Legal)
				return true;

			const int x = rangeStatic.MinX + index % rangeStatic.Width;
			const int y = rangeStatic.MinY + index / rangeStatic.Width;

			if (x > rangeStatic.MinX
				&& rangeData.Cells[BuildRangeIndex(rangeStatic, x - 1, y)]
					== BuildRangeCellType::Legal)
			{
				return true;
			}

			if (x + 1 < rangeStatic.MinX + rangeStatic.Width
				&& rangeData.Cells[BuildRangeIndex(rangeStatic, x + 1, y)]
					== BuildRangeCellType::Legal)
			{
				return true;
			}

			if (y > rangeStatic.MinY
				&& rangeData.Cells[BuildRangeIndex(rangeStatic, x, y - 1)]
					== BuildRangeCellType::Legal)
			{
				return true;
			}

			if (y + 1 < rangeStatic.MinY + rangeStatic.Height
				&& rangeData.Cells[BuildRangeIndex(rangeStatic, x, y + 1)]
					== BuildRangeCellType::Legal)
			{
				return true;
			}

			return false;
		};

		for (int y = rangeStatic.MinY; y < rangeStatic.MinY + rangeStatic.Height; ++y)
		{
			for (int x = rangeStatic.MinX; x < rangeStatic.MinX + rangeStatic.Width; ++x)
			{
				const int index = BuildRangeIndex(rangeStatic, x, y);

				if (!rangeStatic.Range[index] && rangeStatic.CellCandidates[index].empty())
					continue;

				const auto pCell = MapClass::Instance.TryGetCellAt(
					CellStruct { static_cast<short>(x), static_cast<short>(y) });
				auto snapshot = CaptureBuildRangeCellSnapshot(pCell);
				const auto previousSnapshot = rangeStatic.Snapshots[index];

				if (snapshot == previousSnapshot)
					continue;

				if (snapshot.Visible != previousSnapshot.Visible)
					CachedBuildRangeFill.Valid = false;
				rangeStatic.Snapshots[index] = snapshot;
				cellChanged[index] = 1;

				// Height is only queried when the cell's height fields changed.
				// The old code called GetCellCoords() for every cell on every
				// refresh, which was one of the largest remaining costs.
				if (snapshot.Level != previousSnapshot.Level
					|| snapshot.Height != previousSnapshot.Height
					|| snapshot.IsoTileTypeIndex != previousSnapshot.IsoTileTypeIndex
					|| snapshot.OverlayTypeIndex != previousSnapshot.OverlayTypeIndex
					|| snapshot.LandType != previousSnapshot.LandType
					|| snapshot.SlopeIndex != previousSnapshot.SlopeIndex)
				{
					const int newZ = pCell ? pCell->GetCellCoords().Z : 0;

					if (rangeData.Heights[index] != newZ)
					{
						CachedBuildRangeFill.Valid = false;
						rangeData.Heights[index] = newZ;
						visualChanged = true;

						if (touchesGreen(index))
							edgeDirtyCells.push_back(index);
					}
				}

				const bool red = IsBuildRangeCellBlocked(pCell,
					rangeStatic.Variants[RangeVariantAt(rangeStatic, {short(x), short(y)})].Type, pOwner);

				if (rangeStatic.Red[index] != static_cast<BYTE>(red ? 1 : 0))
					rangeStatic.Red[index] = red ? 1 : 0;

				for (auto const candidateIndex : rangeStatic.CellCandidates[index])
				{
					if (candidateDirty[candidateIndex])
						continue;

					candidateDirty[candidateIndex] = 1;
					dirtyCandidates.push_back(candidateIndex);
				}
			}
		}

		for (auto const candidateIndex : dirtyCandidates)
		{
			auto& candidate = rangeStatic.Candidates[candidateIndex];
			const auto& variant = rangeStatic.Variants[candidate.Variant];
			const bool valid = CandidateTerrainMatches(rangeStatic, candidate) && ValidateBuildRangeCandidate(
				variant.Type, pOwner, candidate.Anchor, variant.Foundation);

			if (valid == candidate.Valid)
				continue;

			candidate.Valid = valid;

			for (auto const& offset : variant.Foundation)
			{
				const CellStruct cell {
					static_cast<short>(candidate.Anchor.X + offset.X),
					static_cast<short>(candidate.Anchor.Y + offset.Y)
				};

				const int index = BuildRangeIndex(rangeStatic, cell.X, cell.Y);
				cellChanged[index] = 1;

				if (valid)
				{
					++rangeStatic.LegalCount[index];
				}
				else if (rangeStatic.LegalCount[index] > 0)
				{
					--rangeStatic.LegalCount[index];
				}
			}
		}

		const auto pRules = RulesExt::Global();
		const bool disableRed = pRules->BuildRange_DisableRed;
		const bool disableYellow = pRules->BuildRange_DisableYellow;

		for (size_t i = 0; i < cellCount; ++i)
		{
			if (!cellChanged[i])
				continue;

			const auto newType = !rangeStatic.Snapshots[i].Visible ? BuildRangeCellType::None : GetBuildRangeDisplayType(
				rangeStatic.Range[i] != 0,
				rangeStatic.Red[i] != 0,
				rangeStatic.LegalCount[i],
				disableRed,
				disableYellow);

			if (rangeData.Cells[i] != newType)
			{
				const auto oldType = rangeData.Cells[i];

				if (oldType == BuildRangeCellType::Legal
					|| newType == BuildRangeCellType::Legal)
				{
					greenChanged = true;
				}
				else if (touchesGreen(static_cast<int>(i)))
				{
					edgeDirtyCells.push_back(static_cast<int>(i));
				}

				rangeData.Cells[i] = newType;
				rangeData.ChangedCells.push_back(static_cast<int>(i));
				visualChanged = true;
			}
		}

		if (!visualChanged)
			return false;

		if (greenChanged)
		{
			RebuildBuildRangeEdges(rangeData);
			++CachedBuildRangeEdgeRevision;
		}
		else if (!edgeDirtyCells.empty())
		{
			RebuildBuildRangeEdgesLocal(rangeData, edgeDirtyCells);
			++CachedBuildRangeEdgeRevision;
		}

		return true;
	}

	CoordStruct CellCornerToWorld(const CellStruct& corner, int z)
	{
		return CoordStruct {
			static_cast<int>(corner.X) * Unsorted::LeptonsPerCell,
			static_cast<int>(corner.Y) * Unsorted::LeptonsPerCell,
			z
		};
	}

	CoordStruct CellCornerToWorldFromCorner(const CellStruct& corner)
	{
		CoordStruct result {
			static_cast<int>(corner.X) * Unsorted::LeptonsPerCell,
			static_cast<int>(corner.Y) * Unsorted::LeptonsPerCell,
			0
		};

		result.Z = MapClass::Instance.GetCellFloorHeight(result);
		return result;
	}

	static bool RasterizeBuildRangeCell(
		std::vector<BYTE>& mask,
		const RectangleStruct& clip,
		const Point2D (&points)[4],
		BYTE value)
	{
		if (clip.Width <= 0 || clip.Height <= 0 || value == 0)
			return false;

		float minY = static_cast<float>(points[0].Y);
		float maxY = minY;

		for (int i = 1; i < 4; ++i)
		{
			minY = std::min(minY, static_cast<float>(points[i].Y));
			maxY = std::max(maxY, static_cast<float>(points[i].Y));
		}

		const int firstY = std::max(clip.Y, static_cast<int>(std::ceil(minY)));
		const int lastY = std::min(clip.Y + clip.Height - 1, static_cast<int>(std::floor(maxY)));

		if (firstY > lastY)
			return false;

		bool written = false;

		for (int y = firstY; y <= lastY; ++y)
		{
			const float scanY = static_cast<float>(y) + 0.5f;
			float intersections[4];
			int count = 0;

			for (int i = 0; i < 4; ++i)
			{
				const Point2D& a = points[i];
				const Point2D& b = points[(i + 1) & 3];
				const float ay = static_cast<float>(a.Y);
				const float by = static_cast<float>(b.Y);

				if ((ay <= scanY && by > scanY) || (by <= scanY && ay > scanY))
				{
					const float ax = static_cast<float>(a.X);
					const float bx = static_cast<float>(b.X);
					intersections[count++] = ax + (scanY - ay) * (bx - ax) / (by - ay);
				}
			}

			if (count < 2)
				continue;

			std::sort(intersections, intersections + count);

			for (int i = 0; i + 1 < count; i += 2)
			{
				const int firstX = std::max(clip.X, static_cast<int>(std::ceil(intersections[i])));
				const int lastX = std::min(clip.X + clip.Width - 1,
					static_cast<int>(std::floor(intersections[i + 1])));

				if (firstX > lastX)
					continue;

				const int row = (y - clip.Y) * clip.Width;

				for (int x = firstX; x <= lastX; ++x)
				{
					BYTE& pixel = mask[row + x - clip.X];

					if (value > pixel)
						pixel = value;
				}

				written = true;
			}
		}

		return written;
	}

	static bool ProjectBuildRangeCell(int x, int y, Point2D (&points)[4])
	{
		// The cells come from the range grid and are already validated against
		// the map, so no MapRect-based clipping here (MapRect can be remapped
		// by large-map extensions and would otherwise discard every cell).
		const CellStruct corners[4] = {
			{ static_cast<short>(x), static_cast<short>(y) },
			{ static_cast<short>(x + 1), static_cast<short>(y) },
			{ static_cast<short>(x + 1), static_cast<short>(y + 1) },
			{ static_cast<short>(x), static_cast<short>(y + 1) }
		};

		for (int i = 0; i < 4; ++i)
			points[i] = TacticalClass::Instance->CoordsToClient(CellCornerToWorldFromCorner(corners[i])).first;

		return true;
	}

	ColorStruct GetBuildRangeColor(BuildRangeCellType type)
	{
		const auto pRules = RulesExt::Global();

		switch (type)
		{
		case BuildRangeCellType::Legal:
			return pRules->BuildRange_LegalColor;
		case BuildRangeCellType::Blocked:
			return pRules->BuildRange_BlockedColor;
		case BuildRangeCellType::Occupied:
			return pRules->BuildRange_OccupiedColor;
		default:
			return ColorStruct { 0, 0, 0 };
		}
	}

	static bool ShouldLogBuildRangeDiag()
	{
		static unsigned int lastFrame = 0;
		const unsigned int frame = Unsorted::CurrentFrame;

		if (frame - lastFrame < 120)
			return false;

		lastFrame = frame;
		return true;
	}

	void DrawBuildRangeFill(const BuildRangeData& data)
	{
		const auto pRules = RulesExt::Global();

		if (!pRules->BuildRange_Fill || data.Width <= 0 || data.Height <= 0)
			return;

		const int opacity = std::clamp(static_cast<int>(pRules->BuildRange_FillOpacity), 0, 100);

		if (opacity <= 0)
			return;

		auto const pSurface = DSurface::Temp;

		if (!pSurface || !TacticalClass::Instance)
			return;

		const RectangleStruct rect = pSurface->GetRect();
		const RectangleStruct clip = Drawing::Intersect(DSurface::ViewBounds, rect);

		if (clip.Width <= 0 || clip.Height <= 0)
			return;

		const Point2D tacticalPos = TacticalClass::Instance->TacticalPos;
		const RectangleStruct view = DSurface::ViewBounds;

		const bool sameView =
			CachedBuildRangeFill.Valid
			&& CachedBuildRangeFill.TacticalPos.X == tacticalPos.X
			&& CachedBuildRangeFill.TacticalPos.Y == tacticalPos.Y
			&& CachedBuildRangeFill.View.X == view.X
			&& CachedBuildRangeFill.View.Y == view.Y
			&& CachedBuildRangeFill.View.Width == view.Width
			&& CachedBuildRangeFill.View.Height == view.Height
			&& CachedBuildRangeFill.MaskWidth == clip.Width
			&& CachedBuildRangeFill.MaskHeight == clip.Height;

		bool rebuildRects = false;

		if (!sameView)
		{
			CachedBuildRangeFill.Mask.assign(
				static_cast<size_t>(clip.Width) * clip.Height, 0);
			CachedBuildRangeFill.MaskWidth = clip.Width;
			CachedBuildRangeFill.MaskHeight = clip.Height;

			for (int y = data.MinY; y < data.MinY + data.Height; ++y)
			{
				for (int x = data.MinX; x < data.MinX + data.Width; ++x)
				{
					const BYTE value = static_cast<BYTE>(data.Cells[BuildRangeIndex(data, x, y)]);

					if (value == 0)
						continue;

					Point2D points[4];

					if (ProjectBuildRangeCell(x, y, points))
						RasterizeBuildRangeCell(CachedBuildRangeFill.Mask, clip, points, value);
				}
			}

			rebuildRects = true;
		}
		else if (CachedBuildRangeFill.Revision != CachedBuildRangeRevision
			&& !data.ChangedCells.empty())
		{
			auto& mask = CachedBuildRangeFill.Mask;

			for (auto const index : data.ChangedCells)
			{
				const int x = data.MinX + index % data.Width;
				const int y = data.MinY + index / data.Width;
				Point2D points[4];

				if (!ProjectBuildRangeCell(x, y, points))
					continue;

				int minX = static_cast<int>(points[0].X);
				int maxX = minX;
				int minY = static_cast<int>(points[0].Y);
				int maxY = minY;

				for (int i = 1; i < 4; ++i)
				{
					minX = std::min(minX, static_cast<int>(points[i].X));
					maxX = std::max(maxX, static_cast<int>(points[i].X));
					minY = std::min(minY, static_cast<int>(points[i].Y));
					maxY = std::max(maxY, static_cast<int>(points[i].Y));
				}

				const int clearX0 = std::max(clip.X, minX - 2);
				const int clearX1 = std::min(clip.X + clip.Width - 1, maxX + 2);
				const int clearY0 = std::max(clip.Y, minY - 2);
				const int clearY1 = std::min(clip.Y + clip.Height - 1, maxY + 2);

				for (int cy = clearY0; cy <= clearY1; ++cy)
				{
					BYTE* const row = mask.data()
						+ static_cast<size_t>(cy - clip.Y) * clip.Width;

					for (int cx = clearX0; cx <= clearX1; ++cx)
						row[cx - clip.X] = 0;
				}

				// Re-rasterize the changed cell and its neighbours because
				// projected cell quads can overlap by one pixel.
				for (int dy = -1; dy <= 1; ++dy)
				{
					for (int dx = -1; dx <= 1; ++dx)
					{
						const int nx = x + dx;
						const int ny = y + dy;

						if (nx < data.MinX || nx >= data.MinX + data.Width
							|| ny < data.MinY || ny >= data.MinY + data.Height)
						{
							continue;
						}

						const BYTE value = static_cast<BYTE>(
							data.Cells[BuildRangeIndex(data, nx, ny)]);

						if (value == 0)
							continue;

						Point2D neighbourPoints[4];

						if (ProjectBuildRangeCell(nx, ny, neighbourPoints))
						{
							RasterizeBuildRangeCell(
								CachedBuildRangeFill.Mask, clip, neighbourPoints, value);
						}
					}
				}
			}

			rebuildRects = true;
		}

		if (rebuildRects)
		{
			auto const& mask = CachedBuildRangeFill.Mask;
			auto& rects = CachedBuildRangeFill.Rects;
			rects.clear();

			for (int y = 0; y < clip.Height; ++y)
			{
				const int row = y * clip.Width;
				int x = 0;

				while (x < clip.Width)
				{
					const BYTE value = mask[row + x];

					if (value == 0)
					{
						++x;
						continue;
					}

					const int firstX = x;

					while (x < clip.Width && mask[row + x] == value)
						++x;

					rects.push_back({ clip.X + firstX, clip.Y + y, x - firstX, 1, value });
				}
			}


			CachedBuildRangeFill.Revision = CachedBuildRangeRevision;
			CachedBuildRangeFill.TacticalPos = tacticalPos;
			CachedBuildRangeFill.View = view;
			CachedBuildRangeFill.Valid = true;
		}

		CachedBuildRangeFill.Revision = CachedBuildRangeRevision;

		if (CachedBuildRangeFill.Rects.empty())
		{
			if (ShouldLogBuildRangeDiag())
			{
				Debug::Log("[BuildRange] fill skipped: no rects (surface=%p clip=%dx%d mask=%dx%d)\n",
					pSurface, clip.Width, clip.Height,
					CachedBuildRangeFill.MaskWidth, CachedBuildRangeFill.MaskHeight);
			}

			return;
		}

		const ColorStruct colors[4] = {
			ColorStruct { 0, 0, 0 },
			GetBuildRangeColor(BuildRangeCellType::Legal),
			GetBuildRangeColor(BuildRangeCellType::Blocked),
			GetBuildRangeColor(BuildRangeCellType::Occupied)
		};

		if (!pSurface->CanLock())
		{
			if (ShouldLogBuildRangeDiag())
				Debug::Log("[BuildRange] fill skipped: surface %p cannot be locked\n", pSurface);

			return;
		}

		BYTE* const base = static_cast<BYTE*>(pSurface->Lock(0, 0));

		if (!base)
		{
			if (ShouldLogBuildRangeDiag())
				Debug::Log("[BuildRange] fill skipped: Lock(%p) returned null\n", pSurface);

			return;
		}

		const int pitch = pSurface->GetPitch();
		const int bpp = pSurface->GetBytesPerPixel();

		if (bpp != 2 && bpp != 4)
		{
			if (ShouldLogBuildRangeDiag())
				Debug::Log("[BuildRange] fill skipped: unsupported bpp=%d\n", bpp);

			pSurface->Unlock();
			return;
		}

		const int inverseOpacity = 100 - opacity;

		if (bpp == 2
			&& (!CachedBuildRangeLut.Valid
				|| CachedBuildRangeLut.Opacity != opacity
				|| CachedBuildRangeLut.Colors[1] != colors[1]
				|| CachedBuildRangeLut.Colors[2] != colors[2]
				|| CachedBuildRangeLut.Colors[3] != colors[3]))
		{
			for (int type = 1; type < 4; ++type)
			{
				const auto& color = colors[type];
				const int srcR = (static_cast<int>(color.R) * 31 + 127) / 255;
				const int srcG = (static_cast<int>(color.G) * 63 + 127) / 255;
				const int srcB = (static_cast<int>(color.B) * 31 + 127) / 255;

				// Blend in the destination's own 5/6/5 channel space. Rounding
				// (instead of truncating after an 8-bit round trip) keeps the
				// rendered colour faithful, and nudging by one step when the
				// rounded result equals the source keeps low opacities visible
				// instead of silently doing nothing.
				auto blend = [opacity, inverseOpacity](int src, int dst)
				{
					const int out = (src * opacity + dst * inverseOpacity + 50) / 100;

					if (opacity > 0 && src != dst && out == dst)
						return dst + (src > dst ? 1 : -1);

					return out;
				};

				for (int value = 0; value < 32; ++value)
				{
					CachedBuildRangeLut.Red[type - 1][value] = static_cast<WORD>(blend(srcR, value) << 11);
					CachedBuildRangeLut.Blue[type - 1][value] = static_cast<WORD>(blend(srcB, value));
				}
				for (int value = 0; value < 64; ++value)
					CachedBuildRangeLut.Green[type - 1][value] = static_cast<WORD>(blend(srcG, value) << 5);

				CachedBuildRangeLut.Colors[type] = color;
			}

			CachedBuildRangeLut.Opacity = opacity;
			CachedBuildRangeLut.Valid = true;
		}

		for (auto const& fillRect : CachedBuildRangeFill.Rects)
		{
			for (int y = fillRect.Y; y < fillRect.Y + fillRect.Height; ++y)
			{
				BYTE* const row = base + static_cast<size_t>(y) * pitch;

				for (int x = fillRect.X; x < fillRect.X + fillRect.Width; ++x)
				{
					BYTE* const pixel = row + static_cast<size_t>(x) * bpp;

					if (bpp == 2)
					{
						WORD& destination = *reinterpret_cast<WORD*>(pixel);
						const int type = fillRect.Type - 1;
						destination = CachedBuildRangeLut.Red[type][destination >> 11]
							| CachedBuildRangeLut.Green[type][(destination >> 5) & 63]
							| CachedBuildRangeLut.Blue[type][destination & 31];
					}
					else
					{
						DWORD& destination = *reinterpret_cast<DWORD*>(pixel);
						const int dr = static_cast<int>((destination >> 16) & 0xFF);
						const int dg = static_cast<int>((destination >> 8) & 0xFF);
						const int db = static_cast<int>(destination & 0xFF);
						const auto& color = colors[fillRect.Type];

						const int r = (static_cast<int>(color.R) * opacity + dr * inverseOpacity) / 100;
						const int g = (static_cast<int>(color.G) * opacity + dg * inverseOpacity) / 100;
						const int b = (static_cast<int>(color.B) * opacity + db * inverseOpacity) / 100;

						destination = (destination & 0xFF000000u)
							| (static_cast<DWORD>(r) << 16)
							| (static_cast<DWORD>(g) << 8)
							| static_cast<DWORD>(b);
					}
				}
			}
		}

		pSurface->Unlock();
	}

	void DrawBuildRangeOutline(const BuildRangeData& data)
	{
		auto const pSurface = DSurface::Temp;

		if (!pSurface || !TacticalClass::Instance)
			return;

		const Point2D tacticalPos = TacticalClass::Instance->TacticalPos;
		RectangleStruct view = DSurface::ViewBounds;

		const bool sameView =
			CachedBuildRangeOutline.Valid
			&& CachedBuildRangeOutline.Revision == CachedBuildRangeEdgeRevision
			&& CachedBuildRangeOutline.TacticalPos.X == tacticalPos.X
			&& CachedBuildRangeOutline.TacticalPos.Y == tacticalPos.Y
			&& CachedBuildRangeOutline.View.X == view.X
			&& CachedBuildRangeOutline.View.Y == view.Y
			&& CachedBuildRangeOutline.View.Width == view.Width
			&& CachedBuildRangeOutline.View.Height == view.Height;

		if (!sameView)
		{
			CachedBuildRangeOutline.Edges.clear();
			CachedBuildRangeOutline.Edges.reserve(data.Edges.size());

			for (auto const& edge : data.Edges)
			{
				// Edges are generated from the green cells in the range grid and
				// are already inside the map; no MapRect-based clip here.
				BuildRangeEdge clipped = edge;

				const CoordStruct worldA = CellCornerToWorld(clipped.A, clipped.Z);
				const CoordStruct worldB = CellCornerToWorld(clipped.B, clipped.Z);
				auto const [screenA, visibleA] = TacticalClass::Instance->CoordsToClient(worldA);
				auto const [screenB, visibleB] = TacticalClass::Instance->CoordsToClient(worldB);

				if (!visibleA && !visibleB)
					continue;

				Point2D start = screenA;
				Point2D end = screenB;

				if (!Line_In_Bounds(&start, &end, &view))
					continue;

				CachedBuildRangeOutline.Edges.push_back({ start, end });
			}

			CachedBuildRangeOutline.Revision = CachedBuildRangeEdgeRevision;
			CachedBuildRangeOutline.TacticalPos = tacticalPos;
			CachedBuildRangeOutline.View = view;
			CachedBuildRangeOutline.Valid = true;
		}

		const int color = Drawing::RGB_To_Int(255, 255, 255);

		for (auto const& edge : CachedBuildRangeOutline.Edges)
		{
			Point2D start = edge.A;
			Point2D end = edge.B;
			pSurface->DrawDashed(&start, &end, color, 0);
		}
	}

	void DrawBuildRange()
	{
		auto const pDisplay = &DisplayClass::Instance;
		auto const pBuilding = abstract_cast<BuildingClass*>(pDisplay->CurrentBuilding);

		// The engine draws its placement grid from CurrentBuildingType and
		// CurrentBuildingOwnerArrayIndex alone. The preview BuildingClass is
		// optional in some mods, so mirror the engine's state instead of
		// requiring the preview object here.
		auto const pType = pBuilding && pBuilding->Type
			? pBuilding->Type
			: abstract_cast<BuildingTypeClass*>(pDisplay->CurrentBuildingType);

		if (!pType || !pDisplay->CurrentFoundation_Data)
		{
			if (PendingBuildRange.Pending)
			{
				PendingBuildRange = {};
				CachedBuildRangeType = nullptr;
			}
			return;
		}

		HouseClass* pOwner = pBuilding ? pBuilding->Owner : nullptr;

		if (!pOwner)
		{
			const int ownerIndex = pDisplay->CurrentBuildingOwnerArrayIndex;

			if (ownerIndex >= 0 && ownerIndex < HouseClass::Array.Count)
				pOwner = HouseClass::Array.GetItem(ownerIndex);
		}

		if (!pOwner)
			return;

		// Use the actual cursor form so a building override (including an
		// Extra land/water variant) takes precedence over the side setting.
		auto* placementType = abstract_cast<BuildingTypeClass*>(pDisplay->CurrentBuildingType);
		if (ConstructionPlacement::Policy(pOwner, placementType ? placementType : pType) & 2)
		{
			if (CachedBuildRangeType || PendingBuildRange.Pending)
				BuildRange::Clear();
			return;
		}

		const unsigned int frame = Unsorted::CurrentFrame;
		const auto pRules = RulesExt::Global();
		const int fillOpacity = std::clamp(static_cast<int>(pRules->BuildRange_FillOpacity), 0, 100);
		const ColorStruct legalColor = pRules->BuildRange_LegalColor;
		const unsigned int refreshFrames = static_cast<unsigned int>(
			std::clamp(static_cast<int>(pRules->BuildRange_RefreshFrames), 1, 60));
		const size_t direction = Phobos::Config::CurrentPlacingDirection;
		const auto forms = RangeForms(pType, direction);
		std::uint64_t foundationHash = 1469598103934665603ull;
		unsigned policy = 0;
		for (auto* form : forms)
		{
			foundationHash = (foundationHash ^ reinterpret_cast<std::uintptr_t>(form)) * 1099511628211ull;
			foundationHash = (foundationHash ^ HashBuildRangeFoundation(form->GetFoundationData(true))) * 1099511628211ull;
			policy |= ConstructionPlacement::Policy(pOwner, form);
		}
		// A limited form still depends on the base even if the other form
		// has UnlimitedPlacement. Only skip base tracking when both do.
		if (!(ConstructionPlacement::Policy(pOwner, forms[0]) & 2)
			|| !(ConstructionPlacement::Policy(pOwner, forms[1]) & 2)) policy &= ~2u;

		const auto pos = TacticalClass::Instance->TacticalPos;
		const auto view = DSurface::ViewBounds;
		const bool windowChanged =
			(pos != CachedBuildRangeWindowPos || view.X != CachedBuildRangeWindowView.X
			|| view.Y != CachedBuildRangeWindowView.Y || view.Width != CachedBuildRangeWindowView.Width
			|| view.Height != CachedBuildRangeWindowView.Height);
		bool rebuildStatic = windowChanged || policy != CachedBuildRangePolicy || !CachedBuildRangeType
			|| CachedBuildRangeType != pType
			|| CachedBuildRangeOwner != pOwner
			|| CachedBuildRangeFoundationHash != foundationHash;

		if (!rebuildStatic && !PendingBuildRange.Pending && frame - CachedBuildRangeFrame >= refreshFrames)
		{
			rebuildStatic = HashBuildRangeBaseSignature(pOwner, policy) != CachedBuildRangeBaseSignature;

			if (!rebuildStatic
				&& RefreshBuildRangeData(
					pType, pOwner, CachedBuildRangeStatic, CachedBuildRangeData))
			{
				++CachedBuildRangeRevision;
			}

			CachedBuildRangeFrame = frame;
		}

		if (rebuildStatic)
		{
			BeginBuildRange(pType, pOwner, direction);
			CachedBuildRangeData = {};
			CachedBuildRangeStatic = {};
			CachedBuildRangeType = pType;
			CachedBuildRangePolicy = policy;
			CachedBuildRangeWindowPos = pos;
			CachedBuildRangeWindowView = view;
			CachedBuildRangeOwner = pOwner;
			CachedBuildRangeFoundationHash = foundationHash;
			CachedBuildRangeBaseSignature = HashBuildRangeBaseSignature(pOwner, policy);
			CachedBuildRangeFrame = frame;
			CachedBuildRangeFill.Valid = false;
			CachedBuildRangeOutline.Valid = false;
		}

		if (PendingBuildRange.Pending)
		{
			if (!ContinueBuildRange(pOwner)) return;
			CachedBuildRangeData = std::move(PendingBuildRange.Data);
			CachedBuildRangeStatic = std::move(PendingBuildRange.Static);
			++CachedBuildRangeRevision;
			++CachedBuildRangeEdgeRevision;
			CachedBuildRangeFrame = frame;
			static unsigned int lastTimingFrame = 0;
			static bool timingLogged = false;
			if (!timingLogged || frame - lastTimingFrame >= 60)
			{
				timingLogged = true;
				lastTimingFrame = frame;
				Debug::Log("[BuildRange] revision=2 phase=ready type=%s forms=%u candidates=%u elapsed-ms=%lu slices=%u max-slice-us=%u pid=%lu tick=%lu\n",
					pType->ID, static_cast<unsigned>(CachedBuildRangeStatic.Variants.size()),
					static_cast<unsigned>(CachedBuildRangeStatic.Candidates.size()), GetTickCount() - PendingBuildRange.Started,
					PendingBuildRange.Slices, PendingBuildRange.MaxSliceUs, GetCurrentProcessId(), GetTickCount());
			}

			// Diagnostic: emitted when the range is (re)built, throttled so an
			// empty result cannot flood the log. If the overlay still does not
			// show, this line tells whether the preview object was missing or
			// whether the generated range contained no cells.
			static unsigned int lastDiagFrame = 0;

			if (frame - lastDiagFrame >= 120)
			{
				lastDiagFrame = frame;

				int legal = 0;
				int blocked = 0;
				int occupied = 0;

				for (auto const cell : CachedBuildRangeData.Cells)
				{
					switch (cell)
					{
					case BuildRangeCellType::Legal: ++legal; break;
					case BuildRangeCellType::Blocked: ++blocked; break;
					case BuildRangeCellType::Occupied: ++occupied; break;
					default: break;
					}
				}

				Debug::Log("[BuildRange] revision=2 phase=rebuild pid=%lu tick=%lu type=%s preview=%p owner=%p idx=%d temp=%p view=%d,%d,%dx%d maprect=%d,%d,%dx%d range=%dx%d cells=%d legal=%d blocked=%d occupied=%d edges=%d fill=%d opacity=%d color=%d,%d,%d\n",
					GetCurrentProcessId(), GetTickCount(),
					pType->ID,
					pBuilding, CachedBuildRangeOwner, pDisplay->CurrentBuildingOwnerArrayIndex,
					static_cast<void*>(DSurface::Temp),
					DSurface::ViewBounds.X, DSurface::ViewBounds.Y,
					DSurface::ViewBounds.Width, DSurface::ViewBounds.Height,
					MapClass::Instance.MapRect.X, MapClass::Instance.MapRect.Y,
					MapClass::Instance.MapRect.Width, MapClass::Instance.MapRect.Height,
					CachedBuildRangeData.Width, CachedBuildRangeData.Height,
					static_cast<int>(CachedBuildRangeData.Cells.size()),
					legal, blocked, occupied,
					static_cast<int>(CachedBuildRangeData.Edges.size()),
					static_cast<int>(pRules->BuildRange_Fill),
					fillOpacity, legalColor.R, legalColor.G, legalColor.B);
			}
		}

		// Compare the live cursor with the finished range cache, without
		// issuing another placement query or scanning the map.
		if (!PendingBuildRange.Pending && CachedBuildRangeData.Width > 0)
		{
			static unsigned cursorReports = 0;
			static DWORD lastCursorTick = 0;
			static CellStruct lastCursor = CellStruct::Empty;
			static BuildingTypeClass* lastCursorType = nullptr;
			const auto cursor = pDisplay->CurrentFoundation_CenterCell + pDisplay->CurrentFoundation_TopLeftOffset;
			const auto tick = GetTickCount();
			if (cursorReports < 32 && (cursor != lastCursor || lastCursorType != pType)
				&& (!cursorReports || tick - lastCursorTick >= 500)
				&& cursor.X >= CachedBuildRangeData.MinX && cursor.Y >= CachedBuildRangeData.MinY
				&& cursor.X < CachedBuildRangeData.MinX + CachedBuildRangeData.Width
				&& cursor.Y < CachedBuildRangeData.MinY + CachedBuildRangeData.Height)
			{
				++cursorReports; lastCursorTick = tick; lastCursor = cursor; lastCursorType = pType;
				const int index = BuildRangeIndex(CachedBuildRangeData, cursor.X, cursor.Y);
				auto* cell = MapClass::Instance.TryGetCellAt(cursor);
				Debug::Log("[BuildRange] revision=3 phase=cursor pid=%lu tick=%lu type=%s at=%d,%d native-adjacent=%d cached-range=%d legal-count=%u display=%u shrouded=%d fog-frame=%d\n",
					GetCurrentProcessId(), tick, pType->ID, cursor.X, cursor.Y, pDisplay->CurrentFoundation_InAdjacent,
					int(CachedBuildRangeStatic.Range[index]), CachedBuildRangeStatic.LegalCount[index],
					unsigned(CachedBuildRangeData.Cells[index]), cell ? int(cell->IsShrouded()) : -1, cell ? int(cell->Foggedness) : -2);
			}
		}
		DrawBuildRangeFill(CachedBuildRangeData);
		DrawBuildRangeOutline(CachedBuildRangeData);
	}
}

namespace BuildRange
{
	void ReportConfiguration()
	{
		Debug::Log("[ConstructionRange] revision=3 state=ready decision-limit=192 input-limit=64 output=debug.log pid=%lu tick=%lu\n", GetCurrentProcessId(), GetTickCount());
		const auto* rules = RulesExt::Global();
		Debug::Log("[BuildRange] revision=3 state=%s visibility=native-shroud opacity=%d refresh=%d pid=%lu tick=%lu\n",
			rules->BuildRange_Fill ? "ready" : "disabled",
			std::clamp(int(rules->BuildRange_FillOpacity), 0, 100),
			std::clamp(int(rules->BuildRange_RefreshFrames), 1, 60), GetCurrentProcessId(), GetTickCount());
	}

	void Draw()
	{
		if (RulesExt::Global()->BuildRange_Fill)
		{
			ConstructionPlacement::PreviewScope preservePlacement;
			DrawBuildRange();
		}
	}

	void Clear()
	{
		PendingBuildRange = {};
		CachedBuildRangeData = {};
		CachedBuildRangeStatic = {};
		CachedBuildRangeFill = {};
		CachedBuildRangeOutline = {};
		CachedBuildRangeType = nullptr;
		CachedBuildRangeOwner = nullptr;
		CachedBuildRangeFrame = 0;
		CachedBuildRangePolicy = 0;
		CachedBuildRangeBaseSignature = 0;
		CachedBuildRangeFoundationHash = 0;
		CachedBuildRangeRevision = 0;
		CachedBuildRangeEdgeRevision = 0;
	}
}
