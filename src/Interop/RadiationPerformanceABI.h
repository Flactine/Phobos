#pragma once
#include <cstdint>

// Optional in-process x86 C ABI. Keep identical in both companion projects.
// IDs are stable within ABI 1, independent of the collector's internal enum.
namespace RadiationPerformanceABI {
constexpr std::uint32_t Version=1;
enum class Phase : std::uint32_t {
    BulletApply,SiteCreate,SiteAdd,LightSetup,Spread,Deactivate,Decay,LightChange,
    FootApply,BuildingApply,FootGather,BuildingGather,Damage,SiteCleanup,DeployCheck,Count
};
enum class Work : std::uint32_t {
    CellCallbacks,CellListItems,FootChecks,FootListItems,BuildingChecks,
    FoundationCells,BuildingListItems,DamageDirect,DamageArea,DamageFull,Count
};
struct API {
    std::uint32_t Version,Size;
    const bool* Enabled;
    bool(__cdecl* Begin)(std::uint32_t);
    void(__cdecl* End)();
    void(__cdecl* AddWork)(std::uint32_t,std::uint32_t);
};
static_assert(sizeof(bool)==1);
static_assert(sizeof(API)==24,"This ABI is for the 32-bit game process");
using Query=const API*(__stdcall*)(std::uint32_t version,std::uint32_t size,std::uint32_t nativeCoverage);
}
