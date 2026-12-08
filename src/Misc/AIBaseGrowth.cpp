#include <Ext/TerrainType/Body.h>
#include "AIBaseGrowth.h"
#include "AIStrategy.h"
#include "AITaskObserver.h"
#include "AITaskRegistry.h"
#include "AITaskArbiter.h"
#include "AIConstructionPlanner.h"
#include "AITechRoutes.h"
#include "PlaceBuildingIdentity.h"
#include <Ext/House/Body.h>
#include <Ext/Rules/Body.h>
#include <Ext/BuildingType/Body.h>
#include <Ext/TechnoType/Body.h>
#include <Ext/Unit/Body.h>
#include <Interop/Construction.h>
#include <BuildingClass.h>
#include <UnitClass.h>
#include <FactoryClass.h>
#include <MapClass.h>
#include <ScenarioClass.h>
#include <SessionClass.h>
#include <TeamClass.h>
#include <ScriptClass.h>
#include <CCINIClass.h>
#include <Unsorted.h>
#include <Phobos.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>
#include <Utilities/SavegameDef.h>
#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <unordered_set>

namespace
{
bool Expand=true,Diagnostics=false,Restoring=false;
int RetryDelay=900,StallDelay=900,ProbeBudget=16,Frame=-1,HouseCursor=0;
unsigned Reports=0;
int SummaryFrame=0;
unsigned long long Reviews=0,Slots=0,Probes=0,Added=0,Requests=0,Deployments=0,DeferredJobs=0,WorkTicks=0,PeakTicks=0;
struct Timer {
    LARGE_INTEGER Start{};
    Timer(){if(Diagnostics)QueryPerformanceCounter(&Start);}
    ~Timer(){if(Start.QuadPart){LARGE_INTEGER end;QueryPerformanceCounter(&end);const auto elapsed=static_cast<unsigned long long>(end.QuadPart-Start.QuadPart);WorkTicks+=elapsed;PeakTicks=std::max(PeakTicks,elapsed);}}
};
std::map<std::string,std::vector<int>> Counts,Extras;
std::vector<std::string> Fortifications;
struct LocalPlan {
    BuildingClass* Yard=nullptr;BuildingTypeClass* Type=nullptr;CellStruct At=CellStruct::Empty;bool Extra=false,Offered=false;
    bool Load(PhobosStreamReader& s,bool){return s.Process(Yard,true).Process(Type,true).Process(At).Process(Extra).Process(Offered).Success();}
    bool Save(PhobosStreamWriter& s)const{return s.Process(Yard).Process(Type).Process(At).Process(Extra).Process(Offered).Success();}
};
struct Bootstrap {
    BuildingClass* Yard=nullptr;BuildingTypeClass* Work=nullptr;
    bool Load(PhobosStreamReader& s,bool){return s.Process(Yard,true).Process(Work,true).Success();}
    bool Save(PhobosStreamWriter& s)const{return s.Process(Yard).Process(Work).Success();}
};
struct State
{
    HouseClass* Owner=nullptr;
    UnitTypeClass* Type=nullptr;
    BuildingTypeClass *Yard=nullptr,*Power=nullptr,*Refinery=nullptr,*Work=nullptr;
    UnitClass* Unit=nullptr;
    BuildingClass *Producer=nullptr,*Deployed=nullptr;
    BuildingClass* ForwardYard=nullptr;
    std::vector<FootClass*> Guards;
    std::vector<BuildingClass*> Anchors;
    std::vector<Bootstrap> NewBases;
    std::vector<LocalPlan> LocalPlans;
    std::vector<int> Blocked;
    CellStruct Source=CellStruct::Empty,At=CellStruct::Empty,Move=CellStruct::Empty;
    CellStruct PowerAt=CellStruct::Empty,RefineryAt=CellStruct::Empty,WorkAt=CellStruct::Empty;
    int Phase=0,Next=0,Review=0,GoalReview=0,FactoryProgress=-1,Cursor=0,Radius=0,Ring=0,Pass=0,Stage=0,Offset=0,Started=0,Progress=0,Distance=INT_MAX;
    bool Ore=false,MoveIssued=false,Spare=false;
    CellStruct ForwardCenter=CellStruct::Empty;
    int LocalReview=0;
    AITaskRegistry::ID Task=0;
    template<class S> bool Serialize(S& s,bool pointers) {
        return s.Process(Owner,pointers).Process(Type,pointers).Process(Yard,pointers).Process(Power,pointers)
          .Process(Refinery,pointers).Process(Work,pointers).Process(Unit,pointers).Process(Producer,pointers).Process(Deployed,pointers)
          .Process(Anchors,pointers).Process(NewBases,pointers).Process(LocalPlans,pointers).Process(Blocked).Process(Source).Process(At).Process(Move).Process(PowerAt).Process(RefineryAt).Process(WorkAt)
          .Process(Phase).Process(Next).Process(Review).Process(GoalReview).Process(FactoryProgress).Process(Cursor).Process(Radius).Process(Ring).Process(Pass).Process(Stage).Process(Offset)
          .Process(Started).Process(Progress).Process(Distance).Process(Ore).Process(MoveIssued).Process(Spare).Process(ForwardCenter).Process(ForwardYard,pointers).Process(Guards,pointers).Process(LocalReview).Process(Task).Success();
    }
    bool Load(PhobosStreamReader& s,bool) {return Serialize(s,true);}
    bool Save(PhobosStreamWriter& s) const {return const_cast<State*>(this)->Serialize(s,false);}
};
std::map<int,State> States;
std::vector<State> Loaded;
std::unordered_set<FootClass*> Reservations;
std::map<FootClass*,std::array<int,5>> SpareObservations;
FootClass* Command=nullptr;
int Now(){return Unsorted::CurrentFrame;}
void Restore(){if(Restoring){for(auto& s:Loaded)if(s.Owner){if(s.Unit && s.Phase>=1 && s.Phase<=4)Reservations.insert(s.Unit);States[s.Owner->ArrayIndex]=std::move(s);}Loaded.clear();Restoring=false;}}
bool Alive(const TechnoClass* t){return t && t->IsAlive && t->Health>0;}
bool Active(HouseClass* h){return AIConstructionPlanner::Enabled(h) && !h->Defeated && !h->Type->MultiplayPassive;}
bool Usable(BuildingClass* b){return Alive(b) && b->IsOnMap && !b->InLimbo && b->CurrentMission!=Mission::Construction
    && b->CurrentMission!=Mission::Selling && !ConstructionInterop::BuildingPending(b);}
void Trace(const char* phase,const State& s,const char* reason="none") {
    AITaskRegistry::SetPhase(s.Task,s.Phase>=4?AITaskRegistry::Phase::Executing:s.Phase==3?AITaskRegistry::Phase::Assigned:s.Phase==2?AITaskRegistry::Phase::Producing:AITaskRegistry::Phase::Requested);
    AITaskObserver::ExpansionEvent(s.Owner,phase,s.Work?s.Work->ID:"none",s.At,reason);
    if(!Diagnostics && Reports>=128)return;if(Reports++>=512)return;
    Debug::Log("[AIBaseGrowth] revision=3 phase=%s task=%llu house=%d type=%s unit=%u cell=%d,%d reason=%s frame=%d pid=%lu tick=%lu\n",
       phase,s.Task,s.Owner?s.Owner->ArrayIndex:-1,s.Work?s.Work->ID:"none",s.Unit?s.Unit->UniqueID:0,s.At.X,s.At.Y,reason,Now(),GetCurrentProcessId(),GetTickCount());
}
void TraceLocal(const char* phase,const State& s,const LocalPlan& p) {
    if(Reports++>=512)return;
    const auto cell=p.At==CellStruct::Empty && p.Yard?p.Yard->GetMapCoords():p.At;
    Debug::Log("[AIBaseGrowth] revision=3 phase=%s house=%d type=%s yard=%u cell=%d,%d frame=%d pid=%lu tick=%lu\n",
      phase,s.Owner?s.Owner->ArrayIndex:-1,p.Type?p.Type->ID:"none",p.Yard?p.Yard->UniqueID:0,cell.X,cell.Y,Now(),GetCurrentProcessId(),GetTickCount());
}
int Distance(CellStruct a,CellStruct b){const int x=a.X-b.X,y=a.Y-b.Y;return x*x+y*y;}
bool Matches(BuildingTypeClass* actual,BuildingTypeClass* expected){return PlaceBuildingIdentity::Matches(actual,expected);}
bool IsFactory(BuildingTypeClass* t,AbstractType kind){return t->Factory==kind;}
int Role(BuildingTypeClass* t) {
    if(t->SuperWeapon>=0 || t->SuperWeapon2>=0)return 0;
    const auto* rules=RulesClass::Instance;
    const auto listed=[&](const auto& list){for(auto* entry:list)if(Matches(t,entry))return true;return false;};
    if(listed(rules->BuildWeapons))return 1;
    if(listed(rules->BuildHelipad))return 2;
    if(listed(rules->BuildBarracks))return 3;
    if(listed(rules->Shipyard) || listed(rules->BuildNavalYard))return 4;
    if(IsFactory(t,AbstractType::UnitType))return t->Naval?4:1;
    if(IsFactory(t,AbstractType::AircraftType))return 2;
    if(IsFactory(t,AbstractType::InfantryType))return 3;
    return -1;
}
int TargetCount(HouseClass* h,BuildingTypeClass* type) {
    const int d=h->GetAIDifficultyIndex();
    const auto base=Counts.find(type->ID),extra=Extras.find(type->ID);
    const int normal=base!=Counts.end() && d<int(base->second.size())?std::max(1,base->second[d]):1;
    const int additional=extra!=Extras.end() && d<int(extra->second.size())?std::max(0,extra->second[d]):0;
    return int(std::min<long long>(INT_MAX,static_cast<long long>(normal)+additional));
}
bool Allowed(HouseClass* h,BuildingTypeClass* t) {
    return t && (t->AIBuildThis || (t->BuildCat==BuildCat::Combat && (AIStrategy::CaptureBases(h) || AIStrategy::ForwardBases(h)) && std::find(Fortifications.begin(),Fortifications.end(),t->ID)!=Fortifications.end())) && t->TechLevel>=0 && t->TechLevel<=h->TechLevel
      && AITechRoutes::Allows(h,t) && !PlaceBuildingIdentity::IsHiddenAIForm(t,h)
      && h->CanExpectToBuild(t,h->Type->FindParentCountryIndex())
      && h->CanBuild(t,false,true)==CanBuildResult::Buildable && AIConstructionPlanner::PrerequisitesReady(h,t);
}
bool PlacementForm(HouseClass* h,BuildingTypeClass* type) {
    std::vector<BuildingTypeClass*> identities;PlaceBuildingIdentity::AppendIdentities(type,identities);
    for(auto* main:identities)if(main!=type && main->AIBuildThis && main->TechLevel>=0
      && h->CanExpectToBuild(main,h->Type->FindParentCountryIndex()))return true;
    return false;
}
std::vector<int> Inventory(HouseClass* h) {
    std::vector<int> result(BuildingTypeClass::Array.Count,0);
    std::set<const BuildingClass*> seen;
    const auto count=[&](BuildingTypeClass* type) {
        std::vector<BuildingTypeClass*> identities;PlaceBuildingIdentity::AppendIdentities(type,identities);
        for(auto* id:identities)++result[id->ArrayIndex];
    };
    const auto add=[&](BuildingClass* b){if(Alive(b) && b->Owner==h && seen.insert(b).second)count(b->Type);};
    for(auto* b:h->Buildings)add(b);
    for(auto* b:HouseExt::Fetch(h)->OwnedLimboDeliveredBuildings)add(b);
    for(auto* f:FactoryClass::Array)if(f && f->Owner==h && f->Object && f->Object->WhatAmI()==AbstractType::Building)
        add(static_cast<BuildingClass*>(f->Object));
    for(const auto& node:h->Base.BaseNodes)if(node.BuildingTypeIndex>=0 && node.BuildingTypeIndex<BuildingTypeClass::Array.Count
      && ConstructionInterop::NodeReserved(h,node.BuildingTypeIndex,node.MapCoords)) {
        auto* c=MapClass::Instance.TryGetCellAt(node.MapCoords);auto* b=c?c->GetBuilding():nullptr;
        if(!b || !seen.contains(b))count(BuildingTypeClass::Array[node.BuildingTypeIndex]);
    }
    return result;
}
int Materialized(HouseClass* h,BuildingTypeClass* type){return Inventory(h)[type->ArrayIndex];}
bool PendingPlan(HouseClass* h,BuildingTypeClass* type) {
    for(int i=0;i<h->Base.BaseNodes.Count;++i) {
        const auto& n=h->Base.BaseNodes[i];if(n.BuildingTypeIndex==-2)break;
        if(n.BuildingTypeIndex!=type->ArrayIndex)continue;
        if(ConstructionInterop::NodeReserved(h,n.BuildingTypeIndex,n.MapCoords))return true;
        if(reinterpret_cast<bool(__thiscall*)(BaseClass*,int)>(0x42E780)(&h->Base,i))continue;
        auto* c=MapClass::Instance.TryGetCellAt(n.MapCoords);auto* b=c?c->GetBuilding():nullptr;
        if(Alive(b) && b->Owner==h && b->GetMapCoords()==n.MapCoords && Matches(b->Type,type))continue;
        return true;
    }
    return false;
}
bool Offer(State& s,BuildingTypeClass* type,CellStruct at,bool extra=false) {
    if(!type || !AITechRoutes::Allows(s.Owner,type))return false;
    auto& nodes=s.Owner->Base.BaseNodes;
    if(!extra)for(auto& n:nodes) {
        if(n.BuildingTypeIndex==-2)break;
        if(n.BuildingTypeIndex==type->ArrayIndex && !n.Placed
          && !ConstructionInterop::NodeReserved(s.Owner,n.BuildingTypeIndex,n.MapCoords)) {
            n.MapCoords=at;n.Attempts=0;return true;
        }
    }
    BaseNodeClass n{};n.BuildingTypeIndex=type->ArrayIndex;n.MapCoords=at;
    int before=nodes.Count;
    for(int i=0;i<nodes.Count;++i)if(nodes[i].BuildingTypeIndex==-2){before=i;break;}
    if(!nodes.AddItem(n))return false;
    std::rotate(nodes.begin()+before,nodes.end()-1,nodes.end());
    ++Added;Trace("demand-added",s,type->ID);return true;
}
BuildingTypeClass* Basic(HouseClass* h,const auto& list) {
    for(auto* t:list)if(Allowed(h,t))return t;return nullptr;
}
bool DeployTeam(UnitClass* u) {
    const auto* team=u->Team;
    if(!team || team->FirstUnit!=u || u->NextTeamMember || !team->CurrentScript || !team->CurrentScript->Type
      || team->CurrentScript->CurrentMission<0 || team->CurrentScript->CurrentMission>=team->CurrentScript->Type->ActionsCount)return false;
    ScriptActionNode action{};team->CurrentScript->GetCurrentAction(&action);
    return action.Action==9; // Native TMission_DEPLOY, not an attack/move script.
}
bool Idle(UnitClass* u,HouseClass* h,AITaskRegistry::ID task=0) {
    if(!Alive(u) || u->Owner!=h || AITaskRegistry::UnitHeld(u,task))return false;
    const bool deploy=DeployTeam(u);
    return Alive(u) && u->Owner==h && !u->InLimbo && u->IsOnMap && (!u->Team || deploy) && !u->Transporter
      && !u->Target && !u->Destination && !u->HasAnyLink() && !u->Deactivated
      && (u->CurrentMission==Mission::Guard || u->CurrentMission==Mission::Area_Guard || u->CurrentMission==Mission::Sleep || u->CurrentMission==Mission::Stop || (deploy && u->CurrentMission==Mission::Unload));
}
int Zone(CellStruct p,UnitTypeClass* type) {
    auto* c=MapClass::Instance.TryGetCellAt(p);
    return c && MapClass::Instance.IsWithinUsableArea(p,false)
      ? MapClass::Instance.GetMovementZoneType(p,type->MovementZone,c->ContainsBridge()):-1;
}
CellStruct NearSource(BuildingClass* factory,UnitTypeClass* type) {
    const auto origin=factory->GetMapCoords();
    for(int r=1;r<=6;++r)for(int x=-r;x<=r;++x)for(int y=-r;y<=r;++y) {
        if(std::abs(x)!=r && std::abs(y)!=r)continue;
        CellStruct at{short(origin.X+x),short(origin.Y+y)};auto* c=MapClass::Instance.TryGetCellAt(at);
        if(c && c->IsClearToMove(type->SpeedType,true,true,-1,type->MovementZone,-1,c->ContainsBridge()) && Zone(at,type)>0)return at;
    }
    return CellStruct::Empty;
}
bool Reachable(CellStruct from,CellStruct to,UnitTypeClass* type) {
    // Use the engine's movement-class zones. Different/unresolved components
    // are not a license to purchase a vehicle or cross an ocean.
    const int a=Zone(from,type),b=Zone(to,type);return a>0 && a==b;
}
bool Overlap(CellStruct a,BuildingTypeClass* ta,CellStruct b,BuildingTypeClass* tb) {
    return AIConstructionPlanner::Overlaps(ta,a,tb,b,true);
}
bool Legal(HouseClass* h,BuildingTypeClass* type,CellStruct p,bool yard=false) {
    ++Probes;
    if(!type || p==CellStruct::Empty || !MapClass::Instance.IsWithinUsableArea(p,false))return false;
    return AIConstructionPlanner::IsAreaFree(h,type,p,0,true) && type->CanCreateHere(p,yard?nullptr:h);
}
bool NearbyOre(CellStruct p) {
    for(int r=2;r<=12;r+=2)for(int d=0;d<8;++d) {
        static constexpr int dx[]{-1,0,1,1,1,0,-1,-1},dy[]{-1,-1,-1,0,1,1,1,0};
        const CellStruct at{short(p.X+dx[d]*r),short(p.Y+dy[d]*r)};
        auto* c=MapClass::Instance.TryGetCellAt(at);
        if(c && c->MapCoords==at && c->GetContainedTiberiumValue()>0)return true;
    }
    return false;
}
bool Workspace(State& s,BuildingTypeClass* type,CellStruct& result) {
    if(!type){result=CellStruct::Empty;return true;}
    if(s.Stage==3 && type==s.Power){result=s.PowerAt;return true;}
    if(s.Stage==3 && type==s.Refinery){result=s.RefineryAt;return true;}
    // Resumable perimeter probes; every caller consumes a global semantic budget.
    const int r=1+s.Offset/8,d=s.Offset++%8;
    static constexpr int dx[]{-1,0,1,1,1,0,-1,-1},dy[]{-1,-1,-1,0,1,1,1,0};
    const int x=dx[d]<0?-type->GetFoundationWidth()-r:dx[d]>0?s.Yard->GetFoundationWidth()+r:0;
    const int y=dy[d]<0?-type->GetFoundationHeight(true)-r:dy[d]>0?s.Yard->GetFoundationHeight(true)+r:0;
    const CellStruct at{short(s.At.X+x),short(s.At.Y+y)};
    auto* cell=MapClass::Instance.TryGetCellAt(at);auto* center=MapClass::Instance.TryGetCellAt(s.At);
    if(!cell || !center || std::abs(int(cell->Level)-int(center->Level))>=3 || Overlap(at,type,s.At,s.Yard)
      || (s.Stage>1 && s.Power && s.PowerAt!=CellStruct::Empty && Overlap(at,type,s.PowerAt,s.Power))
      || (s.Stage>2 && s.Refinery && s.RefineryAt!=CellStruct::Empty && Overlap(at,type,s.RefineryAt,s.Refinery)))return false;
    if(!Legal(s.Owner,type,at))return false;result=at;return true;
}
bool VerifiedSite(const State& s) {
    return Legal(s.Owner,s.Yard,s.At,true) && Legal(s.Owner,s.Power,s.PowerAt)
      && Legal(s.Owner,s.Refinery,s.RefineryAt) && Legal(s.Owner,s.Work,s.WorkAt);
}
void ResetJob(State& s,const char* reason) {
    ++DeferredJobs;
    // Finished work/other orders are never abandoned through a stale producer.
    if(s.Phase==2 && s.Unit && s.Producer && s.Producer->Owner==s.Owner && s.Producer->Factory
      && s.Producer->Factory->Object==s.Unit)s.Producer->Factory->AbandonProduction();
    auto* unit=s.Unit;
    Reservations.erase(unit);
    s.Unit=nullptr;s.Producer=nullptr;s.Phase=0;s.Next=Now()+RetryDelay;s.MoveIssued=false;
    Trace("expansion-deferred",s,reason);
    AITaskRegistry::Finish(s.Task,AITaskRegistry::End::Cancelled);s.Task=0;
    if(unit && unit->Owner==s.Owner && Alive(unit) && !unit->Team) {
        Command=unit;unit->SetDestination(nullptr,false);if(Command)Command->QueueMission(Mission::Guard,true);Command=nullptr;
    }
}
bool Prepare(State& s,UnitClass* spare=nullptr) {
    s.Power=Basic(s.Owner,RulesClass::Instance->BuildPower);
    s.Refinery=Basic(s.Owner,RulesClass::Instance->BuildRefinery);
    if(!s.Power || !s.Refinery)return false;
    for(auto* type:RulesClass::Instance->BaseUnit) {
        if(spare && spare->Type!=type)continue;
        auto* yard=type->DeploysInto;
        if(!yard || !yard->ConstructionYard || !yard->BaseNormal || !AITechRoutes::Allows(s.Owner,yard))continue;
        UnitClass* idle=nullptr;
        bool sparePending=false;
        for(auto* t:TechnoTypeExt::Fetch(type)->Array)if(t->WhatAmI()==AbstractType::Unit && Alive(t) && t->Owner==s.Owner) {
            auto* unit=static_cast<UnitClass*>(t);
            if(Idle(unit,s.Owner)){idle=unit;break;}
            if(!unit->Team)sparePending=true;
        }
        if(!idle)for(auto* f:FactoryClass::Array)if(f && f->Owner==s.Owner && f->CountTotal(type)>0){sparePending=true;break;}
        if(!idle && sparePending)continue;
        auto* producer=type->FindFactory(true,true,true,s.Owner);
        if(!idle && (s.Owner->CanBuild(type,false,true)!=CanBuildResult::Buildable || !producer))continue;
        const auto funds=static_cast<long long>(std::max(0,s.Power->GetActualCost(s.Owner)))+std::max(0,s.Refinery->GetActualCost(s.Owner));
        if(!idle && static_cast<long long>(s.Owner->Available_Money())<static_cast<long long>(std::max(0,type->GetActualCost(s.Owner)))+funds)continue;
        s.Type=type;s.Yard=yard;s.Source=idle?idle->GetMapCoords():NearSource(producer,type);
        if(s.Source==CellStruct::Empty)continue;
        // Keep a spare MCV out of ambient auto-deployment/recruitment while
        // the bounded search verifies its destination, including after load.
        s.Task=AITaskRegistry::Begin(AITaskRegistry::Kind::Expansion,s.Owner,s.Owner,nullptr,s.Work?s.Work->ID:"expansion");
        if(!AITaskRegistry::Reserve(s.Task,idle)) {AITaskRegistry::Finish(s.Task,AITaskRegistry::End::Cancelled);s.Task=0;continue;}
        s.Unit=idle;if(idle)Reservations.insert(idle);
        s.Spare=spare!=nullptr;
        s.Phase=1;s.Stage=s.Offset=s.Cursor=s.Ring=s.Pass=0;s.Radius=0;s.Started=s.Progress=Now();s.Distance=INT_MAX;
        Trace("expansion-search",s);return true;
    }
    return false;
}
bool ByTrafficLane(const State& s) {
    // Sample around the footprint so the yard overlooks the lane and leaves the lane free.
    static constexpr CellStruct offsets[]={{-4,0},{4,0},{0,-4},{0,4},{-3,-3},{3,3},{3,-3},{-3,3}};
    int blocked=0;
    for(auto offset:offsets) {
        const CellStruct at{short(s.At.X+offset.X),short(s.At.Y+offset.Y)};
        auto* c=MapClass::Instance.TryGetCellAt(at);
        if(!c || !MapClass::Instance.IsWithinUsableArea(at,false))continue;
        if(c->ContainsBridge() || c->LandType==LandType::Road || c->LandType==LandType::Railroad || c->TubeIndex>=0)return true;
        if(!c->IsClearToMove(s.Type->SpeedType,true,true,-1,s.Type->MovementZone,-1,c->ContainsBridge()))++blocked;
    }
    return blocked>=2 && blocked<=6;
}
void FindExpansion(State& s,int& budget,int& cheap) {
    while(budget>0 && cheap-->0 && s.Phase==1) {
        ++Slots;
        if(s.Stage==0) {
            const int r=s.Radius,side=r?s.Ring/(2*r):0,k=r?s.Ring%(2*r):0;
            const int x=!r?0:side==0?-r+k:side==1?r:side==2?r-k:-r;
            const int y=!r?0:side==0?-r:side==1?-r+k:side==2?r:r-k;
            const bool forward=s.ForwardCenter!=CellStruct::Empty;
            const auto origin=forward?s.ForwardCenter:s.Source;
            if(forward && s.Radius>5){ResetJob(s,"no-forward-lane");return;}
            s.At={short(origin.X+x*4+s.Pass%4),short(origin.Y+y*4+s.Pass/4)};
            if(++s.Ring>=(r?8*r:1)){s.Ring=0;if(++s.Radius>128){s.Radius=0;if(++s.Pass==16){ResetJob(s,"no-verified-site");return;}}}
            ++s.Cursor;
            auto* c=MapClass::Instance.TryGetCellAt(s.At);
            if(!c || c->MapCoords!=s.At || !MapClass::Instance.IsWithinUsableArea(s.At,false))continue;
            if(forward) {
                --budget;
                if(Distance(s.At,s.Source)<16*16 || !ByTrafficLane(s))continue;
            }
            if(s.Spare || forward) {
                bool close=false;for(auto* b:s.Owner->ConYards)if(Alive(b) && Distance(b->GetMapCoords(),s.At)<144){close=true;break;}
                if(close)continue;
            }
            s.Yard=UnitExt::ResolveDeployBuildingType(s.Type->DeploysInto,c);
            if(!s.Yard || !s.Yard->ConstructionYard || !s.Yard->BaseNormal || !AITechRoutes::Allows(s.Owner,s.Yard))continue;
            auto* move=(s.Yard->GetFoundationWidth()>2 || s.Yard->GetFoundationHeight(false)>2)?c->GetNeighbourCell(FacingType::SouthEast):c;
            if(move && UnitExt::ResolveDeployBuildingType(s.Type->DeploysInto,move)!=s.Yard)continue;
            if(!move || !Reachable(s.Source,move->MapCoords,s.Type)
              || !move->IsClearToMove(s.Type->SpeedType,true,true,-1,s.Type->MovementZone,-1,move->ContainsBridge()))continue;
            --budget;
            if(!Legal(s.Owner,s.Yard,s.At,true))continue;
            s.Move=move->MapCoords;s.PowerAt=s.RefineryAt=s.WorkAt=CellStruct::Empty;s.Stage=1;s.Offset=0;
        } else {
            --budget;
            auto* type=s.Stage==1?s.Power:s.Stage==2?s.Refinery:s.Work;
            auto& out=s.Stage==1?s.PowerAt:s.Stage==2?s.RefineryAt:s.WorkAt;
            if(Workspace(s,type,out)) {++s.Stage;s.Offset=0;}
            else if(s.Offset>=48){s.Stage=s.Offset=0;continue;}
            if(s.Stage==4) {
                // If the future work site is already in current build range,
                // use it directly instead of buying a redundant MCV.
                using Proximity=bool(__thiscall*)(HouseClass*,BuildingTypeClass*,CellStruct*);
                auto work=s.WorkAt;
                if(s.ForwardCenter==CellStruct::Empty && !s.Spare && reinterpret_cast<Proximity>(0x50B760)(s.Owner,s.Work,&work)) {
                    Offer(s,s.Work,work);AIBaseGrowth::SiteRecovered(s.Owner,s.Work);ResetJob(s,"remote-owned-range-recovered");return;
                }
                s.Ore=NearbyOre(s.RefineryAt);
                // Prefer verified ore sites early; after a bounded number of
                // candidates, usable construction space is still worth taking.
                if(s.ForwardCenter==CellStruct::Empty && !s.Ore && s.Cursor<512){s.Stage=0;continue;}
                s.Phase=2;s.Progress=Now();Trace("expansion-site-verified",s,s.Ore?"ore-and-workspace":"workspace");return;
            }
        }
    }
}
void Progress(State& s) {
    if(s.Phase==5) {
        if(!Alive(s.Deployed) || s.Deployed->Owner!=s.Owner){ResetJob(s,"yard-lost");return;}
        if(!Usable(s.Deployed))return;
        Trace("expansion-established",s);AITaskRegistry::Finish(s.Task,AITaskRegistry::End::Completed);s.Task=0;s.Phase=0;s.Next=Now()+RetryDelay;s.Deployed=nullptr;s.Blocked.clear();return;
    }
    if(s.Phase==2) {
        if(Now()-s.Progress>StallDelay){ResetJob(s,"production-timeout");return;}
        if(s.Producer) {
            auto* f=s.Producer->Factory;
            if(f && f->Object && f->Object->GetType()==s.Type){
                if(!s.Unit){if(!AITaskRegistry::Reserve(s.Task,static_cast<UnitClass*>(f->Object),s.Producer)){ResetJob(s,"unit-reservation-conflict");return;}s.Unit=static_cast<UnitClass*>(f->Object);Reservations.insert(s.Unit);}
                const int progress=f->GetProgress();
                if(progress>s.FactoryProgress){s.FactoryProgress=progress;s.Progress=Now();}
                return;
            }
            if(Now()-s.Started>120){AITaskRegistry::Reserve(s.Task,s.Unit);s.Producer=nullptr;}
            return;
        }
        if(Now()%30!=s.Owner->ArrayIndex%30)return;
        for(auto* t:TechnoTypeExt::Fetch(s.Type)->Array)if(t->WhatAmI()==AbstractType::Unit) {
            auto* u=static_cast<UnitClass*>(t);
            if((!s.Unit || s.Unit==u) && Idle(u,s.Owner,s.Task) && Reachable(u->GetMapCoords(),s.Move,s.Type) && VerifiedSite(s) && AITaskRegistry::Reserve(s.Task,u))
                {s.Unit=u;Reservations.insert(u);s.Phase=3;s.Progress=Now();s.MoveIssued=false;break;}
        }
    }
    if(s.Phase!=3 && s.Phase!=4)return;
    auto* u=s.Unit;
    if(!Alive(u) || u->Owner!=s.Owner || u->Type!=s.Type || (u->Team && !DeployTeam(u))){ResetJob(s,"vehicle-lost-or-reassigned");return;}
    if(u->InLimbo || !u->IsOnMap)return;
    AITaskRegistry::Reserve(s.Task,s.Unit);s.Producer=nullptr;
    const int distance=Distance(u->GetMapCoords(),s.Move);
    if(distance<s.Distance){s.Distance=distance;s.Progress=Now();}
    if(Now()-s.Progress>StallDelay){ResetJob(s,"travel-or-deploy-stalled");return;}
    if(s.Phase==4)return;
    if(u->GetMapCoords()==s.Move) {
        s.Phase=4;Command=u;u->SetDestination(nullptr,false);
        if(Command)Command->QueueMission(Mission::Unload,true);Command=nullptr;Trace("deploy-request",s);return;
    }
    if(!s.MoveIssued) {
        auto* destination=MapClass::Instance.TryGetCellAt(s.Move);if(!destination){ResetJob(s,"target-disappeared");return;}
        s.MoveIssued=true;Command=u;u->SetDestination(destination,true);if(Command)Command->QueueMission(Mission::Move,true);Command=nullptr;
        Trace("vehicle-dispatched",s);
    }
}
void QueueLocal(State& s,BuildingClass* yard,BuildingTypeClass* type,bool extra=false) {
    if(!type || !Allowed(s.Owner,type))return;
    for(const auto& p:s.LocalPlans)if(p.Yard==yard && p.Type==type)return;
    s.LocalPlans.push_back({yard,type,CellStruct::Empty,extra,false});
    TraceLocal("local-demand-queued",s,s.LocalPlans.back());
}
bool NearbyOwned(HouseClass* h,BuildingTypeClass* type,CellStruct at) {
    for(auto* b:h->Buildings)if(Alive(b) && b->Owner==h && Matches(b->Type,type) && Distance(b->GetMapCoords(),at)<144)return true;
    return false;
}
void ReviewLocal(State& s) {
    if(s.LocalReview>Now())return;s.LocalReview=Now()+90;
    for(size_t i=0;i<s.NewBases.size();) {
        const auto entry=s.NewBases[i];auto* yard=entry.Yard;
        if(!Alive(yard) || yard->Owner!=s.Owner){s.NewBases.erase(s.NewBases.begin()+i);continue;}
        if(!Usable(yard)){++i;continue;}
        auto* power=Basic(s.Owner,RulesClass::Instance->BuildPower);
        auto* refinery=Basic(s.Owner,RulesClass::Instance->BuildRefinery);
        if(power && s.Owner->PowerOutput<s.Owner->PowerDrain+s.Owner->PowerSurplus+(refinery?refinery->PowerDrain:0))QueueLocal(s,yard,power);
        if(refinery && NearbyOre(yard->GetMapCoords()) && !NearbyOwned(s.Owner,refinery,yard->GetMapCoords()))QueueLocal(s,yard,refinery,true);
        const auto* rules=RulesClass::Instance;
        const auto& defenses=s.Owner->SideIndex==0?rules->AlliedBaseDefenses:s.Owner->SideIndex==1?rules->SovietBaseDefenses:rules->ThirdBaseDefenses;
        BuildingTypeClass* defense=nullptr;int cost=INT_MAX;
        for(auto* t:defenses)if(t && t->BuildCat==BuildCat::Combat && !t->CanBeOccupied && !t->Bunker && Allowed(s.Owner,t)
          && (t->AntiAirValue>0 || t->AntiArmorValue>0 || t->AntiInfantryValue>0) && t->GetActualCost(s.Owner)<cost) {
            defense=t;cost=t->GetActualCost(s.Owner);
        }
        if(yard==s.ForwardYard && AIStrategy::ForwardBases(s.Owner))
            for(const auto& id:Fortifications) {
                auto* t=BuildingTypeClass::Find(id.c_str());
                if(Allowed(s.Owner,t)){defense=t;break;}
            }
        if(defense && !NearbyOwned(s.Owner,defense,yard->GetMapCoords()))QueueLocal(s,yard,defense,true);
        auto* work=entry.Work;
        if(work && (Role(work)<0 || Materialized(s.Owner,work)<TargetCount(s.Owner,work)))QueueLocal(s,yard,work);
        else if(work && yard==s.ForwardYard && AIStrategy::ForwardBases(s.Owner) && !NearbyOwned(s.Owner,work,yard->GetMapCoords()))QueueLocal(s,yard,work,true);
        if(!work) {
            const auto inventory=Inventory(s.Owner);
            for(int role=0;role<5 && !work;++role)for(auto* t:BuildingTypeClass::Array)
                if(Role(t)==role && !PlacementForm(s.Owner,t) && inventory[t->ArrayIndex]<TargetCount(s.Owner,t) && Allowed(s.Owner,t)) {work=t;QueueLocal(s,yard,t);break;}
        }
        Trace("new-base-bootstrap",s,work?work->ID:"economy-and-defense");
        s.NewBases.erase(s.NewBases.begin()+i);
    }
    std::erase_if(s.LocalPlans,[&](const auto& p){
        if(!Alive(p.Yard) || p.Yard->Owner!=s.Owner || !p.Type || !AITechRoutes::Allows(s.Owner,p.Type))return true;
        auto* c=p.At!=CellStruct::Empty?MapClass::Instance.TryGetCellAt(p.At):nullptr;auto* b=c?c->GetBuilding():nullptr;
        const bool complete=Usable(b) && b->Owner==s.Owner && b->GetMapCoords()==p.At && Matches(b->Type,p.Type);
        if(complete)TraceLocal("local-demand-completed",s,p);
        return complete;
    });
    // Add at most one starter demand per review, allowing the native main and
    // defense slots to proceed independently. Cooling orders keep their anchor.
    for(auto& p:s.LocalPlans) {
        if(!Allowed(s.Owner,p.Type) || AIConstructionPlanner::Deferred(s.Owner,p.Type->ArrayIndex))continue;
        if(p.Offered && PendingPlan(s.Owner,p.Type))continue;
        bool sameType=false;
        for(const auto& other:s.LocalPlans)if(&other!=&p && other.Offered && other.Type==p.Type){sameType=true;break;}
        if(sameType)continue;
        p.Offered=Offer(s,p.Type,p.At,p.Extra && !PendingPlan(s.Owner,p.Type));
        if(p.Offered){HouseExt::Fetch(s.Owner)->AIConstructionReviewFrame=0;TraceLocal("local-demand-offered",s,p);return;}
    }
}
UnitClass* IdleSpare(HouseClass* h) {
    for(auto* type:RulesClass::Instance->BaseUnit)if(type->DeploysInto && type->DeploysInto->ConstructionYard)
        for(auto* t:TechnoTypeExt::Fetch(type)->Array)if(t->WhatAmI()==AbstractType::Unit && Alive(t) && t->Owner==h) {
            auto* u=static_cast<UnitClass*>(t);
            if(Diagnostics) {
                int action=-1;
                if(u->Team && u->Team->CurrentScript && u->Team->CurrentScript->Type
                  && u->Team->CurrentScript->CurrentMission>=0 && u->Team->CurrentScript->CurrentMission<u->Team->CurrentScript->Type->ActionsCount) {
                    ScriptActionNode node{};u->Team->CurrentScript->GetCurrentAction(&node);action=node.Action;
                }
                const std::array<int,5> view{int(u->CurrentMission),u->Destination!=nullptr,u->Target!=nullptr,action,u->Team?u->Team->TotalObjects:0};
                const auto seen=SpareObservations.find(u);
                if((seen!=SpareObservations.end() || SpareObservations.size()<128) && (seen==SpareObservations.end() || seen->second!=view)) {
                    SpareObservations[u]=view;
                    if(Reports++<512)Debug::Log("[AIBaseGrowth] revision=3 phase=spare-review house=%d type=%s unit=%u mission=%d destination=%d target=%d script-action=%d team-members=%d idle=%d frame=%d pid=%lu tick=%lu\n",
                      h->ArrayIndex,type->ID,u->UniqueID,view[0],view[1],view[2],view[3],view[4],int(Idle(u,h)),Now(),GetCurrentProcessId(),GetTickCount());
                }
            }
            if(Idle(u,h))return u;
        }
    return nullptr;
}
}

BuildingClass* AIBaseGrowth::ForwardYard(HouseClass* h) {
    const auto it=States.find(h->ArrayIndex);
    if(it==States.end())return nullptr;
    auto* yard=it->second.ForwardYard;
    return Usable(yard) && yard->Owner==h ? yard : nullptr;
}
void AIBaseGrowth::GuardForwardYard(FootClass* unit) {
    auto* h=unit->Owner;
    auto* yard=ForwardYard(h);
    if(!yard || unit->Team || unit->Transporter || unit->Target || unit->Destination || unit->IsInAir()
        || unit->Deactivated || unit->BunkerLinkedItem || !unit->IsArmed() || unit->GetTechnoType()->ResourceGatherer
        || unit->GetTechnoType()->Naval || unit->IsEngineer() || unit->Passengers.NumPassengers
        || (unit->CurrentMission!=Mission::Guard && unit->CurrentMission!=Mission::Area_Guard)
        || AITaskRegistry::UnitHeld(unit))return;
    auto& guards=States[h->ArrayIndex].Guards;
    std::erase_if(guards,[&](auto* g){return !Alive(g) || g->Owner!=h || g->Team || g->Transporter;});
    const bool assigned=std::find(guards.begin(),guards.end(),unit)!=guards.end();
    if(!assigned && guards.size()>=4)return;
    if(auto* vehicle=abstract_cast<UnitClass*,true>(unit);vehicle && (vehicle->Type->DeploysInto || vehicle->Type->Harvester))return;
    if(Distance(unit->GetMapCoords(),yard->GetMapCoords())<=36) {
        if(!assigned)guards.push_back(unit);
        if(unit->CurrentMission!=Mission::Area_Guard)unit->QueueMission(Mission::Area_Guard,true);
        return;
    }
    auto* t=unit->GetTechnoType();
    const auto sourceZone=MapClass::Instance.GetMovementZoneType(unit->GetMapCoords(),t->MovementZone,unit->OnBridge);
    auto at=yard->GetMapCoords();
    for(int i=0;i<8;++i) {
        const auto d=(unsigned(unit->UniqueID)+i)%8;
        static constexpr int dx[]={-1,0,1,1,1,0,-1,-1},dy[]={-1,-1,-1,0,1,1,1,0};
        CellStruct cell{short(at.X+dx[d]*4),short(at.Y+dy[d]*4)};
        auto* c=MapClass::Instance.TryGetCellAt(cell);
        if(!c || sourceZone<=0 || MapClass::Instance.GetMovementZoneType(cell,t->MovementZone,c->ContainsBridge())!=sourceZone
            || !c->IsClearToMove(t->SpeedType,true,true,-1,t->MovementZone,-1,c->ContainsBridge()))continue;
        if(!assigned)guards.push_back(unit);
        unit->SetDestination(c,true);unit->QueueMission(Mission::Move,true);break;
    }
}
bool AIBaseGrowth::IsCaptureAnchor(BuildingClass* building) {
    if(!AIStrategy::CaptureBases(building->Owner))return false;
    const auto it=States.find(building->Owner->ArrayIndex);
    return it!=States.end() && std::find(it->second.Anchors.begin(),it->second.Anchors.end(),building)!=it->second.Anchors.end();
}
void AIBaseGrowth::OnForwardCapture(HouseClass* h, BuildingClass* building) {
    if(!AIStrategy::CaptureBases(h) || !Active(h) || !building || h->EnemyHouseIndex<0 || h->EnemyHouseIndex>=HouseClass::Array.Count)return;
    auto* enemy=HouseClass::Array[h->EnemyHouseIndex];
    if(enemy->Defeated || h->IsAlliedWith(enemy) || Distance(building->GetMapCoords(),enemy->GetBaseCenter())>32*32)return;
    Restore();
    auto& state=States[h->ArrayIndex];state.Owner=h;
    for(const auto& id:Fortifications) {
        auto* type=BuildingTypeClass::Find(id.c_str());
        if(!type || !Allowed(h,type) || NearbyOwned(h,type,building->GetMapCoords()))continue;
        if(std::find(state.Anchors.begin(),state.Anchors.end(),building)==state.Anchors.end())state.Anchors.push_back(building);
        QueueLocal(state,building,type,true);
        break;
    }
}
void AIBaseGrowth::LoadRules(CCINIClass* ini) {
    INI_EX ex(ini);
    Expand=ini->ReadBool("AI","AI.BuildingPlanner.Expand",Expand);
    Diagnostics=ini->ReadBool("AI","AI.BuildingPlanner.Diagnostics",Diagnostics);
    RetryDelay=std::clamp(ini->ReadInteger("AI","AI.BuildingPlanner.ExpansionRetryDelay",RetryDelay),150,18000);
    StallDelay=std::clamp(ini->ReadInteger("AI","AI.BuildingPlanner.ExpansionStallDelay",StallDelay),150,18000);
    if(ini->Exists("AI","AI.Strategy.Fortifications")) {
        ValueableVector<BuildingTypeClass*> types;types.Read(ex,"AI","AI.Strategy.Fortifications");
        Fortifications.clear();for(auto* t:types)if(t)Fortifications.emplace_back(t->ID);
    }
    ProbeBudget=std::clamp(ini->ReadInteger("AI","AI.BuildingPlanner.ExpansionBudget",ProbeBudget),1,64);
    for(auto* type:BuildingTypeClass::Array)for(int which=0;which<2;++which) {
        const auto* key=which?"AIExtraCounts":"AIBuildCounts";if(!ini->Exists(type->ID,key))continue;
        ValueableVector<int> values;values.Read(ex,type->ID,key);
        (which?Extras:Counts)[type->ID]=std::vector<int>(values.begin(),values.end());
    }
    Reports=0;
    Debug::Log("[AIBaseGrowth] revision=3 state=%s expand=%d quota=base-plus-max-extra budget=%d retry=%d stall=%d adopt-extra-yards=1 spare-deploy-teams=1 pid=%lu tick=%lu\n",
      RulesExt::Global()->AIBuildingPlanner?"ready":"disabled",int(Expand),ProbeBudget,RetryDelay,StallDelay,GetCurrentProcessId(),GetTickCount());
}
bool AIBaseGrowth::Refill(HouseClass* h) {
    if(Phobos::IsLoadingSaveGame || !Active(h) || h->ProducingBuildingTypeIndex>=0
      || (h->Primary_ForBuildings && (h->Primary_ForBuildings->Object || h->Primary_ForBuildings->QueuedObjects.Count)))return false;Restore();
    auto& s=States[h->ArrayIndex];s.Owner=h;
    if(s.Review>Now())return false;s.Review=Now()+90;
    Timer timer;++Reviews;
    std::vector<BuildingTypeClass*> candidates;
    for(auto* t:BuildingTypeClass::Array)if(Role(t)>=0 && t->AIBuildThis && !PlacementForm(h,t))candidates.push_back(t);
    std::stable_sort(candidates.begin(),candidates.end(),[](auto* a,auto* b){return Role(a)<Role(b);});
    const auto inventory=Inventory(h);
    for(auto* type:candidates) {
        if(inventory[type->ArrayIndex]>=TargetCount(h,type) || PendingPlan(h,type) || !Allowed(h,type))continue;
        if(type->BuildCat==BuildCat::Combat && (HouseExt::Fetch(h)->AIDefenseFactory
          || (h->Primary_ForDefenses && (h->Primary_ForDefenses->Object || h->Primary_ForDefenses->QueuedObjects.Count))))continue;
        if(BuildingTypeExt::Fetch(type)->LimboBuild)return Offer(s,type,CellStruct::Empty);
        CellStruct at;const auto result=AIConstructionPlanner::FindSite(h,type,at);
        if(result==AIConstructionPlanner::SiteResult::Found)return Offer(s,type,at);
        if(result==AIConstructionPlanner::SiteResult::Pending)return false;
    }
    return false;
}
void AIBaseGrowth::NoLocalSpace(HouseClass* h,BuildingTypeClass* type) {
    if(!Active(h) || (Role(type)<0 && type->BuildCat==BuildCat::Combat))return;Restore();auto& s=States[h->ArrayIndex];s.Owner=h;
    if(std::find(s.Blocked.begin(),s.Blocked.end(),type->ArrayIndex)==s.Blocked.end())s.Blocked.push_back(type->ArrayIndex);
}
void AIBaseGrowth::SiteRecovered(HouseClass* h,BuildingTypeClass* type) {
    const auto it=States.find(h->ArrayIndex);if(it==States.end())return;
    std::erase(it->second.Blocked,type->ArrayIndex);
}
void AIBaseGrowth::Tick() {
    if(Phobos::IsLoadingSaveGame || !RulesExt::Global()->AIBuildingPlanner || Frame==Now())return;Frame=Now();Restore();
    Timer timer;
    if(Diagnostics && Now()>=SummaryFrame) {
        SummaryFrame=Now()+600;LARGE_INTEGER frequency;QueryPerformanceFrequency(&frequency);
        Debug::Log("[AIBaseGrowth] revision=3 phase=summary reviews=%llu slots=%llu legal-probes=%llu added=%llu vehicle-requests=%llu deployments=%llu deferred=%llu ticks=%llu peak=%llu frequency=%lld frame=%d\n",
          Reviews,Slots,Probes,Added,Requests,Deployments,DeferredJobs,WorkTicks,PeakTicks,frequency.QuadPart,Now());
    }
    if(HouseClass::Array.Count==0)return;
    int budget=ProbeBudget,cheap=256;
    for(int n=0;n<HouseClass::Array.Count && budget>0 && cheap>0;++n) {
        auto* h=HouseClass::Array[HouseCursor++%HouseClass::Array.Count];
        if(!Active(h))continue;
        auto& s=States[h->ArrayIndex];
        if(s.Owner!=h){s=State{};s.Owner=h;}
        if(AITaskRegistry::Assisted() && s.Phase>0 && !AITaskRegistry::Valid(s.Task)) {
            // Lost identity never authorizes cancelling/reissuing somebody
            // else's native factory or movement order.
            Reservations.erase(s.Unit);s.Unit=nullptr;s.Producer=nullptr;s.Task=0;
            s.Phase=0;s.Next=Now()+RetryDelay;s.MoveIssued=false;
        }
        ReviewLocal(s);
        std::erase_if(s.Anchors,[&](auto* b){return !Alive(b) || b->Owner!=h;});
        if(s.Phase>0 && s.Phase<=2 && s.Work && s.GoalReview<=Now()) {
            s.GoalReview=Now()+90;
            if(!AITechRoutes::Allows(h,s.Work) || (s.ForwardCenter==CellStruct::Empty && !s.Spare && ((Role(s.Work)>=0 && Materialized(h,s.Work)>=TargetCount(h,s.Work))
              || std::find(s.Blocked.begin(),s.Blocked.end(),s.Work->ArrayIndex)==s.Blocked.end())))
                {ResetJob(s,"demand-satisfied-or-route-blocked");continue;}
        }
        if(s.Phase==1){FindExpansion(s,budget,cheap);continue;}
        Progress(s);
        if(!Expand || s.Phase || s.Next>Now() || h->ConYards.Count==0)continue;
        auto* spare=IdleSpare(h);
        s.Work=nullptr;s.ForwardCenter=CellStruct::Empty;
        for(int index:s.Blocked)if(index>=0 && index<BuildingTypeClass::Array.Count) {
            auto* type=BuildingTypeClass::Array[index];
            if(Allowed(h,type) && (Role(type)<0 || Materialized(h,type)<TargetCount(h,type))){s.Work=type;break;}
        }
        if(!s.Work && AIStrategy::ForwardBases(h) && h->ConYards.Count==1 && h->CountResourceDestinations>0
            && h->Available_Money()>=8000 && h->EnemyHouseIndex>=0 && h->EnemyHouseIndex<HouseClass::Array.Count) {
            auto* enemy=HouseClass::Array[h->EnemyHouseIndex];
            const auto home=h->ConYards[0]->GetMapCoords(),goal=enemy->GetBaseCenter();
            if(!enemy->Defeated && !h->IsAlliedWith(enemy) && goal!=CellStruct::Empty && Distance(home,goal)>=36*36) {
                s.Work=Basic(h,RulesClass::Instance->BuildBarracks);
                if(s.Work)s.ForwardCenter={short((home.X+goal.X)/2),short((home.Y+goal.Y)/2)};
            }
        }
        if(!s.Work && spare)s.Work=Basic(h,RulesClass::Instance->BuildRefinery);
        if(!s.Work){s.Next=Now()+90;continue;}
        s.Next=Now()+RetryDelay;if(!Prepare(s,spare))Trace("expansion-wait",s,"no-eligible-vehicle-or-startup-funds");
    }
}
bool AIBaseGrowth::Reserved(FootClass* unit) {
    if(Phobos::IsLoadingSaveGame)return false;Restore();
    if(!Reservations.contains(unit) || !unit->Owner || unit->Owner->Defeated)return false;
    const auto state=States.find(unit->Owner->ArrayIndex);
    return state!=States.end() && state->second.Owner==unit->Owner && state->second.Unit==unit && state->second.Phase>=1 && state->second.Phase<=4;
}
bool AIBaseGrowth::HoldDeploymentTeam(TeamClass* team) {
    auto* unit=team?team->FirstUnit:nullptr;
    return unit && unit->WhatAmI()==AbstractType::Unit && Reserved(unit) && DeployTeam(static_cast<UnitClass*>(unit));
}
bool AIBaseGrowth::ChooseProduction(BuildingClass* producer,TechnoTypeClass*& candidate) {
    if(Phobos::IsLoadingSaveGame || !Active(producer->Owner) || !Usable(producer) || !producer->HasPower || producer->Type->Factory!=AbstractType::UnitType
      || (producer->Factory && producer->Factory->Object))return false;
    Restore();const auto it=States.find(producer->Owner->ArrayIndex);if(it==States.end())return false;auto& s=it->second;
    if(AITaskRegistry::ProducerHeld(producer) || s.Phase!=2 || s.Unit || s.Producer || !s.Type || producer->Type->Naval!=s.Type->Naval)return false;
    const auto startup=static_cast<long long>(std::max(0,s.Power->GetActualCost(s.Owner)))+std::max(0,s.Refinery->GetActualCost(s.Owner));
    if(s.Owner->CanBuild(s.Type,false,true)!=CanBuildResult::Buildable
      || static_cast<long long>(s.Owner->Available_Money())<static_cast<long long>(std::max(0,s.Type->GetActualCost(s.Owner)))+startup
      || !Reachable(NearSource(producer,s.Type),s.Move,s.Type) || !VerifiedSite(s))return false;
    if(!AITaskRegistry::Reserve(s.Task,nullptr,producer))return false;
    s.Producer=producer;s.Started=s.Progress=Now();s.FactoryProgress=-1;candidate=s.Type;++Requests;Trace("vehicle-production-request",s);return true;
}
bool AIBaseGrowth::ProposeProduction(BuildingClass* producer,AIProductionOffer& offer) {
    if(Phobos::IsLoadingSaveGame || !Active(producer->Owner) || !Usable(producer) || !producer->HasPower || producer->Type->Factory!=AbstractType::UnitType
      || (producer->Factory && producer->Factory->Object))return false;
    Restore();const auto it=States.find(producer->Owner->ArrayIndex);if(it==States.end())return false;auto& s=it->second;
    if(AITaskRegistry::ProducerHeld(producer) || s.Phase!=2 || s.Unit || s.Producer || !s.Type || producer->Type->Naval!=s.Type->Naval)return false;
    const auto startup=static_cast<long long>(std::max(0,s.Power->GetActualCost(s.Owner)))+std::max(0,s.Refinery->GetActualCost(s.Owner));
    if(s.Owner->CanBuild(s.Type,false,true)!=CanBuildResult::Buildable
      || static_cast<long long>(s.Owner->Available_Money())<static_cast<long long>(std::max(0,s.Type->GetActualCost(s.Owner)))+startup
      || !Reachable(NearSource(producer,s.Type),s.Move,s.Type) || !VerifiedSite(s))return false;
    offer.Source=AITaskRegistry::Kind::Expansion;offer.Owner=s.Owner;offer.Producer=producer;offer.Type=s.Type;offer.Task=s.Task;offer.Startup=startup;offer.Priority=200;
    const bool needsEconomy=!s.Owner->HasFullPower() || s.Owner->CountResourceDestinations<=0 || s.Owner->CountResourceGatherers<=0;
    bool essential=s.Work && s.Work->PowerBonus>0;
    for(auto* type:RulesClass::Instance->BuildRefinery)if(s.Work && Matches(s.Work,type))essential=true;
    offer.EconomicRecovery=needsEconomy && essential;
    if(offer.EconomicRecovery)offer.Priority=750;
    return true;
}
unsigned long long AIBaseGrowth::CommitProduction(const AIProductionOffer& offer) {
    const auto it=States.find(offer.Owner->ArrayIndex);if(it==States.end())return 0;auto& s=it->second;
    if(s.Owner!=offer.Owner || s.Task!=offer.Task || s.Phase!=2 || s.Unit || s.Producer || s.Type!=offer.Type || !AITaskRegistry::Valid(s.Task)
        || offer.Producer->Owner!=s.Owner || (offer.Producer->Factory && offer.Producer->Factory->Object))return 0;
    if(!AITaskRegistry::Reserve(s.Task,nullptr,offer.Producer))return 0;
    s.Producer=offer.Producer;s.Started=s.Progress=Now();s.FactoryProgress=-1;++Requests;Trace("vehicle-production-request",s);return s.Task;
}
void AIBaseGrowth::OnExit(BuildingClass* producer,FootClass* product) {
    if(Phobos::IsLoadingSaveGame || !product || product->WhatAmI()!=AbstractType::Unit)return;
    const auto it=States.find(producer->Owner->ArrayIndex);if(it==States.end())return;auto& s=it->second;
    if(s.Phase==2 && s.Producer==producer && product->Owner==s.Owner && product->GetType()==s.Type) {
        if(!AITaskRegistry::Reserve(s.Task,product)){ResetJob(s,"unit-reservation-conflict");return;}
        s.Unit=static_cast<UnitClass*>(product);Reservations.insert(product);s.Phase=3;s.Progress=Now();s.MoveIssued=false;s.Distance=INT_MAX;Trace("vehicle-produced",s);
    }
}
bool AIBaseGrowth::OnDeployed(UnitClass* unit,BuildingClass* yard) {
    if(Phobos::IsLoadingSaveGame)return false;Restore();
    if(!unit || !Active(unit->Owner) || !Alive(yard) || yard->Owner!=unit->Owner || !yard->Type->ConstructionYard)return false;
    auto& s=States[unit->Owner->ArrayIndex];s.Owner=unit->Owner;
    const bool managed=s.Unit==unit;
    if(managed && s.ForwardCenter!=CellStruct::Empty){s.ForwardYard=yard;s.Guards.clear();}
    if(!managed && s.Owner->NumConYards<=1)return false; // Original starting-base path.
    ++Deployments;
    if(std::find(s.Anchors.begin(),s.Anchors.end(),yard)==s.Anchors.end()) {
        s.Anchors.push_back(yard);s.NewBases.push_back({yard,managed?s.Work:nullptr});s.LocalReview=0;
    }
    if(managed){AITaskRegistry::Reserve(s.Task,nullptr);s.Deployed=yard;Reservations.erase(unit);s.Unit=nullptr;s.Phase=5;}
    const auto* rules=RulesExt::Global();
    // Let the existing spawn-bias selector retain its preferred yard. Invalid
    // spawn waypoints retain AISetBaseCenter's native newly-deployed fallback.
    const bool biased=rules->AIBiasSpawnCell && !SessionClass::IsCampaign()
      && s.Owner->ConYards.Count>1 && s.Owner->GetSpawnPosition()!=-1;
    const bool setCenter=rules->AISetBaseCenter || s.Owner->NumConYards<=1;
    if(setCenter && !biased) {
        s.Owner->BaseSpawnCell=yard->GetMapCoords();s.Owner->Base.Center=yard->GetMapCoords();
    }
    Trace("yard-deployed",s,biased?"spawn-biased-center":setCenter?"new-yard-center":"original-center");return true;
}
bool AIBaseGrowth::PreferredSite(HouseClass* h,BuildingTypeClass* type,CellStruct& origin,CellStruct& at) {
    const auto it=States.find(h->ArrayIndex);if(it==States.end())return false;
    for(const auto& p:it->second.LocalPlans)if(p.Type==type && p.Offered && Usable(p.Yard) && p.Yard->Owner==h) {
        origin=p.Yard->GetMapCoords();at=p.At;return true;
    }
    return false;
}
void AIBaseGrowth::RecordSite(HouseClass* h,BuildingTypeClass* type,const CellStruct& at) {
    const auto it=States.find(h->ArrayIndex);if(it==States.end())return;
    for(auto& p:it->second.LocalPlans)if(p.Type==type && p.Offered){if(p.At!=at){p.At=at;TraceLocal("local-site-selected",it->second,p);}return;}
}
int AIBaseGrowth::PlacementLevel(HouseClass* h,const CellStruct& at,int original) {
    const auto it=States.find(h->ArrayIndex);if(it==States.end())return original;
    int nearest=Distance(at,h->Base.Center);
    for(auto* b:it->second.Anchors)if(Alive(b) && b->Owner==h) {
        const int d=Distance(at,b->GetMapCoords());auto* c=MapClass::Instance.TryGetCellAt(b->GetMapCoords());
        if(c && d<nearest){nearest=d;original=c->Level;}
    }
    return original;
}
void AIBaseGrowth::PointerGotInvalid(void* p,bool removed) {
    if(!removed)return;if(Command==p)Command=nullptr;
    Reservations.erase(static_cast<FootClass*>(p));
    SpareObservations.erase(static_cast<FootClass*>(p));
    for(auto& [id,s]:States){if(s.Owner==p)s.Owner=nullptr;if(s.Unit==p)s.Unit=nullptr;if(s.Producer==p)s.Producer=nullptr;if(s.Deployed==p)s.Deployed=nullptr;if(s.ForwardYard==p){s.ForwardYard=nullptr;s.Guards.clear();}std::erase(s.Guards,static_cast<FootClass*>(p));std::erase(s.Anchors,static_cast<BuildingClass*>(p));
        for(auto& b:s.NewBases){if(b.Yard==p)b.Yard=nullptr;if(b.Work==p)b.Work=nullptr;}
        for(auto& b:s.LocalPlans){if(b.Yard==p)b.Yard=nullptr;if(b.Type==p)b.Type=nullptr;}
    }
}
void AIBaseGrowth::Clear(){States.clear();Loaded.clear();Reservations.clear();SpareObservations.clear();Counts.clear();Extras.clear();Fortifications.clear();Expand=true;Diagnostics=Restoring=false;RetryDelay=StallDelay=900;ProbeBudget=16;Frame=-1;HouseCursor=0;Reports=0;Command=nullptr;SummaryFrame=0;Reviews=Slots=Probes=Added=Requests=Deployments=DeferredJobs=WorkTicks=PeakTicks=0;}
bool AIBaseGrowth::SaveGlobals(PhobosStreamWriter& s) {
    Restore();std::vector<State> states;for(const auto& [id,value]:States)if(value.Owner)states.push_back(value);
    const std::vector<std::pair<std::string,std::vector<int>>> counts(Counts.begin(),Counts.end()),extras(Extras.begin(),Extras.end());
    return s.Process(Expand).Process(Diagnostics).Process(RetryDelay).Process(StallDelay).Process(ProbeBudget).Process(counts).Process(extras).Process(Fortifications).Process(states).Success();
}
bool AIBaseGrowth::LoadGlobals(PhobosStreamReader& s) {
    Clear();std::vector<std::pair<std::string,std::vector<int>>> counts,extras;
    s.Process(Expand).Process(Diagnostics).Process(RetryDelay).Process(StallDelay).Process(ProbeBudget).Process(counts).Process(extras).Process(Fortifications).Process(Loaded,true);
    if(!s.Success() || Loaded.size()>65536 || counts.size()>65536 || extras.size()>65536 || ProbeBudget<1 || ProbeBudget>64)return false;
    for(const auto& [id,v]:counts)if(!Counts.emplace(id,v).second)return false;
    for(const auto& [id,v]:extras)if(!Extras.emplace(id,v).second)return false;
    for(const auto& v:Loaded)if(v.Phase<0 || v.Phase>5 || v.Blocked.size()>65536 || v.NewBases.size()>65536 || v.LocalPlans.size()>65536)return false;
    Restoring=true;return true;
}
