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

namespace {
constexpr int MaxPassChecks=1024;
constexpr int RadiusLimit=32;
unsigned Reports=0;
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
bool InRect(CellStruct cell,CellStruct origin,int width,int height) {
    return cell.X>=origin.X && cell.Y>=origin.Y && cell.X<origin.X+width && cell.Y<origin.Y+height;
}
bool GroundOpen(CellStruct at,SpeedType speed) {
    auto* cell=MapClass::Instance.TryGetCellAt(at);
    return cell && cell->MapCoords==at && MapClass::Instance.IsWithinUsableArea(at,false)
        && cell->IsClearToMove(speed,true,true,-1,MovementZone::Normal,-1,cell->ContainsBridge());
}
bool KeepsProductionAccess(HouseClass* house,CellStruct at,int width,int height) {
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
        if(bib>h && at.X<origin.X+w && at.X+width>origin.X && at.Y<origin.Y+bib && at.Y+height>origin.Y+h)return false;
        const auto speed=type->Factory==AbstractType::InfantryType?SpeedType::Foot:SpeedType::Track;
        bool before=false,after=false;
        const auto sample=[&](CellStruct p) {
            if(!GroundOpen(p,speed))return;
            before=true;if(!InRect(p,at,width,height))after=true;
        };
        for(int x=-1;x<=w;++x){sample({short(origin.X+x),short(origin.Y-1)});sample({short(origin.X+x),short(origin.Y+bib)});}
        for(int y=0;y<bib;++y){sample({short(origin.X-1),short(origin.Y+y)});sample({short(origin.X+w),short(origin.Y+y)});}
        if(before && !after)return false;
    }
    return true;
}
bool Candidate(HouseClass* house,BuildingTypeClass* type,CellStruct at,int spacing) {
    auto& map=MapClass::Instance;
    if(at==CellStruct::Empty || !map.IsWithinUsableArea(at,false))return false;
    auto* target=map.TryGetCellAt(at);
    auto* center=map.TryGetCellAt(house->Base.Center);
    if(!target || target->MapCoords!=at)return false;
    const int w=type->GetFoundationWidth(),h=type->GetFoundationHeight(false);
    if(w<=0 || h<=0)return false;
    if(!AIMapAdaptation::AllowsSite(house,type,at,ReservingSpace))return false;
    RectangleStruct rectangle{at.X-spacing,at.Y-spacing,w+2*spacing,h+2*spacing};
    using Area=bool(__thiscall*)(MapClass*,RectangleStruct*,int);
    using Proximity=bool(__thiscall*)(HouseClass*,BuildingTypeClass*,CellStruct*);
    // Exact native acceptance interfaces from 5069CD..506A38; never replace
    // legal foundations, ownership proximity or height with our layout score.
    const int level=AIBaseGrowth::PlacementLevel(house,at,center?int(center->Level):int(target->Level));
    if(type->Naval) {
        if(!target->IsClearToMove(SpeedType::Float,true,true,-1,MovementZone::Normal,-1,target->ContainsBridge()))return false;
        bool withinNavalRange=false;
        // Native naval placement uses AINavalYardAdjacency. An explicitly
        // expanded base may use its own yard rather than only ConYards[0].
        for(auto* yard:house->ConYards)if(Owned(yard,house)) {
            const double range=RulesClass::Instance->AINavalYardAdjacency*256.0;
            if(target->GetCoords().DistanceFrom(yard->GetCoords())<=range){withinNavalRange=true;break;}
        }
        if(!withinNavalRange)return false;
    }
    if(!reinterpret_cast<Area>(0x586780)(&map,&rectangle,house->ArrayIndex)
        || !type->CanCreateHere(at,house) || (!type->Naval && std::abs(level-int(target->Level))>=3)
        || (!type->Naval && !reinterpret_cast<Proximity>(0x50B760)(house,type,&at)))return false;
    return KeepsProductionAccess(house,at,w,h);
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
    search.Result=SiteResult::Pending;
    if(local && preferred!=CellStruct::Empty && ext->AIConstructionBudget>0) {
        --ext->AIConstructionBudget;
        if(Candidate(house,type,preferred,Spacing(type,Stages()-1))) {result=preferred;search.Result=SiteResult::Found;return SiteResult::Found;}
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
        if(search.Radius>(search.LocalOnly?12:RadiusLimit)) {
            AIBaseGrowth::NoLocalSpace(house,type);
            search.Stage=search.Anchor=search.Offset=search.Radius=search.Ring=search.Checked=0;
            Defer(house,type->ArrayIndex,"no-layout-this-pass");return SiteResult::Deferred;
        }
        const int spacing=Spacing(type,search.Stage);
        const auto at=NextCandidate(house,type,search);
        --ext->AIConstructionBudget;++search.Checked;
        if(Candidate(house,type,at,spacing)) {
            result=at;search.Checked=0;search.Result=SiteResult::Found;
            AIBaseGrowth::RecordSite(house,type,result);
            AIBaseGrowth::SiteRecovered(house,type);
            Trace(house,type,"site-selected",at,spacing);return SiteResult::Found;
        }
        if(search.Checked>=MaxPassChecks) {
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
        if(node.MapCoords!=CellStruct::Empty && (!local || node.MapCoords==preferred) && Candidate(house,type,node.MapCoords,Spacing(type,Stages()-1)))return &node;
        CellStruct site;
        const auto status=FindSite(house,type,site);
        if(status==SiteResult::Found){node.MapCoords=site;Trace(house,type,"demand-selected",site,priority);return &node;}
        if(status==SiteResult::Pending)return nullptr;
    }
    const bool added=AIBaseGrowth::Refill(house);
    state->AIConstructionReviewFrame=Unsorted::CurrentFrame+(added?1:60);
    return nullptr;
}
void AIConstructionPlanner::ReportConfig() {
    Reports=0;
    const auto* rules=RulesExt::Global();
    Debug::Log("[AIPlanner] revision=1 state=%s auto-plan-only=1 compact=%d budget=%d retry=%d sell-for-space=0 frame=%d pid=%lu tick=%lu\n",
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
