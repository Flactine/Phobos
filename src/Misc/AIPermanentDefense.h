#pragma once
#include <GeneralStructures.h>
class CCINIClass;
class HouseClass;
class BuildingTypeClass;
class BaseNodeClass;
namespace AIPermanentDefense
{
	void LoadRules(CCINIClass* ini);
	void Placement(HouseClass*, BuildingTypeClass*, unsigned product, CellStruct planned, CellStruct site, int attempt, bool placed);
	void Snapshot(HouseClass* owner, const BaseNodeClass* selected);
	void Trace(HouseClass* owner, BuildingTypeClass* type, const char* phase);
}
