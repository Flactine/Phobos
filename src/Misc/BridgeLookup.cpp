#include "BridgeLookup.h"
#include <Interop/NavigationPerformance.h>
#include <MapClass.h>
#include <Utilities/Macro.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <vector>

namespace {
using namespace NavigationPerformance;
static_assert(sizeof(ZoneConnectionClass)==16);
static_assert(offsetof(ZoneConnectionClass,FromMapCoords)==0 && offsetof(ZoneConnectionClass,ToMapCoords)==4);
// YRpp's legacy Cell pointer is the native integer Type; never dereference it.
static_assert(offsetof(ZoneConnectionClass,Cell)==12);
static_assert(offsetof(MapClass,ZoneConnections)==0x50);
using Buckets=std::map<int,std::vector<int>>;
struct Cache {
 MapClass* Owner=nullptr;const ZoneConnectionClass* Items=nullptr;int Count=-1;
 bool Ready=false;Buckets Vertical,Horizontal;
};
Cache cache;
unsigned rebuilding=0;
bool loading=false;
struct Trace {const NavigationPerformanceABI::API* Active=nullptr;int Start=0,Count=0;};
std::array<Trace,8> traces;
unsigned queryDepth=0;
void Invalidate(){cache.Ready=false;AddWork(Work::BridgeInvalidations);}
void BeginQuery(int start,int count){
 ++queryDepth;if(queryDepth>traces.size())return;
 auto& trace=traces[queryDepth-1];trace={nullptr,start,count};
 const auto* a=Backend;if(a && *a->Enabled && a->Begin(unsigned(Phase::BridgeLookup)))trace.Active=a;
}
void EndQuery(int result,bool native){
 if(!queryDepth)return;
 if(queryDepth<=traces.size()) {
  const auto trace=traces[queryDepth-1];
  if(native && trace.Start>=0 && trace.Start<trace.Count) {
   const int tested=result>=trace.Start && result<trace.Count?result-trace.Start+1:trace.Count-trace.Start;
   AddWork(Work::BridgeNativeItems,unsigned(tested));
  }
  if(result>=0)AddWork(Work::BridgeMatches);
  if(trace.Active)trace.Active->End();
 }
 --queryDepth;
}
bool Matches(const ZoneConnectionClass& con,const CellStruct& cell,int distance){
 if(con.Cell!=nullptr)return false;
 const auto from=con.FromMapCoords,to=con.ToMapCoords;
 // Preserve native signed bounds, including unusual or reversed endpoints.
 if(from.X==to.X)return cell.Y>=from.Y && cell.Y<=to.Y && std::abs(int(cell.X)-from.X)<=distance;
 return cell.X<=to.X && cell.X>=from.X && std::abs(int(cell.Y)-from.Y)<=distance;
}
bool Build(MapClass* map){
 Scope scope(Phase::BridgeBuild);AddWork(Work::BridgeBuilds);
 cache.Ready=false;
 try {
  cache.Vertical.clear();cache.Horizontal.clear();
  const auto& list=map->ZoneConnections;
  for(int i=0;i<list.Count;++i) {
   const auto& con=list.Items[i];if(con.Cell!=nullptr)continue;
   if(con.FromMapCoords.X==con.ToMapCoords.X)cache.Vertical[con.FromMapCoords.X].push_back(i);
   else cache.Horizontal[con.FromMapCoords.Y].push_back(i);
  }
  cache.Owner=map;cache.Items=list.Items;cache.Count=list.Count;cache.Ready=true;
  AddWork(Work::BridgeBuildItems,unsigned(list.Count));return true;
 }catch(...) {
  cache.Ready=false;AddWork(Work::BridgeBuildFailures);return false;
 }
}
bool Indexed(MapClass* map,const CellStruct& cell,int distance,int start,int& result){
 // Broad searches and tiny tables are cheaper on the existing native loop.
 // These are acceleration thresholds only; every rejected case keeps native behavior.
 if(map!=&MapClass::Instance || start<0 || distance<0 || distance>16){AddWork(Work::BridgeUnsupportedFallback);return false;}
 if(loading || rebuilding){AddWork(Work::BridgeBusyFallback);return false;}
 if(map->ZoneConnections.Count<8){AddWork(Work::BridgeSmallFallback);return false;}
 const auto& list=map->ZoneConnections;
 if(start>=list.Count){result=-1;return true;}
 if(!cache.Ready || cache.Owner!=map || cache.Items!=list.Items || cache.Count!=list.Count)
  if(!Build(map))return false;
 int best=list.Count;unsigned tested=0;
 const auto scan=[&](const Buckets& buckets,int axis){
  const int low=axis-distance,high=axis+distance;
  for(auto bucket=buckets.lower_bound(low);bucket!=buckets.end() && bucket->first<=high;++bucket) {
   const auto& indices=bucket->second;
   for(auto i=std::lower_bound(indices.begin(),indices.end(),start);i!=indices.end() && *i<best;++i) {
    ++tested;
    if(Matches(list.Items[*i],cell,distance)){best=*i;break;}
   }
  }
 };
 scan(cache.Vertical,cell.X);scan(cache.Horizontal,cell.Y);
 AddWork(Work::BridgeCandidates,tested);result=best==list.Count?-1:best;return true;
}
}
void BridgeLookup::Clear(){cache=Cache{};rebuilding=0;loading=false;}
void BridgeLookup::BeginLoad(){loading=true;Invalidate();}
void BridgeLookup::EndLoad(){loading=false;Invalidate();}

// Complete SUB ESP,8; MOV EAX,[ESP+14h]. Entry ESP still holds all three args.
// Replacement returns through the native plain RET 0Ch, without its prologue.
DEFINE_HOOK(0x56DA10, MapClass_BridgeLookup_Index, 0x7)
{
 auto* map=R->ECX<MapClass*>();const auto* cell=R->Stack<const CellStruct*>(4);
 const int distance=R->Stack<int>(8),start=R->Stack<int>(12);
 BeginQuery(start,map->ZoneConnections.Count);AddWork(Work::BridgeQueries);
 int result=-1;
 if(Indexed(map,*cell,distance,start,result)) {
  AddWork(Work::BridgeIndexed);EndQuery(result,false);R->EAX(result);return 0x56DAC3;
 }
 AddWork(Work::BridgeNativeFallback);return 0;
}
// Native false epilogue: POP EDI/ESI/EBP; OR EAX,-1. Replay it unchanged.
DEFINE_HOOK(0x56DAB9, MapClass_BridgeLookup_NativeMiss, 0x6)
{
 EndQuery(-1,true);return 0;
}
// Native success epilogue: MOV EAX,[ESP+24h]; POP EDI.
DEFINE_HOOK(0x56DAC6, MapClass_BridgeLookup_NativeHit, 0x5)
{
 EndQuery(R->Stack<int>(0x24),true);return 0;
}
// The only native runtime geometry rebuild: invalidate before clearing the list.
DEFINE_HOOK(0x56D6E0, MapClass_BridgeLookup_RebuildBegin, 0x5)
{
 ++rebuilding;Invalidate();return 0;
}
DEFINE_HOOK(0x56D9FC, MapClass_BridgeLookup_RebuildEnd, 0x7)
{
 if(rebuilding)--rebuilding;return 0;
}
// Map deserialization replaces coordinates even when pointer and count match.
DEFINE_HOOK(0x5BDF70, MapClass_BridgeLookup_LoadBegin, 0x5)
{
 BridgeLookup::BeginLoad();return 0;
}
