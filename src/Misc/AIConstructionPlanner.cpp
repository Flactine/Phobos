#include <Misc/AIFailureDiagnostics.h>
#include "AIStrategy.h"
#include <Ext/TerrainType/Body.h>
#include "AIConstructionPlanner.h"
#include "AIMapAdaptation.h"
#include "AIBaseGrowth.h"
#include <Ext/House/Body.h>
#include <Ext/Rules/Body.h>
#include <Ext/BuildingType/Body.h>
#include <Misc/PlaceBuildingIdentity.h>
#include <Interop/Construction.h>
#include <BuildingClass.h>
#include <FactoryClass.h>
#include <SessionClass.h>
#include <MapClass.h>
#include <Unsorted.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <deque>

namespace {
constexpr int MaxPassChecks=1024;
constexpr int RadiusLimit=32;
unsigned Reports=0;
struct FootprintSpan {int Y,X,End;};
struct Footprint {BuildingTypeClass* Type;const CellStruct* Data;int Spacing;bool Bib;std::vector<FootprintSpan> Rows;};
std::deque<Footprint> Footprints;
unsigned FootprintReports=0;
bool Custom(BuildingTypeClass* type) {return int(type->Foundation)==0x7f;}
const Footprint* Shape(BuildingTypeClass* type,int spacing,bool bib) {
    const auto* data=type->GetFoundationData(bib);
    for(const auto& shape:Footprints)
        if(shape.Type==type && shape.Data==data && shape.Spacing==spacing && shape.Bib==bib)return shape.Rows.empty()?nullptr:&shape;
    const int w=type->GetFoundationWidth(),h=type->GetFoundationHeight(false);
    const int bh=type->GetFoundationHeight(bib);
    // Cache derived row spans once, never allocate a mask per candidate.
    // Oversized/invalid configurations retain the former conservative rectangle.
    if(Footprints.size()>=256)return nullptr;
    const auto fallback=[&]() -> const Footprint* {
        Footprints.push_back({type,data,spacing,bib,{}});
        if(Custom(type) && FootprintReports++<32)
            Debug::Log("[AIPlanner] revision=3 phase=custom-foundation-fallback type=%s width=%d height=%d spacing=%d bib=%d frame=%d pid=%lu tick=%lu\n",
                type->ID,w,h,spacing,int(bib),Unsorted::CurrentFrame,GetCurrentProcessId(),GetTickCount());
        return nullptr;
    };
    if(!data || w<=0 || h<=0 || spacing<0 || spacing>16 || w>64 || bh>64)return fallback();
    const int limit=w*bh;
    std::vector<FootprintSpan> rows;
    bool ended=false;
    const auto add=[&](int x,int y) {
        for(int dy=-spacing;dy<=spacing;++dy)rows.push_back({y+dy,x-spacing,x+spacing+1});
    };
    for(int i=0;i<=limit;++i) {
        if(data[i]==CellStruct{0x7fff,0x7fff}){ended=true;break;}
        if(i==limit || rows.size()+2*spacing+1>65536)return fallback();
        add(data[i].X,data[i].Y);
    }
    if(!ended || rows.empty())return fallback();
    // The native custom Occupy_List can omit the bib; preserve requests which
    // explicitly reserve that apron in addition to the occupied cells.
    if(bh>h && rows.size()+w*(bh-h)*(2*spacing+1)>65536)return fallback();
    if(bh>h)for(int y=h;y<bh;++y)for(int x=0;x<w;++x)add(x,y);
    std::sort(rows.begin(),rows.end(),[](auto a,auto b){return a.Y!=b.Y?a.Y<b.Y:a.X<b.X;});
    std::vector<FootprintSpan> merged;
    for(const auto row:rows) {
        if(!merged.empty() && merged.back().Y==row.Y && row.X<=merged.back().End)
            merged.back().End=std::max(merged.back().End,row.End);
        else merged.push_back(row);
    }
    if(Custom(type) && FootprintReports++<32)
        Debug::Log("[AIPlanner] revision=3 phase=custom-foundation type=%s width=%d height=%d spacing=%d bib=%d spans=%u frame=%d pid=%lu tick=%lu\n",
            type->ID,w,h,spacing,int(bib),unsigned(merged.size()),Unsorted::CurrentFrame,GetCurrentProcessId(),GetTickCount());
    Footprints.push_back({type,data,spacing,bib,std::move(merged)});
    return &Footprints.back();
}
bool ReservingSpace=false;
void Trace(HouseClass* house,BuildingTypeClass* type,const char* phase,CellStruct cell=CellStruct::Empty,int detail=0) {
    if(Reports>=192)return;++Reports;
    Debug::Log("[AIPlanner] revision=1 phase=%s house=%d type=%s cell=%d,%d detail=%d frame=%d pid=%lu tick=%lu\n",
        phase,house->ArrayIndex,type?type->ID:"marker",cell.X,cell.Y,detail,Unsorted::CurrentFrame,GetCurrentProcessId(),GetTickCount());
}
void SyncSpace(HouseClass* house) {
    auto* ext=HouseExt::Fetch(house);
    if(ext->AIConstructionBuildingCount==house->Buildings.Count
        && ext->AIConstructionBoundaryCount==house->Base.Cells_24.Count && ext->AIConstructionCenter==house->Base.Center)return;
    ext->AIConstructionBuildingCount=house->Buildings.Count;
    ext->AIConstructionBoundaryCount=house->Base.Cells_24.Count;ext->AIConstructionCenter=house->Base.Center;
    ext->AIConstructionDeferred.clear();ext->AIConstructionSearches.clear();
    AIMapAdaptation::ResetSites(house);
    ext->AIConstructionReviewFrame=0;
}
bool Special(BuildingTypeClass* type) {
    const auto* ext=BuildingTypeExt::Fetch(type);
    return type->Wall || type->ToOverlay || type->PlaceAnywhere || type->CloakGenerator
        || type->PowersUpBuilding[0] || !ext->PowersUp_Buildings.empty() || ext->LimboBuild;
}
bool Owned(BuildingClass* building,HouseClass* house) {
    return building && building->Owner==house && building->IsAlive && building->Health>0
        && building->CurrentMission!=Mission::Selling
        && ((!building->InLimbo && building->IsOnMap) || HouseExt::Fetch(house)->OwnsLimboDeliveredBuilding(building));
}
template<class List> bool Member(BuildingTypeClass* actual,const List& list) {
    for(auto* expected:list)if(PlaceBuildingIdentity::Matches(actual,expected))return true;
    return false;
}
struct Facts {
    std::vector<BuildingTypeClass*> Available;
    int Power=0,Refinery=0,Barracks=0,Factory=0,Radar=0,Tech=0;
    explicit Facts(HouseClass* house) {
        const auto* rules=RulesClass::Instance;
        const auto add=[&](BuildingClass* building) {
            if(!Owned(building,house))return;
            auto* type=building->Type;
            Power+=type->PowerBonus>0;
            Refinery+=Member(type,rules->BuildRefinery);
            Barracks+=Member(type,rules->BuildBarracks);
            Factory+=Member(type,rules->BuildWeapons);
            Radar+=Member(type,rules->BuildRadar);
            Tech+=Member(type,rules->BuildTech);
            if(building->CurrentMission!=Mission::Construction)
                PlaceBuildingIdentity::AppendIdentities(type,Available);
        };
        for(auto* building:house->Buildings)add(building);
        // Limbo delivery is a separate owned source; do not count a building
        // twice if a host also retains it in House::Buildings.
        for(auto* building:HouseExt::Fetch(house)->OwnedLimboDeliveredBuildings)
            if(std::find(house->Buildings.begin(),house->Buildings.end(),building)==house->Buildings.end())add(building);
    }
    bool Prerequisites(HouseClass* house,BuildingTypeClass* type) const {
        DynamicVectorClass<BuildingTypeClass*> view;
        view.Items=const_cast<BuildingTypeClass**>(Available.data());
        view.Count=view.Capacity=static_cast<int>(Available.size());
        // A borrowed vector: its allocator must never free our STL storage.
        view.IsAllocated=false;
        return house->AllPrerequisitesAvailable(type,view,view.Count);
    }
    int Priority(HouseClass* house,BuildingTypeClass* type) const {
        auto* rules=RulesClass::Instance;
        if(AIStrategy::BarracksFirst(house) && !Barracks && Member(type,rules->BuildBarracks))return 1100;
        if(type->PowerBonus>0 && (Power==0 || house->PowerOutput<house->PowerDrain+house->PowerSurplus))return 1000;
        if(Member(type,rules->BuildRefinery) && (Refinery==0 || house->CountResourceDestinations==0))return 900;
        if(Member(type,rules->BuildBarracks) && Barracks==0)return 800;
        if(Member(type,rules->BuildWeapons) && Factory==0)return 750;
        if(Member(type,rules->BuildRadar) && Radar==0)return 650;
        if(Member(type,rules->BuildTech) && Tech==0)return 600;
        // Preserve original order within a role and after the essential first
        // facilities. Existing defense markers still expand through native AI.
        return 0;
    }
};
bool GroundOpen(CellStruct at,SpeedType speed) {
    auto* cell=MapClass::Instance.TryGetCellAt(at);
    return cell && cell->MapCoords==at && MapClass::Instance.IsWithinUsableArea(at,false)
        && cell->IsClearToMove(speed,true,true,-1,MovementZone::Normal,-1,cell->ContainsBridge());
}
bool KeepsProductionAccess(HouseClass* house,BuildingTypeClass* product,CellStruct at,int width,int height) {
    for(auto* building:house->Buildings) {
        if(!Owned(building,house) || building->InLimbo)continue;
        const auto* type=building->Type;
        if(type->Naval || (type->Factory!=AbstractType::UnitType && type->Factory!=AbstractType::InfantryType))continue;
        const auto origin=building->GetMapCoords();
        const int w=type->GetFoundationWidth(), h=type->GetFoundationHeight(false);
        const int bib=type->GetFoundationHeight(true);
        if(at.X>origin.X+w+2 || at.Y>origin.Y+bib+2 || at.X+width<origin.X-2 || at.Y+height<origin.Y-2)continue;
        // A bib is an engine-defined apron, not an invented universal factory
        // exit. Keep it clear and preserve at least one existing passable side.
        if(bib>h && AIConstructionPlanner::OverlapsRect(product,at,{origin.X,origin.Y+h,w,bib-h}))return false;
        const auto speed=type->Factory==AbstractType::InfantryType?SpeedType::Foot:SpeedType::Track;
        bool before=false,after=false;
        const auto sample=[&](CellStruct p) {
            if(!GroundOpen(p,speed))return;
            before=true;if(!AIConstructionPlanner::ContainsCell(product,at,p))after=true;
        };
        for(int x=-1;x<=w;++x){sample({short(origin.X+x),short(origin.Y-1)});sample({short(origin.X+x),short(origin.Y+bib)});}
        for(int y=0;y<bib;++y){sample({short(origin.X-1),short(origin.Y+y)});sample({short(origin.X+w),short(origin.Y+y)});}
        if(before && !after)return false;
    }
    return true;
}
bool Candidate(HouseClass* house,BuildingTypeClass* type,CellStruct at,int spacing,bool allowClearance=false) {
    using namespace AIFailureDiagnostics;
    auto& map=MapClass::Instance;
    if(at==CellStruct::Empty || !map.IsWithinUsableArea(at,false))return Rejected(Reject::Outside, at);
    auto* target=map.TryGetCellAt(at);
    auto* center=map.TryGetCellAt(house->Base.Center);
    if(!target || target->MapCoords!=at)return Rejected(Reject::Outside, at);
    const int w=type->GetFoundationWidth(),h=type->GetFoundationHeight(false);
    if(w<=0 || h<=0)return Rejected(Reject::Foundation, at);
    if(!AIMapAdaptation::AllowsSite(house,type,at,ReservingSpace))return Rejected(Reject::Reserved, at);
    using Proximity=bool(__thiscall*)(HouseClass*,BuildingTypeClass*,CellStruct*);
    // Exact native acceptance interfaces from 5069CD..506A38; never replace
    // legal foundations, ownership proximity or height with our layout score.
    const int level=AIBaseGrowth::PlacementLevel(house,at,center?int(center->Level):int(target->Level));
    if(type->Naval) {
        if(!target->IsClearToMove(SpeedType::Float,true,true,-1,MovementZone::Normal,-1,target->ContainsBridge()))return Rejected(Reject::Water, at);
        bool withinNavalRange=false;
        // Native naval placement uses AINavalYardAdjacency. An explicitly
        // expanded base may use its own yard rather than only ConYards[0].
        for(auto* yard:house->ConYards)if(Owned(yard,house)) {
            const double range=RulesClass::Instance->AINavalYardAdjacency*256.0;
            if(target->GetCoords().DistanceFrom(yard->GetCoords())<=range){withinNavalRange=true;break;}
        }
        if(!withinNavalRange)return Rejected(Reject::YardRange, at);
    }
    if(!AIConstructionPlanner::IsAreaFree(house,type,at,spacing))return false;
    if(!allowClearance && !type->CanCreateHere(at,house))return Rejected(Reject::NativeFoundation,at);
    if(!type->Naval && std::abs(level-int(target->Level))>=3)return Rejected(Reject::Level,at);
    if(!type->Naval && !reinterpret_cast<Proximity>(0x50B760)(house,type,&at))return Rejected(Reject::Proximity,at);
    if(!KeepsProductionAccess(house,type,at,w,h))return Rejected(Reject::Exit,at);
    return true;
}
int Spacing(BuildingTypeClass* type,int stage) {
    if(type->Naval)return 1; // Native Nearby_Location reserves width/height +2.
    const int base=std::max(0,RulesClass::Instance->AIBaseSpacing);
    const int extra=int(type->ProtectWithWall || type->WantsExtraSpace);
    if(!RulesExt::Global()->AIBuildingPlannerCompact || stage==0)return base+extra;
    return (stage==1?base/2:0)+extra;
}
int Stages() {
    if(!RulesExt::Global()->AIBuildingPlannerCompact || RulesClass::Instance->AIBaseSpacing<=0)return 1;
    return RulesClass::Instance->AIBaseSpacing==1?2:3;
}
CellStruct NextCandidate(HouseClass* house,BuildingTypeClass* type,AIConstructionPlanner::Search& search) {
    const int w=type->GetFoundationWidth(),h=type->GetFoundationHeight(false);
    const int spacing=Spacing(type,search.Stage);
    const int boundary=search.LocalOnly?0:house->Base.Cells_24.Count;
    const int anchors=search.LocalOnly?1:boundary+house->Buildings.Count+1;
    if(search.Anchor<anchors) {
        CellStruct anchor=search.Center;
        if(search.Anchor<boundary)anchor=house->Base.Cells_24.Items[search.Anchor];
        else if(!search.LocalOnly && search.Anchor<boundary+house->Buildings.Count) {
            auto* building=house->Buildings.Items[search.Anchor-boundary];
            if(building && !building->InLimbo)anchor=building->GetMapCoords();
        }
        const std::array<CellStruct,12> offsets{{{0,0},{short(1-w),0},{0,short(1-h)},{short(1-w),short(1-h)},
            {short(spacing+1),0},{short(-w-spacing),0},{0,short(spacing+1)},{0,short(-h-spacing)},
            {short(spacing+1),short(spacing+1)},{short(-w-spacing),short(spacing+1)},
            {short(spacing+1),short(-h-spacing)},{short(-w-spacing),short(-h-spacing)}}};
        const auto offset=offsets[search.Offset++];
        if(search.Offset==int(offsets.size())) {
            search.Offset=0;
            if(++search.Stage==Stages()){search.Stage=0;++search.Anchor;}
        }
        return {short(anchor.X+offset.X),short(anchor.Y+offset.Y)};
    }
    // Also examine holes inside the base. The work is resumable and globally
    // budgeted per house/frame, rather than a fresh radius scan every failure.
    const int r=search.Radius;
    const int side=r?search.Ring/(2*r):0,k=r?search.Ring%(2*r):0;
    const int x=!r?0:side==0?-r+k:side==1?r:side==2?r-k:-r;
    const int y=!r?0:side==0?-r:side==1?-r+k:side==2?r:r-k;
    if(++search.Stage==Stages()) {
        search.Stage=0;
        if(++search.Ring>=(r?8*r:1)){search.Ring=0;++search.Radius;}
    }
    return {short(search.Center.X+x),short(search.Center.Y+y)};
}
}

bool AIConstructionPlanner::Enabled(HouseClass* house) {
    return RulesExt::Global()->AIBuildingPlanner && house && !house->IsControlledByHuman()
        && !SessionClass::IsCampaign() && HouseExt::Fetch(house)->AIVirtualPlanGenerated;
}
bool AIConstructionPlanner::Manages(HouseClass* house,BuildingTypeClass* type) {
    return Enabled(house) && type && !Special(type);
}
bool AIConstructionPlanner::Searching(HouseClass* house,int type) {
    if(!Enabled(house))return false;
    for(const auto& search:HouseExt::Fetch(house)->AIConstructionSearches)
        if(search.Type==type)return search.Result==SiteResult::Pending;
    return false;
}
bool AIConstructionPlanner::DefenseSiteReady(HouseClass* house, BuildingTypeClass* type, CellStruct at, bool allowClearance)
{
    return Candidate(house,type,at,0,allowClearance);
}
bool AIConstructionPlanner::RelocateDefense(HouseClass* house, BuildingTypeClass* type, CellStruct anchor, int attempt, CellStruct& out)
{
    if(!Manages(house,type) || attempt<=0)return false;
    if(!MapClass::Instance.IsWithinUsableArea(anchor,false))anchor=house->Base.Center;
    const int first=(attempt-1)*24;
    for(int i=first;i<first+24;++i)
    {
        int radius=1, offset=i;
        while(offset>=8*radius){offset-=8*radius;++radius;}
        const int side=offset/(2*radius), k=offset%(2*radius);
        const int x=side==0?-radius+k:side==1?radius:side==2?radius-k:-radius;
        const int y=side==0?-radius:side==1?-radius+k:side==2?radius:radius-k;
        const CellStruct at{short(anchor.X+x),short(anchor.Y+y)};
        if(Candidate(house,type,at,0)){out=at;return true;}
    }
    return false;
}
bool AIConstructionPlanner::PrerequisitesReady(HouseClass* house,BuildingTypeClass* type) {
    return !Enabled(house) || (type && Facts(house).Prerequisites(house,type));
}
bool AIConstructionPlanner::Deferred(HouseClass* house,int type) {
    if(AIMapAdaptation::PaidDeferred(house,type))return true;
    SyncSpace(house);
    const auto& delays=HouseExt::Fetch(house)->AIConstructionDeferred;
    for(const auto& entry:delays)if(entry.first==type && entry.second>Unsorted::CurrentFrame)return true;
    return false;
}
void AIConstructionPlanner::Defer(HouseClass* house,int type,const char* reason,CellStruct retry) {
    if(!Enabled(house) || type<0 || type>=BuildingTypeClass::Array.Count)return;
    if(strstr(reason,"layout") || strstr(reason,"placement-timeout"))AIMapAdaptation::NoteSpacePressure(house);
    SyncSpace(house);
    auto& entries=HouseExt::Fetch(house)->AIConstructionDeferred;
    for(auto& search:HouseExt::Fetch(house)->AIConstructionSearches)
        if(search.Type==type)search.Result=SiteResult::Deferred;
    const int until=Unsorted::CurrentFrame+RulesExt::Global()->AIBuildingPlannerRetryDelay.Get();
    if(retry!=CellStruct::Empty) {
        auto& searches=HouseExt::Fetch(house)->AIConstructionSearches;
        auto found=std::find_if(searches.begin(),searches.end(),[&](const auto& search){return search.Type==type;});
        if(found==searches.end()) {
            searches.emplace_back();found=searches.end()-1;found->Type=type;
            found->Buildings=house->Buildings.Count;found->Boundary=house->Base.Cells_24.Count;found->Center=house->Base.Center;
        }
        found->RetryCell=retry;found->RetryFrame=until;found->Result=SiteResult::Deferred;
    }
    for(auto& entry:entries)if(entry.first==type){entry.second=until;Trace(house,BuildingTypeClass::Array.Items[type],reason,CellStruct::Empty,until);return;}
    entries.emplace_back(type,until);Trace(house,BuildingTypeClass::Array.Items[type],reason,CellStruct::Empty,until);
}
AIConstructionPlanner::SiteResult AIConstructionPlanner::FindSite(HouseClass* house,BuildingTypeClass* type,CellStruct& result) {
    if(!Enabled(house) || !type || Special(type))return SiteResult::Native;
    if(Deferred(house,type->ArrayIndex))return SiteResult::Deferred;
    auto* ext=HouseExt::Fetch(house);
    if(ext->AIConstructionBudgetFrame!=Unsorted::CurrentFrame) {
        ext->AIConstructionBudgetFrame=Unsorted::CurrentFrame;
        ext->AIConstructionBudget=RulesExt::Global()->AIBuildingPlannerSearchBudget.Get();
    }
    auto& searches=ext->AIConstructionSearches;
    auto found=std::find_if(searches.begin(),searches.end(),[&](const auto& s){return s.Type==type->ArrayIndex;});
    if(found==searches.end()){searches.emplace_back();found=searches.end()-1;found->Type=type->ArrayIndex;}
    auto& search=*found;
    CellStruct origin=house->Base.Center,preferred=CellStruct::Empty;
    const bool local=AIBaseGrowth::PreferredSite(house,type,origin,preferred);
    if(search.Buildings!=house->Buildings.Count || search.Boundary!=house->Base.Cells_24.Count || search.Center!=origin || search.LocalOnly!=local) {
        search={};search.Type=type->ArrayIndex;search.Buildings=house->Buildings.Count;
        search.Boundary=house->Base.Cells_24.Count;search.Center=origin;search.LocalOnly=local;
    }
    const bool refinery=!type->Naval && Member(type,RulesClass::Instance->BuildRefinery);
    if(refinery && search.OreScan<1089)search.Result=SiteResult::Pending;
    // Sample a 65x65-cell region at two-cell intervals. One representative
    // per eight-cell tile prevents a dense ore field consuming every slot.
    // Sampling and legal probes consume the existing shared house budget.
    while(refinery && search.OreScan<1089 && ext->AIConstructionBudget>0) {
        const int i=search.OreScan++,x=i%33*2-32,y=i/33*2-32;
        --ext->AIConstructionBudget;
        const CellStruct at{short(origin.X+x),short(origin.Y+y)};
        auto* cell=MapClass::Instance.TryGetCellAt(at);
        if(cell && cell->MapCoords==at && MapClass::Instance.IsWithinUsableArea(at,false)
            && cell->GetContainedTiberiumValue()>0) {
            const int slot=std::min(7,(x+32)/8)+8*std::min(7,(y+32)/8);
            search.Ore[slot]=at;
        }
    }
    if(refinery && search.OreScan<1089)return SiteResult::Pending;
    const bool hasOre=refinery && std::any_of(search.Ore.begin(),search.Ore.end(),[](auto p){return p!=CellStruct{};});
    const auto choose=[&](CellStruct at,int spacing) {
        if(!hasOre) {search.BestCell=at;search.BestSpacing=spacing;return;}
        const int x=at.X*2+type->GetFoundationWidth(),y=at.Y*2+type->GetFoundationHeight(true);
        int distance=INT_MAX;
        for(const auto ore:search.Ore)if(ore!=CellStruct{}) {
            const int dx=x-ore.X*2-1,dy=y-ore.Y*2-1;
            distance=std::min(distance,dx*dx+dy*dy);
        }
        if(search.FirstLegal<0)search.FirstLegal=search.Checked;
        if(search.BestCell==CellStruct::Empty || distance<search.BestDistance) {
            search.BestCell=at;search.BestDistance=distance;search.BestSpacing=spacing;
        }
    };
    const auto publish=[&]() {
        result=search.BestCell;search.Result=SiteResult::Found;
        AIBaseGrowth::RecordSite(house,type,result);AIBaseGrowth::SiteRecovered(house,type);
        Trace(house,type,hasOre?"refinery-near-ore":"site-selected",result,hasOre?search.BestDistance:search.BestSpacing);
        return SiteResult::Found;
    };
    if(search.Result==SiteResult::Found && search.BestCell!=CellStruct::Empty && ext->AIConstructionBudget>0) {
        --ext->AIConstructionBudget;
        if(Candidate(house,type,search.BestCell,search.BestSpacing))return publish();
        search.BestCell=CellStruct::Empty;search.BestDistance=INT_MAX;search.FirstLegal=-1;
    }
    search.Result=SiteResult::Pending;
    if(local && preferred!=CellStruct::Empty && ext->AIConstructionBudget>0) {
        --ext->AIConstructionBudget;
        if(Candidate(house,type,preferred,Spacing(type,Stages()-1))) {choose(preferred,Spacing(type,Stages()-1));if(!hasOre)return publish();}
    }
    if(ext->AIConstructionBudget>0 && search.RetryCell!=CellStruct::Empty && Unsorted::CurrentFrame>=search.RetryFrame) {
        --ext->AIConstructionBudget;
        search.RetryFrame=Unsorted::CurrentFrame+RulesExt::Global()->AIBuildingPlannerRetryDelay.Get();
        if(Candidate(house,type,search.RetryCell,Spacing(type,Stages()-1))) {
            result=search.RetryCell;search.RetryCell=CellStruct::Empty;search.Result=SiteResult::Found;
            AIBaseGrowth::RecordSite(house,type,result);
            AIBaseGrowth::SiteRecovered(house,type);
            Trace(house,type,"blocked-site-recovered",result);return SiteResult::Found;
        }
    }
    while(ext->AIConstructionBudget>0) {
        if(search.BestCell!=CellStruct::Empty && (!hasOre || search.Checked-search.FirstLegal>=128)) {
            --ext->AIConstructionBudget;
            if(Candidate(house,type,search.BestCell,search.BestSpacing))return publish();
            search.BestCell=CellStruct::Empty;search.BestDistance=INT_MAX;search.FirstLegal=-1;
            if(ext->AIConstructionBudget<=0)return SiteResult::Pending;
        }
        if(search.Radius>(search.LocalOnly?12:RadiusLimit)) {
            if(search.BestCell!=CellStruct::Empty) {
                --ext->AIConstructionBudget;
                if(Candidate(house,type,search.BestCell,search.BestSpacing))return publish();
                search.BestCell=CellStruct::Empty;search.BestDistance=INT_MAX;search.FirstLegal=-1;
            }
            AIBaseGrowth::NoLocalSpace(house,type);
            search.Stage=search.Anchor=search.Offset=search.Radius=search.Ring=search.Checked=0;
            Defer(house,type->ArrayIndex,"no-layout-this-pass");return SiteResult::Deferred;
        }
        int spacing=Spacing(type,search.Stage);
        CellStruct at;
        if(hasOre && search.OreCandidate<512) {
            const int i=search.OreCandidate++;
            const auto ore=search.Ore[i/8];
            --ext->AIConstructionBudget;++search.Checked;
            if(ore==CellStruct{})continue;
            static constexpr int dx[]{-1,0,1,1,1,0,-1,-1},dy[]{-1,-1,-1,0,1,1,1,0};
            spacing=Spacing(type,Stages()-1);
            const int w=type->GetFoundationWidth(),h=type->GetFoundationHeight(true);
            at={short(ore.X+(dx[i%8]<0?-w-spacing:dx[i%8]>0?1+spacing:-w/2)),
                short(ore.Y+(dy[i%8]<0?-h-spacing:dy[i%8]>0?1+spacing:-h/2))};
            // Expansion foundations retain their local search radius.
            if(local && (std::abs(int(at.X)-origin.X)>12 || std::abs(int(at.Y)-origin.Y)>12))continue;
        } else {
            at=NextCandidate(house,type,search);
            --ext->AIConstructionBudget;++search.Checked;
        }
        if(Candidate(house,type,at,spacing)) {
            choose(at,spacing);
            if(!hasOre)return publish();
        }
        if(search.Checked>=MaxPassChecks) {
            if(search.BestCell!=CellStruct::Empty) {
                // Revalidate on the next call if this frame's budget is spent.
                search.FirstLegal=search.Checked-128;
                if(ext->AIConstructionBudget>0)continue;
                return SiteResult::Pending;
            }
            // Resume after the last tested candidate on the next review;
            // a bounded pass is not proof that the entire map is unbuildable.
            search.Checked=0;
            Defer(house,type->ArrayIndex,"layout-budget-deferred");return SiteResult::Deferred;
        }
    }
    return SiteResult::Pending;
}
BaseNodeClass* AIConstructionPlanner::Select(HouseClass* house,bool(*eligible)(HouseClass*,int)) {
    SyncSpace(house);
    auto* state=HouseExt::Fetch(house);
    if(Unsorted::CurrentFrame<state->AIConstructionReviewFrame)return nullptr;
    state->AIConstructionReviewFrame=Unsorted::CurrentFrame+8;
    Facts facts(house);
    std::vector<std::pair<int,int>> choices;
    auto& nodes=house->Base.BaseNodes;
    for(int i=0;i<nodes.Count;++i) {
        auto& node=nodes.Items[i];
        if(node.BuildingTypeIndex==-2)break;
        // Query before eligible(), which may reset the coordinates of a
        // previously placed node. An in-transit core owns this exact demand.
        if(ConstructionInterop::NodeReserved(house,node.BuildingTypeIndex,node.MapCoords))continue;
        if(!eligible(house,i))continue;
        if(node.BuildingTypeIndex<0){choices.emplace_back(0,i);continue;}
        if(node.BuildingTypeIndex>=BuildingTypeClass::Array.Count || Deferred(house,node.BuildingTypeIndex))continue;
        auto* type=BuildingTypeClass::Array.Items[node.BuildingTypeIndex];
        if(!facts.Prerequisites(house,type) || !type->FindFactory(true,true,true,house))continue;
        CellStruct origin,at;
        choices.emplace_back(AIBaseGrowth::PreferredSite(house,type,origin,at)?2000:facts.Priority(house,type),i);
    }
    std::stable_sort(choices.begin(),choices.end(),[](const auto& a,const auto& b){return a.first>b.first;});
    const auto protectBasics=[&]() {
        if(AIMapAdaptation::ReserveSpace(house)) {
            // Protect one future regular power plant and refinery footprint.
            // Reuse the same resumable native-eligibility search and frame budget.
            for(int role=0;role<2;++role) {
                BuildingTypeClass* reserve=nullptr;
                for(const auto& n:nodes) {
                    if(n.BuildingTypeIndex<0 || n.BuildingTypeIndex>=BuildingTypeClass::Array.Count)continue;
                    auto* candidate=BuildingTypeClass::Array[n.BuildingTypeIndex];
                    if(Special(candidate) || !(role?Member(candidate,RulesClass::Instance->BuildRefinery):candidate->PowerBonus>0)
                        || !facts.Prerequisites(house,candidate) || !candidate->FindFactory(true,true,true,house))continue;
                    reserve=candidate;break;
                }
                if(!reserve || AIMapAdaptation::HasSite(house,reserve))continue;
                CellStruct at;ReservingSpace=true;const auto status=FindSite(house,reserve,at);ReservingSpace=false;
                if(status==SiteResult::Pending)return false;
                if(status==SiteResult::Found) {AIMapAdaptation::ReserveSite(house,reserve,at);Trace(house,reserve,"essential-space-reserved",at,role);}
            }
        }
        return true;
    };
    for(const auto& [priority,index]:choices) {
        auto& node=nodes.Items[index];
        if(node.BuildingTypeIndex<0) {if(!protectBasics())return nullptr;return &node;}
        auto* type=BuildingTypeClass::Array.Items[node.BuildingTypeIndex];
        const auto* rules=RulesClass::Instance;
        const bool essential=type->PowerBonus>0 || Member(type,rules->BuildRefinery)
            || Member(type,rules->BuildBarracks) || Member(type,rules->BuildWeapons);
        if(!essential && !protectBasics())return nullptr;
        if(Special(type)){Trace(house,type,"native-special-demand",node.MapCoords,priority);return &node;}
        CellStruct origin,preferred;const bool local=AIBaseGrowth::PreferredSite(house,type,origin,preferred);
        // Refineries also review pre-generated coordinates once. Thereafter
        // FindSite reuses its selected cell until layout/placement invalidates it.
        const bool refinery=!type->Naval && Member(type,rules->BuildRefinery);
        if(!refinery && node.MapCoords!=CellStruct::Empty && (!local || node.MapCoords==preferred) && Candidate(house,type,node.MapCoords,Spacing(type,Stages()-1)))return &node;
        CellStruct site;
        const auto status=FindSite(house,type,site);
        if(status==SiteResult::Found){node.MapCoords=site;Trace(house,type,"demand-selected",site,priority);return &node;}
        if(status==SiteResult::Pending)return nullptr;
    }
    const bool added=AIBaseGrowth::Refill(house);
    state->AIConstructionReviewFrame=Unsorted::CurrentFrame+(added?1:60);
    return nullptr;
}
void AIConstructionPlanner::ResetFootprints() {Footprints.clear();FootprintReports=0;}
bool AIConstructionPlanner::IsAreaFree(HouseClass* house,BuildingTypeClass* type,CellStruct at,int spacing,bool bib) {
    if(Custom(type))if(const auto* shape=Shape(type,spacing,bib)) {
        for(size_t i=0;i<shape->Rows.size();) {
            const auto row=shape->Rows[i];size_t next=i+1;
            while(next<shape->Rows.size() && shape->Rows[next].Y==shape->Rows[next-1].Y+1
                && shape->Rows[next].X==row.X && shape->Rows[next].End==row.End)++next;
            RectangleStruct rect{at.X+row.X,at.Y+row.Y,row.End-row.X,shape->Rows[next-1].Y-row.Y+1};
            if(!TerrainTypeExt::IsAreaFreeForAI(&MapClass::Instance,&rect,house->ArrayIndex))return false;
            i=next;
        }
        return true;
    }
    RectangleStruct rect{at.X-spacing,at.Y-spacing,type->GetFoundationWidth()+2*spacing,type->GetFoundationHeight(bib)+2*spacing};
    return TerrainTypeExt::IsAreaFreeForAI(&MapClass::Instance,&rect,house->ArrayIndex);
}
bool AIConstructionPlanner::OverlapsRect(BuildingTypeClass* type,CellStruct at,const RectangleStruct& rect) {
    if(Custom(type))if(const auto* shape=Shape(type,0,false)) {
        for(const auto row:shape->Rows)
            if(at.Y+row.Y>=rect.Y && at.Y+row.Y<rect.Y+rect.Height && at.X+row.X<rect.X+rect.Width && at.X+row.End>rect.X)return true;
        return false;
    }
    return at.X<rect.X+rect.Width && at.X+type->GetFoundationWidth()>rect.X && at.Y<rect.Y+rect.Height && at.Y+type->GetFoundationHeight(false)>rect.Y;
}
bool AIConstructionPlanner::ContainsCell(BuildingTypeClass* type,CellStruct at,CellStruct cell) {
    return OverlapsRect(type,at,{cell.X,cell.Y,1,1});
}
bool AIConstructionPlanner::Overlaps(BuildingTypeClass* ta,CellStruct a,BuildingTypeClass* tb,CellStruct b,bool bib) {
    const bool bounds=a.X<b.X+tb->GetFoundationWidth() && a.Y<b.Y+tb->GetFoundationHeight(bib)
        && b.X<a.X+ta->GetFoundationWidth() && b.Y<a.Y+ta->GetFoundationHeight(bib);
    if(!bounds || (!Custom(ta) && !Custom(tb)))return bounds;
    const auto* left=Shape(ta,0,bib);const auto* right=Shape(tb,0,bib);
    if(!left || !right)return bounds;
    size_t i=0,j=0;
    while(i<left->Rows.size() && j<right->Rows.size()) {
        const auto x=left->Rows[i],y=right->Rows[j];
        if(a.Y+x.Y<b.Y+y.Y){++i;continue;}
        if(a.Y+x.Y>b.Y+y.Y){++j;continue;}
        if(a.X+x.X<b.X+y.End && b.X+y.X<a.X+x.End)return true;
        if(a.X+x.End<=b.X+y.X)++i;else ++j;
    }
    return false;
}
void AIConstructionPlanner::ReportConfig() {
    ResetFootprints();
    Debug::Log("[AIPlanner] revision=3 foundation=ares-cell-list shape-cache=256 max-dimension=64 fallback=rectangle frame=%d pid=%lu tick=%lu\n",
        Unsorted::CurrentFrame,GetCurrentProcessId(),GetTickCount());
    Reports=0;
    const auto* rules=RulesExt::Global();
    Debug::Log("[AIPlanner] revision=2 state=%s auto-plan-only=1 compact=%d budget=%d retry=%d ore-radius=32 ore-samples=1089 ore-slots=64 compare-after-legal=128 terrain-context=shared sell-for-space=0 frame=%d pid=%lu tick=%lu\n",
        rules->AIBuildingPlanner?"ready":"disabled",int(rules->AIBuildingPlannerCompact.Get()),
        rules->AIBuildingPlannerSearchBudget.Get(),rules->AIBuildingPlannerRetryDelay.Get(),Unsorted::CurrentFrame,GetCurrentProcessId(),GetTickCount());
}

// Pointer-only companion callback: an unpaid/paid Core may search without
// entering native KickOutUnit. Preserve its demand and share planner cooldown.
DEFINE_EXPORT(void,Phobos_DeferAIPlacement,HouseClass* house,int type)
{
    if(!AIConstructionPlanner::Enabled(house) || type<0 || type>=BuildingTypeClass::Array.Count)return;
    AIMapAdaptation::DeferPaid(house,type);
    AIConstructionPlanner::Defer(house,type,"core-placement-timeout");
}

namespace {
// AI_Building's advanced-power branch passes instance pointers as types.
// Only the opt-in automatic planner substitutes real owned type identities.
bool __fastcall PowerPrerequisites(HouseClass* house,void*,TechnoTypeClass* type,
    const DynamicVectorClass<BuildingTypeClass*>* native,int count) {
    if(!AIConstructionPlanner::Enabled(house))return house->AllPrerequisitesAvailable(type,*native,count);
    if(!type)return false;
    // If the large power plant has just failed spatial planning, let the
    // native branch fall back to its regular plant rather than insert it again.
    if(AIConstructionPlanner::Deferred(house,static_cast<BuildingTypeClass*>(type)->ArrayIndex))return false;
    const Facts facts(house);
    return facts.Prerequisites(house,static_cast<BuildingTypeClass*>(type));
}
}
DEFINE_FUNCTION_JUMP(CALL,0x4FE841,PowerPrerequisites);

// After the native owned-building vector cleanup, before inserting a power
// demand: MOV EAX,[ESP+10h] / MOV EDX,[EBP+5704h], ten whole bytes.
// EBP=house, EDI=selected power type. Reuse an existing unfulfilled demand;
// a cramped base must not grow an endless list of duplicate power nodes.
DEFINE_HOOK(0x4FE893,HouseClass_AdaptivePowerDemandReservation,0xA) {
    auto* house=R->EBP<HouseClass*>();
    if(!AIConstructionPlanner::Enabled(house))return 0;
    auto* power=R->EDI<BuildingTypeClass*>();
    auto* current=R->Stack<BaseNodeClass*>(0x10);
    if(current && current->BuildingTypeIndex>=0 && current->BuildingTypeIndex<BuildingTypeClass::Array.Count
        && AIStrategy::BarracksFirst(house) && Member(BuildingTypeClass::Array[current->BuildingTypeIndex],RulesClass::Instance->BuildBarracks)
        && Facts(house).Barracks==0)
    {
        house->ProducingBuildingTypeIndex=current->BuildingTypeIndex;
        return 0x4FEA48;
    }
    auto& nodes=house->Base.BaseNodes;
    for(int i=0;i<nodes.Count;++i) {
        const auto& node=nodes.Items[i];
        if(node.BuildingTypeIndex==-2)break;
        if(&node==current || node.BuildingTypeIndex!=power->ArrayIndex)continue;
        if(reinterpret_cast<bool(__thiscall*)(BaseClass*,int)>(0x42E780)(&house->Base,i))continue;
        if(current)AIConstructionPlanner::Defer(house,current->BuildingTypeIndex,"waiting-for-power-demand");
        return 0x4FEA48; // Native balanced idle epilogue; no paid order exists.
    }
    return 0;
}

// Normal Where_To_Place_Building exhaustion, before writing its empty result
// and freeing the native local vectors. Seven whole bytes:
// MOV ESI,[EBP+8] / MOV EDX,[ESP+28h]. House=[ESP+1Ch], type=[EBP+0Ch].
// The compact search never takes ownership of the caller's native buffers.
DEFINE_HOOK(0x506AAD,HouseClass_AdaptivePlacementFallback,0x7) {
    auto* house=R->Stack<HouseClass*>(0x1C);
    auto* type=*reinterpret_cast<BuildingTypeClass**>(R->EBP()+0xC);
    CellStruct site;
    if(AIConstructionPlanner::FindSite(house,type,site)!=AIConstructionPlanner::SiteResult::Found)return 0;
    R->ESI(*reinterpret_cast<CellStruct**>(R->EBP()+8));
    R->EDX(R->Stack<DWORD>(0x28));
    R->Stack<CellStruct>(0x24,site);
    return 0x506ABE; // Native result write and both vector cleanup paths.
}
