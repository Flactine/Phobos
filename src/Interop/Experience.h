#pragma once
#include <cstdint>
#include <cstddef>

class TechnoClass;

// Shared Win32 C ABI with Phobos Interop/Experience.h. Bump Version if the
// packet, callback convention or handled-result semantics change.
namespace ExperienceBridge {
constexpr unsigned Version=1;
enum Source : std::uint32_t { NativeKill=1,AresKill=2,Squid=3,Temporal=4 };
struct Award {
    std::uint32_t Size=sizeof(Award),Origin=0;
    TechnoClass* Recipient=nullptr;
    int RecipientCost=0;
    double Points=0.0; // After Phobos pAE, before the native denominator/cap.
    TechnoClass* Victim=nullptr;
    TechnoClass* Killer=nullptr;
};
static_assert(sizeof(Award)==32 && offsetof(Award,Points)==16);
using AwardHandler=int (__stdcall*)(const Award*); // 1: already settled; 0: host continues.
using DisplayHandler=int (__stdcall*)(TechnoClass*,int*,int*); // 1: both output values supplied.
using GetVersion=unsigned (__stdcall*)();
using SetHandlers=int (__stdcall*)(AwardHandler,DisplayHandler);
}

namespace ExperienceBridge {
// Called only at existing award/display sites. Callbacks are registered during
// rules initialization and must remain valid until the game process exits.
bool __cdecl TryAward(TechnoClass*,int,double,std::uint32_t,TechnoClass* =nullptr,TechnoClass* =nullptr);
bool __cdecl TryDisplay(TechnoClass*,int*,int*);
}
