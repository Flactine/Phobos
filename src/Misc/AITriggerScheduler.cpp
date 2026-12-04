#include "AITriggerScheduler.h"
#include "AIMapAdaptation.h"
#include <AITriggerTypeClass.h>
#include <HouseClass.h>
#include <ScriptClass.h>
#include <Ext/Team/Body.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>
#include <Utilities/SavegameDef.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    bool Enabled = false, Diagnostics = false;
    // Rules can precede AITriggerTypes. Persist text; compile after their array exists.
    std::map<std::string, std::vector<std::string>> Raw;
    struct Policy
    {
        std::string Group;
        int Priority = 0, MaxPreparing = 1, Timeout = 0;
    };
    std::vector<Policy> Policies;
    std::unordered_map<const AITriggerTypeClass*, int> Indices;
    bool Dirty = true;
    // House array index -> group -> frame until which retries are deferred.
    std::map<int, std::map<std::string, int>> Cooldowns;
    struct Candidate { AITriggerTypeClass* Trigger; int Weight; int Priority; bool NativeSpecial; };
    struct RoundState
    {
        HouseClass* House = nullptr;
        bool Active = false;
        std::vector<Candidate> Candidates;
        std::set<TeamTypeClass*> BusyTypes;
        std::map<std::string, int> Preparing;
    } Round;
    struct Selection
    {
        HouseClass* House = nullptr;
        int Frame = -1, Trigger = -1;
        TeamTypeClass* Types[2] {};
    } Pending;
    int BudgetFrame = -1, Releases = 0, SummaryFrame = 0;
    unsigned Details = 0;
    struct Counters
    {
        unsigned long long Rounds = 0, Qualified = 0, Busy = 0, Capacity = 0;
        unsigned long long Cooling = 0, InvalidWeight = 0, LowerPriority = 0;
        unsigned long long Choices = 0, Created = 0, Timeouts = 0, Released = 0;
    } Counts;

    int Now() { return Unsorted::CurrentFrame; }
    std::string Key(const char* text)
    {
        std::string value(text ? text : "");
        const auto first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return {};
        value = value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
        for (auto& c : value) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        return value;
    }
    int Integer(const std::string& text, int fallback)
    {
        int result;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
        return parsed.ec == std::errc() && parsed.ptr == text.data() + text.size() ? result : fallback;
    }
    void Compile()
    {
        if (!Dirty && Policies.size() == size_t(AITriggerTypeClass::Array.Count)) return;
        Policies.clear(); Indices.clear();
        for (auto* trigger : AITriggerTypeClass::Array)
        {
            Policy p;
            p.Group = Key(trigger->ID);
            p.MaxPreparing = int(trigger->Team1 != nullptr) + int(trigger->Team2 != nullptr);
            p.MaxPreparing = std::max(1, p.MaxPreparing);
            const auto it = Raw.find(p.Group);
            if (it != Raw.end() && it->second.size() == 4)
            {
                const auto& v = it->second;
                if (!v[0].empty()) p.Group = v[0];
                p.Priority = Integer(v[1], 0);
                p.MaxPreparing = std::max(0, Integer(v[2], p.MaxPreparing));
                p.Timeout = std::max(0, Integer(v[3], 0));
            }
            Indices.emplace(trigger, int(Policies.size()));
            Policies.push_back(std::move(p));
        }
        Dirty = false;
    }
    int Index(const AITriggerTypeClass* trigger)
    {
        const auto it = Indices.find(trigger);
        return it == Indices.end() ? -1 : it->second;
    }
    bool Preparing(const TeamClass* team)
    {
        // IsHasBeen is set by native strength/start processing. Never time out
        // teams which have already reached full strength or begun their script.
        return !team->IsHasBeen && !team->IsFullStrength && !team->IsForcedActive
            && (!team->CurrentScript || team->CurrentScript->CurrentMission < 0);
    }
    void Detail(const char* phase, TeamClass* team, int trigger)
    {
        if (!Diagnostics || Details >= 64) return;
        ++Details;
        Debug::Log("[AITriggerScheduler] revision=1 phase=%s house=%d trigger=%s team-type=%s frame=%d pid=%lu tick=%lu\n",
            phase, team && team->Owner ? team->Owner->ArrayIndex : (Round.House ? Round.House->ArrayIndex : -1),
            trigger >= 0 && trigger < AITriggerTypeClass::Array.Count ? AITriggerTypeClass::Array[trigger]->ID : "none",
            team && team->Type ? team->Type->ID : "none", Now(), GetCurrentProcessId(), GetTickCount());
    }
    void Summary()
    {
        if (!Diagnostics || Now() - SummaryFrame < 300) return;
        SummaryFrame = Now();
        Debug::Log("[AITriggerScheduler] revision=1 phase=summary frame=%d rounds=%llu qualified=%llu busy=%llu capacity=%llu cooling=%llu invalid-weight=%llu lower-priority=%llu choices=%llu created=%llu timeouts=%llu released=%llu pid=%lu tick=%lu\n",
            Now(), Counts.Rounds, Counts.Qualified, Counts.Busy, Counts.Capacity, Counts.Cooling,
            Counts.InvalidWeight, Counts.LowerPriority, Counts.Choices, Counts.Created, Counts.Timeouts,
            Counts.Released, GetCurrentProcessId(), GetTickCount());
    }
    void Begin(HouseClass* house)
    {
        Round.House = house; Round.Active = house && !house->IsControlledByHuman() && (Enabled || AIMapAdaptation::AdjustsWeights(house));
        Round.Candidates.clear(); Round.BusyTypes.clear(); Round.Preparing.clear(); Pending = {};
        if (!Round.Active) return;
        Compile(); ++Counts.Rounds;
        // One native Team array pass per lottery, never a unit/world scan per trigger.
        if(Enabled)for (auto* team : TeamClass::Array)
        {
            if (!team || team->Owner != house) continue;
            // Mirror the native late duplicate veto, before drawing the lottery.
            if (team->IsReforming || !team->IsMoving) Round.BusyTypes.insert(team->Type);
            const auto ext = TeamExt::Fetch(team);
            const int origin = ext->SchedulerTrigger;
            if (origin >= 0 && size_t(origin) < Policies.size()
                && (Preparing(team) || ext->SchedulerCancelling))
                ++Round.Preparing[Policies[origin].Group];
        }
        Summary();
    }
    void Collect(AITriggerTypeClass* trigger)
    {
        ++Counts.Qualified;
        const int index = Index(trigger);
        if (index < 0) return;
        const auto& p = Policies[index];
        if (Enabled && ((trigger->Team1 && Round.BusyTypes.contains(trigger->Team1))
            || (trigger->Team2 && Round.BusyTypes.contains(trigger->Team2))))
        { ++Counts.Busy; return; }
        const int needed = int(trigger->Team1 != nullptr) + int(trigger->Team2 != nullptr);
        if (Enabled && (!needed || Round.Preparing[p.Group] > p.MaxPreparing - needed))
        { ++Counts.Capacity; return; }
        const auto houseIt = Cooldowns.find(Round.House->ArrayIndex);
        if (Enabled && houseIt != Cooldowns.end())
        {
            const auto it = houseIt->second.find(p.Group);
            if (it != houseIt->second.end() && Now() < it->second) { ++Counts.Cooling; return; }
        }
        const auto weight = trigger->Weight_Current;
        // Native lottery truncates to integer. Reject non-finite/overflowing or
        // zero tickets instead of overflowing its signed total in this opt-in path.
        if (!std::isfinite(weight) || weight < 1 || weight > std::numeric_limits<int>::max())
        { ++Counts.InvalidWeight; return; }
        Round.Candidates.push_back({trigger, AIMapAdaptation::Weight(Round.House,trigger,int(weight)), Enabled?p.Priority:0, int(weight)==5000});
    }
    struct Ticket { AITriggerTypeClass* Trigger; int Weight; };
    struct Distribution
    {
        void* VTable;
        Ticket* Items;
        int Capacity;
        unsigned char Initialized, Allocated;
        unsigned short Padding;
        int Count, Growth, Total;
    };
    static_assert(sizeof(Distribution) == 0x1C);
    static_assert(offsetof(Distribution, Total) == 0x18);
    void Finish(Distribution* distribution)
    {
        if (!Round.Active || Round.Candidates.empty()) return;
        const int priority = std::max_element(Round.Candidates.begin(), Round.Candidates.end(),
            [](const Candidate& a, const Candidate& b) { return a.Priority < b.Priority; })->Priority;
        const bool special = std::any_of(Round.Candidates.begin(), Round.Candidates.end(),
            [=](const Candidate& c) { return c.Priority == priority && c.NativeSpecial; });
        const auto add = reinterpret_cast<bool(__thiscall*)(Distribution*, const Ticket*)>(0x6F25E0);
        // Keep native allocation/destruction and the one native RNG draw. Rescale
        // only an overflowing total; positive tickets remain selectable.
        long long total = 0;
        for (const auto& c : Round.Candidates)
            if (c.Priority == priority && (!special || c.NativeSpecial)) total += c.Weight;
        const long long divisor = std::max(1LL, (total + 0x3FFFFFFE) / 0x3FFFFFFF);
        for (const auto& c : Round.Candidates)
        {
            if (c.Priority != priority) { ++Counts.LowerPriority; continue; }
            if (special && !c.NativeSpecial) continue;
            const Ticket ticket {c.Trigger, int(std::max(1LL, c.Weight / divisor))};
            if (add(distribution, &ticket)) distribution->Total += ticket.Weight;
        }
    }
    void Selected(AITriggerTypeClass* trigger)
    {
        if (!Round.Active) return;
        Pending.House = Round.House; Pending.Frame = Now(); Pending.Trigger = Index(trigger);
        Pending.Types[0] = trigger->Team1; Pending.Types[1] = trigger->Team2;
        ++Counts.Choices; Detail("selected", nullptr, Pending.Trigger);
        // Do not retain the round's snapshot across native team creation.
        Round.Active = false;
    }
}

void AITriggerScheduler::Created(TeamClass* team)
{
    if (!Enabled || Pending.Frame != Now() || Pending.House != team->Owner
        || Pending.Trigger < 0 || size_t(Pending.Trigger) >= Policies.size()) return;
    for (auto& type : Pending.Types)
    {
        if (!type || type != team->Type) continue;
        auto ext = TeamExt::Fetch(team);
        ext->SchedulerTrigger = Pending.Trigger;
        ext->SchedulerTimeout = Policies[Pending.Trigger].Timeout;
        type = nullptr; ++Counts.Created; Detail("created", team, Pending.Trigger); break;
    }
}

bool AITriggerScheduler::Update(TeamClass* team)
{
    if (!Enabled) return false;
    auto ext = TeamExt::Fetch(team);
    if (ext->SchedulerTrigger < 0 || !team->Owner || team->Owner->IsControlledByHuman()) return false;
    if (!ext->SchedulerCancelling)
    {
        // Native strength recomputation immediately follows this hook. A member
        // may have just completed the TaskForce while the cached full flag is
        // still false. Let that recomputation settle before deciding timeout.
        // Empty never-started teams retain the dirty bit natively and must not
        // be excluded here, otherwise their timeout could never fire.
        if (team->FirstUnit && team->NeedsToDisappear) return false;
        if (ext->SchedulerTimeout <= 0 || !Preparing(team)
            || Now() - team->CreationFrame < ext->SchedulerTimeout) return false;
        Compile();
        if (size_t(ext->SchedulerTrigger) >= Policies.size()) return false;
        ext->SchedulerCancelling = true; ++Counts.Timeouts;
        const auto& group = Policies[ext->SchedulerTrigger].Group;
        Cooldowns[team->Owner->ArrayIndex][group] = int(std::min<long long>(INT_MAX, static_cast<long long>(Now()) + 300));
        Detail("prepare-timeout", team, ext->SchedulerTrigger);
    }
    if (BudgetFrame != Now()) { BudgetFrame = Now(); Releases = 4; }
    // LiberateMember unlinks membership/counters; it does not delete the team.
    // Retire empty teams through native strength processing, never delete 'this'
    // from our callback or destroy any of the released units.
    while (team->FirstUnit && Releases > 0)
    {
        auto* member = team->FirstUnit;
        team->LiberateMember(member);
        if (team->FirstUnit == member) return true;
        member->RecruitableB = true;
        if (!member->Team && member->IsAlive && !member->InLimbo && !member->Transporter)
        {
            member->SetTarget(nullptr); member->SetDestination(nullptr, false);
            member->QueueMission(Mission::Guard, true);
        }
        --Releases; ++Counts.Released;
    }
    if (team->FirstUnit) return true;
    team->IsHasBeen = true;
    team->NeedsToDisappear = true;
    Detail("cancelled-empty-team", team, ext->SchedulerTrigger);
    return false; // native 6EA3E0 deletes only this now-empty team and exits AI
}

void AITriggerScheduler::LoadRules(CCINIClass* ini)
{
    if (ini->Exists("AI", "AI.Scheduler")) Enabled = ini->ReadBool("AI", "AI.Scheduler", Enabled);
    if (ini->Exists("AI", "AI.Scheduler.Diagnostics")) Diagnostics = ini->ReadBool("AI", "AI.Scheduler.Diagnostics", Diagnostics);
    constexpr const char* keys[] {"AI.Group", "AI.Priority", "AI.MaxPreparing", "AI.PrepareTimeout"};
    for (auto* section = ini->Sections.First(); section && section->IsValid(); section = section->Next())
    {
        if (!section->Name) continue;
        for (int i = 0; i < 4; ++i)
        {
            if (!ini->Exists(section->Name, keys[i])) continue;
            auto& values = Raw[Key(section->Name)]; values.resize(4);
            char buffer[1024] {};
            ini->ReadString(section->Name, keys[i], "", buffer, sizeof(buffer));
            values[i] = Key(buffer);
        }
    }
    Dirty = true;
    Debug::Log("[AITriggerScheduler] revision=1 state=%s bindings=%u diagnostics=%d retry-delay=300 release-budget=4 pid=%lu tick=%lu\n",
        Enabled ? "ready-native-qualified-candidates" : "disabled", unsigned(Raw.size()), Diagnostics,
        GetCurrentProcessId(), GetTickCount());
}
void AITriggerScheduler::Clear()
{
    Enabled = Diagnostics = false; Raw.clear(); Policies.clear(); Indices.clear(); Cooldowns.clear();
    Dirty = true; Round = {}; Pending = {}; BudgetFrame = -1; SummaryFrame = 0;
    Releases = 0; Details = 0; Counts = {};
}
bool AITriggerScheduler::SaveGlobals(PhobosStreamWriter& stream)
{
    std::vector<std::string> cooldowns;
    for (const auto& [house, groups] : Cooldowns)
        for (const auto& [group, frame] : groups)
        {
            cooldowns.push_back(std::to_string(house));
            cooldowns.push_back(group);
            cooldowns.push_back(std::to_string(frame));
        }
    stream.Process(Enabled).Process(Diagnostics).Process(Raw).Process(cooldowns);
    return stream.Success();
}
bool AITriggerScheduler::LoadGlobals(PhobosStreamReader& stream)
{
    Clear();
    std::vector<std::string> cooldowns;
    stream.Process(Enabled).Process(Diagnostics).Process(Raw).Process(cooldowns);
    if (!stream.Success() || cooldowns.size() % 3) return false;
    for (size_t i = 0; i < cooldowns.size(); i += 3)
    {
        const int house = Integer(cooldowns[i], -1), frame = Integer(cooldowns[i + 2], -1);
        if (house < 0 || frame < 0 || cooldowns[i + 1].empty()) return false;
        Cooldowns[house][cooldowns[i + 1]] = frame;
    }
    return true;
}

// Native CDF is initialized. Full MOV EAX,[A8B210], House at ESP+14h.
DEFINE_HOOK(0x6F0C29, TeamTypeClass_SchedulerBegin, 0x5)
{
    Begin(R->Stack<HouseClass*>(0x14)); return 0;
}
// Called only after ConditionMet passed every native and named-condition gate.
// Replace full FLD [ESI+B8h]; never leave an unmatched x87 stack push behind.
DEFINE_HOOK(0x6F0C61, TeamTypeClass_SchedulerCandidate, 0x6)
{
    if (!Round.Active) return 0;
    Collect(R->ESI<AITriggerTypeClass*>()); return 0x6F0CB6;
}
// Full MOV EAX,[ESP+5Ch] / XOR EDI,EDI. Native owns the distribution and RNG.
DEFINE_HOOK(0x6F0CC4, TeamTypeClass_SchedulerLottery, 0x6)
{
    Finish(reinterpret_cast<Distribution*>(R->ESP() + 0x44)); return 0;
}
// Native chosen trigger in EDI; full MOV ESI,[EDI+DCh], before result insertion.
DEFINE_HOOK(0x6F0D26, TeamTypeClass_SchedulerSelected, 0x6)
{
    Selected(R->EDI<AITriggerTypeClass*>()); return 0;
}
// Full MOV AL,[ESI+7Dh] / TEST AL,AL. Recruitment has not begun this update.
DEFINE_HOOK(0x6E917B, TeamClass_SchedulerPreparation, 0x5)
{
    return AITriggerScheduler::Update(R->ESI<TeamClass*>()) ? 0x6E94C1 : 0;
}
