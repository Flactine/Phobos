#pragma once
class HouseClass;
class BuildingTypeClass;
namespace PlaceBuildingIdentity {
void Bind(HouseClass* house);
void Unbind(HouseClass* house);
void Configure();
void Clear();
void Invalidate();
bool Matches(const BuildingTypeClass* actual,const BuildingTypeClass* requested);
}
