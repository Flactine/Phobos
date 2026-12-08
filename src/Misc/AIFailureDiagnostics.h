#pragma once
#include <GeneralStructures.h>
class HouseClass;
class BuildingTypeClass;
namespace AIFailureDiagnostics
{
	extern bool Enabled;
	void Reset();
	void Tick();
	enum class Reject { Outside, Foundation, Reserved, Water, YardRange, Terrain, Spacer, Overlay,
		Passability, Slope, Building, NativeFoundation, Level, Proximity, Exit, Host, Occupied, Unlimbo, Native, Count };
	struct Order;
	extern Order* Current;
	bool Rejected(Reject why, CellStruct cell);
	class Placement
	{
	public:
		Placement(HouseClass* house, BuildingTypeClass* type, unsigned product, CellStruct planned);
		~Placement();
		void Finish(const char* result);
	private:
		Order* Previous;
	};
}
