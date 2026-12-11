#include "AITriggerConditions.h"
#include <AITriggerTypeClass.h>
#include "AITechRoutes.h"
#include "AIStrategy.h"
#include <CCINIClass.h>
#include <BuildingClass.h>
#include <HouseClass.h>
#include <SuperClass.h>
#include <Ext/BuildingType/Body.h>
#include <Ext/House/Body.h>
#include <Misc/PlaceBuildingIdentity.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>
#include <Utilities/SavegameDef.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    using Properties = std::map<std::string, std::string>;
    // Serialized text is canonical configuration, not derived pointers/caches.
    std::map<std::string, std::string> Roots, Subtypes, RawLevels;
    std::map<std::string, Properties> Definitions, Bindings;

    std::string Key(std::string_view value)
    {
        const auto first = value.find_first_not_of(" \t\r\n");
        if (first == std::string_view::npos) return {};
        const auto last = value.find_last_not_of(" \t\r\n");
        std::string result(value.substr(first, last - first + 1));
        for (auto& c : result) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        return result;
    }

    struct CaseLess
    {
        using is_transparent = void;
        bool operator()(std::string_view a, std::string_view b) const
        {
            return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                [](unsigned char x, unsigned char y) {
                    if (x >= 'a' && x <= 'z') x -= 'a' - 'A';
                    if (y >= 'a' && y <= 'z') y -= 'a' - 'A';
                    return x < y;
                });
        }
    };

    enum class Kind { Invalid, All, Any, Not, Count, Prerequisite, Money, PowerSurplus, LowPower, SuperWeapon, TechRoute, CaptureRaids };
    enum class Subject { Self, Enemy, Neutral };
    enum class Comparison { Less, LessEqual, Equal, GreaterEqual, Greater, NotEqual };
    struct Node
    {
        std::string ID;
        Kind Type = Kind::Invalid;
        Subject House = Subject::Self;
        Comparison Compare = Comparison::GreaterEqual;
        double Value = 0;
        TechnoTypeClass* Object = nullptr;
        SuperWeaponTypeClass* Super = nullptr;
        std::string Route;
        std::vector<int> Children;
        bool Root = false, Subtype = false, Valid = true;
        int Visit = 0, Depth = 0;
        std::uint64_t Serial = 0;
        bool Result = false;
    };
    struct Binding
    {
        int Root = -1, Minimum = 0, Maximum = -1, RawMinimum = 0;
        bool Replace = false, Respect = false, Valid = true;
        unsigned Reports = 0;
    };
    std::vector<Node> Nodes;
    std::map<std::string, int> Indices;
    std::map<std::string, Binding, CaseLess> CompiledBindings;
    bool Dirty = true;
    std::uint64_t EvaluationSerial = 0;
    unsigned ConfigReports = 0, RuntimeReports = 0;

    const std::string& Get(const Properties& p, const char* key)
    {
        static const std::string empty;
        const auto it = p.find(key);
        return it == p.end() ? empty : it->second;
    }

    void Error(const std::string& id, const char* reason)
    {
        if (ConfigReports++ < 64)
            Debug::Log("[AITriggerConditions] revision=1 phase=config-invalid id=%s reason=%s\n", id.c_str(), reason);
    }

    bool Integer(const std::string& text, int& result)
    {
        if (text.empty()) return false;
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, result);
        return parsed.ec == std::errc() && parsed.ptr == end;
    }

    bool Number(const std::string& text, double& result)
    {
        if (text.empty()) return false;
        char* end = nullptr;
        result = std::strtod(text.c_str(), &end);
        return end == text.c_str() + text.size() && std::isfinite(result);
    }

    bool Boolean(const std::string& value, bool& result)
    {
        if (value == "YES" || value == "TRUE" || value == "1") { result = true; return true; }
        if (value == "NO" || value == "FALSE" || value == "0") { result = false; return true; }
        return false;
    }

    std::vector<std::string> Split(const std::string& text)
    {
        std::vector<std::string> values;
        std::size_t begin = 0;
        do
        {
            auto end = text.find(',', begin);
            values.push_back(Key(std::string_view(text).substr(begin,
                end == std::string::npos ? end : end - begin)));
            if (end == std::string::npos) break;
            begin = end + 1;
        } while (begin <= text.size());
        return values;
    }

    void Overlay(CCINIClass* ini, const char* section, Properties& properties, const char* key)
    {
        if (!ini->Exists(section, key)) return;
        char buffer[8192] {};
        const int length = ini->ReadString(section, key, "", buffer, sizeof(buffer));
        if (length >= int(sizeof(buffer) - 1))
        {
            properties[key] = "<INVALID-TOO-LONG>";
            return;
        }
        properties[key] = Key(buffer);
    }

    void Registry(CCINIClass* ini, const char* section, std::map<std::string, std::string>& registry)
    {
        char buffer[8192] {};
        for (int i = 0; i < ini->GetKeyCount(section); ++i)
        {
            const auto* key = ini->GetKeyName(section, i);
            ini->ReadString(section, key, "", buffer, sizeof(buffer));
            registry[Key(key)] = Key(buffer);
        }
    }

    bool Validate(int index, int depth)
    {
        auto& n = Nodes[index];
        if (n.Visit == 2) return n.Valid;
        if (n.Visit == 1 || depth > 128)
        {
            n.Valid = false;
            Error(n.ID, n.Visit == 1 ? "cyclic-subtype" : "nesting-exceeds-128");
            return false;
        }
        n.Visit = 1;
        for (const int child : n.Children)
        {
            if (!Validate(child, depth + 1)) n.Valid = false;
            n.Depth = std::max(n.Depth, Nodes[child].Depth + 1);
        }
        if (n.Depth > 128) { n.Valid = false; Error(n.ID, "nesting-exceeds-128"); }
        n.Visit = 2;
        return n.Valid;
    }

    void Compile()
    {
        if (!Dirty) return;
        Dirty = false;
        Nodes.clear(); Indices.clear(); CompiledBindings.clear();
        ConfigReports = RuntimeReports = 0;
        const auto registerNode = [](const auto& registry, bool root) {
            for (const auto& [slot, id] : registry)
            {
                if (id.empty() || id == "<NONE>") continue;
                auto [it, inserted] = Indices.emplace(id, int(Nodes.size()));
                if (inserted) { Node node; node.ID = id; Nodes.push_back(std::move(node)); }
                if (root) Nodes[it->second].Root = true;
                else Nodes[it->second].Subtype = true;
            }
        };
        registerNode(Roots, true); registerNode(Subtypes, false);
        for (auto& n : Nodes)
        {
            const auto found = Definitions.find(n.ID);
            if (found == Definitions.end()) { n.Valid = false; Error(n.ID, "missing-section"); continue; }
            const auto& p = found->second;
            const auto& type = Get(p, "Type");
            if (type == "ALL") n.Type = Kind::All;
            else if (type == "ANY") n.Type = Kind::Any;
            else if (type == "NOT") n.Type = Kind::Not;
            else if (type == "COUNT") n.Type = Kind::Count;
            else if (type == "PREREQUISITE") n.Type = Kind::Prerequisite;
            else if (type == "MONEY") n.Type = Kind::Money;
            else if (type == "POWERSURPLUS") n.Type = Kind::PowerSurplus;
            else if (type == "LOWPOWER") n.Type = Kind::LowPower;
            else if (type == "SUPERWEAPON") n.Type = Kind::SuperWeapon;
            else if (type == "CAPTURERAIDS") n.Type = Kind::CaptureRaids;
            else if (type == "TECHROUTE") n.Type = Kind::TechRoute;
            else n.Valid = false;
            if (n.Type == Kind::All || n.Type == Kind::Any || n.Type == Kind::Not)
            {
                for (const auto& id : Split(Get(p, "Subtype")))
                {
                    const auto child = Indices.find(id);
                    if (child == Indices.end() || !Nodes[child->second].Subtype) n.Valid = false;
                    else n.Children.push_back(child->second);
                }
                if (n.Children.empty() || (n.Type == Kind::Not && n.Children.size() != 1)) n.Valid = false;
            }
            else
            {
                const auto& house = Get(p, "House");
                if (house.empty() || house == "SELF") n.House = Subject::Self;
                else if (house == "ENEMY") n.House = Subject::Enemy;
                else if (house == "NEUTRAL") n.House = Subject::Neutral;
                else n.Valid = false;
                if (n.Type == Kind::Count || n.Type == Kind::Prerequisite)
                {
                    n.Object = TechnoTypeClass::Find(Get(p, "Object").c_str());
                    if (!n.Object) n.Valid = false;
                }
                if (n.Type == Kind::SuperWeapon)
                {
                    n.Super = SuperWeaponTypeClass::Find(Get(p, "Object").c_str());
                    if (!n.Super) n.Valid = false;
                }
                const auto& op = Get(p, "Operator");
                if (op.empty() || op == ">=") n.Compare = Comparison::GreaterEqual;
                else if (op == "<") n.Compare = Comparison::Less;
                else if (op == "<=") n.Compare = Comparison::LessEqual;
                else if (op == "==") n.Compare = Comparison::Equal;
                else if (op == ">") n.Compare = Comparison::Greater;
                else if (op == "!=") n.Compare = Comparison::NotEqual;
                else n.Valid = false;
                if (n.Type == Kind::TechRoute)
                {
                    n.Route = Get(p, "Route");
                    if (n.Route.empty() || !AITechRoutes::Registered(n.Route.c_str())) n.Valid = false;
                }
                else if (n.Type == Kind::LowPower || n.Type == Kind::Prerequisite || n.Type == Kind::CaptureRaids)
                {
                    bool value = true;
                    if (!Get(p, "Value").empty() && !Boolean(Get(p, "Value"), value)) n.Valid = false;
                    n.Value = value ? 1 : 0;
                }
                else if (!Number(Get(p, "Value"), n.Value)) n.Valid = false;
                if (n.Type == Kind::Count && (n.Value < 0 || n.Value > INT_MAX || std::floor(n.Value) != n.Value)) n.Valid = false;
                if (n.Type == Kind::SuperWeapon && (n.Value < 0 || n.Value > 100)) n.Valid = false;
            }
            if (!n.Valid) Error(n.ID, "invalid-type-subtype-house-object-operator-or-value");
        }
        for (int i = 0; i < int(Nodes.size()); ++i) Validate(i, 0);
        // The empty ID stores the rules-wide policy in the existing serialized
        // bindings. A registered trigger always has a nonempty ID.
        const bool respectAll = Bindings.contains("");
        const Properties empty;
        unsigned checked = 0;
        for (const auto* trigger : AITriggerTypeClass::Array)
        {
            if (!trigger || !trigger->ID[0]) continue;
            const auto id = Key(trigger->ID);
            const auto binding = Bindings.find(id);
            if (binding == Bindings.end() && !respectAll) continue;
            const auto& p = binding == Bindings.end() ? empty : binding->second;
            Binding b;
            const auto& condition = Get(p, "Conditions");
            b.Replace = p.contains("Conditions") && condition != "<NONE>";
            if (b.Replace)
            {
                const auto root = Indices.find(condition);
                if (root == Indices.end() || !Nodes[root->second].Root || !Nodes[root->second].Valid) b.Valid = false;
                else b.Root = root->second;
            }
            if (p.contains("RespectTechLevel") && !Boolean(Get(p, "RespectTechLevel"), b.Respect)) b.Valid = false;
            b.Respect |= respectAll;
            checked += unsigned(b.Respect);
            if (p.contains("TechLevel.Min") && (!Integer(Get(p, "TechLevel.Min"), b.Minimum) || b.Minimum < 0)) b.Valid = false;
            if (p.contains("TechLevel.Max") && (!Integer(Get(p, "TechLevel.Max"), b.Maximum) || b.Maximum < -1)) b.Valid = false;
            if (b.Maximum >= 0 && b.Maximum < b.Minimum) b.Valid = false;
            const auto raw = RawLevels.find(id);
            if (b.Respect && (raw == RawLevels.end() || !Integer(raw->second, b.RawMinimum))) b.Valid = false;
            if (!b.Valid) Error(id, "invalid-trigger-binding-or-tech-level");
            CompiledBindings.emplace(id, b);
            if (CompiledBindings.size() <= 32)
                Debug::Log("[AITriggerConditions] revision=1 phase=bound trigger=%s valid=%d respect-tech=%d raw-tech=%d minimum=%d maximum=%d replace=%d condition=%s\n",
                    id.c_str(), int(b.Valid), int(b.Respect), b.RawMinimum, b.Minimum, b.Maximum, int(b.Replace), condition.c_str());
        }
        Debug::Log("[AITriggerConditions] revision=2 state=%s roots=%u subtypes=%u nodes=%u bindings=%u respect-all=%d tech-checked=%u errors=%u pid=%lu tick=%lu\n",
            ConfigReports ? "partial-invalid-config" : (CompiledBindings.empty() ? "disabled" : "ready"),
            unsigned(Roots.size()), unsigned(Subtypes.size()), unsigned(Nodes.size()), unsigned(CompiledBindings.size()),
            respectAll, checked, ConfigReports,
            GetCurrentProcessId(), GetTickCount());
    }

    bool Compare(double actual, Comparison op, double value)
    {
        switch (op)
        {
        case Comparison::Less: return actual < value;
        case Comparison::LessEqual: return actual <= value;
        case Comparison::Equal: return actual == value;
        case Comparison::GreaterEqual: return actual >= value;
        case Comparison::Greater: return actual > value;
        case Comparison::NotEqual: return actual != value;
        }
        return false;
    }

    struct Context
    {
        HouseClass* Self;
        HouseClass* Enemy;
        std::uint64_t Serial;
        std::map<HouseClass*, std::vector<BuildingTypeClass*>> PrerequisiteViews;
        HouseClass* House(Subject subject) const
        {
            if (subject == Subject::Self) return Self;
            if (subject == Subject::Enemy) return Enemy;
            // The native neutral condition selects the first Civilian Side.
            return HouseClass::FindCivilianSide();
        }
        bool Prerequisites(HouseClass* house, TechnoTypeClass* type)
        {
            auto [it, inserted] = PrerequisiteViews.try_emplace(house);
            auto& view = it->second;
            if (inserted)
            {
                const auto add = [&](BuildingClass* building) {
                    if (building && building->Owner == house && building->IsAlive && building->Health > 0
                        && building->CurrentMission != Mission::Construction && building->CurrentMission != Mission::Selling)
                        PlaceBuildingIdentity::AppendIdentities(building->Type, view);
                };
                for (auto* building : house->Buildings) add(building);
                for (auto* building : HouseExt::Fetch(house)->OwnedLimboDeliveredBuildings)
                    if (std::find(house->Buildings.begin(), house->Buildings.end(), building) == house->Buildings.end()) add(building);
            }
            DynamicVectorClass<BuildingTypeClass*> borrowed;
            borrowed.Items = view.data(); borrowed.Count = borrowed.Capacity = int(view.size()); borrowed.IsAllocated = false;
            // Public semantic entry retains Ares generic/alternative prerequisites.
            return house->AllPrerequisitesAvailable(type, borrowed, borrowed.Count);
        }
    };

    bool Evaluate(int index, Context& context)
    {
        auto& node = Nodes[index];
        if (node.Serial == context.Serial) return node.Result;
        node.Serial = context.Serial;
        bool result = false;
        if (node.Type == Kind::All)
        {
            result = true;
            for (int child : node.Children) if (!Evaluate(child, context)) { result = false; break; }
        }
        else if (node.Type == Kind::Any)
        {
            for (int child : node.Children) if (Evaluate(child, context)) { result = true; break; }
        }
        else if (node.Type == Kind::Not) result = !Evaluate(node.Children.front(), context);
        else if (auto* house = context.House(node.House))
        {
            switch (node.Type)
            {
            case Kind::Count:
            {
                int count = -1;
                if (node.Object->WhatAmI() == AbstractType::BuildingType)
                    count = BuildingTypeExt::GetUpgradesAmount(static_cast<BuildingTypeClass*>(node.Object), house);
                if (count < 0) count = house->CountOwnedAndPresent(node.Object);
                result = Compare(count, node.Compare, node.Value);
                break;
            }
            case Kind::Prerequisite: result = context.Prerequisites(house, node.Object) == (node.Value != 0); break;
            case Kind::Money: result = Compare(house->Available_Money(), node.Compare, node.Value); break;
            case Kind::PowerSurplus: result = Compare(double(house->PowerOutput) - house->PowerDrain, node.Compare, node.Value); break;
            case Kind::LowPower: result = house->HasLowPower() == (node.Value != 0); break;
            case Kind::CaptureRaids: result = AIStrategy::CaptureBases(house) == (node.Value != 0); break;
            case Kind::TechRoute: result = AITechRoutes::Matches(house, node.Route.c_str()); break;
            case Kind::SuperWeapon:
                for (auto* super : house->Supers)
                    if (super && super->Type == node.Super && super->IsPresent)
                    {
                        const int total = super->GetRechargeTime();
                        const double progress = super->IsReady ? 100.0 : (total > 0
                            ? 100.0 * std::clamp(1.0 - double(super->RechargeTimer.GetTimeLeft()) / total, 0.0, 1.0) : 0.0);
                        result = Compare(progress, node.Compare, node.Value);
                        break;
                    }
                break;
            default: break;
            }
        }
        node.Result = result;
        return result;
    }

    // Only called from the native primary-condition dispatch after its native
    // tech check. -1 preserves the native condition; 0/1 replace its result.
    int Condition(AITriggerTypeClass* trigger, HouseClass* self, HouseClass* enemy)
    {
        if (Bindings.empty()) return -1;
        Compile();
        const auto found = CompiledBindings.find(trigger->ID);
        if (found == CompiledBindings.end()) return -1;
        auto& b = found->second;
        const int required = std::max(b.Minimum, b.Respect ? b.RawMinimum : 0);
        const char* reason = nullptr;
        int result = -1;
        if (!b.Valid) { result = 0; reason = "invalid-config"; }
        else if (self->TechLevel < required || (b.Maximum >= 0 && self->TechLevel > b.Maximum))
        { result = 0; reason = "tech-level"; }
        else if (b.Replace)
        {
            Context context {self, enemy, ++EvaluationSerial, {}};
            result = Evaluate(b.Root, context) ? 1 : 0;
            reason = result ? "conditions-pass" : "conditions-fail";
        }
        if (reason && b.Reports++ < 4 && RuntimeReports++ < 128)
            Debug::Log("[AITriggerConditions] revision=1 phase=evaluate trigger=%s house=%d enemy=%d frame=%d result=%d reason=%s house-tech=%d taskforce-tech=%d raw-tech=%d required=%d\n",
                trigger->ID, self->ArrayIndex, enemy ? enemy->ArrayIndex : -1, Unsorted::CurrentFrame, result, reason,
                self->TechLevel, trigger->TechLevel, b.RawMinimum, required);
        return result;
    }
}

void AITriggerConditions::LoadRules(CCINIClass* ini)
{
    constexpr auto respectAll = "AITrigger.RespectTechLevel";
    if (ini->Exists("AI", respectAll))
    {
        if (ini->ReadBool("AI", respectAll, false)) Bindings[""][respectAll] = "YES";
        else Bindings.erase("");
    }
    Registry(ini, "Conditions", Roots);
    Registry(ini, "Subtype", Subtypes);
    constexpr const char* nodeKeys[] {"Type", "Subtype", "House", "Object", "Operator", "Value", "Route"};
    const auto readDefinitions = [&](const auto& registry) {
        for (const auto& [slot, id] : registry)
            if (!id.empty() && id != "<NONE>" && ini->GetSection(id.c_str()))
                for (const auto* key : nodeKeys) Overlay(ini, id.c_str(), Definitions[id], key);
    };
    readDefinitions(Roots); readDefinitions(Subtypes);
    for (auto* section = ini->Sections.First(); section && section->IsValid(); section = section->Next())
    {
        if (!section->Name) continue;
        constexpr const char* keys[] {"Conditions", "RespectTechLevel", "TechLevel.Min", "TechLevel.Max"};
        for (const auto* key : keys)
            if (ini->Exists(section->Name, key)) Overlay(ini, section->Name, Bindings[Key(section->Name)], key);
    }
    Dirty = true;
    Debug::Log("[AITriggerConditions] revision=1 state=%s phase=rules-loaded roots=%u subtypes=%u bindings=%u pid=%lu tick=%lu\n",
        Bindings.empty() ? "disabled" : "pending-validation", unsigned(Roots.size()), unsigned(Subtypes.size()), unsigned(Bindings.size()), GetCurrentProcessId(), GetTickCount());
}

void AITriggerConditions::Clear()
{
    Roots.clear(); Subtypes.clear(); RawLevels.clear(); Definitions.clear(); Bindings.clear();
    Nodes.clear(); Indices.clear(); CompiledBindings.clear(); Dirty = true; EvaluationSerial = 0;
}

namespace
{
    std::vector<std::string> Pack(const std::map<std::string, std::string>& values)
    {
        std::vector<std::string> result;
        for (const auto& [key, value] : values) { result.push_back(key); result.push_back(value); }
        return result;
    }
    std::vector<std::string> Pack(const std::map<std::string, Properties>& values)
    {
        std::vector<std::string> result;
        for (const auto& [id, properties] : values)
            for (const auto& [key, value] : properties)
            { result.push_back(id); result.push_back(key); result.push_back(value); }
        return result;
    }
    bool Unpack(const std::vector<std::string>& values, std::map<std::string, std::string>& result)
    {
        if (values.size() % 2) return false;
        for (std::size_t i = 0; i < values.size(); i += 2) result[values[i]] = values[i + 1];
        return true;
    }
    bool Unpack(const std::vector<std::string>& values, std::map<std::string, Properties>& result)
    {
        if (values.size() % 3) return false;
        for (std::size_t i = 0; i < values.size(); i += 3) result[values[i]][values[i + 1]] = values[i + 2];
        return true;
    }
}

bool AITriggerConditions::SaveGlobals(PhobosStreamWriter& stream)
{
    const auto roots = Pack(Roots), subtypes = Pack(Subtypes), definitions = Pack(Definitions),
        bindings = Pack(Bindings), levels = Pack(RawLevels);
    stream.Process(roots).Process(subtypes).Process(definitions).Process(bindings).Process(levels);
    return stream.Success();
}

bool AITriggerConditions::LoadGlobals(PhobosStreamReader& stream)
{
    Clear();
    std::vector<std::string> roots, subtypes, definitions, bindings, levels;
    stream.Process(roots).Process(subtypes).Process(definitions).Process(bindings).Process(levels);
    return stream.Success() && Unpack(roots, Roots) && Unpack(subtypes, Subtypes)
        && Unpack(definitions, Definitions) && Unpack(bindings, Bindings) && Unpack(levels, RawLevels);
}

// Native field 4 has just been returned by strtok. EBP=AITriggerTypeClass,
// EAX=unmodified token. ADD ESP,8 / TEST EAX,EAX are complete (five bytes).
// Never call strtok here: it would disturb the native parser's global cursor.
DEFINE_HOOK(0x41F717, AITriggerTypeClass_CaptureExplicitTechLevel, 0x5)
{
    const auto* trigger = R->EBP<AITriggerTypeClass*>();
    const auto* text = R->EAX<const char*>();
    if (text) { RawLevels[Key(trigger->ID)] = Key(text); Dirty = true; }
    return 0;
}

// ESI=trigger, EDI=calling House, EBX=current enemy. Native earlier gates and
// TaskForce-derived tech gate ran normally. Full MOV EAX,[ESI+98h] (six bytes).
// Success continues at the native reachability/production/Max chain, not RET.
DEFINE_HOOK(0x41E8F0, AITriggerTypeClass_NamedConditions, 0x6)
{
    const int result = Condition(R->ESI<AITriggerTypeClass*>(), R->EDI<HouseClass*>(), R->EBX<HouseClass*>());
    return result < 0 ? 0 : (result ? 0x41E9EA : 0x41E9E1);
}
