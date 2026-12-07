#pragma once
#include <windows.h>
class AbstractClass; class TechnoClass; class HouseClass;

// Optional, passive observer. No gameplay values, RNG or network events change.
namespace AchievementInterop
{
inline void Observe(int kind, AbstractClass* subject, TechnoClass* source, HouseClass* owner, int value = 0)
{
	using Callback = void(__cdecl*)(int, AbstractClass*, TechnoClass*, HouseClass*, int);
	static const auto callback = []() -> Callback
	{
		const auto module = GetModuleHandleA("Kaleidoscope.dll");
		if (!module) return nullptr;
		auto address = GetProcAddress(module, "Kaleidoscope_AchievementObserve");
		if (!address) address = GetProcAddress(module, "_Kaleidoscope_AchievementObserve");
		return reinterpret_cast<Callback>(address);
	}();
	if (callback) callback(kind, subject, source, owner, value);
}
inline thread_local int AnimationID = 0;
struct AnimationScope
{
	int Previous;
	explicit AnimationScope(int id) : Previous(AnimationID) { AnimationID = id; }
	~AnimationScope() { AnimationID = Previous; }
};
}
