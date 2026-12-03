#include "PlaceBuildingIdentity.h"
#include <Ext/BuildingType/Body.h>
#include <Ext/House/Body.h>
#include <BuildingClass.h>
#include <Phobos.h>
#include <Utilities/Debug.h>
#include <algorithm>
#include <map>
#include <vector>
namespace {
std::map<CounterClass*,HouseClass*> Counters;
std::vector<std::vector<int>> Parents;
std::vector<bool> MainTypes;
bool Ready=false,Enabled=false;
void Build(){
 if(Ready)return;Ready=true;Enabled=false;
 const int count=BuildingTypeClass::Array.Count;Parents.assign(count,{});MainTypes.assign(count,false);
 for(auto* main:BuildingTypeClass::Array){
  auto* ext=BuildingTypeExt::TryFetch(main);
  if(!ext||!ext->PlaceBuilding_Extra||!ext->PlaceBuilding_CountAsMain)continue;
  const auto add=[&](const auto& types){for(auto* child:types)if(child&&child!=main){const int i=child->ArrayIndex;if(i>=0&&i<count)Parents[i].push_back(main->ArrayIndex);}};
  add(ext->PlaceBuilding_OnLand);add(ext->PlaceBuilding_OnWater);
 }
 // Shared/nested/cyclic references visit each ancestor once.
 const auto direct=Parents;
 for(int i=0;i<count;++i){std::vector<bool> seen(count,false);seen[i]=true;std::vector<int> pending=direct[i],out;
  while(!pending.empty()){const int p=pending.back();pending.pop_back();if(p<0||p>=count||seen[p])continue;seen[p]=true;out.push_back(p);pending.insert(pending.end(),direct[p].begin(),direct[p].end());}
  std::sort(out.begin(),out.end());Parents[i]=std::move(out);for(int p:Parents[i])MainTypes[p]=true;Enabled=Enabled||!Parents[i].empty();
 }
}
void Adjust(CounterClass* counter,int index,int delta){
 if(Phobos::IsLoadingSaveGame)return;
 const auto binding=Counters.find(counter);if(binding==Counters.end())return;
 Build();if(!Enabled||index<0||index>=int(Parents.size()))return;
 for(int parent:Parents[index])if(counter->EnsureItem(parent))counter->Items[parent]+=delta;
 // Total remains physical; owned/produced counters and build limits are untouched.
}
}
void PlaceBuildingIdentity::Bind(HouseClass* house){Counters[&house->ActiveBuildingTypes]=house;}
void PlaceBuildingIdentity::Unbind(HouseClass* house){Counters.erase(&house->ActiveBuildingTypes);}
void PlaceBuildingIdentity::Clear(){Counters.clear();Parents.clear();MainTypes.clear();Ready=Enabled=false;}
void PlaceBuildingIdentity::Invalidate(){Ready=false;}
void PlaceBuildingIdentity::Configure(){
 Invalidate();Build();unsigned relationships=0;for(const auto& p:Parents)relationships+=unsigned(p.size());
 for(auto* house:HouseClass::Array)Bind(house);
 Debug::Log("place-identity: revision=1 state=%s relationships=%u counters=active-buildings limits=independent pid=%lu tick=%lu\n",Enabled?"ready":"inactive",relationships,GetCurrentProcessId(),GetTickCount());
}
bool PlaceBuildingIdentity::Matches(const BuildingTypeClass* actual,const BuildingTypeClass* requested){
 if(actual==requested)return true;if(!actual||!requested)return false;Build();const int index=actual->ArrayIndex;
 return index>=0&&index<int(Parents.size())&&std::binary_search(Parents[index].begin(),Parents[index].end(),requested->ArrayIndex);
}
bool PlaceBuildingIdentity::IsHiddenAIForm(const BuildingTypeClass* type,HouseClass* house){
 if(!type || !house || type->TechLevel>=0)return false;
 Build();const int index=type->ArrayIndex;
 if(index<0 || index>=int(Parents.size()))return false;
 for(int parent:Parents[index]){
  const auto* main=BuildingTypeClass::Array.Items[parent];
  if(main->TechLevel>=0 && main->TechLevel<=house->TechLevel && main->AIBuildThis
   && house->CanExpectToBuild(main,house->Type->FindParentCountryIndex()))return true;
 }
 return false;
}
void PlaceBuildingIdentity::AppendIdentities(BuildingTypeClass* actual,std::vector<BuildingTypeClass*>& types){
 if(!actual)return;Build();
 const auto append=[&](BuildingTypeClass* type){if(std::find(types.begin(),types.end(),type)==types.end())types.push_back(type);};
 append(actual);const int index=actual->ArrayIndex;
 if(index>=0 && index<int(Parents.size()))for(int parent:Parents[index])append(BuildingTypeClass::Array.Items[parent]);
}
// Query view consumers must remove every logical identity of an unfinished
// site, without changing the physical owned/build-limit counters.
DEFINE_EXPORT(int, Phobos_ConstructionIdentityAliases, const BuildingTypeClass* type,int* output,int capacity){
 Build();if(!type)return 0;const int index=type->ArrayIndex;
 if(index<0||index>=int(Parents.size()))return 0;
 int count=0;const auto add=[&](int value){if(output&&count<capacity)output[count]=value;++count;};
 add(index);for(int parent:Parents[index])add(parent);return count;
}
// Successful native tails: Total committed, ESI=this, EBX=index, ECX=Items.
// Replay POP ESI / MOV EAX,[ECX+EBX*4] / POP EBX. Refresh a relocated Items.
static_assert(sizeof(CounterClass)==0x14&&offsetof(CounterClass,Total)==0x10);
static_assert(offsetof(HouseClass,OwnedBuildingTypes)==0x5500&&offsetof(HouseClass,ActiveBuildingTypes)==0x5550);
DEFINE_HOOK(0x49FA54, Counter_Increment_PlaceBuildingIdentity, 0x5){
 auto* counter=R->ESI<CounterClass*>();Adjust(counter,R->EBX<int>(),1);R->ECX(counter->Items);return 0;
}
DEFINE_HOOK(0x49FAC4, Counter_Decrement_PlaceBuildingIdentity, 0x5){
 auto* counter=R->ESI<CounterClass*>();Adjust(counter,R->EBX<int>(),-1);R->ECX(counter->Items);return 0;
}
// Base::GetBuildingForNode: widen only the type test after native coordinate
// and owner checks; retain the native upgrade fallback and return sequence.
DEFINE_HOOK(0x42E8C4, Base_GetBuildingForNode_PlaceBuildingIdentity, 0x8){
 auto* building=R->EBX<BuildingClass*>();auto* requested=R->EBP<BuildingTypeClass*>();
 return PlaceBuildingIdentity::Matches(building->Type,requested)?0x42E8CC:0;
}
// FindBuildingOfType has an OwnedBuildingTypes early-out. Let a live alias
// pass that existence gate without modifying the owned/build-limit counter.
// Covered PUSH EAX + LEA ECX,[EBX+5500h]; skipping the CALL also skips its
// argument push, so the stack at4FD079 is the same as after native RET4.
DEFINE_HOOK(0x4FD06D, House_FindBuildingOfType_PlaceBuildingIdentityGate, 0x7){
 auto* house=R->EBX<HouseClass*>();const int index=R->EAX<int>();
 if(index<0||index>=BuildingTypeClass::Array.Count)return 0;
 Build();if(index>=int(MainTypes.size())||!MainTypes[index])return 0;
 const int count=house->ActiveBuildingTypes.GetItemCount(index);
 if(count>0&&!house->OwnedBuildingTypes.GetItemCount(index)){R->EAX(count);return 0x4FD079;}
 return 0;
}
// Type comparison inside the existing owned-building walk. InLimbo and
// optional sector checks retain their original paths.
DEFINE_HOOK(0x4FD0C5, House_FindBuildingOfType_PlaceBuildingIdentityMatch, 0x6){
 const int index=R->Stack<int>(0x24);if(index<0||index>=BuildingTypeClass::Array.Count)return 0;
 return PlaceBuildingIdentity::Matches(R->ESI<BuildingClass*>()->Type,BuildingTypeClass::Array[index])?0x4FD0CB:0x4FD0F2;
}
