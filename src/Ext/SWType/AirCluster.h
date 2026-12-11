#pragma once

class AircraftClass;
class TechnoClass;
class WeaponTypeClass;
class AbstractClass;

namespace AirCluster
{
	void TraceDispatch(AircraftClass* plane, bool placed);
	bool HasDispatchTraces();
	void TraceProjectile(TechnoClass* root, TechnoClass* firer, WeaponTypeClass* weapon, AbstractClass* target);
	void InstallAresBridge();
	void Clear();
	bool IsReady();
}
