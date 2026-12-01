#pragma once
class HouseClass;
class AircraftTypeClass;
class FactoryClass;
namespace AIProduction {
bool CanStartAircraft(HouseClass* house, AircraftTypeClass* type, FactoryClass* current = nullptr);
}
