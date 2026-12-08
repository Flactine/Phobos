#include <Misc/AIStrategy.h>
#include "AIRetarget.h"
#include "AICombatSupport.h"
#include <AircraftClass.h>
#include <BuildingClass.h>
#include <InfantryClass.h>
#include <MapClass.h>
#include <Ext/Script/Body.h>
#include <Ext/Team/Body.h>
#include <Ext/WeaponType/Body.h>
#include <Ext/WarheadType/Body.h>
#include <Utilities/TargetEnvironment.h>
#include <Utilities/SavegameDef.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

namespace
{
    struct Configuration
    {
        bool Enabled = false, Diagnostics = false;
        int Interval = 90, Hold = 150, SearchRadius = 12, ThreatRadius = 10;
        int ScanBudget = 128, PairBudget = 16, OrderBudget = 4, Horizon = 90;
        double Improvement = 0.3, RiskWeight = 1.0;
        template<class S> void Serialize(S& s)
        {
            s.Process(Enabled).Process(Diagnostics).Process(Interval).Process(Hold)
                .Process(SearchRadius).Process(ThreatRadius).Process(ScanBudget)
                .Process(PairBudget).Process(OrderBudget).Process(Horizon)
                .Process(Improvement).Process(RiskWeight);
        }
    } Config;

    struct Context
    {
        int Script = -1, Line = -1, Action = -1, Argument = 0, List = -1, Item = -1;
        ScriptClass* ScriptObject = nullptr;
        TechnoClass* Focus = nullptr;
        bool Native = false;
    };
    struct Member
    {
        FootClass* Object = nullptr;
        double Cost = 0, Health = 0;
        CoordStruct Position {};
    };
    struct Candidate
    {
        TechnoClass* Object = nullptr;
        double Cost = 0, Priority = 0, DPS = 0, Loss = 0, Reward = 0, Travel = 0, Score = 0;
        bool Unknown = false, InRange = false, Eligible = true;
        CoordStruct Position {};
        std::vector<int> Ranges;
        std::vector<double> Incoming;
    };
    enum class Phase { Members, Cells, Air, Outgoing, Incoming, Score, Decide, Stop };
    struct Review
    {
        TeamClass* Team = nullptr;
        Context Initial;
        FootClass* Leader = nullptr;
        FootClass* MemberCursor = nullptr;
        ObjectClass* ObjectCursor = nullptr;
        std::vector<Member> Members;
        std::vector<Candidate> Candidates;
        std::vector<TechnoClass*> Threats;
        std::unordered_set<int> Seen;
        Phase Stage = Phase::Members;
        int Started = 0, Region = 0, Cell = 0, Air = 0;
        size_t CandidateIndex = 0, MemberIndex = 0, ThreatIndex = 0;
        CellStruct Center {}, FocusCenter {};
        CoordStruct LeaderPosition {};
        double TeamCost = 0;
        bool Invalid = false;
    } Active;

    std::deque<TeamClass*> Pending;
    int BudgetFrame = -1, TickFrame = -1, Orders = 0;
    unsigned Reports = 0, DecisionReports = 0, SummaryFrame = 0, NextTeamID = 0;
    std::unordered_map<TeamClass*, unsigned> DiagnosticTeamIDs;
    struct Counters
    {
        unsigned long long Cells = 0, Objects = 0, Eligible = 0, Pairs = 0;
        unsigned long long Reviews = 0, Switched = 0, Paused = 0, Resumed = 0, Special = 0;
        unsigned long long Updates = 0, Aborted = 0, Unknown = 0;
        long long Ticks = 0, Peak = 0;
    } Counts;

    int Now() { return Unsorted::CurrentFrame; }
    bool Alive(TechnoClass* p) { return ScriptExt::IsUnitAvailable(p, true) && !p->IsBeingWarpedOut(); }
    double Distance(const CoordStruct& a, const CoordStruct& b)
    {
        return std::hypot(double(a.X) - b.X, double(a.Y) - b.Y);
    }
    void FrameBudget()
    {
        if (BudgetFrame != Now()) { BudgetFrame = Now(); Orders = Config.OrderBudget; }
    }
    void Report(const char* phase, TeamClass* team, TechnoClass* target = nullptr,
        double score = 0, double loss = 0, double reward = 0, double travel = 0)
    {
        if (!Config.Diagnostics) return;
        const bool decision = !strcmp(phase, "switched") || !strcmp(phase, "pursuit-held")
            || !strcmp(phase, "pursuit-resumed");
        auto& count = decision ? DecisionReports : Reports;
        if (count >= (decision ? 96u : 32u)) return;
        ++count;
        unsigned id = 0;
        if (team)
        {
            const auto [it, inserted] = DiagnosticTeamIDs.try_emplace(team, NextTeamID + 1);
            if (inserted) ++NextTeamID;
            id = it->second;
        }
        // TeamClass::UniqueID is -1 in real sessions. These are diagnostic-only
        // live-instance serials, retired by Forget and reset at load/scenario clear.
        Debug::Log("[AIRetarget] revision=2 phase=%s team=%u team-type=%s target=%u target-type=%s team-cost=%.2f target-cost=%d score=%.2f loss=%.2f reward=%.2f travel=%.2f frame=%d pid=%lu tick=%lu\n",
            phase, id, team ? team->Type->ID : "none",
            target ? target->UniqueID : 0, target ? target->GetTechnoType()->ID : "none",
            Active.TeamCost, target ? target->GetTechnoType()->GetCost() : 0,
            score, loss, reward, travel, Now(), GetCurrentProcessId(), GetTickCount());
    }
    void ResetWork() { Active = Review {}; }

    bool ReadContext(TeamClass* team, Context& c)
    {
        if (AICombatSupport::OwnsTeam(team)) return false;
        if (!team || !team->Owner || team->Owner->IsControlledByHuman() || !team->FirstUnit
            || !team->CurrentScript || !team->CurrentScript->Type || team->StepCompleted
            || team->IsSuspended || team->IsReforming || team->NeedsReGrouping || team->IsLeavingMap)
            return false;
        const auto type = TeamTypeExt::Fetch(team->Type);
        if (!type->AI_Retarget.Get(Config.Enabled)
            || (team->Type->Suicide && !type->AI_Retarget.Get(false))) return false;
        const auto script = team->CurrentScript;
        c.Line = script->CurrentMission;
        if (c.Line < 0 || c.Line >= script->Type->ActionsCount) return false;
        const auto node = script->Type->ScriptActions[c.Line];
        c.Script = script->Type->ArrayIndex; c.ScriptObject = script;
        c.Action = node.Action; c.Argument = node.Argument;
        c.Native = c.Action == 0;
        if (c.Native)
        {
            // Quarry 8 has base-defense-specific behavior; do not reinterpret it.
            if (c.Argument < 1 || c.Argument > 11 || c.Argument == 8) return false;
        }
        else
        {
            if (c.Action < 10000 || c.Action > 10017) return false;
            const bool list = c.Action == 10002 || c.Action == 10003 || c.Action == 10004
                || c.Action == 10007 || c.Action == 10008 || c.Action == 10009
                || c.Action == 10012 || c.Action == 10013 || c.Action == 10016 || c.Action == 10017;
            if (list)
            {
                c.List = c.Argument;
                const auto& lists = RulesExt::Global()->AITargetTypesLists;
                if (c.List < 0 || size_t(c.List) >= lists.size() || lists[c.List].empty()) return false;
                if (c.Action == 10004 || c.Action == 10009)
                {
                    c.Item = TeamExt::Fetch(team)->IdxSelectedObjectFromAIList;
                    if (c.Item < 0 || size_t(c.Item) >= lists[c.List].size()) return false;
                }
            }
        }
        c.Focus = abstract_cast<TechnoClass*>(team->Focus);
        return Alive(c.Focus) && (!team->QueuedFocus || team->QueuedFocus == team->Focus);
    }
    bool SameContext()
    {
        Context c;
        return !Active.Invalid && (!Active.Leader || Active.Leader->Owner == Active.Team->Owner)
            && ReadContext(Active.Team, c)
            && c.ScriptObject == Active.Initial.ScriptObject && c.Line == Active.Initial.Line
            && c.Action == Active.Initial.Action && c.Argument == Active.Initial.Argument
            && c.Item == Active.Initial.Item && c.Focus == Active.Initial.Focus;
    }
    bool Hostile(TechnoClass* p)
    {
        auto const house = Active.Team->Owner;
        return Alive(p) && p->Owner && p->Owner != house
            && (!house->IsAlliedWith(p->Owner) || ScriptExt::IsMindControlledByEnemy(house, p))
            && (p->CloakState != CloakState::Cloaked || p->IsSensorVisibleToHouse(house));
    }
    bool CandidateAllowed(TechnoClass* p, int& nativeValue)
    {
        if (!Hostile(p)) return false;
        const auto leader = Active.Leader;
        const auto owner = leader->Owner;
        bool onlyEnemy = Active.Team->Type->OnlyTargetHouseEnemy;
        const auto he = HouseExt::Fetch(owner);
        if (he->ForceOnlyTargetHouseEnemyMode != -1) onlyEnemy = he->ForceOnlyTargetHouseEnemy;
        if (onlyEnemy && owner->EnemyHouseIndex >= 0
            && p->Owner->ArrayIndex != owner->EnemyHouseIndex) return false;
        const int index = leader->SelectWeapon(p);
        const auto slot = index >= 0 ? leader->GetWeapon(index) : nullptr;
        if (!slot || !slot->WeaponType) return false;
        if (Active.Initial.Native)
            return TechnoExt::EvaluateScriptCandidate(leader, p, Active.Initial.Argument, nativeValue);

        // Same predicates as the existing Phobos attack candidate path, followed
        // by the final host weapon check when constructing the combat profile.
        if (!ScriptExt::EvaluateObjectWithMask(p, Active.Initial.Argument,
            Active.Initial.List, Active.Initial.Item, leader)) return false;
        const auto type = p->GetTechnoType();
        if (Active.Initial.Item >= 0
            && type != RulesExt::Global()->AITargetTypesLists[Active.Initial.List][Active.Initial.Item])
            return false;
        if (p->TemporalTargetingMe || !type->LegalTarget || type->Immune) return false;
        if (const auto building = abstract_cast<BuildingClass*>(p); building && building->Type->InvisibleInGame)
            return false;
        const auto weapon = slot->WeaponType;
        if (!weapon->Projectile || !weapon->Warhead
            || (p->IsInAir() ? !weapon->Projectile->AA : !weapon->Projectile->AG)
            || GeneralUtils::GetWarheadVersusArmor(weapon->Warhead, p, type) == 0.0
            || (int(p->CurrentMission) >= 0 && int(p->CurrentMission) < 32
                && MissionControlClass::Array[int(p->CurrentMission)].NoThreat)
            || (p->EstimatedHealth <= 0 && leader->GetTechnoType()->VHPScan == 2)) return false;
        const auto lt = leader->GetTechnoType();
        if (type->Naval && p->CloakState == CloakState::Cloaked && type->Underwater
            && (lt->NavalTargeting == NavalTargetingType::Underwater_Never
                || lt->NavalTargeting == NavalTargetingType::Naval_None)) return false;
        if (type->Naval && lt->LandTargeting == LandTargetingType::Land_Not_OK
            && p->GetCell()->LandType != LandType::Water) return false;
        return TechnoExt::AllowedTargetByZone(leader, p,
            TechnoExt::Fetch(leader)->TypeExtData->TargetZoneScanType, weapon);
    }
    double Cost(TechnoClass* p)
    {
        // Replacement value, not historical money paid or the sale refund.
        const int cost = p->Owner == Active.Team->Owner
            ? p->GetTechnoType()->GetActualCost(p->Owner) : p->GetTechnoType()->GetCost();
        return std::max(0, cost);
    }
    void Consider(TechnoClass* p, int& pairs)
    {
        if (!Hostile(p)) return;
        const auto position = p->GetCoords();
        // Aircraft live in a global array. Only local aircraft belong in this
        // review, just like objects collected from the two cell regions.
        if (Distance(position, Active.Leader->GetCoords()) > Config.SearchRadius * 256.0
            && Distance(position, Active.Initial.Focus->GetCoords()) > Config.ThreatRadius * 256.0)
            return;
        if (!Active.Seen.insert(p->UniqueID).second) return;
        Active.Threats.push_back(p);
        if (Distance(position, Active.Leader->GetCoords()) > Config.SearchRadius * 256.0)
            return;
        --pairs; ++Counts.Eligible;
        int nativeValue = 0;
        if (!CandidateAllowed(p, nativeValue)) return;
        Candidate c; c.Object = p; c.Cost = Cost(p); c.Position = p->GetCoords();
        const double distance = Distance(c.Position, Active.Leader->GetCoords()) / 256.0;
        const bool farther = Active.Initial.Action == 10005 || Active.Initial.Action == 10006
            || Active.Initial.Action == 10007 || Active.Initial.Action == 10008 || Active.Initial.Action == 10009
            || Active.Initial.Action == 10014 || Active.Initial.Action == 10015
            || Active.Initial.Action == 10016 || Active.Initial.Action == 10017;
        c.Priority = (c.Cost + 1.0) * (farther ? (1.0 + distance) : 1.0 / (1.0 + distance));
        if (p == Active.Initial.Focus) return;
        if (Active.Candidates.size() < 9) Active.Candidates.push_back(std::move(c));
        else
        {
            auto worst = std::min_element(Active.Candidates.begin() + 1, Active.Candidates.end(),
                [](const auto& a, const auto& b) { return a.Priority < b.Priority; });
            if (c.Priority > worst->Priority) *worst = std::move(c);
        }
    }
    struct FireProfile { double DPS = 0; int Range = 0; bool Unknown = false, InRange = false; };
    FireProfile Profile(TechnoClass* firer, TechnoClass* victim)
    {
        FireProfile result;
        if (!Alive(firer) || !Alive(victim) || !TechnoExt::IsActive(firer)
            || TechnoExt::HasWeaponsDisabled(firer)) return result;
        if (firer->WhatAmI() == AbstractType::Building && !firer->IsPowerOnline()) return result;
        const int index = firer->SelectWeapon(victim);
        const auto slot = index >= 0 ? firer->GetWeapon(index) : nullptr;
        const auto w = slot ? slot->WeaponType : nullptr;
        if (!w || !w->Warhead || !w->Projectile || TargetEnvironment::RejectWeapon(firer, victim, w, index))
            return result;
        if (firer->GetTechnoType()->Ammo >= 0 && firer->Ammo <= 0 && !TechnoExt::CanFireNoAmmoWeapon(firer, index))
            return result;
        const auto error = firer->GetFireErrorWithoutRange(victim, index);
        if (error == FireError::ILLEGAL || error == FireError::CANT || error == FireError::AMMO)
            return result;
        result.Range = WeaponTypeExt::GetRangeWithModifiers(w, firer);
        if (result.Range < 0) result.Range = 32768;
        result.InRange = firer->IsCloseEnough(victim, index);
        const auto wh = w->Warhead;
        const auto shield = TechnoExt::Fetch(victim)->Shield.get();
        if (w->Damage <= 0 || wh->Temporal || wh->MindControl || wh->Parasite || wh->IvanBomb
            || wh->Culling || (shield && shield->IsActive()))
        {
            result.Unknown = true;
            return result;
        }
        const double versus = GeneralUtils::GetWarheadVersusArmor(wh, victim, victim->GetTechnoType());
        const double armor = TechnoExt::GetCurrentArmorMultiplier(victim, victim->GetTechnoType(), firer->Owner, wh);
        result.DPS = std::max(0.0, w->Damage * double(std::max(1, w->Burst)) * versus
            * TechnoExt::GetCurrentFirepowerMultiplier(firer) / std::max(armor, 0.01)
            / std::max(1.0, w->ROF * TechnoExt::Fetch(firer)->AE.ROFMultiplier));
        if (!std::isfinite(result.DPS)) { result.DPS = 0; result.Unknown = true; }
        return result;
    }
    CoordStruct EngagementPoint(const Member& member, const Candidate& c, int range)
    {
        const double distance = Distance(member.Position, c.Position);
        if (distance <= range || distance < 1.0) return member.Position;
        const double scale = std::max(0, range) * 0.9 / distance;
        return CoordStruct { int(c.Position.X + (member.Position.X - c.Position.X) * scale),
            int(c.Position.Y + (member.Position.Y - c.Position.Y) * scale), member.Position.Z };
    }
    void Begin(TeamClass* team, const Context& context)
    {
        ResetWork(); Active.Team = team; Active.Initial = context;
        Active.Started = Now(); Active.MemberCursor = team->FirstUnit;
        Active.Members.reserve(std::clamp(team->TotalObjects, 1, 256));
        ++Counts.Reviews;
    }
    void Finish()
    {
        if (Active.Team)
            TeamExt::Fetch(Active.Team)->RetargetNextReview = Now() + Config.Interval;
        ResetWork();
    }
    void Resume(TeamExt* ext)
    {
        if (ext->RetargetPaused)
        {
            ++Counts.Resumed;
            Report("pursuit-resumed", Active.Team, Active.Initial.Focus);
            ext->RetargetDispatch = true; ext->RetargetDispatchFrame = Now();
            ext->RetargetDispatchBlocked = true;
        }
        ext->RetargetPaused = false;
    }
    void Decide()
    {
        const auto team = Active.Team;
        const auto ext = TeamExt::Fetch(team);
        auto& old = Active.Candidates.front();
        // Do not redirect using a battlefield which moved outside the sample.
        if (Distance(old.Position, old.Object->GetCoords()) > 512.0
            || Distance(Active.LeaderPosition, Active.Leader->GetCoords()) > 512.0)
        { ++Counts.Aborted; Finish(); return; }
        if (old.Unknown)
        {
            ++Counts.Unknown; Resume(ext);
            Report("uncertain-kept", team, old.Object); Finish(); return;
        }
        auto best = Active.Candidates.begin();
        for (auto it = best + 1; it != Active.Candidates.end(); ++it)
            if (Alive(it->Object) && !it->Unknown && it->Eligible
                && Distance(it->Position, it->Object->GetCoords()) <= 512.0
                && it->Score > best->Score) best = it;
        const bool hard = !old.Eligible || old.DPS <= 0;
        const double margin = Config.Improvement * std::max(std::abs(old.Score), Active.TeamCost * 0.1);
        const bool finishing = old.InRange && old.Object->Health <= old.DPS * 30.0;
        if (best != Active.Candidates.begin() && best->Score > 0
            && (hard || (Now() - ext->RetargetLastSwitch >= Config.Hold
                && !finishing && best->Score > old.Score + margin)))
        {
            int value = 0;
            if (CandidateAllowed(best->Object, value))
            {
                // Phobos already assigns Focus directly when selecting an attack.
                // AssignMissionTarget would synchronously Guard/reset every member;
                // use the shared per-member delivery gates to budget propagation.
                team->Focus = best->Object; team->QueuedFocus = best->Object;
                ext->RetargetFocusID = best->Object->UniqueID;
                ext->RetargetLastSwitch = Now(); ext->RetargetPaused = false;
                ext->RetargetDispatch = true; ext->RetargetDispatchFrame = Now();
                ext->RetargetDispatchBlocked = true;
                ++Counts.Switched;
                Report("switched", team, best->Object, best->Score, best->Loss, best->Reward, best->Travel);
            }
            Finish(); return;
        }
        // Distance helps rank alternatives; it must not by itself stop a valid
        // attack. Holding requires an unfavorable combat exchange, not merely
        // an expensive team's long journey toward an undefended target.
        if (!hard && Config.RiskWeight * old.Loss > old.Reward && !old.InRange)
        {
            if (!ext->RetargetPaused)
            {
                ext->RetargetPaused = true; ext->RetargetDispatch = false;
                ++Counts.Paused;
                Report("pursuit-held", team, old.Object, old.Score, old.Loss, old.Reward, old.Travel);
            }
            // Finish partially delivered holds after load or review cancellation.
            Active.Stage = Phase::Stop; Active.MemberIndex = 0; return;
        }
        else Resume(ext);
        Finish();
    }
    void Work()
    {
        if (!Active.Team) return;
        if (!SameContext() || Now() - Active.Started > std::max(600, Config.Interval * 4))
        { ++Counts.Aborted; Finish(); return; }
        int scans = Config.ScanBudget, pairs = Config.PairBudget;
        while (Active.Team && scans > 0 && pairs > 0)
        {
            if (Active.Invalid) { ++Counts.Aborted; Finish(); return; }
            switch (Active.Stage)
            {
            case Phase::Members:
                if (const auto p = Active.MemberCursor)
                {
                    --scans; Active.MemberCursor = p->NextTeamMember;
                    if (!Alive(p)) break;
                    const auto type = p->GetTechnoType();
                    const auto infantry = abstract_cast<InfantryClass*>(p);
                    if (p->WhatAmI() == AbstractType::Aircraft || p->IsOnCarryall || type->Passengers > 0
                        || (infantry && (infantry->Type->Engineer || infantry->Type->Agent)))
                    { ++Counts.Special; Report("special-team-kept", Active.Team); Finish(); break; }
                    const double cost = Cost(p);
                    Active.Members.push_back({p, cost, double(p->Health), p->GetCoords()});
                    Active.TeamCost += cost;
                    break;
                }
                if (Active.Members.empty()) { Finish(); break; }
                Active.Leader = Active.Initial.Native ? Active.Team->FetchALeader()
                    : ScriptExt::FindTheTeamLeader(Active.Team);
                if (!Alive(Active.Leader)) { Finish(); break; }
                Active.Center = Active.Leader->GetMapCoords();
                Active.LeaderPosition = Active.Leader->GetCoords();
                Active.FocusCenter = Active.Initial.Focus->GetMapCoords();
                {
                    Candidate c; c.Object = Active.Initial.Focus; c.Cost = Cost(c.Object);
                    c.Position = c.Object->GetCoords();
                    int value = 0; --pairs; c.Eligible = CandidateAllowed(c.Object, value);
                    Active.Candidates.push_back(std::move(c));
                    Active.Seen.insert(Active.Initial.Focus->UniqueID);
                    Active.Threats.push_back(Active.Initial.Focus);
                }
                Active.Stage = Phase::Cells; break;
            case Phase::Cells:
                if (Active.ObjectCursor)
                {
                    auto const object = Active.ObjectCursor;
                    Active.ObjectCursor = object->NextObject;
                    --scans; ++Counts.Objects;
                    if (const auto techno = abstract_cast<TechnoClass*>(object)) Consider(techno, pairs);
                    break;
                }
                if (Active.Region >= 2) { Active.Stage = Phase::Air; break; }
                {
                    const int radius = Active.Region ? Config.ThreatRadius : Config.SearchRadius;
                    const int side = radius * 2 + 1;
                    if (Active.Cell >= side * side) { ++Active.Region; Active.Cell = 0; break; }
                    const auto center = Active.Region ? Active.FocusCenter : Active.Center;
                    const CellStruct cell { short(center.X + Active.Cell % side - radius),
                        short(center.Y + Active.Cell / side - radius) };
                    ++Active.Cell; --scans; ++Counts.Cells;
                    if (const auto pCell = MapClass::Instance.TryGetCellAt(cell))
                    {
                        Active.ObjectCursor = pCell->GetContent();
                        if (pCell->Jumpjet) Consider(pCell->Jumpjet, pairs);
                    }
                }
                break;
            case Phase::Air:
                if (Active.Air < AircraftClass::Array.Count)
                { --scans; ++Counts.Objects; Consider(AircraftClass::Array[Active.Air++], pairs); break; }
                for (auto& c : Active.Candidates)
                { c.Ranges.resize(Active.Members.size()); c.Incoming.resize(Active.Members.size()); }
                Active.Stage = Phase::Outgoing; break;
            case Phase::Outgoing:
                if (Active.CandidateIndex >= Active.Candidates.size())
                { Active.Stage = Phase::Incoming; Active.MemberIndex = 0; break; }
                {
                    auto& c = Active.Candidates[Active.CandidateIndex];
                    auto const p = Active.Members[Active.MemberIndex].Object;
                    --pairs; ++Counts.Pairs;
                    const auto profile = Profile(p, c.Object);
                    c.DPS += profile.DPS; c.Unknown |= profile.Unknown;
                    c.InRange |= profile.DPS > 0 && profile.InRange;
                    c.Ranges[Active.MemberIndex] = profile.Range;
                    if (++Active.MemberIndex >= Active.Members.size())
                    { Active.MemberIndex = 0; ++Active.CandidateIndex; }
                }
                break;
            case Phase::Incoming:
                if (Active.ThreatIndex >= Active.Threats.size())
                { Active.Stage = Phase::Score; Active.CandidateIndex = 0; Active.MemberIndex = 0; break; }
                {
                    auto const enemy = Active.Threats[Active.ThreatIndex];
                    const auto& member = Active.Members[Active.MemberIndex];
                    --pairs; ++Counts.Pairs;
                    const bool hostile = Hostile(enemy);
                    const auto profile = hostile ? Profile(enemy, member.Object) : FireProfile {};
                    if (hostile)
                    {
                        const auto position = enemy->GetCoords();
                        for (auto& c : Active.Candidates)
                        {
                            const auto projected = EngagementPoint(member, c, c.Ranges[Active.MemberIndex]);
                            const bool exposed = Distance(position, projected) <= profile.Range
                                || Distance(position, member.Position) <= profile.Range;
                            if (exposed)
                            {
                                // One defender is not multiplied into one simultaneous
                                // attacker per member. Distribute its fire across the team.
                                c.Incoming[Active.MemberIndex] += profile.DPS / Active.Members.size();
                                c.Unknown |= profile.Unknown;
                            }
                        }
                    }
                    if (++Active.MemberIndex >= Active.Members.size())
                    { Active.MemberIndex = 0; ++Active.ThreatIndex; }
                }
                break;
            case Phase::Score:
                if (Active.CandidateIndex >= Active.Candidates.size()) { Active.Stage = Phase::Decide; break; }
                {
                    auto& c = Active.Candidates[Active.CandidateIndex];
                    const auto& member = Active.Members[Active.MemberIndex]; --scans;
                    c.Loss += member.Cost * std::clamp(c.Incoming[Active.MemberIndex] * Config.Horizon
                        / std::max(1.0, member.Health), 0.0, 1.0);
                    if (++Active.MemberIndex >= Active.Members.size())
                    {
                        const double chance = Alive(c.Object)
                            ? std::clamp(c.DPS * Config.Horizon / std::max(1, c.Object->Health), 0.0, 1.0) : 0.0;
                        c.Reward = c.Cost * chance;
                        const double travel = Distance(c.Position, Active.Leader->GetCoords()) / 256.0;
                        c.Travel = Active.TeamCost * travel * 0.002;
                        c.Score = c.Reward - Config.RiskWeight * c.Loss - c.Travel;
                        Active.MemberIndex = 0; ++Active.CandidateIndex;
                    }
                }
                break;
            case Phase::Decide: Decide(); break;
            case Phase::Stop:
                if (Active.MemberIndex >= Active.Members.size()) { Finish(); break; }
                if (Orders <= 0) return;
                {
                    --scans;
                    auto const p = Active.Members[Active.MemberIndex++].Object;
                    if (Alive(p))
                    {
                        if (!p->Target && !p->Destination
                            && (p->CurrentMission == Mission::Guard || p->CurrentMission == Mission::Area_Guard))
                            break;
                        --Orders; ++Counts.Updates;
                        p->SetTarget(nullptr); p->SetDestination(nullptr, false);
                        p->QueueMission(Mission::Guard, true);
                    }
                }
                break;
            }
        }
    }
    void Tick()
    {
        if (TickFrame == Now()) return;
        TickFrame = Now();
        LARGE_INTEGER before {}, after {};
        if (Config.Diagnostics) QueryPerformanceCounter(&before);
        if (!Active.Team && !Pending.empty())
        {
            const auto team = Pending.front(); Pending.pop_front();
            Context c;
            if (ReadContext(team, c)) Begin(team, c);
        }
        Work();
        if (Config.Diagnostics)
        {
            QueryPerformanceCounter(&after);
            const auto elapsed = after.QuadPart - before.QuadPart;
            Counts.Ticks += elapsed; Counts.Peak = std::max(Counts.Peak, elapsed);
            if (unsigned(Now()) >= SummaryFrame)
            {
                SummaryFrame = unsigned(Now()) + 300;
                LARGE_INTEGER frequency {}; QueryPerformanceFrequency(&frequency);
                Debug::Log("[AIRetarget] revision=2 phase=summary cells=%llu objects=%llu eligibility=%llu pairs=%llu reviews=%llu switches=%llu holds=%llu resumed=%llu special=%llu orders=%llu aborted=%llu uncertain=%llu queued=%u active=%d total-us=%.2f peak-tick-us=%.2f frame=%d pid=%lu tick=%lu\n",
                    Counts.Cells, Counts.Objects, Counts.Eligible, Counts.Pairs, Counts.Reviews,
                    Counts.Switched, Counts.Paused, Counts.Resumed, Counts.Special, Counts.Updates, Counts.Aborted, Counts.Unknown,
                    unsigned(Pending.size()), Active.Team != nullptr,
                    Counts.Ticks * 1000000.0 / frequency.QuadPart,
                    Counts.Peak * 1000000.0 / frequency.QuadPart,
                    Now(), GetCurrentProcessId(), GetTickCount());
            }
        }
    }
}

bool AIRetarget::Update(TeamClass* team)
{
	AIStrategy::ReviewTeam(team);
    auto const ext = TeamExt::Fetch(team);
    if (AICombatSupport::UpdateTeam(team))
    {
        if (AICombatSupport::HoldingTeam(team)) return true;
        ext->RetargetPaused = false; ext->RetargetDispatch = true;
        ext->RetargetDispatchFrame = Now(); ext->RetargetDispatchBlocked = false;
        return false;
    }
    Context c;
    FrameBudget();
    if (ext->RetargetSupportDispatch)
    {
        const auto script = team->CurrentScript;
        const bool same = script && script->Type && script->Type->ArrayIndex == ext->RetargetScriptID
            && script->CurrentMission == ext->RetargetLine && !team->StepCompleted;
        if (same && ext->RetargetDispatch)
        {
            // Finish restoring members even if the previous target died and
            // native attack selection is still finding a replacement Focus.
            // This also works when ordinary retargeting is disabled for a team.
            if (ext->RetargetDispatchFrame != Now())
            {
                if (!ext->RetargetDispatchBlocked)
                {
                    ext->RetargetDispatch = false; ext->RetargetSupportDispatch = false;
                }
                ext->RetargetDispatchBlocked = false; ext->RetargetDispatchFrame = Now();
            }
            if (ext->RetargetSupportDispatch) return false;
        }
        else
        {
            ext->RetargetDispatch = false; ext->RetargetSupportDispatch = false;
        }
    }
    if (!ReadContext(team, c))
    {
        ext->RetargetPaused = false; ext->RetargetDispatch = false;
        if (Active.Team == team) { ++Counts.Aborted; Finish(); }
        if (!Pending.empty() || Active.Team) Tick();
        return false;
    }
    if (ext->RetargetFocusID != int(c.Focus->UniqueID) || ext->RetargetScriptID != c.Script || ext->RetargetLine != c.Line)
    {
        ext->RetargetFocusID = c.Focus->UniqueID; ext->RetargetScriptID = c.Script;
        ext->RetargetLine = c.Line; ext->RetargetPaused = false; ext->RetargetDispatch = false;
        ext->RetargetLastSwitch = Now();
        ext->RetargetNextReview = Now() + Config.Interval
            + int((unsigned(team->CreationFrame) ^ unsigned(c.Script)) % 17);
    }
    if (ext->RetargetDispatch && ext->RetargetDispatchFrame != Now())
    {
        if (!ext->RetargetDispatchBlocked)
            ext->RetargetDispatch = false;
        ext->RetargetDispatchBlocked = false; ext->RetargetDispatchFrame = Now();
    }
    if (Now() >= ext->RetargetNextReview && Active.Team != team
        && std::find(Pending.begin(), Pending.end(), team) == Pending.end())
    {
        Pending.push_back(team); ext->RetargetNextReview = Now() + Config.Interval;
    }
    Tick();
    return ext->RetargetPaused;
}

double AIRetarget::DamagePerFrame(TechnoClass* firer, TechnoClass* target)
{
    return Profile(firer,target).DPS;
}

bool AIRetarget::AllowOrders(TeamClass* team, FootClass* member)
{
	if (AIStrategy::Detouring(member)) return false;
    const auto ext = TeamExt::Fetch(team);
    if (!ext->RetargetDispatch || member->Target == team->Focus) return true;
    // Let native regrouping bring late members into the attack before touching
    // their destination. The native per-member loop performs the same gate.
    const bool supportAircraft = ext->RetargetSupportDispatch && member->WhatAmI() == AbstractType::Aircraft;
    if (!ScriptExt::IsUnitAvailable(member, true) || (!member->IsInitiated && !supportAircraft)) return true;
    FrameBudget();
    if (Orders <= 0) { ext->RetargetDispatchBlocked = true; return false; }
    --Orders; ++Counts.Updates;
    // Native AttackFocus only installs Focus when Target is null; changing the
    // root alone leaves an existing old target in place (6EB7EB..6EB807).
    // Deliver it through the normal virtual setter and discard the old route.
    // Leave mission selection (including Phobos sabotage cases) to the caller.
    member->SetDestination(nullptr, false);
    member->SetTarget(team->Focus);
    return true;
}

void AIRetarget::RedirectSupport(TeamClass* team, AbstractClass* target)
{
    Forget(team);
    team->Focus = target; team->QueuedFocus = target;
    const auto ext = TeamExt::Fetch(team);
    ext->RetargetPaused = false; ext->RetargetDispatch = true;
    ext->RetargetSupportDispatch = true;
    ext->RetargetDispatchFrame = Now(); ext->RetargetDispatchBlocked = true;
    ext->RetargetFocusID = target ? target->UniqueID : 0;
    ext->RetargetScriptID = team->CurrentScript && team->CurrentScript->Type ? team->CurrentScript->Type->ArrayIndex : -1;
    ext->RetargetLine = team->CurrentScript ? team->CurrentScript->CurrentMission : -1;
    ext->RetargetLastSwitch = Now(); ext->RetargetNextReview = Now() + Config.Interval;
}

bool AIRetarget::TakeSupportOrderBudget()
{
    FrameBudget();
    if (Orders <= 0) return false;
    --Orders; ++Counts.Updates; return true;
}

void AIRetarget::Forget(TeamClass* team)
{
    DiagnosticTeamIDs.erase(team);
    std::erase(Pending, team);
    if (Active.Team == team) ResetWork();
}

void AIRetarget::PointerGotInvalid(void* object, bool removed)
{
    if (!Active.Team) return;
    if (Active.Team == object) { Forget(Active.Team); return; }
    if (Active.Initial.Focus == object || Active.Initial.ScriptObject == object
        || Active.Leader == object || Active.MemberCursor == object)
        Active.Invalid = true;
    if (Active.ObjectCursor == object)
    {
        Active.ObjectCursor = nullptr;
        // Revisit this cell, retaining Seen IDs, rather than dropping its tail.
        Active.Cell = std::max(0, Active.Cell - 1);
    }
    for (const auto& member : Active.Members)
        if (member.Object == object) Active.Invalid = true;
    for (auto& candidate : Active.Candidates)
        if (candidate.Object == object) { candidate.Object = nullptr; candidate.Unknown = true; }
    for (auto& threat : Active.Threats) if (threat == object) threat = nullptr;
}

void AIRetarget::LoadRules(CCINIClass* ini)
{
    INI_EX ex(ini);
    auto read = [&](const char* key, auto& value)
    {
        using T = std::remove_reference_t<decltype(value)>;
        Valueable<T> parsed {value}; parsed.Read(ex, "AI", key); value = parsed.Get();
    };
    read("AI.Retarget", Config.Enabled); read("AI.Retarget.Diagnostics", Config.Diagnostics);
    read("AI.Retarget.Interval", Config.Interval); read("AI.Retarget.HoldFrames", Config.Hold);
    read("AI.Retarget.SearchRadius", Config.SearchRadius); read("AI.Retarget.ThreatRadius", Config.ThreatRadius);
    read("AI.Retarget.ScanBudget", Config.ScanBudget); read("AI.Retarget.PairBudget", Config.PairBudget);
    read("AI.Retarget.OrderBudget", Config.OrderBudget); read("AI.Retarget.Horizon", Config.Horizon);
    read("AI.Retarget.Improvement", Config.Improvement); read("AI.Retarget.RiskWeight", Config.RiskWeight);
    Config.Interval = std::clamp(Config.Interval, 15, 3600); Config.Hold = std::clamp(Config.Hold, 0, 3600);
    Config.SearchRadius = std::clamp(Config.SearchRadius, 2, 32); Config.ThreatRadius = std::clamp(Config.ThreatRadius, 2, 32);
    Config.ScanBudget = std::clamp(Config.ScanBudget, 8, 2048); Config.PairBudget = std::clamp(Config.PairBudget, 1, 128);
    Config.OrderBudget = std::clamp(Config.OrderBudget, 1, 64); Config.Horizon = std::clamp(Config.Horizon, 15, 600);
    if (!std::isfinite(Config.Improvement) || Config.Improvement < 0) Config.Improvement = 0.3;
    if (!std::isfinite(Config.RiskWeight) || Config.RiskWeight < 0) Config.RiskWeight = 1.0;
    Pending.clear(); ResetWork(); TickFrame = -1;
    Debug::Log("[AIRetarget] revision=2 state=%s global=%d interval=%d hold=%d search=%d threat=%d scan-budget=%d pair-budget=%d order-budget=%d diagnostics=%d pid=%lu tick=%lu\n",
        Config.Enabled ? "ready" : "disabled-global-team-overrides-available", Config.Enabled,
        Config.Interval, Config.Hold, Config.SearchRadius, Config.ThreatRadius, Config.ScanBudget,
        Config.PairBudget, Config.OrderBudget, Config.Diagnostics, GetCurrentProcessId(), GetTickCount());
}

void AIRetarget::Clear()
{
    Config = Configuration {}; Pending.clear(); ResetWork();
    BudgetFrame = -1; TickFrame = -1; Orders = 0; Reports = 0; DecisionReports = 0;
    SummaryFrame = 0; NextTeamID = 0; DiagnosticTeamIDs.clear(); Counts = Counters {};
}
bool AIRetarget::SaveGlobals(PhobosStreamWriter& stream)
{
    Config.Serialize(stream); return stream.Success();
}
bool AIRetarget::LoadGlobals(PhobosStreamReader& stream)
{
    Clear(); Config.Serialize(stream);
    Debug::Log("[AIRetarget] revision=2 state=loaded-reviews-pending global=%d pid=%lu tick=%lu\n",
        Config.Enabled, GetCurrentProcessId(), GetTickCount());
    return stream.Success();
}
