#include "AirCluster.h"
#include "Body.h"

#include <AircraftClass.h>
#include <FootClass.h>
#include <SuperClass.h>
#include <Interop/RadiationPerformance.h>
#include <Utilities/AresHelper.h>
#include <Utilities/Patch.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

namespace
{
	// Ares 3.0p1 ABI, checked against the actual caller and virtual call sites.
	// Do not declare Ares' STL containers here: they remain owned by Ares.
	struct TargetingInfo
	{
		SuperClass* Super;
		HouseClass* Owner;
		void* TypeExt;
		void* NewType;
	};
	static_assert(sizeof(TargetingInfo) == 16);
	struct TargetResult
	{
		CellStruct Cell;
		bool Success;
		unsigned char Padding[3];
	};
	static_assert(sizeof(TargetResult) == 8);
	using PickTarget = TargetResult* (__stdcall*)(TargetResult*, const TargetingInfo*);
	using ReadMode = void (__thiscall*)(int*, CCINIClass**, const char*, const char*);
	PickTarget originalPick = nullptr;
	ReadMode originalRead = nullptr;
	bool ready = false;
	constexpr int CustomMode = 21;
	unsigned SelectionReports = 0, EmptyReports = 0;
	struct DispatchTrace
	{
		unsigned Id;
		bool PlaneFired;
		bool AttachmentFired;
	};
	std::array<DispatchTrace, 24> DispatchTraces {};
	unsigned DispatchCount = 0, DispatchReports = 0;

	struct Row
	{
		std::vector<int> X;
		std::vector<int> Prefix;
	};
	struct Snapshot
	{
		HouseClass* Owner = nullptr;
		int Frame = -1;
		std::vector<CellStruct> Cells;
		std::map<int, Row> Rows;
		int Units = 0;
	};
	std::vector<Snapshot> snapshots;

	const Snapshot& GetSnapshot(HouseClass* owner)
	{
		const int frame = Unsorted::CurrentFrame;
		for (const auto& snapshot : snapshots)
			if (snapshot.Owner == owner && snapshot.Frame == frame)
				return snapshot;
		// No unit pointers are retained. Rebuild only on an actual targeting request.
		Snapshot next;
		next.Owner = owner;
		next.Frame = frame;
		std::map<std::pair<int, int>, int> counts;
		for (auto* foot : FootClass::Array)
		{
			// Match the Ares cluster selectors' alliance/cloak policy, but use the
			// host's airborne predicate instead of ground-cell occupant lists.
			if (!foot || !foot->IsAlive || foot->Health <= 0 || foot->InLimbo
				|| !foot->Owner || owner->IsAlliedWith(foot->Owner)
				|| !foot->IsInAir() || foot->CloakState == CloakState::Cloaked)
				continue;
			const auto cell = foot->GetMapCoords();
			if (cell == CellStruct::Empty || !MapClass::Instance.CoordinatesLegal(cell))
				continue;
			++counts[{cell.Y, cell.X}];
			++next.Units;
		}
		// Aggregate units sharing a cell. Row prefix sums make a circular query
		// independent of the number of units in a dense stack.
		for (const auto& [position, count] : counts)
		{
			const auto [y, x] = position;
			next.Cells.push_back({static_cast<short>(x), static_cast<short>(y)});
			auto& row = next.Rows[y];
			row.X.push_back(x);
			row.Prefix.push_back(count + (row.Prefix.empty() ? 0 : row.Prefix.back()));
		}
		for (auto& snapshot : snapshots)
		{
			if (snapshot.Owner == owner)
			{
				snapshot = std::move(next);
				return snapshot;
			}
		}
		snapshots.push_back(std::move(next));
		return snapshots.back();
	}

	int CountCircle(const Snapshot& snapshot, CellStruct center, double radius)
	{
		int count = 0;
		const double squared = radius * radius;
		// Clamp only the search bounds to the coordinate representation, never
		// the requested radius. Even an enormous radius visits occupied rows only.
		const int low = static_cast<int>(std::max(-32768.0, center.Y - radius));
		const int high = static_cast<int>(std::min(32767.0, center.Y + radius));
		for (auto it = snapshot.Rows.lower_bound(low); it != snapshot.Rows.end() && it->first <= high; ++it)
		{
			const double dy = it->first - center.Y;
			if (dy * dy > squared)
				continue;
			const double dx = std::sqrt(std::max(0.0, squared - dy * dy));
			const auto& row = it->second;
			const auto first = std::lower_bound(row.X.begin(), row.X.end(), center.X - dx);
			const auto last = std::upper_bound(row.X.begin(), row.X.end(), center.X + dx);
			if (first != last)
			{
				count += row.Prefix[last - row.X.begin() - 1];
				if (first != row.X.begin())
					count -= row.Prefix[first - row.X.begin() - 1];
			}
		}
		return count;
	}

	bool CanFireAt(const TargetingInfo* info, CellStruct cell)
	{
		// Ares NewSWType::CanFireAt(TargetingData const&, CellStruct, bool),
		// virtual slot +4. This preserves the active host's complete validation.
		using CanFire = bool (__thiscall*)(void*, const void*, CellStruct, bool);
		auto** table = *reinterpret_cast<void***>(info->NewType);
		return reinterpret_cast<CanFire>(table[1])(info->NewType,
			reinterpret_cast<const char*>(info) + 16, cell, false);
	}

	TargetResult* __stdcall Select(TargetResult* result, const TargetingInfo* info)
	{
		if (*reinterpret_cast<const int*>(static_cast<const char*>(info->TypeExt) + 0x210) != CustomMode)
			return originalPick(result, info);
		*result = {CellStruct::Empty, false, {0, 0, 0}};
		const auto* ext = SWTypeExt::TryFetch(info->Super->Type);
		const double radius = ext ? ext->SW_AITargeting_AirCluster_Radius.Get() : 4.0;
		const auto& snapshot = GetSnapshot(info->Owner);
		int best = 0;
		for (const auto cell : snapshot.Cells)
		{
			const int score = CountCircle(snapshot, cell, radius);
			if (score > best && CanFireAt(info, cell))
			{
				best = score;
				result->Cell = cell;
				result->Success = true;
			}
		}
		auto& reports = result->Success ? SelectionReports : EmptyReports;
		if (reports < (result->Success ? 48u : 4u))
		{
			++reports;
			Debug::Log("[AirCluster] revision=1 phase=selected super=%s house=%d units=%d cells=%u radius=%.2f score=%d target=%d,%d valid=%d frame=%d pid=%lu tick=%lu\n",
				info->Super->Type->ID, info->Owner->ArrayIndex, snapshot.Units,
				static_cast<unsigned>(snapshot.Cells.size()), radius, best, result->Cell.X,
				result->Cell.Y, result->Success, static_cast<int>(Unsorted::CurrentFrame),
				GetCurrentProcessId(), GetTickCount());
		}
		return result;
	}

	void __fastcall Read(int* value, void*, CCINIClass** parser, const char* section, const char* key)
	{
		char text[128] {};
		if ((*parser)->ReadString(section, key, "", text, sizeof(text)) > 0
			&& !_strcmpi(text, "AirCluster"))
		{
			*value = CustomMode;
			return;
		}
		originalRead(value, parser, section, key);
	}
}

void AirCluster::Clear()
{
	snapshots.clear();
	SelectionReports = EmptyReports = DispatchCount = DispatchReports = 0;
}

void AirCluster::TraceDispatch(AircraftClass* plane, bool placed)
{
	const auto* collector = RadiationPerformance::Backend;
	if (!collector || !*collector->Enabled || DispatchReports >= DispatchTraces.size()
		|| (plane->QueuedMission != Mission::Attack && plane->CurrentMission != Mission::Attack) || !plane->Owner
		|| plane->Owner->IsControlledByHuman())
		return;
	++DispatchReports;
	if (placed)
		DispatchTraces[DispatchCount++] = {plane->UniqueID, false, false};
	const auto target = plane->Target;
	const auto cell = target ? CellClass::Coord2Cell(target->GetCoords()) : CellStruct::Empty;
	Debug::Log("[SpyPlaneAttack] revision=1 phase=dispatch plane=%s id=%u house=%d target=%d,%d ammo=%d placed=%d frame=%d pid=%lu tick=%lu\n",
		plane->Type->ID, plane->UniqueID, plane->Owner->ArrayIndex, cell.X, cell.Y, plane->Ammo, placed,
		Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
}

bool AirCluster::HasDispatchTraces()
{
	const auto* collector = RadiationPerformance::Backend;
	return DispatchCount && collector && *collector->Enabled;
}

void AirCluster::TraceProjectile(TechnoClass* root, TechnoClass* firer, WeaponTypeClass* weapon, AbstractClass* target)
{
	for (unsigned index = 0; index < DispatchCount; ++index)
	{
		auto& trace = DispatchTraces[index];
		if (trace.Id != root->UniqueID)
			continue;
		auto& fired = firer == root ? trace.PlaneFired : trace.AttachmentFired;
		if (fired)
			return;
		fired = true;
		Debug::Log("[SpyPlaneAttack] revision=1 phase=projectile plane-id=%u firer=%s firer-id=%u weapon=%s target-id=%u target-air=%d frame=%d pid=%lu tick=%lu\n",
			root->UniqueID, firer->GetTechnoType()->ID, firer->UniqueID, weapon->ID,
			target ? target->UniqueID : 0u, target && target->IsInAir(), Unsorted::CurrentFrame,
			GetCurrentProcessId(), GetTickCount());
		return;
	}
}

bool AirCluster::IsReady()
{
	return ready;
}

void AirCluster::InstallAresBridge()
{
	// Keep the complete Ares TryFire path, including money/constraints and the
	// single Fire_SW call. Replace just its selector and INI enum-reader calls.
	if (AresHelper::AresVersion != AresHelper::Version::Ares30p)
	{
		Debug::LogDeferred("[AirCluster] revision=1 status=blocked reason=unsupported-ares-contract\n");
		return;
	}
	const DWORD base = AresHelper::AresBaseAddress;
	const unsigned char pickCaller[] {0x8D,0x44,0x24,0x18,0x50,0x8D,0x44,0x24,0x14,0x50,0xE8,0xE5,0x02,0x00,0x00,0x80,0x7C,0x24,0x14,0x00};
	const unsigned char readCaller[] {0x57,0x8D,0x44,0x24,0x18,0x50,0x8D,0x8E,0x10,0x02,0x00,0x00,0xE8,0x18,0x07,0x00,0x00};
	const unsigned char reader[] {0xFF,0x74,0x24,0x0C,0x8B,0x54,0x24,0x08,0xFF,0x74,0x24,0x0C,0xE8,0x3F,0x06,0x00,0x00,0xC2,0x0C,0x00};
	const unsigned char typeInfoCall[] {0x8B,0x4F,0x0C,0x6A,0x00,0x56,0x8B,0x01,0x8B,0x50,0x04,0x8D,0x47,0x10,0x50,0xFF,0xD2};
	const unsigned char modeRead[] {0x8B,0x47,0x08,0x8B,0x80,0x10,0x02,0x00,0x00,0x83,0xF8,0x14};
	if (std::memcmp(reinterpret_cast<void*>(base + 0x38DEC), pickCaller, sizeof(pickCaller))
		|| std::memcmp(reinterpret_cast<void*>(base + 0x33FF7), readCaller, sizeof(readCaller))
		|| std::memcmp(reinterpret_cast<void*>(base + 0x34720), reader, sizeof(reader))
		|| std::memcmp(reinterpret_cast<void*>(base + 0x392D8), typeInfoCall, sizeof(typeInfoCall))
		|| std::memcmp(reinterpret_cast<void*>(base + 0x39154), modeRead, sizeof(modeRead)))
	{
		Debug::LogDeferred("[AirCluster] revision=1 status=blocked reason=ares-instructions-mismatch\n");
		return;
	}
	originalPick = reinterpret_cast<PickTarget>(base + 0x390E0);
	originalRead = reinterpret_cast<ReadMode>(base + 0x34720);
	const std::array<DWORD, 2> sites {base + 0x38DF6, base + 0x34003};
	const std::array<DWORD, 2> targets {reinterpret_cast<DWORD>(&Select), reinterpret_cast<DWORD>(&Read)};
	std::array<std::array<unsigned char, 5>, 2> previous {};
	for (size_t i = 0; i < sites.size(); ++i)
		std::memcpy(previous[i].data(), reinterpret_cast<void*>(sites[i]), 5);
	for (size_t i = 0; i < sites.size(); ++i)
	{
		Patch::Apply_CALL(sites[i], targets[i]);
		const auto* bytes = reinterpret_cast<const unsigned char*>(sites[i]);
		if (bytes[0] != 0xE8 || sites[i] + 5 + *reinterpret_cast<const int*>(bytes + 1) != targets[i])
		{
			for (size_t j = 0; j <= i; ++j)
			{
				Patch restore {sites[j], 5, previous[j].data()};
				restore.Apply();
			}
			Debug::LogDeferred("[AirCluster] revision=1 status=blocked reason=patch-verification\n");
			return;
		}
	}
	ready = true;
	Debug::LogDeferred("[AirCluster] revision=1 status=ready host=ares-3.0p1 selector=0x38DF6 parser=0x34003\n");
}
