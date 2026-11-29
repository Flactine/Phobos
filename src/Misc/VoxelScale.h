#pragma once

class TechnoClass;
class HouseClass;
class TechnoExt;
class WarheadTypeExt;

namespace VoxelScaling
{
	double Get(TechnoClass* object);
	void Apply(WarheadTypeExt* warhead, HouseClass* house, TechnoClass* target);
	void Update(TechnoExt* extension);
	void UpdateAttachEffects(TechnoExt* extension);
}
