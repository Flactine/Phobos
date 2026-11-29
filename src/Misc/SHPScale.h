#pragma once

#include "VoxelScale.h"

class UnitClass;
struct SHPStruct;

namespace SHPScaling
{
	void SelectBody(UnitClass* object, SHPStruct* image);
	void Clear();
	void ReportConfiguration();
}
