// Compile the actual production callback against controlled engine boundaries.
#include <cassert>
#include <cstdint>
#include <iostream>

struct ParticleSystemClass;
struct BuildingClass
{
	ParticleSystemClass* NaturalParticleSystem = nullptr;
	bool AllFogged = false;
	int FogQueries = 0;
	bool IsAllFogged() { ++FogQueries; return AllFogged; }
};
struct AbstractClass { virtual ~AbstractClass() = default; };
struct CellClass : AbstractClass
{
	BuildingClass* Building = nullptr;
	BuildingClass* GetBuilding() { return Building; }
};
struct ParticleSystemClass { AbstractClass* Target = nullptr; };
struct ParticleClass { ParticleSystemClass* ParticleSystem = nullptr; };
struct ScenarioClass
{
	struct { bool FogOfWar = false; } SpecialFlags;
	inline static ScenarioClass* Instance = nullptr;
};
template<class T> T abstract_cast(AbstractClass* p) { return dynamic_cast<T>(p); }
struct Registers
{
	ParticleClass* EDI;
	uint32_t Canary[4] { 0x12345678, 0x87654321, 0x11223344, 0x44332211 };
};
#define DEFINE_HOOK(address, name, size) unsigned name(Registers* R)
#define GET(type, name, reg) type name = R->reg
#include "callback.h"

int main()
{
	ScenarioClass scenario;
	ScenarioClass::Instance = &scenario;
	BuildingClass building;
	CellClass cell;
	cell.Building = &building;
	ParticleSystemClass natural { &cell }, weapon { &cell };
	building.NaturalParticleSystem = &natural;
	ParticleClass particle { &natural };
	Registers registers { &particle };
	auto draw = [&] { return ParticleClass_DrawIt_NaturalParticleSystem_SkipInFog(&registers); };

	// Fog disabled: even an unavailable source must never be queried.
	building.AllFogged = true;
	registers.EDI = nullptr;
	assert(draw() == 0 && building.FogQueries == 0);
	registers.EDI = &particle;
	scenario.SpecialFlags.FogOfWar = true;

	// Regression: native projected-location visibility already allowed this call.
	// A tall/drifting particle still disappears with its completely fogged source.
	for (int frame = 0; frame < 100; ++frame)
		assert(draw() == 0x62D28B);
	assert(particle.ParticleSystem == &natural && natural.Target == &cell);
	assert(building.NaturalParticleSystem == &natural && building.AllFogged);
	assert(registers.EDI == &particle && registers.Canary[0] == 0x12345678
		&& registers.Canary[1] == 0x87654321 && registers.Canary[2] == 0x11223344
		&& registers.Canary[3] == 0x44332211);

	// Revealing any part of the building resumes native drawing immediately.
	building.AllFogged = false;
	assert(draw() == 0);
	building.AllFogged = true;
	assert(draw() == 0x62D28B);

	// Other systems may target the same cell; identity must match exactly.
	const int queries = building.FogQueries;
	particle.ParticleSystem = &weapon;
	assert(draw() == 0 && building.FogQueries == queries);
	building.NaturalParticleSystem = nullptr;
	particle.ParticleSystem = &natural;
	assert(draw() == 0 && building.FogQueries == queries);

	// Missing/deleted building, non-cell target, detached system and bare particle.
	building.NaturalParticleSystem = &natural;
	cell.Building = nullptr;
	assert(draw() == 0);
	cell.Building = &building;
	AbstractClass nonCell;
	natural.Target = &nonCell;
	assert(draw() == 0);
	natural.Target = nullptr;
	assert(draw() == 0);
	particle.ParticleSystem = nullptr;
	assert(draw() == 0);
	assert(building.FogQueries == queries);
	std::cout << "PASS: hidden natural emitter, high/drifting particles, reveal/partial visibility, disabled fog, exact system identity, missing sources and read-only draw callback.\n";
}
