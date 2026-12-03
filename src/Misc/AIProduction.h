#pragma once
#include <GeneralStructures.h>
class HouseClass;
class AircraftTypeClass;
class FactoryClass;
class BuildingClass;
class BaseNodeClass;
class REGISTERS;
namespace AIProduction {
bool CanStartAircraft(HouseClass* house, AircraftTypeClass* type, FactoryClass* current = nullptr);
void TracePlacement(BuildingClass* builder, BuildingClass* product,
    const BaseNodeClass* node, const CellStruct& cell, const char* phase);
void RefreshVirtualBuildingPlan(HouseClass* house);
unsigned long PrepareBuildingPlacement(REGISTERS* registers);
}
