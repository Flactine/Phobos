#include "AIGarrisonDefense.h"
#include "AITaskRegistry.h"
#include "AITaskArbiter.h"
#include "AIMapAdaptation.h"
#include <BuildingClass.h>
#include <FactoryClass.h>
#include <InfantryClass.h>
#include <UnitClass.h>
#include <TeamClass.h>
#include <SessionClass.h>
#include <Ext/House/Body.h>
#include <Misc/PlaceBuildingIdentity.h>
#include <Interop/Construction.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>
#include <Utilities/SavegameDef.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    constexpr int ReviewInterval = 90, OrderTimeout = 1800, StockBudget = 64;
    bool Enabled = false, Diagnostics = false, Dirty = true, Restoring = false;
    int MaxUnready = 1, Frame = -1, SummaryFrame = 0, HouseCursor = 0;
    DWORD ProjectCursor = 0, OrderCursor = 0;
    unsigned Details = 0;
    struct Counters { unsigned long long Reviews=0, Stock=0, Reserved=0, Requested=0, Produced=0, Arrived=0, Released=0, Blocked=0, WorkTicks=0, TypeValues=0, BuildingValues=0, ZeroCoverage=0; } Counts;
    struct WorkTimer
    {
        LARGE_INTEGER Start{};
        WorkTimer() {if(Diagnostics)QueryPerformanceCounter(&Start);}
        ~WorkTimer() {if(Start.QuadPart) {LARGE_INTEGER end;QueryPerformanceCounter(&end);Counts.WorkTicks+=end.QuadPart-Start.QuadPart;}}
    };
    std::map<std::string, std::vector<std::string>> RawPlans, RawBindings;
    struct Entry { TechnoTypeClass* Type; int Count; };
    struct Plan { std::string ID; unsigned Roles=0; std::vector<std::string> Houses; std::vector<Entry> Entries; int Total=0; };
    std::vector<Plan> Plans;
    std::unordered_map<BuildingTypeClass*, std::vector<int>> Bindings;
    std::unordered_map<BuildingTypeClass*, std::vector<int>> EffectiveBindings;
    // Derived caches only; neither pointer keys nor frame-local values are saved.
    std::unordered_map<HouseTypeClass*,std::unordered_map<BuildingTypeClass*,unsigned>> TypeRoles;
    struct DefenseCache { int Frame=-1; HouseClass* Owner=nullptr; HouseTypeClass* Country=nullptr; BuildingTypeClass* Type=nullptr; unsigned Roles=0; int Occupants=-1; TechnoClass* Linked=nullptr; };
    std::unordered_map<BuildingClass*,DefenseCache> DefenseRoles;
    struct Project
    {
        BuildingClass* Building=nullptr;
        HouseClass* Owner=nullptr;
        std::string PlanID;
        int Scan=0, Missing=-1, Retry=0;
        bool Searched=false;
        bool Load(PhobosStreamReader& s,bool) { return s.Process(Building,true).Process(Owner,true).Process(PlanID).Process(Retry).Success(); }
        bool Save(PhobosStreamWriter& s) const { return s.Process(Building).Process(Owner).Process(PlanID).Process(Retry).Success(); }
    };
	enum class EndReason : unsigned
	{
		None, WaitLimbo, WaitLink, WaitTarget, WaitAdmission, Arrived,
		UnitGone, TargetGone, OwnerInactive, UnitOwner, TargetOwner,
		TeamAssigned, Transported, OrderChanged, Timeout,
		InvalidUnit, InvalidTarget, InvalidOwner, ReservationCollision, ReservationLost, Count
	};
	struct OrderSnapshot
	{
		unsigned long long Reservation = 0;
		DWORD UnitID = 0, BuildingID = 0, DestinationID = 0;
		int House = -1, UnitHouse = -1, BuildingHouse = -1;
		int Mission = -1, Queued = -1, Expected = -1, Frame = -1;
		int BuildingMission = -1, BuildingQueued = -1;
		DWORD EMPLock = 0;
		int Started = 0, Progress = 0, Distance = -1, UnitHealth = 0, BuildingHealth = 0;
		CoordStruct UnitAt {}, BuildingAt {};
		unsigned Flags = 0;
		char UnitType[32] {}, BuildingType[32] {}, Plan[64] {}, Team[32] {};
	};
    struct Order
    {
        FootClass* Unit=nullptr;
        BuildingClass* Building=nullptr;
        HouseClass* Owner=nullptr;
        int Started=0, Progress=0, Distance=0;
        bool Issued=false;
        AITaskRegistry::ID Task=0;
		// Diagnostic-only derived state. No new saved fields or game decisions.
		OrderSnapshot Snapshot {};
		EndReason LastWait = EndReason::None;
		int WaitFrame = -1;
        bool Load(PhobosStreamReader& s,bool) { return s.Process(Unit,true).Process(Building,true).Process(Owner,true).Process(Started).Process(Progress).Process(Distance).Process(Issued).Process(Task).Success(); }
        bool Save(PhobosStreamWriter& s) const { return s.Process(Unit).Process(Building).Process(Owner).Process(Started).Process(Progress).Process(Distance).Process(Issued).Process(Task).Success(); }
    };
    struct Pending
    {
        BuildingClass* Producer=nullptr;
        BuildingClass* Target=nullptr;
        HouseClass* Owner=nullptr;
        TechnoTypeClass* Type=nullptr;
        int Started=0;
        AITaskRegistry::ID Task=0;
        bool Load(PhobosStreamReader& s,bool) { return s.Process(Producer,true).Process(Target,true).Process(Owner,true).Process(Type,true).Process(Started).Process(Task).Success(); }
        bool Save(PhobosStreamWriter& s) const { return s.Process(Producer).Process(Target).Process(Owner).Process(Type).Process(Started).Process(Task).Success(); }
    };
    struct HouseState
    {
        HouseClass* Owner=nullptr;
        int Review=0, Produce=0;
        bool OrdinaryTurn=false;
        int LastThreat[3] {-1800,-1800,-1800};
        bool Load(PhobosStreamReader& s,bool) { return s.Process(Owner,true).Process(Review).Process(Produce).Process(OrdinaryTurn).Process(LastThreat).Success(); }
        bool Save(PhobosStreamWriter& s) const { return s.Process(Owner).Process(Review).Process(Produce).Process(OrdinaryTurn).Process(LastThreat).Success(); }
    };
    // Stable native IDs define work order, never allocator addresses.
    std::map<DWORD, Project> Projects;
    std::set<DWORD> Waiting;
    std::map<DWORD, Order> Orders;
    std::unordered_map<FootClass*, DWORD> OrderIndex;
    std::map<DWORD, Pending> Production;
    std::map<int, HouseState> Houses;
    FootClass* CommandUnit=nullptr;
    struct Admission { int Frame=-1, Unready=0; };
    std::map<int,Admission> Admissions;
    // Swizzled pointers must remain at stable addresses until native loading ends.
    std::vector<Project> LoadedProjects;
    std::vector<Order> LoadedOrders;
    std::vector<Pending> LoadedProduction;
    std::vector<HouseState> LoadedHouses;
    int Now() { return Unsorted::CurrentFrame; }
	struct TraceEvent
	{
		OrderSnapshot Snapshot {};
		const char* Stage = "none";
		EndReason Reason = EndReason::None;
		unsigned long long Sequence = 0;
		int Frame = 0, Result = 0;
		bool ResultKnown = false;
	};
	// Fixed storage: invalidation never allocates, formats logs or calls the host.
	std::array<TraceEvent, 192> TraceQueue {};
	std::array<unsigned long long, static_cast<unsigned>(EndReason::Count)> EndReasons {};
	unsigned TraceHead = 0, TraceCount = 0, StageDetails = 0, EndDetails = 0;
	unsigned long long TraceNextReservation = 1, TraceNextEvent = 1;
	unsigned long long TraceDropped = 0, CommandsIssued = 0;
	DWORD TraceSession = 0;
	int TraceFlushFrame = -1;
	const char* ReasonName(EndReason reason)
	{
		switch (reason)
		{
		case EndReason::WaitLimbo: return "waiting-product-limbo";
		case EndReason::WaitLink: return "waiting-unit-link";
		case EndReason::WaitTarget: return "waiting-target-ready";
		case EndReason::WaitAdmission: return "entry-query-rejected";
		case EndReason::Arrived: return "arrived";
		case EndReason::UnitGone: return "unit-not-living";
		case EndReason::TargetGone: return "target-not-living";
		case EndReason::OwnerInactive: return "owner-inactive";
		case EndReason::UnitOwner: return "unit-owner-changed";
		case EndReason::TargetOwner: return "target-owner-changed";
		case EndReason::TeamAssigned: return "unit-has-team";
		case EndReason::Transported: return "unit-has-transporter";
		case EndReason::OrderChanged: return "destination-or-mission-overridden";
		case EndReason::Timeout: return "no-progress-timeout";
		case EndReason::InvalidUnit: return "unit-invalidated";
		case EndReason::InvalidTarget: return "target-invalidated";
		case EndReason::InvalidOwner: return "owner-invalidated";
		case EndReason::ReservationCollision: return "native-unit-id-already-reserved";
		case EndReason::ReservationLost: return "reservation-no-longer-current";
		default: return "none";
		}
	}
	void QueueTrace(const OrderSnapshot& snapshot, const char* stage, EndReason reason = EndReason::None,
		bool terminal = false, bool resultKnown = false, int result = 0)
	{
		if (!Diagnostics) return;
		if (terminal) ++EndReasons[static_cast<unsigned>(reason)];
		auto& quota = terminal ? EndDetails : StageDetails;
		// Reserve 64 queue slots and a separate lifetime quota for ending events.
		if (quota >= (terminal ? 128u : 256u) || TraceCount >= (terminal ? 192u : 128u))
		{
			++TraceDropped;
			return;
		}
		++quota;
		auto& event = TraceQueue[(TraceHead + TraceCount++) % TraceQueue.size()];
		event = {snapshot, stage, reason, TraceNextEvent++, Now(), result, resultKnown};
	}
	void CaptureOrder(Order& order)
	{
		if (!Diagnostics) return;
		auto& s = order.Snapshot;
		auto* u = order.Unit;
		auto* b = order.Building;
		if (!s.Reservation)
		{
			s.Reservation = order.Task ? order.Task : TraceNextReservation++;
			s.UnitID = u->UniqueID; s.BuildingID = b->UniqueID;
			s.House = order.Owner ? order.Owner->ArrayIndex : -1;
			strncpy_s(s.UnitType, static_cast<TechnoTypeClass*>(u->GetType())->ID, _TRUNCATE);
			strncpy_s(s.BuildingType, b->Type->ID, _TRUNCATE);
			const auto project = Projects.find(b->UniqueID);
			strncpy_s(s.Plan, project == Projects.end() ? "none" : project->second.PlanID.c_str(), _TRUNCATE);
		}
		s.Frame = Now(); s.Started = order.Started; s.Progress = order.Progress; s.Distance = order.Distance;
		s.UnitHouse = u->Owner ? u->Owner->ArrayIndex : -1;
		s.BuildingHouse = b->Owner ? b->Owner->ArrayIndex : -1;
		s.Mission = int(u->CurrentMission); s.Queued = int(u->QueuedMission);
		s.BuildingMission = int(b->CurrentMission); s.BuildingQueued = int(b->QueuedMission);
		s.EMPLock = u->EMPLockRemaining;
		s.Expected = int(b->Type->Bunker ? Mission::Enter : Mission::Capture);
		s.UnitAt = u->Location; s.BuildingAt = b->Location;
		s.UnitHealth = u->Health; s.BuildingHealth = b->Health;
		s.DestinationID = u->Destination ? u->Destination->UniqueID : 0;
		s.Flags = unsigned(u->IsAlive) | (unsigned(b->IsAlive) << 1) | (unsigned(u->InLimbo) << 2)
			| (unsigned(u->IsOnMap) << 3) | (unsigned(u->Team != nullptr) << 4)
			| (unsigned(u->Transporter != nullptr) << 5) | (unsigned(u->Destination == b) << 6)
			| (unsigned(order.Issued) << 7) | (unsigned(u->BunkerLinkedItem == b) << 8)
			| (unsigned(b->BunkerLinkedItem == u) << 9) | (unsigned(u->Destination != nullptr) << 10)
			| (unsigned(b->InLimbo) << 11) | (unsigned(b->IsOnMap) << 12)
			| (unsigned(u->Deactivated) << 13) | (unsigned(b->Deactivated) << 14)
			| (unsigned(u->BeingWarpedOut) << 15) | (unsigned(b->BeingWarpedOut) << 16)
			| (unsigned(u->BunkerLinkedItem != nullptr) << 17) | (unsigned(b->BunkerLinkedItem != nullptr) << 18);
		strncpy_s(s.Team, u->Team && u->Team->Type ? u->Team->Type->ID : "none", _TRUNCATE);
	}
	void TraceOrder(Order& order, const char* stage, EndReason reason = EndReason::None,
		bool terminal = false, bool resultKnown = false, int result = 0)
	{
		if (!Diagnostics) return;
		CaptureOrder(order);
		QueueTrace(order.Snapshot, stage, reason, terminal, resultKnown, result);
	}
	void TraceAfterCall(DWORD id, const Order& before, const char* stage, bool known = false, int result = 0)
	{
		if (!Diagnostics) return;
		const auto it = Orders.find(id);
		if (it != Orders.end() && it->second.Unit == before.Unit && it->second.Building == before.Building
			&& it->second.Snapshot.Reservation == before.Snapshot.Reservation)
			TraceOrder(it->second, stage, EndReason::None, false, known, result);
		else QueueTrace(before.Snapshot, stage, EndReason::ReservationLost, false, known, result);
	}
	void TraceWait(Order& order, EndReason reason)
	{
		if (!Diagnostics || (order.LastWait == reason && Now() - order.WaitFrame < 300)) return;
		order.LastWait = reason; order.WaitFrame = Now();
		TraceOrder(order, "waiting", reason);
	}
	void FlushTrace()
	{
		if (!Diagnostics || TraceFlushFrame == Now()) return;
		TraceFlushFrame = Now();
		for (int n = 0; n < 2 && TraceCount; ++n)
		{
			const auto& e = TraceQueue[TraceHead];
			const auto& s = e.Snapshot;
			Debug::Log("[AIGarrisonTrace] revision=2 segment=%lu event=%llu reservation=%llu phase=%s reason=%s house=%d unit=%u unit-type=%s building=%u building-type=%s plan=%s unit-owner=%d building-owner=%d mission=%d queued=%d expected=%d building-mission=%d building-queued=%d emp-lock=%u destination=%u flags=%u team=%s health=%d,%d unit-at=%d,%d,%d building-at=%d,%d,%d distance=%d started=%d last-progress=%d snapshot-frame=%d event-frame=%d result-known=%d result=%d frame=%d pid=%lu tick=%lu\n",
				TraceSession, e.Sequence, s.Reservation, e.Stage, ReasonName(e.Reason), s.House,
				s.UnitID, s.UnitType, s.BuildingID, s.BuildingType, s.Plan, s.UnitHouse, s.BuildingHouse,
				s.Mission, s.Queued, s.Expected, s.BuildingMission, s.BuildingQueued, s.EMPLock, s.DestinationID, s.Flags, s.Team,
				s.UnitHealth, s.BuildingHealth, s.UnitAt.X, s.UnitAt.Y, s.UnitAt.Z,
				s.BuildingAt.X, s.BuildingAt.Y, s.BuildingAt.Z, s.Distance, s.Started, s.Progress,
				s.Frame, e.Frame, int(e.ResultKnown), e.Result, Now(), GetCurrentProcessId(), GetTickCount());
			TraceHead = (TraceHead + 1) % TraceQueue.size(); --TraceCount;
		}
	}
    std::string Key(const char* text)
    {
        std::string s(text?text:"");
        const auto first=s.find_first_not_of(" \t\r\n");
        if(first==s.npos)return {};
        s=s.substr(first,s.find_last_not_of(" \t\r\n")-first+1);
        for(auto& c:s)if(c>='a' && c<='z')c-='a'-'A';
        return s;
    }
    std::vector<std::string> SplitList(const std::string& text)
    {
        std::vector<std::string> result;
        size_t first=0;
        while(first<text.size()) {
            const auto end=text.find(',',first);
            auto item=Key(text.substr(first,end==text.npos?end:end-first).c_str());
            if(!item.empty())result.push_back(std::move(item));
            if(end==text.npos)break; first=end+1;
        }
        return result;
    }
    int Integer(const std::string& s)
    {
        int value=0;const auto r=std::from_chars(s.data(),s.data()+s.size(),value);
        return r.ec==std::errc() && r.ptr==s.data()+s.size()?value:0;
    }
    bool Active(HouseClass* h) { return Enabled && h && !h->Defeated && !h->IsControlledByHuman() && !h->Type->MultiplayPassive && !SessionClass::IsCampaign(); }
    bool Living(TechnoClass* t) { return t && t->IsAlive && t->Health>0; }
    TechnoTypeClass* TypeOf(TechnoClass* t) { return static_cast<TechnoTypeClass*>(t->GetType()); }
    bool Ready(BuildingClass* b)
    {
        return Living(b) && !b->InLimbo && b->CurrentMission!=Mission::Construction
            && b->CurrentMission!=Mission::Selling && !b->IsBeingWarpedOut() && !b->Deactivated
            && !ConstructionInterop::BuildingPending(b);
    }
    int Capacity(BuildingTypeClass* t) { return t->Bunker?1:(t->CanBeOccupied?std::max(0,t->MaxNumberOccupants):0); }
    void Trace(const char* phase,BuildingClass* b,TechnoTypeClass* type=nullptr)
    {
        if(!Diagnostics || Details>=128)return; ++Details;
        const auto project=b?Projects.find(b->UniqueID):Projects.end();
        Debug::Log("[AIGarrisonDefense] revision=4 phase=%s house=%d building=%s plan=%s unit=%s frame=%d pid=%lu tick=%lu\n",
            phase,b && b->Owner?b->Owner->ArrayIndex:-1,b?b->Type->ID:"none",project==Projects.end()?"none":project->second.PlanID.c_str(),type?type->ID:"none",Now(),GetCurrentProcessId(),GetTickCount());
    }
    void Compile()
    {
        if(!Dirty)return;
        Plans.clear();Bindings.clear();EffectiveBindings.clear();TypeRoles.clear();DefenseRoles.clear();
        std::map<std::string,int> indices;
        for(const auto& [id,v]:RawPlans) {
            if(v.size()!=4)continue;
            Plan p;p.ID=id;p.Houses=SplitList(v[0]);
            const auto units=SplitList(v[2]), counts=SplitList(v[3]);
            bool valid=!units.empty() && units.size()==counts.size();
            const auto roles=SplitList(v[1]);
            if(roles.empty())valid=false;
            for(const auto& role:roles) {
                if(role=="ANTIAIR")p.Roles|=1u;
                else if(role=="ANTIINFANTRY")p.Roles|=2u;
                else if(role=="ANTIARMOR")p.Roles|=4u;
                else valid=false;
            }
            for(const auto& h:p.Houses)if(!HouseTypeClass::Find(h.c_str()))valid=false;
            for(size_t i=0;valid && i<units.size();++i) {
                TechnoTypeClass* type=InfantryTypeClass::Find(units[i].c_str());
                if(!type)type=UnitTypeClass::Find(units[i].c_str());
                const int count=Integer(counts[i]);
                if(!type || count<=0 || count>INT_MAX-p.Total) {valid=false;break;}
                p.Total+=count;
                auto it=std::find_if(p.Entries.begin(),p.Entries.end(),[&](const auto& e){return e.Type==type;});
                if(it==p.Entries.end())p.Entries.push_back({type,count});else it->Count+=count;
            }
            if(!valid) {Debug::Log("[AIGarrisonDefense] revision=4 invalid-plan=%s reason=role-country-units-counts\n",id.c_str());continue;}
            if(Diagnostics && Details<128) {
                ++Details;
                Debug::Log("[AIGarrisonDefense] revision=4 phase=plan id=%s roles=%u members=%d frame=%d pid=%lu tick=%lu\n",
                    id.c_str(),p.Roles,p.Total,Now(),GetCurrentProcessId(),GetTickCount());
            }
            indices[id]=int(Plans.size());Plans.push_back(std::move(p));
        }
        for(const auto& [id,values]:RawBindings) {
            auto* type=BuildingTypeClass::Find(id.c_str());if(!type)continue;
            auto& dst=Bindings[type];
            for(const auto& name:values) {
                const auto it=indices.find(name);
                if(it==indices.end()) {Debug::Log("[AIGarrisonDefense] revision=4 building=%s missing-plan=%s\n",id.c_str(),name.c_str());continue;}
                if(std::find(dst.begin(),dst.end(),it->second)==dst.end())dst.push_back(it->second);
            }
        }
        Dirty=false;
        Debug::Log("[AIGarrisonDefense] revision=4 state=%s valid-plans=%u bindings=%u pid=%lu tick=%lu\n",
            Enabled?"ready-native-production-and-entry":"disabled",unsigned(Plans.size()),unsigned(Bindings.size()),GetCurrentProcessId(),GetTickCount());
    }
    void Restore()
    {
        if(!Restoring)return;
        Restoring=false;
        for(auto& p:LoadedProjects)if(p.Building && p.Owner) {
            Waiting.insert(p.Building->UniqueID);Projects.emplace(p.Building->UniqueID,std::move(p));
        }
        for(auto& o:LoadedOrders)if(o.Unit && o.Building && o.Owner) {OrderIndex[o.Unit]=o.Unit->UniqueID;Orders.emplace(o.Unit->UniqueID,o);}
        for(auto& p:LoadedProduction)if(p.Producer && p.Target && p.Owner && p.Type)Production.emplace(p.Producer->UniqueID,p);
        for(auto& h:LoadedHouses)if(h.Owner)Houses.emplace(h.Owner->ArrayIndex,h);
        LoadedProjects.clear();LoadedOrders.clear();LoadedProduction.clear();LoadedHouses.clear();
    }
    const std::vector<int>& Options(BuildingTypeClass* type)
    {
        const auto direct=Bindings.find(type);
        if(direct!=Bindings.end())return direct->second;
        const auto cached=EffectiveBindings.find(type);
        if(cached!=EffectiveBindings.end())return cached->second;
        std::vector<BuildingTypeClass*> identities;PlaceBuildingIdentity::AppendIdentities(type,identities);
        std::vector<int> result;
        for(auto* identity:identities) {
            const auto it=Bindings.find(identity);if(it==Bindings.end())continue;
            for(int i:it->second)if(std::find(result.begin(),result.end(),i)==result.end())result.push_back(i);
        }
        return EffectiveBindings.emplace(type,std::move(result)).first->second;
    }
    bool Managed(BuildingTypeClass* type)
    {
        if(Bindings.contains(type))return true;
        return !Options(type).empty();
    }
    const Plan* Find(const std::string& id)
    {
        const auto it=std::find_if(Plans.begin(),Plans.end(),[&](const auto& p){return p.ID==id;});
        return it==Plans.end()?nullptr:&*it;
    }
    bool Allowed(const Plan& p,HouseClass* h,BuildingTypeClass* b)
    {
        if(p.Total>Capacity(b) || (!p.Houses.empty() && std::find(p.Houses.begin(),p.Houses.end(),Key(h->Type->ID))==p.Houses.end()))return false;
        for(const auto& e:p.Entries) {
            if(b->Bunker) {if(e.Type->WhatAmI()!=AbstractType::UnitType || !e.Type->Bunkerable)return false;}
            else if(e.Type->WhatAmI()!=AbstractType::InfantryType || !static_cast<InfantryTypeClass*>(e.Type)->Occupier)return false;
        }
        return true;
    }
    int Actual(BuildingClass* b,TechnoTypeClass* t)
    {
        if(b->Type->Bunker)return b->BunkerLinkedItem && b->BunkerLinkedItem->Owner==b->Owner && TypeOf(b->BunkerLinkedItem)==t?1:0;
        int n=0;for(auto* u:b->Occupants)if(Living(u) && u->Owner==b->Owner && TypeOf(u)==t)++n;
        return n;
    }
    int Occupied(BuildingClass* b) { return b->Type->Bunker?int(b->BunkerLinkedItem!=nullptr):b->Occupants.Count; }
    bool Complete(BuildingClass* b,const Plan& p)
    {
        for(const auto& e:p.Entries)if(Actual(b,e.Type)<e.Count)return false;return true;
    }
    unsigned CompletedRoles(BuildingClass* b)
    {
        if(!Ready(b))return 0;
        auto& cached=DefenseRoles[b];
        if(cached.Frame==Now() && cached.Owner==b->Owner && cached.Country==b->Owner->Type && cached.Type==b->Type
            && cached.Occupants==b->Occupants.Count && cached.Linked==b->BunkerLinkedItem)return cached.Roles;
        unsigned roles=0;
        const auto it=Projects.find(b->UniqueID);
        const Plan* chosen=it==Projects.end() || it->second.Owner!=b->Owner?nullptr:Find(it->second.PlanID);
        if(chosen && Allowed(*chosen,b->Owner,b->Type) && Complete(b,*chosen))roles=chosen->Roles;
        else for(int index:Options(b->Type)) {
            const auto& p=Plans[index];
            if(Allowed(p,b->Owner,b->Type) && Complete(b,p)) {roles=p.Roles;break;}
        }
        cached={Now(),b->Owner,b->Owner->Type,b->Type,roles,b->Occupants.Count,b->BunkerLinkedItem};
        return roles;
    }
    int Assigned(BuildingClass* b,TechnoTypeClass* t=nullptr)
    {
        int n=0;
        for(const auto& [id,o]:Orders)if(o.Building==b && o.Unit && (!t || TypeOf(o.Unit)==t))++n;
        for(const auto& [id,p]:Production)if(p.Target==b && (!t || p.Type==t))++n;
        return n;
    }
    int Missing(const Project& project,const Plan& plan)
    {
        auto* b=project.Building;
        if(!Ready(b) || b->Owner!=project.Owner || Occupied(b)+Assigned(b)>=Capacity(b->Type))return -1;
        for(size_t i=0;i<plan.Entries.size();++i) {
            const auto& e=plan.Entries[i];if(Actual(b,e.Type)+Assigned(b,e.Type)<e.Count)return int(i);
        }
        return -1;
    }
    int Distance(FootClass* u,BuildingClass* b)
    {
        const auto a=u->GetMapCoords(),c=b->GetMapCoords();return std::abs(int(a.X)-c.X)+std::abs(int(a.Y)-c.Y);
    }
    bool CanEnter(FootClass* u,BuildingClass* b)
    {
        if(!Living(u) || !Ready(b) || u->Owner!=b->Owner || u->Deactivated || u->IsUnderEMP() || u->Transporter || u->IsBeingWarpedOut())return false;
        if(b->Type->Bunker) {
            // Native TechnoClass::IsBunkerableNow, including Phobos' existing
            // Locomotor/BunkerableAnyway extension at 70FB73.
            using Query=bool(__thiscall*)(TechnoClass*);
            return u->WhatAmI()==AbstractType::Unit && !b->BunkerLinkedItem
                && (!b->HasAnyLink() || b->ContainsLink(u)) && reinterpret_cast<Query>(0x70FB50)(u);
        }
        return u->WhatAmI()==AbstractType::Infantry && b->CanBeOccupiedBy(static_cast<InfantryClass*>(u));
    }
    bool Idle(FootClass* u,HouseClass* h)
    {
        if(!Living(u) || u->Owner!=h || u->InLimbo || u->Team || u->Target || u->Destination || u->BunkerLinkedItem || u->Transporter
            || u->ShouldEnterAbsorber || u->ShouldEnterOccupiable || u->ShouldGarrisonStructure || OrderIndex.contains(u) || AITaskRegistry::UnitHeld(u) || AIMapAdaptation::RepairReserved(u))return false;
        const auto mission=u->CurrentMission;
        return (mission==Mission::Guard || mission==Mission::Area_Guard || mission==Mission::Sleep || mission==Mission::Stop)
            && u->QueuedMission==Mission::None && u->CanBeRecruited(h);
    }
    bool Reserve(FootClass* u,BuildingClass* b,HouseClass* h,AITaskRegistry::ID task=0,BuildingClass* producer=nullptr)
    {
        if(OrderIndex.contains(u)) {AITaskRegistry::Finish(task,AITaskRegistry::End::Cancelled);return false;}
        if(!task)task=AITaskRegistry::Begin(AITaskRegistry::Kind::Garrison,h,nullptr,b,TypeOf(u)->ID,Capacity(b->Type)-Occupied(b));
        if(!AITaskRegistry::Reserve(task,u,producer)) {AITaskRegistry::Finish(task,AITaskRegistry::End::Cancelled);return false;}
		const auto inserted = Orders.emplace(u->UniqueID,Order{u,b,h,Now(),Now(),INT_MAX,false,task});
        if(!inserted.second) {AITaskRegistry::Finish(task,AITaskRegistry::End::Cancelled);return false;}
        OrderIndex[u]=u->UniqueID;
        AITaskRegistry::SetPhase(task,u->InLimbo?AITaskRegistry::Phase::Producing:AITaskRegistry::Phase::Assigned);
		if (Diagnostics)
		{
			if (inserted.second) TraceOrder(inserted.first->second, "reserved");
			else QueueTrace(inserted.first->second.Snapshot, "reservation-collision", EndReason::ReservationCollision);
		}
        ++Counts.Reserved;Trace("reserved",b,TypeOf(u));return true;
    }
    bool ProductFits(BuildingClass* producer,TechnoTypeClass* type)
    {
        const auto kind=producer->Type->Factory;
        return (type->WhatAmI()==AbstractType::InfantryType && (kind==AbstractType::InfantryType || kind==AbstractType::Infantry))
            || (type->WhatAmI()==AbstractType::UnitType && (kind==AbstractType::UnitType || kind==AbstractType::Unit) && type->Naval==producer->Type->Naval);
    }
    bool Buildable(HouseClass* h,TechnoTypeClass* type)
    {
        return type->TechLevel>=0 && type->TechLevel<=h->TechLevel && h->CanBuild(type,false,false)==CanBuildResult::Buildable
            && type->FindFactory(true,true,true,h)!=nullptr;
    }
    bool Obtainable(const Plan& p,HouseClass* h)
    {
        for(const auto& e:p.Entries)if(h->CountOwnedNow(e.Type)<e.Count && !Buildable(h,e.Type))return false;
        return true;
    }
    void Review(HouseClass* h)
    {
        auto& state=Houses[h->ArrayIndex];state.Owner=h;state.Review=Now()+ReviewInterval;++Counts.Reviews;
        std::array<int,3> coverage{};
        for(const auto& [id,p]:Projects)if(p.Owner==h)Waiting.erase(id);
        // One owned-building pass per review, not one world scan per plan.
        for(auto* b:h->Buildings) {
            if(!Ready(b) || !Managed(b->Type))continue;
            const unsigned roles=CompletedRoles(b);
            for(int role=0;role<3;++role)if(roles&(1u<<role))++coverage[role];
        }
        int accepted=0;
        for(auto* b:h->Buildings) {
            if(!Ready(b) || !Managed(b->Type))continue;
            auto it=Projects.find(b->UniqueID);
            const Plan* chosen=it==Projects.end()?nullptr:Find(it->second.PlanID);
            if(chosen && (!Allowed(*chosen,h,b->Type) || it->second.Owner!=h))chosen=nullptr;
            if(chosen && Complete(b,*chosen))continue;
            if(accepted>=MaxUnready)continue;
            if(!chosen) {
                double best=-1;
                const double forecast[3] {h->PredictionEnemyAir,h->PredictionEnemyInfantry,h->PredictionEnemyArmor};
                for(int index:Options(b->Type)) {
                    const auto& p=Plans[index];if(!Allowed(p,h,b->Type))continue;
                    // Preserve already complete lawful rosters regardless of threats.
                    if(Complete(b,p)) {chosen=&p;break;}
                    if(!Obtainable(p,h))continue;
                    double score=0.0;
                    for(int role=0;role<3;++role)if(p.Roles&(1u<<role)) {
                        const double base=std::isfinite(forecast[role])?std::max(0.0,forecast[role]):0.0;
                        score+=(1.0+base+(Now()-state.LastThreat[role]<1800?1.0:0.0))/(1+coverage[role]);
                    }
                    if(score>best) {best=score;chosen=&p;}
                }
                if(!chosen)continue;
                Project p;p.Building=b;p.Owner=h;p.PlanID=chosen->ID;
                Projects[b->UniqueID]=std::move(p);it=Projects.find(b->UniqueID);Trace("project",b);
            }
            if(!Complete(b,*chosen)) {++accepted;Waiting.insert(b->UniqueID);}
            if(it->second.Searched) {it->second.Searched=false;it->second.Scan=0;}
        }
        std::erase_if(Projects,[&](const auto& item){const auto& p=item.second;return p.Owner==h && (!Living(p.Building) || p.Building->Owner!=h);});
    }
    void SearchStock()
    {
        if(Waiting.empty())return;
        auto it=Waiting.upper_bound(ProjectCursor);if(it==Waiting.end())it=Waiting.begin();ProjectCursor=*it;
        const auto project=Projects.find(*it);if(project==Projects.end()) {Waiting.erase(it);return;}
        auto& p=project->second;const auto* plan=Find(p.PlanID);
        if(!plan || !Active(p.Owner) || p.Retry>Now())return;
        const int missing=Missing(p,*plan);
        if(missing<0) {p.Missing=-1;p.Searched=false;p.Scan=0;return;}
        if(missing!=p.Missing) {p.Missing=missing;p.Searched=false;p.Scan=0;}
        if(p.Searched)return;
        auto* type=plan->Entries[missing].Type;
        // Foot array creation order is shared by peers. A bounded rolling pass
        // completes before paid production is permitted for this missing slot.
        for(int n=0;n<StockBudget && p.Scan<FootClass::Array.Count;++n) {
            auto* u=FootClass::Array[p.Scan++];++Counts.Stock;
            if(!u || TypeOf(u)!=type || !Idle(u,p.Owner) || Distance(u,p.Building)>20 || !CanEnter(u,p.Building))continue;
            if(Reserve(u,p.Building,p.Owner)) {p.Missing=-1;p.Scan=0;return;}
        }
        if(p.Scan>=FootClass::Array.Count)p.Searched=true;
    }
    void UpdateOrders()
    {
        const int limit=std::min(8,int(Orders.size()));
        for(int n=0;n<limit && !Orders.empty();++n) {
            auto it=Orders.upper_bound(OrderCursor);if(it==Orders.end())it=Orders.begin();
            const auto id=it->first;OrderCursor=id;
            if(AITaskRegistry::Assisted() && !AITaskRegistry::Valid(it->second.Task)) {
                QueueTrace(it->second.Snapshot,"reservation-ended",EndReason::ReservationLost,true);
                OrderIndex.erase(it->second.Unit);Orders.erase(it);continue;
            }
			if (Diagnostics && !it->second.Snapshot.Reservation) TraceOrder(it->second, "observed-existing-order");
			const auto o=it->second;
            auto* u=o.Unit;auto* b=o.Building;
            const auto mission=b->Type->Bunker?Mission::Enter:Mission::Capture;
            const bool arrived=Living(b) && Living(u) && (b->Type->Bunker?b->BunkerLinkedItem==u:b->Occupants.FindItemIndex(static_cast<InfantryClass*>(u))>=0);
            const bool ourOrder=o.Issued && Living(u) && u->Destination==b
                && (u->CurrentMission==mission || u->QueuedMission==mission);
            bool timedOut=false;
			// Same short-circuit qualification order as the original OR expression.
			EndReason reason = EndReason::None;
			if (!Living(u)) reason = EndReason::UnitGone;
			else if (!Living(b)) reason = EndReason::TargetGone;
			else if (!Active(o.Owner)) reason = EndReason::OwnerInactive;
			else if (u->Owner != o.Owner) reason = EndReason::UnitOwner;
			else if (b->Owner != o.Owner) reason = EndReason::TargetOwner;
			else if (u->Team) reason = EndReason::TeamAssigned;
			else if (u->Transporter) reason = EndReason::Transported;
			bool release = reason != EndReason::None;
            if(arrived) {release=true;reason=EndReason::Arrived;++Counts.Arrived;Trace("arrived",b,TypeOf(u));}
            if(!release && !u->InLimbo) {
                AITaskRegistry::ReleaseProducer(o.Task);
                const int distance=Distance(u,b);
                if(distance<o.Distance) {it->second.Distance=distance;it->second.Progress=Now();}
                if(o.Issued && !ourOrder) {release=true;reason=EndReason::OrderChanged;} // a new order wins
                if(Now()-it->second.Progress>=OrderTimeout) {release=true;timedOut=true;reason=EndReason::Timeout;}
				// Evaluate each existing gate once, only where the original && did.
				bool canIssue = false;
				if (!release && !o.Issued)
				{
					if (u->HasAnyLink()) TraceWait(it->second, EndReason::WaitLink);
					else if (!Ready(b)) TraceWait(it->second, EndReason::WaitTarget);
					else if (!CanEnter(u,b)) TraceWait(it->second, EndReason::WaitAdmission);
					else canIssue = true;
				}
				if (canIssue) {
                    // Mark before calling the host; callbacks may invalidate objects.
                    it->second.Issued=true;
                    AITaskRegistry::SetPhase(o.Task,AITaskRegistry::Phase::Executing);
					if (Diagnostics) ++CommandsIssued;
					TraceOrder(it->second, "destination-before");
                    u->SetDestination(b,true);
					TraceAfterCall(id, o, "destination-after");
                    if(!OrderIndex.contains(u))continue;
					if(b->Type->Bunker)
					{
						TraceAfterCall(id, o, "radio-before");
						const auto reply = u->SendCommand(RadioCommand::RequestLink,b);
						TraceAfterCall(id, o, "radio-after", true, int(reply));
					}
                    if(!OrderIndex.contains(u))continue;
					TraceAfterCall(id, o, "mission-before");
                    u->QueueMission(mission,true);
					// QueueMission's header says bool, but the native reference has
					// void semantics. Observe resulting mission fields, not EAX.
					TraceAfterCall(id, o, "mission-after");
                }
            }
            // A paid product remains in limbo while building/blocked at its
            // factory exit. Native cancellation invalidates it. Do not time out
            // a slow production job and accidentally pay for a duplicate.
			else if(!release)
			{
				it->second.Progress=Now();
				TraceWait(it->second, EndReason::WaitLimbo);
			}
            if(release) {
				TraceOrder(it->second, "reservation-ended", reason, true);
                AITaskRegistry::Finish(o.Task,arrived?AITaskRegistry::End::Completed:AITaskRegistry::End::Cancelled);
                Orders.erase(id);OrderIndex.erase(u);++Counts.Released;
                if(auto p=Projects.find(b?b->UniqueID:0);p!=Projects.end()) {p->second.Retry=arrived?0:Now()+300;p->second.Scan=0;p->second.Searched=false;}
                if((timedOut || (Living(b) && b->Owner!=o.Owner)) && ourOrder
                    && Living(u) && u->Owner==o.Owner && !u->Team && !u->Transporter) {
                    Trace(timedOut?"entry-timeout":"target-owner-changed",b,TypeOf(u));
                    CommandUnit=u;u->SetDestination(nullptr,false);
                    if(CommandUnit)CommandUnit->QueueMission(Mission::Guard,true);
                    CommandUnit=nullptr;
                }
            }
        }
    }
    void UpdateProduction()
    {
        // Only our few pending products, never all units/factories per frame.
        for(auto it=Production.begin();it!=Production.end();) {
            const auto p=it->second;
            if(AITaskRegistry::Assisted() && !AITaskRegistry::Valid(p.Task)) {it=Production.erase(it);continue;}
            if(!Living(p.Producer) || !Living(p.Target) || p.Producer->Owner!=p.Owner || p.Target->Owner!=p.Owner || !Active(p.Owner)) {AITaskRegistry::Finish(p.Task,AITaskRegistry::End::Inactive);it=Production.erase(it);continue;}
            auto* factory=p.Producer->Factory;
            auto* product=factory?factory->Object:nullptr;
            if(product && TypeOf(product)==p.Type) {
                auto* foot=abstract_cast<FootClass*>(product);
                it=Production.erase(it);if(foot) {++Counts.Produced;Reserve(foot,p.Target,p.Owner,p.Task,p.Producer);Trace("production-accepted",p.Target,p.Type);}continue;
            }
            if(Now()-p.Started>30) {Trace("production-not-accepted",p.Target,p.Type);AITaskRegistry::Finish(p.Task,AITaskRegistry::End::Cancelled);it=Production.erase(it);continue;}
            ++it;
        }
    }
}

void AIGarrisonDefense::Tick()
{
    if(!Enabled || Frame==Now())return;Frame=Now();Compile();Restore();
    WorkTimer timer;
    FlushTrace();
    UpdateProduction();UpdateOrders();
    if(HouseClass::Array.Count) {
        if(HouseCursor>=HouseClass::Array.Count)HouseCursor=0;
        auto* h=HouseClass::Array[HouseCursor++];
        if(Active(h)) {
            if(!Houses.contains(h->ArrayIndex) || Houses[h->ArrayIndex].Review<=Now())Review(h);
        }
        else if(h && Houses.contains(h->ArrayIndex)) {
            for(const auto& [id,p]:Projects)if(p.Owner==h)Waiting.erase(id);
            std::erase_if(Projects,[&](const auto& item){return item.second.Owner==h;});
            Houses.erase(h->ArrayIndex);
        }
    }
    SearchStock();
    if(Diagnostics && Now()-SummaryFrame>=300) {
        SummaryFrame=Now();
        LARGE_INTEGER frequency;QueryPerformanceFrequency(&frequency);
        Debug::Log("[AIGarrisonDefense] revision=4 phase=summary frame=%d projects=%u orders=%u pending=%u reviews=%llu stock-checks=%llu reserved=%llu production-requests=%llu production-accepted=%llu arrived=%llu released=%llu blocked=%llu type-values=%llu building-values=%llu zero-coverage=%llu work-us=%.1f pid=%lu tick=%lu\n",
            Now(),unsigned(Projects.size()),unsigned(Orders.size()),unsigned(Production.size()),Counts.Reviews,Counts.Stock,Counts.Reserved,Counts.Requested,Counts.Produced,Counts.Arrived,Counts.Released,Counts.Blocked,Counts.TypeValues,Counts.BuildingValues,Counts.ZeroCoverage,Counts.WorkTicks*1000000.0/frequency.QuadPart,GetCurrentProcessId(),GetTickCount());
		const auto count = [](EndReason reason) { return EndReasons[static_cast<unsigned>(reason)]; };
		Debug::Log("[AIGarrisonTrace] revision=2 phase=summary segment=%lu command-starts=%llu arrived=%llu unit-gone=%llu target-gone=%llu owner-inactive=%llu unit-owner=%llu target-owner=%llu team=%llu transport=%llu overridden=%llu timeout=%llu invalid-unit=%llu invalid-target=%llu invalid-owner=%llu queued=%u dropped=%llu stage-records=%u end-records=%u frame=%d pid=%lu tick=%lu\n",
			TraceSession, CommandsIssued, count(EndReason::Arrived), count(EndReason::UnitGone),
			count(EndReason::TargetGone), count(EndReason::OwnerInactive), count(EndReason::UnitOwner),
			count(EndReason::TargetOwner), count(EndReason::TeamAssigned), count(EndReason::Transported),
			count(EndReason::OrderChanged), count(EndReason::Timeout), count(EndReason::InvalidUnit),
			count(EndReason::InvalidTarget), count(EndReason::InvalidOwner), TraceCount, TraceDropped,
			StageDetails, EndDetails, Now(), GetCurrentProcessId(), GetTickCount());
    }
}
bool AIGarrisonDefense::Reserved(FootClass* unit)
{
    if(!Enabled)return false;Restore();return OrderIndex.contains(unit);
}
bool AIGarrisonDefense::UsesPlanValues(HouseClass* house,BuildingTypeClass* type)
{
    // Native loading can query defense before all occupant/owner pointers are
    // swizzled. Do not compile or inspect those records until normal Tick.
    if(!Enabled || Restoring || !house || !house->Type || !type || !Active(house))return false;
    Compile();return Managed(type);
}
bool AIGarrisonDefense::DefenseTypeValue(HouseClass* house,BuildingTypeClass* type,int role,int& value)
{
    if(!UsesPlanValues(house,type))return false;
    auto& byType=TypeRoles[house->Type];
    auto it=byType.find(type);
    if(it==byType.end()) {
        unsigned roles=0;
        for(int index:Options(type))if(Allowed(Plans[index],house,type))roles|=Plans[index].Roles;
        it=byType.emplace(type,roles).first;
    }
    value=(it->second&(1u<<role))?1:0;++Counts.TypeValues;
    return true;
}
bool AIGarrisonDefense::DefenseValue(BuildingClass* building,int role,int& value)
{
    if(!building || !UsesPlanValues(building->Owner,building->Type))return false;
    value=(CompletedRoles(building)&(1u<<role))?1:0;++Counts.BuildingValues;
    return true;
}
bool AIGarrisonDefense::CanStartBuilding(HouseClass* h,BuildingTypeClass* type)
{
    if(!Active(h))return true;Compile();Restore();if(!Managed(type))return true;
    WorkTimer timer;
    bool usable=false;
    for(int index:Options(type)) {
        const auto& p=Plans[index];if(!Allowed(p,h,type))continue;
        if(Obtainable(p,h)) {usable=true;break;}
    }
    if(!usable) {++Counts.Blocked;return false;}
    auto& admission=Admissions[h->ArrayIndex];
    if(admission.Frame!=Now()) {
        admission.Frame=Now();admission.Unready=0;
        for(auto* b:h->Buildings) {
            if(!Living(b) || b->InLimbo || !Managed(b->Type) || b->CurrentMission==Mission::Selling)continue;
            bool complete=false;
            for(int index:Options(b->Type))if(Allowed(Plans[index],h,b->Type) && Complete(b,Plans[index])) {complete=true;break;}
            if(!complete)++admission.Unready;
        }
        // An in-transit Core can outlive its native factory. Its exact base
        // node remains reserved by Kaleidoscope until the site takes over.
        for(int i=0;i<h->Base.BaseNodes.Count;++i) {
            const auto& node=h->Base.BaseNodes[i];
            if(node.BuildingTypeIndex<0 || node.BuildingTypeIndex>=BuildingTypeClass::Array.Count
                || !Managed(BuildingTypeClass::Array[node.BuildingTypeIndex])
                || !ConstructionInterop::NodeReserved(h,node.BuildingTypeIndex,node.MapCoords))continue;
            using FindBuilding=BuildingClass*(__thiscall*)(BaseClass*,int);
            if(!reinterpret_cast<FindBuilding>(0x42E820)(&h->Base,i))++admission.Unready;
        }
    }
    // Factories are few. Recheck accepted products on the same frame, too; a
    // second parallel building line must observe the first line's reservation.
    int unready=admission.Unready;
    for(auto* f:FactoryClass::Array) {
        if(f->Owner!=h || !f->Object || !f->Object->InLimbo)continue;
        if(auto* b=abstract_cast<BuildingClass*>(f->Object);b && Managed(b->Type)
            && ConstructionInterop::FactoryState(f)!=2)++unready;
    }
    if(unready>=MaxUnready) {++Counts.Blocked;return false;}return true;
}
TechnoTypeClass* AIGarrisonDefense::ChooseProduction(BuildingClass* producer,TechnoTypeClass* ordinary)
{
    auto* h=producer->Owner;
    if(!Active(h) || !Ready(producer) || !producer->HasPower || !h->Production)return ordinary;
    const auto kind=producer->Type->Factory;
    if(kind!=AbstractType::InfantryType && kind!=AbstractType::Infantry && kind!=AbstractType::UnitType && kind!=AbstractType::Unit)return ordinary;
    WorkTimer timer;
    Compile();Restore();auto& state=Houses[h->ArrayIndex];state.Owner=h;
    if(state.Produce>Now() || Production.contains(producer->UniqueID) || AITaskRegistry::ProducerHeld(producer))return ordinary;
    if(ordinary && ordinary->WhatAmI()==AbstractType::UnitType) {
        auto* t=static_cast<UnitTypeClass*>(ordinary);if(t->Harvester || t->Weeder)return ordinary;
    }
    if(state.OrdinaryTurn && ordinary) {state.OrdinaryTurn=false;return ordinary;}
    for(auto id:Waiting) {
        auto& p=Projects.at(id);
        if(p.Owner!=h || p.Retry>Now() || !p.Searched)continue;
        const auto* plan=Find(p.PlanID);if(!plan)continue;
        const int index=Missing(p,*plan);if(index<0 || index!=p.Missing)continue;
        auto* type=plan->Entries[index].Type;
        if(!ProductFits(producer,type) || !Buildable(h,type) || h->Available_Money()<std::max(0,type->GetCost()))continue;
        const auto task=AITaskRegistry::Begin(AITaskRegistry::Kind::Garrison,h,nullptr,p.Building,type->ID,Capacity(p.Building->Type)-Occupied(p.Building));
        if(!AITaskRegistry::Reserve(task,nullptr,producer)) {AITaskRegistry::Finish(task,AITaskRegistry::End::Cancelled);continue;}
        AITaskRegistry::SetPhase(task,AITaskRegistry::Phase::Producing);
        Production.emplace(producer->UniqueID,Pending{producer,p.Building,h,type,Now(),task});
        p.Searched=false;p.Scan=0;p.Missing=-1;state.Produce=Now()+150;state.OrdinaryTurn=true;
        ++Counts.Requested;Trace("production-request",p.Building,type);return type;
    }
    return ordinary;
}
bool AIGarrisonDefense::ProposeProduction(BuildingClass* producer,TechnoTypeClass* ordinary,AIProductionOffer& offer)
{
    auto* h=producer->Owner;
    if(!Active(h) || !Ready(producer) || !producer->HasPower || !h->Production)return false;
    const auto kind=producer->Type->Factory;
    if(kind!=AbstractType::InfantryType && kind!=AbstractType::Infantry && kind!=AbstractType::UnitType && kind!=AbstractType::Unit)return false;
    WorkTimer timer;Compile();Restore();auto& state=Houses[h->ArrayIndex];state.Owner=h;
    if(state.Produce>Now() || Production.contains(producer->UniqueID) || AITaskRegistry::ProducerHeld(producer))return false;
    if(ordinary && ordinary->WhatAmI()==AbstractType::UnitType) {
        auto* t=static_cast<UnitTypeClass*>(ordinary);if(t->Harvester || t->Weeder)return false;
    }
    if(state.OrdinaryTurn && ordinary) {offer.YieldOrdinary=true;return false;}
    for(auto id:Waiting) {
        auto& p=Projects.at(id);
        if(p.Owner!=h || p.Retry>Now() || !p.Searched)continue;
        const auto* plan=Find(p.PlanID);if(!plan)continue;
        const int index=Missing(p,*plan);if(index<0 || index!=p.Missing)continue;
        auto* type=plan->Entries[index].Type;
        if(!ProductFits(producer,type) || !Buildable(h,type) || h->Available_Money()<std::max(0,type->GetCost()))continue;
        offer.Source=AITaskRegistry::Kind::Garrison;offer.Owner=h;offer.Producer=producer;offer.Target=p.Building;offer.Type=type;offer.Detail=index;
        offer.Priority=(plan->Roles&1u)?600:400;
        for(int role=0;role<3;++role)if((plan->Roles&(1u<<role)) && Now()-state.LastThreat[role]<1800) {offer.Priority+=100;break;}
        return true;
    }
    return false;
}
unsigned long long AIGarrisonDefense::CommitProduction(const AIProductionOffer& offer)
{
    const auto it=Projects.find(offer.Target->UniqueID);if(it==Projects.end())return 0;
    auto& p=it->second;
    if(p.Building!=offer.Target || p.Owner!=offer.Owner || !p.Searched || p.Retry>Now()
        || offer.Producer->Owner!=offer.Owner || (offer.Producer->Factory && offer.Producer->Factory->Object))return 0;
    const auto* plan=Find(p.PlanID);
    if(!plan || Missing(p,*plan)!=offer.Detail || offer.Detail<0 || offer.Detail>=int(plan->Entries.size()) || plan->Entries[offer.Detail].Type!=offer.Type)return 0;
    const auto task=AITaskRegistry::Begin(AITaskRegistry::Kind::Garrison,offer.Owner,nullptr,p.Building,offer.Type->ID,Capacity(p.Building->Type)-Occupied(p.Building));
    if(!AITaskRegistry::Reserve(task,nullptr,offer.Producer)) {AITaskRegistry::Finish(task,AITaskRegistry::End::Cancelled);return 0;}
    AITaskRegistry::SetPhase(task,AITaskRegistry::Phase::Producing);
    Production.emplace(offer.Producer->UniqueID,Pending{offer.Producer,p.Building,offer.Owner,offer.Type,Now(),task});
    auto& state=Houses[offer.Owner->ArrayIndex];p.Searched=false;p.Scan=0;p.Missing=-1;state.Produce=Now()+150;state.OrdinaryTurn=true;
    ++Counts.Requested;Trace("production-request",p.Building,offer.Type);return task;
}
void AIGarrisonDefense::AcceptOrdinaryTurn(BuildingClass* producer)
{
    const auto it=Houses.find(producer->Owner->ArrayIndex);
    if(it!=Houses.end())it->second.OrdinaryTurn=false;
}
void AIGarrisonDefense::OnExit(BuildingClass* producer,FootClass* product)
{
    if(!Enabled)return;Restore();
    const auto it=Production.find(producer->UniqueID);
    if(it==Production.end() || TypeOf(product)!=it->second.Type || product->Owner!=it->second.Owner)return;
    const auto p=it->second;Production.erase(it);
    if(Living(p.Target) && p.Target->Owner==p.Owner) {++Counts.Produced;Reserve(product,p.Target,p.Owner,p.Task,p.Producer);Trace("production-accepted",p.Target,p.Type);}
    else AITaskRegistry::Finish(p.Task,AITaskRegistry::End::Cancelled);
}
void AIGarrisonDefense::ObserveDamage(TechnoClass* target,TechnoClass* attacker,int damage)
{
    if(!Enabled || damage<=0 || !attacker || target->WhatAmI()!=AbstractType::Building || !Active(target->Owner)
        || target->Owner->IsAlliedWith(attacker->Owner))return;
    auto& state=Houses[target->Owner->ArrayIndex];state.Owner=target->Owner;
    state.LastThreat[attacker->IsInAir()?0:(attacker->WhatAmI()==AbstractType::Infantry?1:2)]=Now();
}
void AIGarrisonDefense::LoadRules(CCINIClass* ini)
{
    if(ini->Exists("AI","AI.GarrisonDefense"))Enabled=ini->ReadBool("AI","AI.GarrisonDefense",Enabled);
    if(ini->Exists("AI","AI.GarrisonDefense.Diagnostics"))Diagnostics=ini->ReadBool("AI","AI.GarrisonDefense.Diagnostics",Diagnostics);
    if(ini->Exists("AI","AI.GarrisonDefense.MaxUnready"))MaxUnready=std::max(0,ini->ReadInteger("AI","AI.GarrisonDefense.MaxUnready",MaxUnready));
	if (Diagnostics && !TraceSession) TraceSession = GetTickCount();
	Debug::Log("[AIGarrisonTrace] revision=2 state=%s segment=%lu queue-capacity=192 stage-quota=256 end-quota=128 flush-per-frame=2 wait-heartbeat=300 snapshot=cached-on-invalidation pid=%lu tick=%lu\n",
		Enabled && Diagnostics ? "ready" : "disabled", TraceSession, GetCurrentProcessId(), GetTickCount());
    std::set<std::string> referenced;
    std::map<std::string, const char*> sections;
    for(auto* s=ini->Sections.First();s && s->IsValid();s=s->Next()) {
        if(!s->Name)continue;
        sections[Key(s->Name)]=s->Name;
        if(!ini->Exists(s->Name,"AI.GarrisonDefense.Plans"))continue;
        char text[4096]{};ini->ReadString(s->Name,"AI.GarrisonDefense.Plans","",text,sizeof(text));
        RawBindings[Key(s->Name)]=SplitList(Key(text));
    }
    for(const auto& [id,names]:RawBindings)for(const auto& name:names)referenced.insert(name);
    constexpr const char* keys[]{"Houses","Role","Units","Counts"};
    for(const auto& name:referenced) {
        // Internal IDs are folded; the native INI section CRC preserves case.
        const auto found=sections.find(name);
        if(found==sections.end())continue;
        const auto section=found->second;
        for(int i=0;i<4;++i) {
            if(!ini->Exists(section,keys[i]))continue;
            auto& v=RawPlans[name];v.resize(4);char text[4096]{};
            ini->ReadString(section,keys[i],"",text,sizeof(text));v[i]=Key(text);
        }
    }
    Dirty=true;
    Debug::Log("[AIGarrisonDefense] revision=4 state=%s bindings=%u plans=%u max-unready=%d diagnostics=%d stock-budget=64 order-budget=8 pid=%lu tick=%lu\n",
        Enabled?"pending-type-compilation":"disabled",unsigned(RawBindings.size()),unsigned(RawPlans.size()),MaxUnready,Diagnostics,GetCurrentProcessId(),GetTickCount());
}
void AIGarrisonDefense::PointerGotInvalid(void* ptr,bool removed)
{
    if(!removed || (!Enabled && !Restoring))return;
    DefenseRoles.erase(static_cast<BuildingClass*>(ptr));
    std::erase_if(DefenseRoles,[&](const auto& item){return item.second.Owner==ptr || item.second.Type==ptr || item.second.Country==ptr;});
    if(CommandUnit==ptr)CommandUnit=nullptr;
    for(const auto& [id,p]:Projects)if(p.Building==ptr || p.Owner==ptr)Waiting.erase(id);
    std::erase_if(Projects,[&](const auto& x){return x.second.Building==ptr || x.second.Owner==ptr;});
    for(auto it=Orders.begin();it!=Orders.end();) {
		if(it->second.Unit==ptr || it->second.Building==ptr || it->second.Owner==ptr)
		{
			const auto& order = it->second;
			const auto reason = order.Unit == ptr ? EndReason::InvalidUnit
				: order.Building == ptr ? EndReason::InvalidTarget : EndReason::InvalidOwner;
			// Only cached POD is copied here. No object reads, allocation or I/O.
			QueueTrace(order.Snapshot, "reservation-invalidated", reason, true);
			OrderIndex.erase(order.Unit);it=Orders.erase(it);
		}
		else ++it;
    }
    std::erase_if(Production,[&](const auto& x){const auto& p=x.second;return p.Producer==ptr || p.Target==ptr || p.Owner==ptr || p.Type==ptr;});
    std::erase_if(Houses,[&](const auto& x){return x.second.Owner==ptr;});
    Admissions.clear();
    for(auto& p:LoadedProjects)if(p.Building==ptr || p.Owner==ptr)p.Building=nullptr;
    for(auto& o:LoadedOrders)if(o.Unit==ptr || o.Building==ptr || o.Owner==ptr)o.Unit=nullptr;
    for(auto& p:LoadedProduction)if(p.Producer==ptr || p.Target==ptr || p.Owner==ptr || p.Type==ptr)p.Producer=nullptr;
    for(auto& h:LoadedHouses)if(h.Owner==ptr)h.Owner=nullptr;
}
void AIGarrisonDefense::Clear()
{
	TraceHead = TraceCount = StageDetails = EndDetails = 0;
	TraceNextReservation = TraceNextEvent = 1; TraceDropped = CommandsIssued = 0;
	TraceSession = 0; TraceFlushFrame = -1; EndReasons.fill(0);
    Enabled=Diagnostics=Restoring=false;Dirty=true;MaxUnready=1;Frame=-1;SummaryFrame=HouseCursor=0;ProjectCursor=OrderCursor=0;Details=0;Counts={};CommandUnit=nullptr;Admissions.clear();
    RawPlans.clear();RawBindings.clear();Plans.clear();Bindings.clear();EffectiveBindings.clear();TypeRoles.clear();DefenseRoles.clear();Projects.clear();Waiting.clear();Orders.clear();OrderIndex.clear();Production.clear();Houses.clear();
    LoadedProjects.clear();LoadedOrders.clear();LoadedProduction.clear();LoadedHouses.clear();
}
bool AIGarrisonDefense::SaveGlobals(PhobosStreamWriter& stream)
{
    Restore();
    std::vector<Project> p;std::vector<Order> o;std::vector<Pending> f;std::vector<HouseState> h;
    for(const auto& [id,v]:Projects)p.push_back(v);for(const auto& [id,v]:Orders)o.push_back(v);
    for(const auto& [id,v]:Production)f.push_back(v);for(const auto& [id,v]:Houses)h.push_back(v);
    return stream.Process(Enabled).Process(Diagnostics).Process(MaxUnready).Process(RawPlans).Process(RawBindings)
        .Process(p).Process(o).Process(f).Process(h).Process(HouseCursor).Process(ProjectCursor).Process(OrderCursor).Success();
}
bool AIGarrisonDefense::LoadGlobals(PhobosStreamReader& stream)
{
    Clear();Restoring=true;
    const bool success = stream.Process(Enabled).Process(Diagnostics).Process(MaxUnready).Process(RawPlans).Process(RawBindings)
        .Process(LoadedProjects,true).Process(LoadedOrders,true).Process(LoadedProduction,true).Process(LoadedHouses,true)
        .Process(HouseCursor).Process(ProjectCursor).Process(OrderCursor).Success();
	if (success && Diagnostics)
	{
		TraceSession = GetTickCount();
		Debug::Log("[AIGarrisonTrace] revision=2 state=ready phase=loaded segment=%lu counters=reset pid=%lu tick=%lu\n",
			TraceSession, GetCurrentProcessId(), GetTickCount());
	}
	return success;
}

// Full CMP EBP,[ESI+5D4h]. EBP=Team, ESI=Foot. The native false epilogue
// restores EDI/ESI/EBP/EBX, discards 8 locals and RET 0Ch. No ownership mutation.
#include "AIBaseGrowth.h"

DEFINE_HOOK(0x6EA61D, TeamClass_CanAdd_GarrisonReservation, 0x6)
{
    if(AITaskRegistry::Assisted())return AITaskRegistry::UnitHeld(R->ESI<FootClass*>())?0x6EA856:0;
    return (AIGarrisonDefense::Reserved(R->ESI<FootClass*>()) || AIMapAdaptation::RepairReserved(R->ESI<FootClass*>())
        || AIBaseGrowth::Reserved(R->ESI<FootClass*>()))?0x6EA856:0;
}

// Pure Building::Anti_* getters: ECX=this, complete MOV EAX,[ECX+520h].
// A managed result resumes the native plain RET, with the entry ESP intact.
DEFINE_HOOK_AGAIN(0x459880, BuildingClass_DefenseValue_GarrisonPlan, 0x6)
DEFINE_HOOK_AGAIN(0x459890, BuildingClass_DefenseValue_GarrisonPlan, 0x6)
DEFINE_HOOK(0x459870, BuildingClass_DefenseValue_GarrisonPlan, 0x6)
{
    int value=0;
    const int role=R->Origin()==0x459870?0:(R->Origin()==0x459880?2:1);
    if(!AIGarrisonDefense::DefenseValue(R->ECX<BuildingClass*>(),role,value))return 0;
    R->EAX(value);return R->Origin()+0xC;
}

// Candidate filters retain native country/tech gates before this load and
// the existing virtual prerequisite wrapper after the native TEST/JLE.
// EDI=House, ESI=BuildingType; only the loaded EAX value is substituted.
DEFINE_HOOK_AGAIN(0x507E26, HouseClass_DefenseCandidate_GarrisonPlan, 0x6)
DEFINE_HOOK_AGAIN(0x508016, HouseClass_DefenseCandidate_GarrisonPlan, 0x6)
DEFINE_HOOK(0x507C36, HouseClass_DefenseCandidate_GarrisonPlan, 0x6)
{
    int value=0;
    const int role=R->Origin()==0x507C36?0:(R->Origin()==0x507E26?2:1);
    if(!AIGarrisonDefense::DefenseTypeValue(R->EDI<HouseClass*>(),R->ESI<BuildingTypeClass*>(),role,value))return 0;
    R->EAX(value);return R->Origin()+0x6;
}

// All three native weight loads converge here. EBP=House, EAX=type,
// EBX=category (air/armor/infantry), EDI=weight. Replay the seven-byte
// MOV [ESP+A4h],EAX so the native distribution still owns selection/RNG.
DEFINE_HOOK(0x5076EF, HouseClass_DefenseWeight_GarrisonPlan, 0x7)
{
    int value=0;
    const int category=R->EBX<int>();
    const int role=category==2?1:(category==1?2:0);
    if(AIGarrisonDefense::DefenseTypeValue(R->EBP<HouseClass*>(),R->EAX<BuildingTypeClass*>(),role,value))R->EDI(value);
    return 0;
}

// Native Calculate_Defense_Values clamps zero to one. Managed zero channels
// must contribute nothing instead. At entry ECX=House, [ESP+4]=Building,
// [ESP+8]=value, four stack arguments. Skip the six-byte unexecuted prologue
// and resume its RET 10h directly; ordinary callers replay the native prologue.
DEFINE_HOOK(0x506D50, HouseClass_ZeroDefenseCoverage_GarrisonPlan, 0x6)
{
    const auto building=R->Stack<BuildingClass*>(0x4);
    if(R->Stack<int>(0x8)<=0 && building
        && AIGarrisonDefense::UsesPlanValues(R->ECX<HouseClass*>(),building->Type)) {
        ++Counts.ZeroCoverage;return 0x506EE3;
    }
    return 0;
}
