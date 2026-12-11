#include <Misc/AIReactiveDefense.h>
#include "AIMapAdaptation.h"
#include "AIConstructionPlanner.h"
#include "AITaskRegistry.h"
#include "AITaskArbiter.h"
#include <AITriggerTypeClass.h>
#include <BuildingClass.h>
#include <FactoryClass.h>
#include <InfantryClass.h>
#include <TeamClass.h>
#include <SessionClass.h>
#include <Ext/House/Body.h>
#include <Ext/Rules/Body.h>
#include <Misc/AIGarrisonDefense.h>
#include <Misc/PlaceBuildingIdentity.h>
#include <Interop/Construction.h>
#include <Utilities/Debug.h>
#include <Utilities/SavegameDef.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    bool Enabled=false, Space=true, Repairs=true, Diagnostics=false, Restoring=false;
    double NavalWeight=2.0, AirWeight=1.5;
    int PlacementTimeout=600, Frame=-1, Scan=0, Water=0, Land=0, TeamCursor=0, HouseCursor=0, NextBridges=0;
    size_t JobCursor=0;
    bool Scanned=false;
    unsigned Reports=0;
    int SummaryFrame=0;
    unsigned long long TerrainChecks=0,RouteChecks=0,StockChecks=0,WorkTicks=0,PeakTicks=0;
    struct Timer {
        LARGE_INTEGER Start{};
        Timer(){if(Diagnostics)QueryPerformanceCounter(&Start);}
        ~Timer(){if(Start.QuadPart){LARGE_INTEGER end;QueryPerformanceCounter(&end);const auto elapsed=static_cast<unsigned long long>(end.QuadPart-Start.QuadPart);WorkTicks+=elapsed;PeakTicks=std::max(PeakTicks,elapsed);}}
    };
    std::map<std::string,std::vector<std::string>> Roles;
    std::map<int,int> ZoneAreas;
    struct HouseInfo { int Next=0,PressureUntil=0;bool Island=false,Small=false; };
    std::map<int,HouseInfo> Houses;
    struct Site {BuildingTypeClass* Type;CellStruct At;};
    std::map<int,std::vector<Site>> Sites;
    std::unordered_map<TeamClass*,int> TeamReviews;
    // Integer records survive save/load without pointers or transient node indices.
    std::vector<int> Paid; // house, channel, product ID, first paid placement attempt
    std::vector<int> PaidCooldowns; // house, type, retry frame; physical-cache independent
    struct Bridge { CellStruct From,To;BuildingClass* Hut; };
    std::vector<Bridge> Bridges;
    struct Job
    {
        HouseClass* Owner=nullptr;
        BuildingClass* Hut=nullptr;
        FootClass* Unit=nullptr;
        BuildingClass* Producer=nullptr;
        InfantryTypeClass* Type=nullptr;
        CellStruct From=CellStruct::Empty,To=CellStruct::Empty;
        int Demand=0,Scan=0,Retry=0,Started=0,Progress=0,Distance=INT_MAX;
        bool Searched=false,Issued=false;
        AITaskRegistry::ID Task=0;
        bool Load(PhobosStreamReader& s,bool) {return s.Process(Owner,true).Process(Hut,true).Process(Unit,true).Process(Producer,true).Process(Type,true)
            .Process(From).Process(To).Process(Demand).Process(Retry).Process(Started).Process(Progress).Process(Distance).Process(Issued).Process(Task).Success();}
        bool Save(PhobosStreamWriter& s) const {return s.Process(Owner).Process(Hut).Process(Unit).Process(Producer).Process(Type)
            .Process(From).Process(To).Process(Demand).Process(Retry).Process(Started).Process(Progress).Process(Distance).Process(Issued).Process(Task).Success();}
    };
    std::vector<Job> Jobs,Loaded;
    FootClass* Command=nullptr;
    int Now(){return Unsorted::CurrentFrame;}
    bool Active(HouseClass* h){return Enabled && h && !h->Defeated && !h->IsControlledByHuman() && !h->Type->MultiplayPassive && !SessionClass::IsCampaign();}
    bool Alive(TechnoClass* t){return t && t->IsAlive && t->Health>0;}
    bool Usable(BuildingClass* b){return Alive(b) && !b->InLimbo && b->CurrentMission!=Mission::Selling && b->CurrentMission!=Mission::Construction && !ConstructionInterop::BuildingPending(b);}
    std::string Key(const char* text) {
        std::string s(text?text:"");
        for(auto& c:s)if(c>='a' && c<='z')c-='a'-'A';
        const auto first=s.find_first_not_of(" \t\r\n");return first==s.npos?"":s.substr(first,s.find_last_not_of(" \t\r\n")-first+1);
    }
    void Trace(const char* phase,const Job& j) {
        AITaskRegistry::SetPhase(j.Task,j.Issued?AITaskRegistry::Phase::Executing:j.Unit?AITaskRegistry::Phase::Assigned:j.Producer?AITaskRegistry::Phase::Producing:AITaskRegistry::Phase::Requested);
        if(!Diagnostics || Reports>=128)return;++Reports;
        Debug::Log("[AIMap] revision=2 phase=%s task=%llu house=%d hut=%u engineer=%u type=%s frame=%d pid=%lu tick=%lu\n",phase,j.Task,
            j.Owner?j.Owner->ArrayIndex:-1,j.Hut?j.Hut->UniqueID:0,j.Unit?j.Unit->UniqueID:0,j.Type?j.Type->ID:"none",Now(),GetCurrentProcessId(),GetTickCount());
    }
    void Restore() {if(Restoring){Jobs=std::move(Loaded);Restoring=false;}}
    int Zone(CellStruct at,MovementZone mz=MovementZone::Normal,bool bridge=false) {
        return MapClass::Instance.IsWithinUsableArea(at,false)?MapClass::Instance.GetMovementZoneType(at,mz,bridge):-1;
    }
    int NearZone(CellStruct at,MovementZone mz=MovementZone::Normal,SpeedType speed=SpeedType::Track) {
        for(int r=0;r<=5;++r)for(int x=-r;x<=r;++x)for(int y=-r;y<=r;++y) {
            if(r && std::abs(x)!=r && std::abs(y)!=r)continue;
            const CellStruct c{short(at.X+x),short(at.Y+y)};auto* cell=MapClass::Instance.TryGetCellAt(c);
            if(cell && MapClass::Instance.IsWithinUsableArea(c,false) && cell->IsClearToMove(speed,true,true,-1,mz,-1,false)) {
                const int zone=Zone(c,mz);if(zone>0)return zone;
            }
        }
        return -1;
    }
    void ScanMap() {
        if(Scanned)return;auto& map=MapClass::Instance;
        for(int n=0;n<256 && Scan<map.Cells.Capacity;++n) {
            auto* c=map.Cells[Scan++];++TerrainChecks;if(!c || !map.IsWithinUsableArea(c->MapCoords,false))continue;
            if(c->LandType==LandType::Water)++Water;
            else if(c->IsClearToMove(SpeedType::Track,true,true,-1,MovementZone::Normal,-1,false)) {
                ++Land;const int zone=Zone(c->MapCoords);if(zone>0)++ZoneAreas[zone];
            }
        }
        if(Scan>=map.Cells.Capacity) {
            Scanned=true;Debug::Log("[AIMap] revision=2 phase=terrain-ready water=%d walkable-land=%d land-zones=%u frame=%d pid=%lu tick=%lu\n",
                Water,Land,unsigned(ZoneAreas.size()),Now(),GetCurrentProcessId(),GetTickCount());
        }
    }
    bool SameSpan(const Bridge& a,const Bridge& b) {return (a.From==b.From && a.To==b.To)||(a.From==b.To && a.To==b.From);}
    bool SameSpan(const Job& a,const Bridge& b) {return (a.From==b.From && a.To==b.To)||(a.From==b.To && a.To==b.From);}
    bool Low(CellStruct at,bool concrete) {
        if(!MapClass::Instance.IsWithinUsableArea(at,false))return false;
        // Actual binary uses ECX=const Cell*, no Map argument and plain RET.
        // The decompilation's member-function spelling does not encode this ABI.
        using Query=int(__fastcall*)(const CellStruct*);
        return reinterpret_cast<Query>(concrete?0x580B70:0x580B20)(&at)!=0;
    }
    bool LowSpan(BuildingClass* hut,Bridge& out) {
        const auto c=hut->GetMapCoords();CellStruct start{};bool found=false,concrete=false;
        for(int y=-2;y<=2;++y)for(int x=-2;x<=2;++x) {
            CellStruct p{short(c.X+x),short(c.Y+y)};
            if(Low(p,false) || Low(p,true)) {start=p;found=true;concrete=Low(p,true);}
        }
        if(!found)return false;
        const int index=MapClass::Instance.GetCellAt(start)->OverlayTypeIndex-(concrete?205:0x4A);
        // Same overlay orientation groups used by native Can_Repair_Bridge.
        const bool alongX=(index>=0 && index<=8)||(index>=18 && index<=21)||index==26;
        const CellStruct along{short(alongX),short(!alongX)},across{short(!alongX),short(alongX)};
        // Normalize the three parallel rows so both huts name the same span.
        for(int i=0;i<3;++i) {
            const CellStruct p{short(start.X-across.X),short(start.Y-across.Y)};
            if(!Low(p,concrete))break;start=p;
        }
        auto from=start,to=start;int n=0;
        while(n++<512 && Low(from,concrete)) {from.X-=along.X;from.Y-=along.Y;}
        if(n>=512)return false;n=0;
        while(n++<512 && Low(to,concrete)) {to.X+=along.X;to.Y+=along.Y;}
        if(n>=512)return false;
        out={from,to,hut};return true;
    }
    void RefreshBridges() {
        if(NextBridges>Now())return;NextBridges=Now()+300;Bridges.clear();
        auto& map=MapClass::Instance;
        static_assert(sizeof(ZoneConnectionClass)==16 && offsetof(ZoneConnectionClass,Cell)==12);
        const auto pack=[](CellStruct c){return (unsigned(static_cast<unsigned short>(c.X))<<16)|unsigned(static_cast<unsigned short>(c.Y));};
        std::map<unsigned,std::vector<int>> endpoints;
        for(int i=0;i<map.ZoneConnections.Count;++i) {
            const auto& con=map.ZoneConnections[i];if(reinterpret_cast<uintptr_t>(con.Cell)!=0)continue;
            endpoints[pack(con.FromMapCoords)].push_back(i);endpoints[pack(con.ToMapCoords)].push_back(i);
        }
        for(auto* hut:BuildingClass::Array) {
            if(!Usable(hut) || !hut->Type->BridgeRepairHut)continue;
            const auto c=hut->GetMapCoords();
            using Index=int(__thiscall*)(MapClass*,const CellStruct&,int,int);
            const int index=reinterpret_cast<Index>(0x56DA10)(&map,c,3,0);
            if(index>=0 && index<map.ZoneConnections.Count) {
                const auto& con=map.ZoneConnections[index];
                // YRpp's legacy pointer field is native integer Type (0=bridge,
                // 1=tunnel). Never dereference it. bool_08 is IsPassable.
                if(reinterpret_cast<uintptr_t>(con.Cell)==0) {
                    // A hut repairs a connected chain of high-bridge spans,
                    // not merely the first span adjacent to its entrance.
                    std::set<int> seen;std::vector<int> pending{index};
                    while(!pending.empty()) {
                        const int n=pending.back();pending.pop_back();if(!seen.insert(n).second)continue;
                        const auto& edge=map.ZoneConnections[n];Bridges.push_back({edge.FromMapCoords,edge.ToMapCoords,hut});
                        const bool alongX=edge.FromMapCoords.X!=edge.ToMapCoords.X;
                        for(const auto end:{edge.FromMapCoords,edge.ToMapCoords})for(int step=-1;step<=1;++step) {
                            const CellStruct adjacent{short(end.X+(alongX?step:0)),short(end.Y+(alongX?0:step))};
                            const auto next=endpoints.find(pack(adjacent));if(next==endpoints.end())continue;
                            for(int candidate:next->second) {
                                const auto& e=map.ZoneConnections[candidate];
                                if((e.FromMapCoords.X!=e.ToMapCoords.X)==alongX && !seen.contains(candidate))pending.push_back(candidate);
                            }
                        }
                    }
                }
            }
            else {Bridge b;if(LowSpan(hut,b))Bridges.push_back(b);}
        }
    }
    bool PotentialRoute(int from,int to,MovementZone mz) {
        ++RouteChecks;
        if(from<=0 || to<=0)return false;if(from==to)return true;
        std::map<int,std::vector<int>> adjacent;
        for(const auto& b:Bridges) {
            const int a=Zone(b.From,mz,true),c=Zone(b.To,mz,true);
            if(a<=0 || c<=0 || a==c)continue;adjacent[a].push_back(c);adjacent[c].push_back(a);
        }
        std::set<int> reached{to};std::vector<int> pending{to};
        for(size_t i=0;i<pending.size();++i) {
            const auto it=adjacent.find(pending[i]);if(it==adjacent.end())continue;
            for(int zone:it->second)if(reached.insert(zone).second) {if(zone==from)return true;pending.push_back(zone);}
        }
        return false;
    }
    void ReviewHouse(HouseClass* h) {
        auto& info=Houses[h->ArrayIndex];if(info.Next>Now())return;info.Next=Now()+300;
        const int own=NearZone(h->Base.Center);
        const bool previous=info.Island,wasConstrained=info.Small;info.Island=false;
        info.Small=info.PressureUntil>Now() || (Scanned && own>0 && ZoneAreas.contains(own) && ZoneAreas[own]<1024);
        if(Scanned && Water>Land && own>0)for(auto* enemy:HouseClass::Array) {
            if(!enemy || enemy==h || enemy->Defeated || enemy->Type->MultiplayPassive || h->IsAlliedWith(enemy))continue;
            const int other=NearZone(enemy->Base.Center);
            if(other>0 && other!=own && !PotentialRoute(own,other,MovementZone::Normal)) {info.Island=true;break;}
        }
        if(Diagnostics && (previous!=info.Island || wasConstrained!=info.Small))
            Debug::Log("[AIMap] revision=2 phase=house-context house=%d island=%d constrained=%d frame=%d pid=%lu tick=%lu\n",h->ArrayIndex,info.Island,info.Small,Now(),GetCurrentProcessId(),GetTickCount());
    }
    bool Repairable(BuildingClass* hut) {return Usable(hut) && hut->Type->BridgeRepairHut && MapClass::Instance.IsLinkedBridgeDestroyed(hut->GetMapCoords());}
    void DemandBridge() {
        if(!Repairs || TeamClass::Array.Count==0)return;
        if(TeamCursor>=TeamClass::Array.Count)TeamCursor=0;
        auto* team=TeamClass::Array[TeamCursor++];
        if(!team || !Active(team->Owner) || !team->FirstUnit || team->IsReforming || team->IsSuspended || team->NeedsReGrouping)return;
        if(TeamReviews[team]>Now())return;TeamReviews[team]=Now()+300;
        auto* unit=team->FirstUnit;
        if(!Alive(unit) || unit->InLimbo || unit->IsInAir())return;
        auto* type=static_cast<TechnoTypeClass*>(unit->GetType());const auto mz=type->MovementZone;
        if(mz!=MovementZone::Normal && mz!=MovementZone::Crusher && mz!=MovementZone::Destroyer && mz!=MovementZone::Infantry && mz!=MovementZone::InfantryDestroyer)return;
        auto* target=team->Focus?team->Focus:(unit->Destination?unit->Destination:unit->Target);
        if(!target || unit->IsLandZoneClear(target))return;
        if(unit->Target==target && unit->IsCloseEnoughToAttack(target))return;
        if(auto* techno=abstract_cast<TechnoClass*>(target);techno && !Alive(techno))return;
        const auto* object=abstract_cast<ObjectClass*>(target);
        const int from=Zone(unit->GetMapCoords(),mz,unit->OnBridge),to=Zone(CellClass::Coord2Cell(target->GetCoords()),mz,object && object->IsOnBridge());
        if(from<=0 || to<=0 || from==to || !PotentialRoute(from,to,mz))return;
        for(const auto& b:Bridges) {
            if(!Repairable(b.Hut) || !unit->IsLandZoneClear(b.Hut))continue;
            const int a=Zone(b.From,mz,true),c=Zone(b.To,mz,true);
            if(!((a==from && PotentialRoute(c,to,mz)) || (c==from && PotentialRoute(a,to,mz))))continue;
            auto it=std::find_if(Jobs.begin(),Jobs.end(),[&](const auto& j){return SameSpan(j,b);});
            if(it!=Jobs.end()) {if(it->Owner==team->Owner)it->Demand=Now();return;}
            // One active repair project per house; one reservation per span.
            if(std::any_of(Jobs.begin(),Jobs.end(),[&](const auto& j){return j.Owner==team->Owner;}))return;
            Job job;job.Task=AITaskRegistry::Begin(AITaskRegistry::Kind::Repair,team->Owner,nullptr,b.Hut,"bridge-repair");if(AITaskRegistry::Assisted() && !job.Task)return;job.Owner=team->Owner;job.Hut=b.Hut;job.From=b.From;job.To=b.To;job.Demand=job.Progress=Now();Jobs.push_back(job);Trace("bridge-demand",job);return;
        }
    }
    bool Idle(InfantryClass* u,HouseClass* h) {
        if(!Alive(u) || u->InLimbo || u->Owner!=h || !u->Type->Engineer || u->Team || u->Target || u->Destination || u->Transporter
            || u->Deactivated || u->IsUnderEMP() || AITaskRegistry::UnitHeld(u) || AIGarrisonDefense::Reserved(u) || AIMapAdaptation::RepairReserved(u))return false;
        return (u->CurrentMission==Mission::Guard || u->CurrentMission==Mission::Area_Guard) && u->QueuedMission==Mission::None && u->CanBeRecruited(h);
    }
    void CancelOrder(const Job& j) {
        auto* u=j.Unit;
        if(!j.Issued || !Alive(u) || u->InLimbo || u->Owner!=j.Owner || u->Team || u->Destination!=j.Hut
            || (u->CurrentMission!=Mission::Capture && u->QueuedMission!=Mission::Capture))return;
        Command=u;u->SetDestination(nullptr,false);if(Command)Command->QueueMission(Mission::Guard,true);Command=nullptr;
    }
    void WorkJobs() {
        // Max one job/house, bounded native player count. No unit/world scans here.
        for(size_t i=0;i<Jobs.size();) {
            auto j=Jobs[i];
            if(!Active(j.Owner) || !Repairable(j.Hut) || Now()-j.Demand>1800) {
                AITaskRegistry::Finish(j.Task,AITaskRegistry::End::Retired);Jobs.erase(Jobs.begin()+i);Trace("bridge-retired",j);CancelOrder(j);continue;
            }
            if(AITaskRegistry::Assisted() && !AITaskRegistry::Valid(j.Task)) {
                // The unit/producer may belong to another live task. Drop only
                // this actor's stale references, without cancelling host work.
                Jobs[i].Unit=nullptr;Jobs[i].Producer=nullptr;Jobs[i].Issued=false;
                Jobs[i].Searched=false;Jobs[i].Retry=Now()+300;
                Jobs[i].Task=AITaskRegistry::Begin(AITaskRegistry::Kind::Repair,j.Owner,nullptr,j.Hut,"bridge-repair");
                ++i;continue;
            }
            if(j.Producer) {
                if(!Alive(j.Producer) || j.Producer->Owner!=j.Owner) {AITaskRegistry::Reserve(j.Task,nullptr);Jobs[i].Producer=nullptr;Jobs[i].Retry=Now()+300;Jobs[i].Searched=false;++i;continue;}
                auto* f=j.Producer->Factory;auto* object=f?f->Object:nullptr;
                if(object && object->GetType()==j.Type && AITaskRegistry::Reserve(j.Task,abstract_cast<FootClass*>(object),j.Producer)) {Jobs[i].Unit=abstract_cast<FootClass*>(object);Jobs[i].Producer=nullptr;Jobs[i].Progress=Now();Trace("engineer-production-accepted",Jobs[i]);}
                else if(Now()-j.Started>30) {AITaskRegistry::Reserve(j.Task,nullptr);Jobs[i].Producer=nullptr;Jobs[i].Retry=Now()+300;}
            }
            j=Jobs[i];
            if(j.Unit && Alive(j.Unit)) {
                auto* u=j.Unit;
                if(!u->InLimbo)AITaskRegistry::ReleaseProducer(j.Task);
                const int d=u->InLimbo?INT_MAX:int(u->DistanceFrom(j.Hut));
                if(u->Owner!=j.Owner || u->Team || u->Transporter || (j.Issued && u->Destination!=j.Hut)) {AITaskRegistry::Reserve(j.Task,nullptr);Jobs[i].Unit=nullptr;Jobs[i].Issued=false;Jobs[i].Searched=false;Jobs[i].Retry=Now()+300;}
                else {
                    if(u->InLimbo || d<j.Distance) {Jobs[i].Progress=Now();Jobs[i].Distance=d;}
                    if(!u->InLimbo && Now()-Jobs[i].Progress>=1800) {CancelOrder(j);AITaskRegistry::Reserve(j.Task,nullptr);Jobs[i].Unit=nullptr;Jobs[i].Issued=false;Jobs[i].Retry=Now()+300;Jobs[i].Searched=false;}
                    else if(!j.Issued && !u->InLimbo && !u->HasAnyLink() && !u->Deactivated && !u->IsUnderEMP() && u->IsLandZoneClear(j.Hut)) {
                        Jobs[i].Issued=true;Trace("engineer-dispatched",Jobs[i]);Command=u;u->SetDestination(j.Hut,true);
                        if(Command)Command->QueueMission(Mission::Capture,true);Command=nullptr;
                    }
                }
            }
            ++i;
        }
        // At most 32 infantry checks globally/frame, completed before purchase.
        if(Jobs.empty())return;if(JobCursor>=Jobs.size())JobCursor=0;
        auto& j=Jobs[JobCursor++];if(j.Unit || j.Producer || j.Retry>Now() || j.Searched)return;
        if(!AITaskRegistry::Valid(j.Task))j.Task=AITaskRegistry::Begin(AITaskRegistry::Kind::Repair,j.Owner,nullptr,j.Hut,"bridge-repair");
        for(int budget=0;budget<32 && j.Scan<InfantryClass::Array.Count;++budget) {
            auto* u=InfantryClass::Array[j.Scan++];++StockChecks;
            if(Idle(u,j.Owner) && u->IsLandZoneClear(j.Hut) && AITaskRegistry::Reserve(j.Task,u)) {j.Unit=u;j.Type=u->Type;j.Progress=Now();j.Distance=INT_MAX;j.Issued=false;Trace("idle-engineer-reserved",j);return;}
        }
        if(j.Scan>=InfantryClass::Array.Count) {j.Searched=true;j.Scan=0;}
    }
}

void AIMapAdaptation::Tick() {
    if(!Enabled || Frame==Now())return;Frame=Now();Timer timer;Restore();ScanMap();RefreshBridges();
    if(HouseClass::Array.Count) {if(HouseCursor>=HouseClass::Array.Count)HouseCursor=0;auto* h=HouseClass::Array[HouseCursor++];if(Active(h))ReviewHouse(h);}
    DemandBridge();WorkJobs();
    if(Diagnostics && Now()-SummaryFrame>=300) {
        SummaryFrame=Now();LARGE_INTEGER frequency;QueryPerformanceFrequency(&frequency);
        Debug::Log("[AIMap] revision=2 phase=summary frame=%d terrain-checks=%llu route-checks=%llu stock-checks=%llu jobs=%u work-us=%.1f peak-us=%.1f pid=%lu tick=%lu\n",
            Now(),TerrainChecks,RouteChecks,StockChecks,unsigned(Jobs.size()),WorkTicks*1000000.0/frequency.QuadPart,PeakTicks*1000000.0/frequency.QuadPart,GetCurrentProcessId(),GetTickCount());
    }
}
bool AIMapAdaptation::AdjustsWeights(HouseClass* h) {return Active(h) && Scanned && Houses.contains(h->ArrayIndex) && Houses[h->ArrayIndex].Island;}
int AIMapAdaptation::Weight(HouseClass* h,AITriggerTypeClass* trigger,int weight) {
    if(!AdjustsWeights(h) || !trigger)return weight;
    const auto it=Roles.find(Key(trigger->ID));if(it==Roles.end())return weight;
    double multiplier=1.0;for(const auto& role:it->second) {if(role=="NAVAL")multiplier=std::max(multiplier,NavalWeight);if(role=="ANTIAIR")multiplier=std::max(multiplier,AirWeight);}
    return int(std::clamp(weight*multiplier,1.0,double(INT_MAX)));
}
bool AIMapAdaptation::ReserveSpace(HouseClass* h) {return Active(h) && Space && Scanned && Houses.contains(h->ArrayIndex) && Houses[h->ArrayIndex].Small;}
void AIMapAdaptation::NoteSpacePressure(HouseClass* h) {if(Active(h)){auto& info=Houses[h->ArrayIndex];info.PressureUntil=Now()+1800;info.Small=true;}}
bool AIMapAdaptation::HasSite(HouseClass* h,BuildingTypeClass* t) {
    const auto it=Sites.find(h->ArrayIndex);if(it==Sites.end())return false;
    std::erase_if(it->second,[&](const auto& s){return s.Type==t && !t->CanCreateHere(s.At,h);});
    return std::any_of(it->second.begin(),it->second.end(),[&](const auto& s){return s.Type==t;});
}
void AIMapAdaptation::ReserveSite(HouseClass* h,BuildingTypeClass* t,const CellStruct& at) {Sites[h->ArrayIndex].push_back({t,at});}
void AIMapAdaptation::ResetSites(HouseClass* h) {Sites.erase(h->ArrayIndex);}
bool AIMapAdaptation::AllowsSite(HouseClass* h,BuildingTypeClass* type,const CellStruct& at,bool reserving) {
    if(!AIReactiveDefense::AllowsSite(h,type,at))return false;
    // The active defense factory and node already survive save/load. Reuse
    // their footprint instead of leaving a second, independently expiring claim.
    const auto* ext=HouseExt::Fetch(h);
    const int defense=ext->ProducingDefenseBuildingTypeIndex;
    if(ext->AIDefenseFactory && ext->AIDefenseFactory->Owner==h && defense>=0 && defense<BuildingTypeClass::Array.Count
        && defense!=type->ArrayIndex && ext->AIDefenseNodeCoords!=CellStruct::Empty
        && MapClass::Instance.IsWithinUsableArea(ext->AIDefenseNodeCoords,false)
        && AIConstructionPlanner::Overlaps(type,at,BuildingTypeClass::Array[defense],ext->AIDefenseNodeCoords))return false;
    if(!ReserveSpace(h))return true;
    const auto* rules=RulesClass::Instance;
    const auto member=[&](const auto& list){for(auto* t:list)if(PlaceBuildingIdentity::Matches(type,t))return true;return false;};
    const bool essential=type->PowerBonus>0 || member(rules->BuildRefinery) || member(rules->BuildBarracks) || member(rules->BuildWeapons);
    if(essential && !reserving)return true;
    const auto it=Sites.find(h->ArrayIndex);if(it==Sites.end())return true;
    for(const auto& s:it->second) {
        if(s.Type==type)continue;
        if(AIConstructionPlanner::Overlaps(type,at,s.Type,s.At))return false;
    }
    return true;
}
bool AIMapAdaptation::RepairReserved(FootClass* unit) {if(!Enabled)return false;Restore();return std::any_of(Jobs.begin(),Jobs.end(),[&](const auto& j){return j.Unit==unit;});}
bool AIMapAdaptation::ChooseProduction(BuildingClass* producer,TechnoTypeClass*& candidate) {
    if(AITaskRegistry::ProducerHeld(producer) || !Active(producer->Owner) || !Repairs || !Usable(producer) || !producer->HasPower || producer->Type->Factory!=AbstractType::InfantryType)return false;
    Timer timer;Restore();
    for(auto& j:Jobs) {
        if(j.Owner!=producer->Owner || j.Unit || j.Producer || !j.Searched || j.Retry>Now() || !Repairable(j.Hut))continue;
        const int hutZone=NearZone(j.Hut->GetMapCoords(),MovementZone::Infantry,SpeedType::Foot);
        if(hutZone<=0 || hutZone!=NearZone(producer->GetMapCoords(),MovementZone::Infantry,SpeedType::Foot))continue;
        for(auto* type:InfantryTypeClass::Array) {
            if(!type->Engineer || type->TechLevel<0 || type->TechLevel>j.Owner->TechLevel || j.Owner->CanBuild(type,false,false)!=CanBuildResult::Buildable
                || !type->FindFactory(true,true,true,j.Owner) || j.Owner->Available_Money()<std::max(0,type->GetCost()))continue;
            if(!AITaskRegistry::Valid(j.Task))j.Task=AITaskRegistry::Begin(AITaskRegistry::Kind::Repair,j.Owner,nullptr,j.Hut,"bridge-repair");
            if(!AITaskRegistry::Reserve(j.Task,nullptr,producer))continue;
            j.Producer=producer;j.Type=type;j.Started=Now();j.Searched=false;candidate=type;Trace("engineer-production-request",j);return true;
        }
        j.Retry=Now()+300;j.Searched=false;j.Scan=0;
    }
    return false;
}
bool AIMapAdaptation::ProposeProduction(BuildingClass* producer,AIProductionOffer& offer) {
    if(AITaskRegistry::ProducerHeld(producer) || !Active(producer->Owner) || !Repairs || !Usable(producer) || !producer->HasPower || producer->Type->Factory!=AbstractType::InfantryType)return false;
    Timer timer;Restore();
    for(auto& j:Jobs) {
        if(j.Owner!=producer->Owner || j.Unit || j.Producer || !j.Searched || j.Retry>Now() || !Repairable(j.Hut))continue;
        const int hutZone=NearZone(j.Hut->GetMapCoords(),MovementZone::Infantry,SpeedType::Foot);
        if(hutZone<=0 || hutZone!=NearZone(producer->GetMapCoords(),MovementZone::Infantry,SpeedType::Foot))continue;
        for(auto* type:InfantryTypeClass::Array) {
            if(!type->Engineer || type->TechLevel<0 || type->TechLevel>j.Owner->TechLevel || j.Owner->CanBuild(type,false,false)!=CanBuildResult::Buildable
                || !type->FindFactory(true,true,true,j.Owner) || j.Owner->Available_Money()<std::max(0,type->GetCost()))continue;
            offer.Source=AITaskRegistry::Kind::Repair;offer.Owner=j.Owner;offer.Producer=producer;offer.Target=j.Hut;offer.Type=type;offer.Task=j.Task;offer.Priority=500;
            return true;
        }
        j.Retry=Now()+300;j.Searched=false;j.Scan=0;
    }
    return false;
}
unsigned long long AIMapAdaptation::CommitProduction(const AIProductionOffer& offer) {
    for(auto& j:Jobs) {
        if(j.Task!=offer.Task || j.Owner!=offer.Owner || j.Hut!=offer.Target || j.Unit || j.Producer || !j.Searched || j.Retry>Now())continue;
        if(offer.Producer->Owner!=j.Owner || (offer.Producer->Factory && offer.Producer->Factory->Object))return 0;
        if(!AITaskRegistry::Valid(j.Task))return 0;
        if(!AITaskRegistry::Reserve(j.Task,nullptr,offer.Producer))return 0;
        j.Producer=offer.Producer;j.Type=static_cast<InfantryTypeClass*>(offer.Type);j.Started=Now();j.Searched=false;Trace("engineer-production-request",j);return j.Task;
    }
    return 0;
}
void AIMapAdaptation::OnExit(BuildingClass* producer,FootClass* unit) {
    if(!Enabled)return;Restore();for(auto& j:Jobs)if(j.Producer==producer && unit->Owner==j.Owner && unit->GetType()==j.Type && AITaskRegistry::Reserve(j.Task,unit)) {j.Unit=unit;j.Producer=nullptr;j.Progress=Now();j.Distance=INT_MAX;Trace("engineer-production-accepted",j);break;}
}
bool AIMapAdaptation::PaidPlacementExpired(HouseClass* h,unsigned product,bool defense) {
    for(size_t i=0;i+3<Paid.size();i+=4)if(Paid[i]==h->ArrayIndex && Paid[i+1]==int(defense)) {
        if(unsigned(Paid[i+2])!=product) {Paid[i+2]=int(product);Paid[i+3]=Now();}
        return PlacementTimeout>0 && Now()-Paid[i+3]>=PlacementTimeout;
    }
    Paid.insert(Paid.end(),{h->ArrayIndex,int(defense),int(product),Now()});return false;
}
void AIMapAdaptation::DeferPaid(HouseClass* h,int type) {
    const int until=Now()+RulesExt::Global()->AIBuildingPlannerRetryDelay.Get();
    for(size_t i=0;i+2<PaidCooldowns.size();) {
        if(PaidCooldowns[i+2]<=Now()) {PaidCooldowns.erase(PaidCooldowns.begin()+i,PaidCooldowns.begin()+i+3);continue;}
        if(PaidCooldowns[i]==h->ArrayIndex && PaidCooldowns[i+1]==type) {PaidCooldowns[i+2]=until;return;}i+=3;
    }
    PaidCooldowns.insert(PaidCooldowns.end(),{h->ArrayIndex,type,until});
}
bool AIMapAdaptation::PaidDeferred(HouseClass* h,int type) {
    for(size_t i=0;i+2<PaidCooldowns.size();i+=3)if(PaidCooldowns[i]==h->ArrayIndex && PaidCooldowns[i+1]==type && PaidCooldowns[i+2]>Now())return true;
    return false;
}
void AIMapAdaptation::LoadRules(CCINIClass* ini) {
    if(ini->Exists("AI","AI.MapAdaptation"))Enabled=ini->ReadBool("AI","AI.MapAdaptation",Enabled);
    if(ini->Exists("AI","AI.MapAdaptation.ReserveSpace"))Space=ini->ReadBool("AI","AI.MapAdaptation.ReserveSpace",Space);
    if(ini->Exists("AI","AI.MapAdaptation.RepairBridges"))Repairs=ini->ReadBool("AI","AI.MapAdaptation.RepairBridges",Repairs);
    if(ini->Exists("AI","AI.MapAdaptation.Diagnostics"))Diagnostics=ini->ReadBool("AI","AI.MapAdaptation.Diagnostics",Diagnostics);
    if(ini->Exists("AI","AI.MapAdaptation.NavalWeight"))NavalWeight=ini->ReadDouble("AI","AI.MapAdaptation.NavalWeight",NavalWeight);
    if(ini->Exists("AI","AI.MapAdaptation.AntiAirWeight"))AirWeight=ini->ReadDouble("AI","AI.MapAdaptation.AntiAirWeight",AirWeight);
    if(!std::isfinite(NavalWeight))NavalWeight=2.0;if(!std::isfinite(AirWeight))AirWeight=1.5;
    NavalWeight=std::clamp(NavalWeight,1.0,16.0);AirWeight=std::clamp(AirWeight,1.0,16.0);
    if(ini->Exists("AI","AI.BuildingPlanner.PlacementTimeout"))PlacementTimeout=std::clamp(ini->ReadInteger("AI","AI.BuildingPlanner.PlacementTimeout",600),0,7200);
    for(auto* s=ini->Sections.First();s && s->IsValid();s=s->Next())if(s->Name && ini->Exists(s->Name,"AI.MapRole")) {
        char text[512]{};ini->ReadString(s->Name,"AI.MapRole","",text,sizeof(text));std::string value=Key(text);auto& roles=Roles[Key(s->Name)];roles.clear();
        size_t first=0;while(first<value.size()) {const auto end=value.find(',',first);auto role=Key(value.substr(first,end==value.npos?end:end-first).c_str());
            if(role=="NAVAL" || role=="ANTIAIR")roles.push_back(role);else if(!role.empty())Debug::Log("[AIMap] revision=2 invalid-role=%s trigger=%s\n",role.c_str(),s->Name);
            if(end==value.npos)break;first=end+1;}
    }
    Debug::Log("[AIMap] revision=2 state=%s roles=%u repair-bridges=%d reserve-space=%d naval=%.2f antiair=%.2f paid-placement-timeout=%d pid=%lu tick=%lu\n",
        Enabled?"pending-terrain-analysis":"disabled",unsigned(Roles.size()),Repairs,Space,NavalWeight,AirWeight,PlacementTimeout,GetCurrentProcessId(),GetTickCount());
}
void AIMapAdaptation::PointerGotInvalid(void* p,bool removed) {
    if(!removed)return;if(Command==p)Command=nullptr;
    TeamReviews.erase(static_cast<TeamClass*>(p));
    for(auto& [house,sites]:Sites)std::erase_if(sites,[&](const auto& s){return s.Type==p;});
    for(auto& j:Jobs) {if(j.Owner==p)j.Owner=nullptr;if(j.Hut==p)j.Hut=nullptr;if(j.Unit==p){j.Unit=nullptr;j.Issued=false;j.Retry=Now()+300;j.Searched=false;j.Scan=0;}if(j.Producer==p)j.Producer=nullptr;if(j.Type==p)j.Type=nullptr;}
    for(auto& j:Loaded) {if(j.Owner==p)j.Owner=nullptr;if(j.Hut==p)j.Hut=nullptr;if(j.Unit==p)j.Unit=nullptr;if(j.Producer==p)j.Producer=nullptr;if(j.Type==p)j.Type=nullptr;}
    for(auto& b:Bridges)if(b.Hut==p)b.Hut=nullptr;
}
void AIMapAdaptation::Clear() {
    Enabled=Diagnostics=Restoring=false;Space=Repairs=true;NavalWeight=2.0;AirWeight=1.5;PlacementTimeout=600;Frame=-1;
    Scan=Water=Land=TeamCursor=HouseCursor=NextBridges=SummaryFrame=0;JobCursor=0;Scanned=false;Reports=0;TerrainChecks=RouteChecks=StockChecks=WorkTicks=PeakTicks=0;Roles.clear();ZoneAreas.clear();Houses.clear();Sites.clear();TeamReviews.clear();Paid.clear();PaidCooldowns.clear();Bridges.clear();Jobs.clear();Loaded.clear();Command=nullptr;
}
bool AIMapAdaptation::SaveGlobals(PhobosStreamWriter& s) {
    Restore();return s.Process(Enabled).Process(Space).Process(Repairs).Process(Diagnostics).Process(NavalWeight).Process(AirWeight).Process(PlacementTimeout).Process(Roles).Process(Paid).Process(PaidCooldowns).Process(Jobs).Success();
}
bool AIMapAdaptation::LoadGlobals(PhobosStreamReader& s) {
    Clear();Restoring=true;return s.Process(Enabled).Process(Space).Process(Repairs).Process(Diagnostics).Process(NavalWeight).Process(AirWeight).Process(PlacementTimeout).Process(Roles).Process(Paid).Process(PaidCooldowns).Process(Loaded,true).Success();
}
