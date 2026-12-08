#include "AIFailureDiagnostics.h"
#include <FootClass.h>
#include <HouseClass.h>
#include <TeamClass.h>
#include <MapClass.h>
#include <BuildingClass.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>
#include <array>
#include <algorithm>

namespace AIFailureDiagnostics
{
	bool Enabled = false;
	struct PathSample
	{
		unsigned Unit = 0, Count = 0, Target = 0, Destination = 0;
		int First = 0, Last = 0, House = -1, Mission = -1;
		CellStruct From {}, To {};
		char Type[25] {}, Team[25] {};
	};
	static std::array<PathSample, 256> Paths {};
	static unsigned Total = 0, Overflow = 0;
	static int Window = -1;

	static void FlushPaths()
	{
		if (Total)
		{
			std::partial_sort(Paths.begin(), Paths.begin() + 8, Paths.end(),
				[](const auto& a, const auto& b) { return a.Count > b.Count || (a.Count == b.Count && a.Unit < b.Unit); });
			Debug::Log("[AIPathFailure] phase=summary window=%d total=%u overflow=%u\n", Window, Total, Overflow);
			for (size_t i = 0; i < 8 && Paths[i].Count; ++i)
			{
				const auto& p = Paths[i];
				Debug::Log("[AIPathFailure] unit=%u type=%s house=%d count=%u first=%d last=%d from=%d,%d to=%d,%d mission=%d team=%s target=%u destination=%u\n",
					p.Unit, p.Type, p.House, p.Count, p.First, p.Last, p.From.X, p.From.Y, p.To.X, p.To.Y,
					p.Mission, p.Team, p.Target, p.Destination);
			}
			Paths.fill({});
			Total = Overflow = 0;
		}
		Window = -1;
	}
	void Tick()
	{
		if (Total && Window != Unsorted::CurrentFrame / 600)
			FlushPaths();
	}
	static void Record(FootClass* unit, CellStruct from, CellStruct to)
	{
		Tick();
		Window = Unsorted::CurrentFrame / 600;
		++Total;
		const unsigned id = unit->UniqueID;
		for (unsigned i = 0; i < 8; ++i)
		{
			auto& p = Paths[(id + i) % Paths.size()];
			if (p.Count && p.Unit != id) continue;
			if (!p.Count)
			{
				p.Unit = id;
				p.First = Unsorted::CurrentFrame;
				strncpy_s(p.Type, unit->GetType()->ID, _TRUNCATE);
			}
			++p.Count;
			p.Last = Unsorted::CurrentFrame;
			p.From = from;
			p.To = to;
			p.House = unit->Owner ? unit->Owner->ArrayIndex : -1;
			p.Mission = int(unit->CurrentMission);
			strncpy_s(p.Team, unit->Team && unit->Team->Type ? unit->Team->Type->ID : "-", _TRUNCATE);
			p.Target = unit->Target ? unit->Target->UniqueID : 0;
			p.Destination = unit->Destination ? unit->Destination->UniqueID : 0;
			return;
		}
		++Overflow;
	}
	// Find_Path keeps Foot in ESI. Skip only printf and its stack setup/cleanup.
	DEFINE_HOOK(0x42CC48, AStar_FindPath_RegularFailureDiagnostic, 0x5)
	{
		if (!Enabled) return 0;
		GET(FootClass*, unit, ESI);
		GET_STACK(CellStruct, from, 0x14);
		GET_STACK(CellStruct, to, 0x10);
		Record(unit, from, to);
		return 0x42CC6D;
	}
	struct Sample { unsigned Count = 0; CellStruct Cell {}; int Overlay = -1; unsigned Object = 0; char Type[25] {}; };
	struct Order
	{
		unsigned Product = 0;
		int House = -1;
		BuildingTypeClass* Type = nullptr;
		CellStruct Planned {};
		std::array<Sample, size_t(Reject::Count)> Reasons {};
	};
	static std::array<Order, 64> Orders {};
	Order* Current = nullptr;
	Placement::Placement(HouseClass* house, BuildingTypeClass* type, unsigned product, CellStruct planned)
		: Previous(Current)
	{
		Current = nullptr;
		if (!Enabled || unsigned(house->ArrayIndex) >= Orders.size()) return;
		auto& order = Orders[house->ArrayIndex];
		if (order.Product != product || order.Type != type)
		{
			order = {};
			order.Product = product;
			order.House = house->ArrayIndex;
			order.Type = type;
			order.Planned = planned;
		}
		Current = &order;
	}
	Placement::~Placement() { Current = Previous; }
	bool Rejected(Reject why, CellStruct at)
	{
		if (Current)
		{
			auto& s = Current->Reasons[size_t(why)];
			if (!s.Count++)
			{
				s.Cell = at;
				if (auto* cell = MapClass::Instance.TryGetCellAt(at); cell && cell->MapCoords == at)
				{
					s.Overlay = cell->OverlayTypeIndex;
					if (auto* object = cell->FirstObject)
					{
						s.Object = object->UniqueID;
						if (auto* type = object->GetType()) strncpy_s(s.Type, type->ID, _TRUNCATE);
					}
				}
			}
		}
		return false;
	}
	void Placement::Finish(const char* result)
	{
		if (!Current) return;
		static constexpr const char* names[] = {"outside", "invalid-foundation", "reserved", "water", "yard-range",
			"terrain", "base-spacer", "overlay", "passability", "slope", "building", "native-foundation", "height",
			"proximity", "factory-exit", "upgrade-host", "occupant", "unlimbo", "native-place"};
		static_assert(std::size(names) == size_t(Reject::Count));
		for (size_t i = 0; i < std::size(names); ++i)
		{
			const auto& s = Current->Reasons[i];
			if (s.Count)
				Debug::Log("[AIPermanentDefense] phase=reject-summary house=%d type=%s product=%u planned=%d,%d result=%s reason=%s count=%u sample=%d,%d overlay=%d object=%u object-type=%s frame=%d\n",
					Current->House, Current->Type->ID, Current->Product, Current->Planned.X, Current->Planned.Y, result, names[i],
					s.Count, s.Cell.X, s.Cell.Y, s.Overlay, s.Object, s.Object ? s.Type : "-", Unsorted::CurrentFrame);
		}
		Current->Type = nullptr;
	}
	void Reset()
	{
		FlushPaths();
		Orders.fill({});
	}
}
