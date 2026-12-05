#pragma once
#include "NavigationPerformanceABI.h"
#include <Windows.h>
#include <Utilities/Debug.h>
namespace NavigationPerformance {
using Phase=NavigationPerformanceABI::Phase;using Work=NavigationPerformanceABI::Work;
inline const NavigationPerformanceABI::API* Backend=nullptr;
inline void Configure(){
 const auto m=GetModuleHandleW(L"Kaleidoscope.dll");
 const auto q=m?reinterpret_cast<NavigationPerformanceABI::Query>(GetProcAddress(m,"_Kaleidoscope_NavigationPerformanceAPI@8")):nullptr;
 const auto* a=q?q(NavigationPerformanceABI::Version,sizeof(NavigationPerformanceABI::API)):nullptr;
 Backend=a && a->Version==NavigationPerformanceABI::Version && a->Size==sizeof(*a) && a->Enabled && a->Begin && a->End && a->AddWork?a:nullptr;
 Debug::Log("navigation-performance: revision=2 state=%s provider=Phobos source-scopes=8 abi=2 regular-node-counter=2 bridge-index=1 fixes=ban-edges,incremental-cost,buffer-reuse,group-index pid=%lu tick=%lu\n",Backend?"connected":"unavailable",GetCurrentProcessId(),GetTickCount());
}
inline void AddWork(Work w,unsigned n=1){const auto* a=Backend;if(a && *a->Enabled)a->AddWork(unsigned(w),n);}
class Scope {const NavigationPerformanceABI::API* active=nullptr;public:
 explicit Scope(Phase p){const auto* a=Backend;if(a && *a->Enabled && a->Begin(unsigned(p)))active=a;}
 ~Scope(){if(active)active->End();}
 Scope(const Scope&)=delete;Scope& operator=(const Scope&)=delete;
};
struct Result {Work Failure;bool Success=false;~Result(){if(!Success)AddWork(Failure);}};
struct Expanded {Work Kind;unsigned Count=0;~Expanded(){AddWork(Kind,Count);}};
}
