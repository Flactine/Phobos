#include <Locomotion/AStar/AStarClass.h>
#include <Interop/NavigationPerformance.h>
#include <EventClass.h>
#include <FootClass.h>
#include <Memory.h>
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstring>

static_assert(sizeof(TargetClass)==5 && sizeof(EventClass)==111);
static_assert(offsetof(EventClass,MegaMission)==7);
static_assert(offsetof(AStarClass,LevelVisitedMarkers)==0x40);
static_assert(offsetof(AStarClass,OpenSetMarkers)==0x4C);
static_assert(offsetof(AStarClass,GCostArray)==0x58);
namespace {
using namespace NavigationPerformance;
struct Capacity {const void* A=nullptr;const void* B=nullptr;const void* C=nullptr;int Count=0;};
std::array<Capacity,3> capacities;
// Fixed command-group scratch; no pointer survives its native call.
struct EventSlot {std::uint64_t Key=0;int Index=-1;};
struct CellSlot {std::uint32_t Key=0;int First=-1;bool Used=false;};
struct Group {
 int Start=0,Count=0;bool Valid=false,Indexed=false,Timed=false;
 std::array<EventSlot,1024> Events;
 std::array<CellSlot,512> Cells;
 std::array<int,256> Next;
};
std::array<Group,4> groups;
unsigned depth=0;
Group* Current(){return depth && depth<=groups.size()?&groups[depth-1]:nullptr;}
std::uint64_t Key(const TargetClass& t){return std::uint32_t(t.m_ID)|(std::uint64_t(t.m_RTTI)<<32);}
unsigned Bucket(std::uint64_t key){key^=key>>23;key*=0x2127599bf4325c37ULL;key^=key>>47;return unsigned(key);}
int EventIndex(Group& g,std::uint64_t key){
 unsigned slot=Bucket(key)&1023;
 for(unsigned i=0;i<1024;++i,slot=(slot+1)&1023) {
  const auto& e=g.Events[slot];if(e.Index<0)return -1;if(e.Key==key)return e.Index;
 }
 return -1;
}
void BeginGroup(int start,int count){
 ++depth;auto* g=Current();if(!g)return;
 g->Start=start;g->Count=count;g->Indexed=false;g->Valid=count>0 && count<=256;
 const auto* api=Backend;g->Timed=api && *api->Enabled && api->Begin(unsigned(Phase::Group));
 if(!g->Valid)return;
 for(auto& e:g->Events)e.Index=-1;
 // Native event search includes start+count; preserve its first-match behavior.
 for(int i=start;i<=start+count;++i) {
  const auto key=Key(EventClass::MegaMissionList[i].MegaMission.Whom);
  unsigned slot=Bucket(key)&1023;
  while(g->Events[slot].Index>=0 && g->Events[slot].Key!=key)slot=(slot+1)&1023;
  if(g->Events[slot].Index<0)g->Events[slot]={key,i};
 }
 AddWork(Work::GroupUnits,count);
}
void EndGroup(){
 if(auto* g=Current()){if(g->Timed && Backend)Backend->End();g->Valid=false;g->Indexed=false;}
 if(depth)--depth;
}
void IndexCells(Group& g,ObjectClass** movers,int count){
 for(auto& c:g.Cells)c.Used=false;
 for(int i=count-1;i>=0;--i) {
  const auto cell=movers[i]->GetMapCoords();
  const auto key=unsigned(static_cast<unsigned short>(cell.X))|(unsigned(static_cast<unsigned short>(cell.Y))<<16);
  unsigned slot=Bucket(key)&511;
  while(g.Cells[slot].Used && g.Cells[slot].Key!=key)slot=(slot+1)&511;
  auto& entry=g.Cells[slot];g.Next[i]=entry.Used?entry.First:-1;entry={key,i,true};
 }
 g.Indexed=true;
}
}

// Complete PUSH EBX/PUSH ESI/PUSH EDI/MOV EDI,87F810h (8 bytes).
// No native prologue executes on the replacement path; resume the plain RET.
DEFINE_HOOK(0x42C1C0, AStarClass_Reset_ReuseCapacity, 0x8)
{
 auto* search=R->ECX<AStarClass*>();if(search!=&AStarClass::Instance)return 0;
 Scope scope(Phase::Reset);AddWork(Work::ResetCalls);
 for(int level=0;level<3;++level) {
  const int count=MapClass::Instance.SubZonesCounts[level];auto& c=capacities[level];
  auto*& a=search->LevelVisitedMarkers[level];auto*& b=search->OpenSetMarkers[level];auto*& costs=search->GCostArray[level];
  const bool reuse=c.A==a && c.B==b && c.C==costs && a && b && costs && c.Count>=count;
  if(!reuse) {
   // Use the game's allocator: the unmodified native destructor owns these arrays.
   const int capacity=std::max(count,std::max(64,c.Count+c.Count/2));
   auto* na=static_cast<int*>(YRMemory::AllocateChecked(std::size_t(capacity)*4));
   auto* nb=static_cast<int*>(YRMemory::AllocateChecked(std::size_t(capacity)*4));
   auto* nc=static_cast<float*>(YRMemory::AllocateChecked(std::size_t(capacity)*4));
   if(a)YRMemory::Deallocate(a);if(b)YRMemory::Deallocate(b);if(costs)YRMemory::Deallocate(costs);
   a=na;b=nb;costs=nc;c={a,b,costs,capacity};AddWork(Work::ResetAllocations,3);
  }
  std::fill_n(a,count,0);std::fill_n(b,count,0);std::fill_n(costs,count,0.0f);
  AddWork(Work::ResetBytes,unsigned(count)*12);
 }
 return 0x42C285;
}
// Forget capacity metadata before the native destructor frees its own pointers.
DEFINE_HOOK(0x42A900, AStarClass_Reset_ForgetCapacity, 0x5)
{
 if(R->ECX<AStarClass*>()==&AStarClass::Instance)capacities={};return 0;
}
DEFINE_HOOK(0x64CDA0, EventGroup_Index_Begin, 0x6)
{
 BeginGroup(R->ECX(),R->EDX());return 0;
}
DEFINE_HOOK(0x64D980, EventGroup_Index_End, 0x6)
{
 EndGroup();return 0;
}
// Only replace the linear lookup, not the native event write or candidate logic.
DEFINE_HOOK_AGAIN(0x64D816, EventGroup_Index_Write, 0x6)
DEFINE_HOOK(0x64D6E0, EventGroup_Index_Write, 0x6)
{
 auto* g=Current();if(!g || !g->Valid)return 0;
 const bool second=R->Origin()==0x64D816;
 const int id=R->Stack<int>(second?0xF0:0xF8);
 const auto key=std::uint32_t(id)|(std::uint64_t(R->DL())<<32);
 AddWork(Work::EventLookups);const int index=EventIndex(*g,key);
 if(index<0)return 0;
 AddWork(Work::EventHits);R->ECX(index);R->EDI(EventClass::MegaMissionList.GetHead());
 return second?0x64D84E:0x64D718;
}
// Native ESI=scan index, [ESP+CCh]=current mover, [ESP+34h]=count.
DEFINE_HOOK(0x64D77C, EventGroup_Index_SameCell, 0x8)
{
 auto* g=Current();if(!g || !g->Valid)return 0;
 const int count=R->Stack<int>(0x34),current=R->Stack<int>(0xCC),scan=R->ESI<int>();
 if(count<1 || count>256 || current<0 || current>=count)return 0;
 if(!g->Indexed)IndexCells(*g,R->Stack<ObjectClass**>(0x28),count);
 int next=g->Next[current];while(next>=0 && next<scan)next=g->Next[next];
 if(next<0){AddWork(Work::GroupSkipped,unsigned(count-scan));R->EAX(count);return 0x64D88F;}
 AddWork(Work::GroupSkipped,unsigned(next-scan));R->ESI(next);return 0;
}
