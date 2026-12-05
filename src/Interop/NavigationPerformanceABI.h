#pragma once
#include <cstdint>
namespace NavigationPerformanceABI {
constexpr std::uint32_t Version=2;
enum class Phase:std::uint32_t {Regular,Hierarchical,FinalPath,Optimize,Reset,Group,FullPath,Distance,Approach,Subzone,ZoneReset,Basic,BridgeLookup,BridgeBuild,Count};
enum class Work:std::uint32_t {RegularCalls,RegularExpanded,RegularFailure,HierCalls,HierExpanded,HierFailure,LineAccepted,LineBanned,GroupUnits,GroupSkipped,EventLookups,EventHits,ResetCalls,ResetAllocations,ResetBytes,FullFailure,BasicFailure,BridgeQueries,BridgeIndexed,BridgeCandidates,BridgeNativeFallback,BridgeNativeItems,BridgeBuilds,BridgeBuildItems,BridgeBuildFailures,BridgeMatches,BridgeInvalidations,BridgeBusyFallback,BridgeSmallFallback,BridgeUnsupportedFallback,Count};
struct API {std::uint32_t Version,Size;const bool* Enabled;bool(__cdecl* Begin)(std::uint32_t);void(__cdecl* End)();void(__cdecl* AddWork)(std::uint32_t,std::uint32_t);};
static_assert(sizeof(API)==24);
using Query=const API*(__stdcall*)(std::uint32_t,std::uint32_t);
}
