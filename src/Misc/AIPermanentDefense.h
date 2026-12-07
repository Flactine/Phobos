#pragma once
class CCINIClass;
class HouseClass;
class BuildingTypeClass;
class BaseNodeClass;
namespace AIPermanentDefense
{
	void LoadRules(CCINIClass* ini);
	void Snapshot(HouseClass* owner, const BaseNodeClass* selected);
	void Trace(HouseClass* owner, BuildingTypeClass* type, const char* phase);
}
