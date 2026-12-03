#pragma once
#include "RadiationPerformanceABI.h"
#include <windows.h>
#include <Utilities/Debug.h>

namespace RadiationPerformance {
using Phase=RadiationPerformanceABI::Phase;
using Work=RadiationPerformanceABI::Work;
inline const RadiationPerformanceABI::API* Backend=nullptr;
// Actual patched-call evidence, not an assumption based on the module name.
unsigned NativeCoverage();
inline void Configure() {
    const auto module=GetModuleHandleW(L"Kaleidoscope.dll");
    const auto query=module?reinterpret_cast<RadiationPerformanceABI::Query>(
        GetProcAddress(module,"_Kaleidoscope_RadiationPerformanceAPI@12")):nullptr;
    const auto coverage=NativeCoverage();
    const auto* api=query?query(RadiationPerformanceABI::Version,sizeof(RadiationPerformanceABI::API),coverage):nullptr;
    Backend=api && api->Version==RadiationPerformanceABI::Version && api->Size==sizeof(*api)
        && api->Enabled && api->Begin && api->End && api->AddWork ? api : nullptr;
    Debug::Log("radiation-performance: revision=1 state=%s abi=1 native-call-mask=%u collector=Kaleidoscope scopes=15 workload-counters=10 pid=%lu tick=%lu\n",
        Backend?(coverage==3?"connected":"partial"):"unavailable",coverage,GetCurrentProcessId(),GetTickCount());
}
class Scope {
    const RadiationPerformanceABI::API* active=nullptr;
public:
    explicit Scope(Phase phase) noexcept {
        const auto* api=Backend;
        if(api && *api->Enabled && api->Begin(static_cast<unsigned>(phase)))active=api;
    }
    ~Scope() noexcept {if(active)active->End();}
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
};
inline void AddWork(Work work,std::uint32_t amount=1) noexcept {
    const auto* api=Backend;
    if(api && *api->Enabled)api->AddWork(static_cast<unsigned>(work),amount);
}
}
