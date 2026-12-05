#include "AIReactiveDefense.h"
#include "PlaceBuildingIdentity.h"
#include <BuildingClass.h>
#include <FootClass.h>
#include <FactoryClass.h>
#include <WeaponTypeClass.h>
#include <SessionClass.h>
#include <Ext/House/Body.h>
#include <Interop/Construction.h>
#include <Interop/RadiationPerformance.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>
#include <Phobos.h>
#include <Utilities/SavegameDef.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace {
bool Enabled=false,Diagnostics=false,Restoring=false;
int QuietDelay=300,ReserveMoney=2000,PredictFrames=120,ScanCursor=0,Frame=-1,Summary=0;
double LookAhead=20.0;
unsigned Reports=0;
unsigned long long Scans=0,SiteChecks=0,Started=0,Placed=0,Sold=0,Rejected=0,WorkTicks=0,PeakTicks=0;
std::map<std::string,double> Spacing;
struct State {
 HouseClass* Owner=nullptr;FactoryClass* Factory=nullptr;BuildingTypeClass* Type=nullptr;
 FootClass* Target=nullptr;int Next=0,LastThreat=0,UnderAttackUntil=0,Search=0,ReadySince=0;unsigned Product=0;bool Responded=false;
 std::vector<unsigned> Known;std::vector<std::string> Bypassed;
 std::vector<CoordStruct> Anchors;int AnchorFrame=-100,AnchorCount=-1;
 bool Load(PhobosStreamReader& s,bool) {return s.Process(Owner,true).Process(Factory,true).Process(Type,true).Process(Target,true)
  .Process(Next).Process(LastThreat).Process(UnderAttackUntil).Process(Search).Process(Product).Process(ReadySince).Process(Responded).Process(Known).Process(Bypassed).Success();}
 bool Save(PhobosStreamWriter& s) const {return s.Process(Owner).Process(Factory).Process(Type).Process(Target)
  .Process(Next).Process(LastThreat).Process(UnderAttackUntil).Process(Search).Process(Product).Process(ReadySince).Process(Responded).Process(Known).Process(Bypassed).Success();}
};
struct Temporary {
 BuildingClass* Building=nullptr;HouseClass* Owner=nullptr;FootClass* Target=nullptr;int LastThreat=0;bool Activated=false,SpacingExempt=false;
 bool Load(PhobosStreamReader& s,bool){return s.Process(Building,true).Process(Owner,true).Process(Target,true).Process(LastThreat).Process(Activated).Process(SpacingExempt).Success();}
 bool Save(PhobosStreamWriter& s) const{return s.Process(Building).Process(Owner).Process(Target).Process(LastThreat).Process(Activated).Process(SpacingExempt).Success();}
};
struct Motion {CoordStruct At{};int Frame=0;};
std::map<int,State> States;
std::vector<State> Loaded;
std::vector<Temporary> Towers;
std::map<FootClass*,Motion> Motions;
int Now(){return Unsorted::CurrentFrame;}
bool Active(HouseClass* h){return h && !h->Defeated && !h->IsControlledByHuman() && !h->Type->MultiplayPassive && !SessionClass::IsCampaign();}
bool Live(TechnoClass* t){return t && t->IsAlive && t->Health>0 && !t->InLimbo;}
bool Operational(BuildingClass* b){return Live(b) && b->ActuallyPlacedOnMap && b->CurrentMission!=Mission::Selling && !ConstructionInterop::BuildingPending(b);}
bool Recording(){const auto* p=RadiationPerformance::Backend;return Diagnostics || (p && *p->Enabled);}
void Trace(const char* phase,HouseClass* h,BuildingTypeClass* t=nullptr){
 if(!Recording() || Reports>=128)return;++Reports;
 Debug::Log("[AIReactiveDefense] revision=1 phase=%s house=%d type=%s frame=%d pid=%lu tick=%lu\n",phase,h?h->ArrayIndex:-1,t?t->ID:"none",Now(),GetCurrentProcessId(),GetTickCount());
}
void Restore(){if(!Restoring)return;Restoring=false;for(auto& s:Loaded)if(s.Owner)States.insert_or_assign(s.Owner->ArrayIndex,std::move(s));Loaded.clear();}
State& For(HouseClass* h){auto& s=States[h->ArrayIndex];s.Owner=h;return s;}
double MinSpacing(BuildingTypeClass* t){
 const auto it=Spacing.find(t->ID);if(it!=Spacing.end())return it->second;
 double value=0;for(const auto& [id,n]:Spacing)if(const auto* main=BuildingTypeClass::Find(id.c_str());main && PlaceBuildingIdentity::Matches(t,main))value=std::max(value,n);
 return value;
}
bool TooClose(HouseClass* h,BuildingTypeClass* t,CellStruct at,BuildingClass* ignore=nullptr){
 const double minimum=MinSpacing(t);if(minimum<=0)return false;
 const int w=t->GetFoundationWidth(),height=t->GetFoundationHeight(false);
 for(auto* b:h->Buildings){
  if(b==ignore || !Live(b) || b->CurrentMission==Mission::Selling
   || !(PlaceBuildingIdentity::Matches(b->Type,t) || PlaceBuildingIdentity::Matches(t,b->Type)))continue;
  const auto p=b->GetMapCoords();
  // Cell-square edges: adjacent foundations have zero intervening cells.
  const int dx=std::max({0,int(p.X)-int(at.X)-w,int(at.X)-int(p.X)-b->Type->GetFoundationWidth()});
  const int dy=std::max({0,int(p.Y)-int(at.Y)-height,int(at.Y)-int(p.Y)-b->Type->GetFoundationHeight(false)});
  if(double(dx)*dx+double(dy)*dy<minimum*minimum)return true;
 }
 return false;
}
bool Enemy(FootClass* t,HouseClass* owner){
 return Live(t) && t->Owner && !owner->IsAlliedWith(t->Owner) && t->DiscoveredByComputer
  && t->VisualCharacter(true,owner)!=VisualType::Hidden && t->GetTechnoType()->ThreatPosed>0;
}
double Distance2(CoordStruct a,CoordStruct b){const double x=double(a.X)-b.X,y=double(a.Y)-b.Y;return x*x+y*y;}
bool NearBase(State& s,CoordStruct at,CoordStruct* anchor=nullptr){
 double best=LookAhead*Unsorted::LeptonsPerCell;best*=best;bool found=false;
 for(const auto& p:s.Anchors){
  const double d=Distance2(p,at);
  if(d<best){best=d;found=true;if(anchor)*anchor=p;}
 }
 return found;
}
void RegisterTemporary(BuildingClass* b,State& s,bool exempt=false){
 if(!b || b->Owner!=s.Owner)return;
 for(auto& p:Towers)if(p.Building==b){p.SpacingExempt|=exempt;return;}
 Towers.push_back({b,s.Owner,s.Target,Now(),false,exempt});Trace("temporary-reserved",s.Owner,b->Type);
}
void ReviewEmergency(State& s){
 if(s.UnderAttackUntil<=Now())return;
 for(auto* b:s.Owner->Buildings)if(Live(b)){
  const auto id=unsigned(b->UniqueID);if(std::binary_search(s.Known.begin(),s.Known.end(),id))continue;
  s.Known.insert(std::lower_bound(s.Known.begin(),s.Known.end(),id),id);
  if(MinSpacing(b->Type)>0 && TooClose(s.Owner,b->Type,b->GetMapCoords(),b)){
   RegisterTemporary(b,s,true);
   if(std::find(s.Bypassed.begin(),s.Bypassed.end(),b->Type->ID)==s.Bypassed.end())s.Bypassed.emplace_back(b->Type->ID);
  }
 }
}
bool Funds(State& s,int cost){return s.Owner->HasFullPower() && s.Owner->Available_Money()>=cost
 && (s.UnderAttackUntil>Now() || s.Owner->Available_Money()-cost>=ReserveMoney);}
BuildingTypeClass* Choose(State& s){
 const auto* rules=RulesClass::Instance;
 const auto& list=s.Owner->SideIndex==0?rules->AlliedBaseDefenses:(s.Owner->SideIndex==1?rules->SovietBaseDefenses:rules->ThirdBaseDefenses);
 BuildingTypeClass* best=nullptr;int cost=INT_MAX;
 const bool air=s.Target->IsInAir(),inf=s.Target->WhatAmI()==AbstractType::Infantry;
 for(auto* type:list){
  if(!type || type->BuildCat!=BuildCat::Combat || type->PowersUpBuilding[0] || type->CanBeOccupied || type->Bunker)continue;
  // Native defense-list builders gate parent-country ownership and the
  // house tech level before checking prerequisites (507B80/507D70/507F60).
  if(type->TechLevel<0 || type->TechLevel>s.Owner->TechLevel || !s.Owner->InOwners(type))continue;
  if((air?type->AntiAirValue:inf?type->AntiInfantryValue:type->AntiArmorValue)<=0)continue;
  auto* weapon=type->GetWeapon(0);if(!weapon || !weapon->WeaponType)continue;
  const int value=std::max(0,type->GetActualCost(s.Owner));
  if((value>cost || (value==cost && best && type->TechLevel>=best->TechLevel)) || !Funds(s,value) || s.Owner->CanBuild(type,false,true)!=CanBuildResult::Buildable)continue;
  auto* builder=type->FindFactory(true,true,true,s.Owner);
  if(!builder || !Operational(builder) || !builder->HasPower || builder->Deactivated)continue;
  best=type;cost=value;
 }
 return best;
}
void Cancel(State& s){
 auto* factory=s.Factory;
 if(factory && FactoryClass::Array.FindItemIndex(factory)>=0){
  ConstructionInterop::ExternalFactory(factory,3);
  if(FactoryClass::Array.FindItemIndex(factory)>=0)GameDelete(factory);
 }
 s.Factory=nullptr;s.Type=nullptr;s.Product=0;s.ReadySince=0;s.Next=Now()+150;
}
bool Start(State& s){
 if(s.Factory || s.Responded || !s.Owner->Production || !ConstructionInterop::ExternalFactory(nullptr,0))return false;
 auto* type=Choose(s);if(!type){s.Next=Now()+90;return false;}
 auto* factory=GameCreate<FactoryClass>();factory->Owner=s.Owner;s.Factory=factory;
 if(!factory->DemandProduction(type,s.Owner,false)){GameDelete(factory);s.Factory=nullptr;return false;}
 s.Responded=true;s.Factory=factory;s.Type=type;s.Search=0;s.ReadySince=0;s.Product=factory->Object?factory->Object->UniqueID:0;
 factory->Unsuspend(false);
 ++Started;Trace("preparing",s.Owner,type);return true;
}
bool Site(State& s,CellStruct at){
 ++SiteChecks;
 auto* type=s.Type;auto& map=MapClass::Instance;
 if(!map.IsWithinUsableArea(at,false) || !AIReactiveDefense::AllowsSite(s.Owner,type,at))return false;
 auto p=CellClass::Cell2Coord(at);p.X+=(type->GetFoundationWidth()-1)*128;p.Y+=(type->GetFoundationHeight(false)-1)*128;
 // Prefer a site that can actually cover the current enemy, not the
 // prediction point used only to start preproduction.
 int range=0;for(int i=0;i<2;++i){const auto* w=type->GetWeapon(i);if(w && w->WeaponType)range=std::max(range,w->WeaponType->Range);}
 if(Distance2(p,s.Target->Location)>double(range)*range)return false;
 RectangleStruct rect{at.X,at.Y,type->GetFoundationWidth(),type->GetFoundationHeight(false)};
 using Area=bool(__thiscall*)(MapClass*,RectangleStruct*,int);
 using Proximity=bool(__thiscall*)(HouseClass*,BuildingTypeClass*,CellStruct*);
 return reinterpret_cast<Area>(0x586780)(&map,&rect,s.Owner->ArrayIndex)
  && type->CanCreateHere(at,s.Owner) && reinterpret_cast<Proximity>(0x50B760)(s.Owner,type,&at);
}
void Work(State& s){

 const bool threatNear=Enemy(s.Target,s.Owner) && NearBase(s,s.Target->Location);
 if(!Enemy(s.Target,s.Owner) || (!threatNear && Now()-s.LastThreat>120)){
  if(s.Factory && Now()-s.LastThreat>=QuietDelay){Trace("preparation-cancelled",s.Owner,s.Type);Cancel(s);}return;
 }
 if(threatNear)s.LastThreat=Now();
 if(!s.Factory){Start(s);return;}
 auto* factory=s.Factory;if(!s.Type || !factory->Object)return;
 if(ConstructionInterop::FactoryState(factory)==2)return;
 auto* builder=s.Type->FindFactory(true,true,true,s.Owner);
 if(!builder || !Operational(builder) || !builder->HasPower || builder->Deactivated || !s.Owner->Production){factory->Suspend(false);return;}
 if(!factory->IsDone()){if(factory->IsSuspended && !factory->IsManual)factory->Unsuspend(false);return;}
 if(!s.ReadySince)s.ReadySince=Now();
 CoordStruct anchor;if(!NearBase(s,s.Target->Location,&anchor))return;
 // 24 deterministic candidates per review, never a synchronous map search.
 for(int n=0;n<24;++n){
  const int i=s.Search++%2401,x=i%49-24,y=i/49-24;
  CellStruct at=CellClass::Coord2Cell(anchor);at.X+=short(x);at.Y+=short(y);
  if(!Site(s,at))continue;
  auto* reserved=reinterpret_cast<BuildingClass*>(ConstructionInterop::ExternalFactory(s.Factory,4));
  const bool exempt=s.UnderAttackUntil>Now() && TooClose(s.Owner,s.Type,at);
  RegisterTemporary(reserved,s,exempt);
  const auto oldTarget=s.Target;const int main=s.Owner->ProducingBuildingTypeIndex;
  const bool success=ConstructionInterop::ExternalFactory(s.Factory,2,&at)!=0;
  s.Owner->ProducingBuildingTypeIndex=main;
  if(success){
   if(exempt && s.Type && std::find(s.Bypassed.begin(),s.Bypassed.end(),s.Type->ID)==s.Bypassed.end())s.Bypassed.emplace_back(s.Type->ID);
   s.Target=oldTarget;
   for(auto* b:s.Owner->Buildings)if(Live(b) && (b->UniqueID==s.Product
    || (b->GetMapCoords()==at && s.Type && PlaceBuildingIdentity::Matches(b->Type,s.Type)))){RegisterTemporary(b,s,exempt);break;}
   if(s.Factory)RegisterTemporary(reinterpret_cast<BuildingClass*>(ConstructionInterop::ExternalFactory(s.Factory,4)),s,exempt);
   // Place_Object may already delete the native factory through Detach.
   if(s.Factory && ConstructionInterop::FactoryState(s.Factory)==2)return;
   Cancel(s);return;
  }
  std::erase_if(Towers,[&](const auto& t){return t.Building==reserved && !t.Activated;});
  ++Rejected;break;
 }
 if(Now()-s.ReadySince>600){Trace("placement-deferred",s.Owner,s.Type);Cancel(s);}
}
}

bool AIReactiveDefense::AllowsSite(HouseClass* h,BuildingTypeClass* type,const CellStruct& at){
 if(Spacing.empty() || !Active(h) || !type || MinSpacing(type)<=0)return true;
 const auto it=States.find(h->ArrayIndex);
 if(it!=States.end() && it->second.UnderAttackUntil>Now()){
  const bool used=std::any_of(it->second.Bypassed.begin(),it->second.Bypassed.end(),[&](const auto& id){const auto* t=BuildingTypeClass::Find(id.c_str());return t && (PlaceBuildingIdentity::Matches(type,t) || PlaceBuildingIdentity::Matches(t,type));});
  if(!used)return true;
 }
 return !TooClose(h,type,at);
}
bool AIReactiveDefense::OwnsFactory(FactoryClass* factory){if(!Enabled || !factory || Phobos::IsLoadingSaveGame)return false;Restore();for(const auto& [id,s]:States)if(s.Factory==factory)return true;return false;}
void AIReactiveDefense::ObserveDamage(TechnoClass* target,TechnoClass* attacker,int damage){
 if((!Enabled && Spacing.empty()) || damage<=0 || !target || !attacker || target->WhatAmI()!=AbstractType::Building
  || !Active(target->Owner) || !attacker->Owner || target->Owner->IsAlliedWith(attacker->Owner))return;
 Restore();auto& s=For(target->Owner);
 if(s.UnderAttackUntil<=Now()){s.Known.clear();for(auto* b:s.Owner->Buildings)if(b)s.Known.push_back(b->UniqueID);std::sort(s.Known.begin(),s.Known.end());}
 s.UnderAttackUntil=Now()+180;s.LastThreat=Now();
 if(attacker->WhatAmI()==AbstractType::Unit || attacker->WhatAmI()==AbstractType::Infantry || attacker->WhatAmI()==AbstractType::Aircraft)s.Target=static_cast<FootClass*>(attacker);
}
void AIReactiveDefense::Tick(){
 if((!Enabled && Spacing.empty()) || Frame==Now())return;Frame=Now();Restore();
 LARGE_INTEGER begin{};if(Recording())QueryPerformanceCounter(&begin);
 if(Enabled)for(auto* h:HouseClass::Array)if(Active(h))For(h);
 for(auto& [id,s]:States)if(Active(s.Owner) && (s.AnchorCount!=s.Owner->Buildings.Count || Now()-s.AnchorFrame>=30)){
  s.AnchorCount=s.Owner->Buildings.Count;s.AnchorFrame=Now();s.Anchors.clear();
  for(auto* b:s.Owner->Buildings)if(Operational(b))s.Anchors.push_back(b->GetCoords());
 }
 if(Enabled){
  for(int n=0;n<std::min(32,FootClass::Array.Count);++n){
   if(ScanCursor>=FootClass::Array.Count)ScanCursor=0;auto* t=FootClass::Array[ScanCursor++];++Scans;
   if(!Live(t))continue;const auto pos=t->Location;CoordStruct predicted=pos;
   const auto last=Motions.find(t);
   if(last!=Motions.end() && Now()>last->second.Frame){
    const double factor=double(PredictFrames)/(Now()-last->second.Frame);
    predicted.X+=int(std::clamp((pos.X-last->second.At.X)*factor,-4096.0,4096.0));
    predicted.Y+=int(std::clamp((pos.Y-last->second.At.Y)*factor,-4096.0,4096.0));
   }
   Motions[t]={pos,Now()};
   for(auto& [id,s]:States)if(Active(s.Owner) && Enemy(t,s.Owner) && (NearBase(s,pos) || NearBase(s,predicted))){
    if(!Enemy(s.Target,s.Owner) || Distance2(pos,CellClass::Cell2Coord(s.Owner->Base.Center))<Distance2(s.Target->Location,CellClass::Cell2Coord(s.Owner->Base.Center)))s.Target=t;
    s.LastThreat=Now();
   }
  }
 }
 for(auto& [id,s]:States)if(!Active(s.Owner) && s.Factory)Cancel(s);
 // Cached tracked buildings only; sale is native and ownership is rechecked.
 for(size_t i=0;i<Towers.size();){
  auto& p=Towers[i];if(!p.Building || !Active(p.Owner) || p.Building->Owner!=p.Owner || p.Building->CurrentMission==Mission::Selling){Towers.erase(Towers.begin()+i);continue;}
  if(!Operational(p.Building)){++i;continue;}
  if(!p.Activated){p.Activated=true;p.LastThreat=Now();++Placed;Trace("temporary-operational",p.Owner,p.Building->Type);}
  const auto it=States.find(p.Owner->ArrayIndex);
  if(it!=States.end() && ((Enemy(p.Target,p.Owner) && NearBase(it->second,p.Target->Location)) || (Enemy(it->second.Target,p.Owner) && NearBase(it->second,it->second.Target->Location)) || it->second.UnderAttackUntil>Now()))p.LastThreat=Now();
  if(Now()-p.LastThreat<QuietDelay || ConstructionInterop::BuildingPending(p.Building)){++i;continue;}
  auto* b=p.Building;Trace("temporary-sold",p.Owner,b->Type);Towers.erase(Towers.begin()+i);++Sold;b->Sell(-1);
 }
 for(auto& [id,s]:States)if(Active(s.Owner)){
  if(s.Factory && FactoryClass::Array.FindItemIndex(s.Factory)>=0){
   if(!s.Factory->Object && ConstructionInterop::FactoryState(s.Factory)==0)Cancel(s);
   else ConstructionInterop::ExternalFactory(s.Factory,1);
  }
  if(Now()-s.LastThreat>=QuietDelay && (!Enemy(s.Target,s.Owner) || !NearBase(s,s.Target->Location))){s.Responded=false;s.Bypassed.clear();s.Target=nullptr;}
  if(Now()>=s.Next){s.Next=Now()+8;ReviewEmergency(s);if(Enabled)Work(s);}
 }
 if(begin.QuadPart){LARGE_INTEGER end;QueryPerformanceCounter(&end);const auto t=static_cast<unsigned long long>(end.QuadPart-begin.QuadPart);WorkTicks+=t;PeakTicks=std::max(PeakTicks,t);}
 if(Recording() && Now()-Summary>=300){Summary=Now();LARGE_INTEGER freq;QueryPerformanceFrequency(&freq);
  Debug::Log("[AIReactiveDefense] revision=1 phase=summary scans=%llu site-checks=%llu started=%llu placed=%llu sold=%llu rejected=%llu work-us=%.1f peak-us=%.1f frame=%d pid=%lu tick=%lu\n",Scans,SiteChecks,Started,Placed,Sold,Rejected,WorkTicks*1e6/freq.QuadPart,PeakTicks*1e6/freq.QuadPart,Now(),GetCurrentProcessId(),GetTickCount());}
}
void AIReactiveDefense::LoadRules(CCINIClass* ini){
 if(ini->Exists("AI","AI.ReactiveDefense"))Enabled=ini->ReadBool("AI","AI.ReactiveDefense",Enabled);
 Diagnostics=ini->ReadBool("AI","AI.ReactiveDefense.Diagnostics",Diagnostics);
 QuietDelay=std::max(1,ini->ReadInteger("AI","AI.ReactiveDefense.QuietDelay",QuietDelay));
 ReserveMoney=std::max(0,ini->ReadInteger("AI","AI.ReactiveDefense.ReserveMoney",ReserveMoney));
 PredictFrames=std::clamp(ini->ReadInteger("AI","AI.ReactiveDefense.PredictFrames",PredictFrames),0,600);
 const double range=ini->ReadDouble("AI","AI.ReactiveDefense.LookAhead",LookAhead);if(std::isfinite(range))LookAhead=std::clamp(range,1.0,64.0);
 for(auto* type:BuildingTypeClass::Array)if(ini->Exists(type->ID,"AI.Defense.MinSpacing")){
  const double value=ini->ReadDouble(type->ID,"AI.Defense.MinSpacing",0.0);if(std::isfinite(value))Spacing[type->ID]=std::max(0.0,value);
 }
 Debug::Log("[AIReactiveDefense] revision=1 state=%s spacing-types=%u quiet-delay=%d reserve=%d look-ahead=%.2f prediction=%d pid=%lu tick=%lu\n",Enabled?(ConstructionInterop::ExternalFactory(nullptr,0)?"ready":"blocked-companion-service"):"disabled",unsigned(Spacing.size()),QuietDelay,ReserveMoney,LookAhead,PredictFrames,GetCurrentProcessId(),GetTickCount());
}
void AIReactiveDefense::PointerGotInvalid(void* p,bool removed){
 if(!removed || (!Enabled && Spacing.empty()))return;Motions.erase(static_cast<FootClass*>(p));
 for(auto& [id,s]:States){if(s.Owner==p){Cancel(s);s.Owner=nullptr;}if(s.Factory==p)s.Factory=nullptr;if(s.Type==p)s.Type=nullptr;if(s.Target==p)s.Target=nullptr;}
 for(auto& t:Towers){if(t.Building==p)t.Building=nullptr;if(t.Owner==p)t.Owner=nullptr;if(t.Target==p)t.Target=nullptr;}
}
void AIReactiveDefense::Clear(){States.clear();Loaded.clear();Towers.clear();Motions.clear();Spacing.clear();Enabled=Diagnostics=Restoring=false;QuietDelay=300;ReserveMoney=2000;PredictFrames=120;LookAhead=20;ScanCursor=0;Frame=-1;Summary=0;Reports=0;Scans=SiteChecks=Started=Placed=Sold=Rejected=WorkTicks=PeakTicks=0;}
bool AIReactiveDefense::SaveGlobals(PhobosStreamWriter& s){
 Restore();std::vector<State> states;for(const auto& [id,p]:States)states.push_back(p);
 const std::vector<std::pair<std::string,double>> values(Spacing.begin(),Spacing.end());
 return s.Process(Enabled).Process(Diagnostics).Process(QuietDelay).Process(ReserveMoney).Process(PredictFrames).Process(LookAhead).Process(values).Process(states).Process(Towers).Success();
}
bool AIReactiveDefense::LoadGlobals(PhobosStreamReader& s){
 Clear();Restoring=true;std::vector<std::pair<std::string,double>> values;
 s.Process(Enabled).Process(Diagnostics).Process(QuietDelay).Process(ReserveMoney).Process(PredictFrames).Process(LookAhead).Process(values).Process(Loaded,true).Process(Towers,true);
 if(!s.Success() || values.size()>65536 || Loaded.size()>65536 || Towers.size()>65536 || QuietDelay<1 || ReserveMoney<0 || PredictFrames<0 || PredictFrames>600 || !std::isfinite(LookAhead) || LookAhead<1 || LookAhead>64)return false;
 for(const auto& [id,value]:values)if(id.empty() || !std::isfinite(value) || value<0 || !Spacing.emplace(id,value).second)return false;
 return true;
}

DEFINE_EXPORT(unsigned, Phobos_AIReactiveOwnsFactory, const FactoryClass* factory) {return AIReactiveDefense::OwnsFactory(const_cast<FactoryClass*>(factory))?1u:0u;}

DEFINE_EXPORT(unsigned, Phobos_AIReactiveAllowsConstructionSite, const BuildingClass* site, const BuildingTypeClass* type, const CellStruct* cell) {
 if(Phobos::IsLoadingSaveGame || !site || !cell || !type)return 1;
 // An already accepted emergency order keeps its spacing exception while
 // its core travels. Physical terrain/occupancy checks remain with the core.
 for(const auto& p:Towers)if(p.Building==site && p.Owner==site->Owner && !p.Activated && p.SpacingExempt)return 1;
 return AIReactiveDefense::AllowsSite(site->Owner,const_cast<BuildingTypeClass*>(type),*cell)?1u:0u;
}
