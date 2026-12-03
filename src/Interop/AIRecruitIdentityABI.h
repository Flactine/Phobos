#pragma once
#include <cstdint>
class TeamClass;
class FootClass;
namespace AIRecruitIdentityABI {
constexpr std::uint32_t Version=1;
enum class Stage : std::uint32_t { Admission,Release,Recruit,Missing,Count };
// Semantic post-host input, never a native register frame or jump address.
struct Event {
    std::uint32_t Size,Stage;
    TeamClass* Team;
    FootClass* Member;
    int HostSlot,RequestedSlot;
    std::uint32_t ForceAdd;
    const void* MissingTypes;
};
static_assert(sizeof(Event)==32,"This ABI is for the 32-bit game process");
// Return an additional slot index, or -1 to preserve the host result.
using Handler=int(__cdecl*)(const Event*);
using Register=int(__stdcall*)(std::uint32_t version,std::uint32_t eventSize,Handler);
}
