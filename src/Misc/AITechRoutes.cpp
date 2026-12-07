#include "AITechRoutes.h"
#include <BuildingTypeClass.h>
#include <BuildingClass.h>
#include <RulesClass.h>
#include <Misc/PlaceBuildingIdentity.h>
#include <CCINIClass.h>
#include <HouseClass.h>
#include <HouseTypeClass.h>
#include <ScenarioClass.h>
#include <Unsorted.h>
#include <Phobos.h>
#include <Ext/BuildingType/Body.h>
#include <Ext/House/Body.h>
#include <Utilities/Debug.h>
#include <Utilities/SavegameDef.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    using TextMap = std::map<std::string, std::string>;
    TextMap Registry, Buildings, CountryRoutes, CountryChances;
    // Exact fixed-point percentages, with up to six fractional decimal places.
    constexpr int PercentUnit = 1000000, TotalChance = 100 * PercentUnit;
    struct Route { std::string ID; std::vector<unsigned char> Allowed; bool Valid = false; };
    struct Choice { std::vector<int> Routes, Ends; bool Valid = false; };
    std::vector<Route> Routes;
    std::vector<Choice> Countries;
    std::map<std::string, int> Indices;
    bool Dirty = true, Configured = false;
    unsigned Revision = 0, Reports = 0;

    std::string Key(std::string_view value)
    {
        const auto begin = value.find_first_not_of(" \t\r\n");
        if (begin == std::string_view::npos) return {};
        const auto end = value.find_last_not_of(" \t\r\n");
        std::string result(value.substr(begin, end - begin + 1));
        for (auto& c : result) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        return result;
    }

    bool Empty(const std::string& value) { return value.empty() || value == "<NONE>"; }

    std::vector<std::string> Split(const std::string& value)
    {
        if (Empty(value)) return {};
        std::vector<std::string> result;
        std::size_t begin = 0;
        for (;;)
        {
            const auto end = value.find(',', begin);
            result.push_back(Key(std::string_view(value).substr(begin,
                end == std::string::npos ? end : end - begin)));
            if (end == std::string::npos) return result;
            begin = end + 1;
        }
    }

    void Overlay(CCINIClass* ini, const char* section, const char* key, TextMap& values, const std::string& id)
    {
        if (!ini->Exists(section, key)) return;
        char buffer[8192] {};
        const int length = ini->ReadString(section, key, "", buffer, sizeof(buffer));
        values[id] = length >= int(sizeof(buffer) - 1) ? "<INVALID-TOO-LONG>" : Key(buffer);
    }

    bool Percent(std::string value, int& result)
    {
        if (!value.empty() && value.back() == '%') value = Key(std::string_view(value).substr(0, value.size() - 1));
        if (value.empty()) return false;
        int whole = 0, fraction = 0, scale = 1;
        bool point = false, digit = false;
        for (const char c : value)
        {
            if (c == '.' && !point) { point = true; continue; }
            if (c < '0' || c > '9') return false;
            digit = true;
            if (!point) { whole = whole * 10 + c - '0'; if (whole > 100) return false; }
            else if (scale < PercentUnit) { fraction = fraction * 10 + c - '0'; scale *= 10; }
            else if (c != '0') return false;
        }
        if (!digit) return false;
        result = whole * PercentUnit + fraction * (PercentUnit / scale);
        return result <= TotalChance;
    }

    void Error(const char* country, const char* reason, const char* route = "none")
    {
        if (Reports++ < 64)
            Debug::Log("[AITechRoutes] revision=3 phase=config state=disabled country=%s route=%s reason=%s pid=%lu tick=%lu\n",
				country, route, reason, GetCurrentProcessId(), GetTickCount());
    }

    void Compile()
    {
        if (!Dirty) return;
        Dirty = false; ++Revision;
        Routes.clear(); Indices.clear(); Countries.assign(HouseTypeClass::Array.Count, {});
        // Placement alternatives share the main route even when CountAsMain=no:
        // this is a production policy, not prerequisite/build-limit identity.
        std::vector<std::vector<int>> forms(BuildingTypeClass::Array.Count);
        for (auto* type : BuildingTypeClass::Array)
        {
            const auto* ext = BuildingTypeExt::TryFetch(type);
            if (!ext || !ext->PlaceBuilding_Extra) continue;
            const auto add = [&](const auto& list) {
                for (auto* form : list) if (form) forms[type->ArrayIndex].push_back(form->ArrayIndex);
            };
            add(ext->PlaceBuilding_OnLand); add(ext->PlaceBuilding_OnWater);
        }
        for (const auto& [slot, id] : Registry)
        {
            if (Empty(id) || Indices.contains(id)) continue;
            Route route; route.ID = id; route.Allowed.assign(forms.size(), 0);
            const auto definition = Buildings.find(id);
            route.Valid = definition != Buildings.end();
			const char* routeReason = route.Valid ? "validated" : "missing-buildings-key";
			std::string invalidObject = "none";
            if (route.Valid)
            {
                std::vector<int> pending;
                for (const auto& name : Split(definition->second))
                {
                    auto* type = BuildingTypeClass::Find(name.c_str());
                    if (!type) { route.Valid = false; routeReason = "unknown-building-type"; invalidObject = name; break; }
                    pending.push_back(type->ArrayIndex);
                }
                while (!pending.empty())
                {
                    const int index = pending.back(); pending.pop_back();
                    if (index < 0 || index >= int(forms.size()) || route.Allowed[index]) continue;
                    route.Allowed[index] = 1;
                    pending.insert(pending.end(), forms[index].begin(), forms[index].end());
                }
            }
			if (Reports++ < 64)
				Debug::Log("[AITechRoutes] revision=3 phase=route state=%s route=%s reason=%s object=%s allowed=%u pid=%lu tick=%lu\n",
					route.Valid ? "ready" : "disabled", id.c_str(), routeReason, invalidObject.c_str(),
					unsigned(std::count(route.Allowed.begin(), route.Allowed.end(), 1)), GetCurrentProcessId(), GetTickCount());
            Indices.emplace(id, int(Routes.size())); Routes.push_back(std::move(route));
        }
        unsigned active = 0;
        for (auto* country : HouseTypeClass::Array)
        {
            const auto id = Key(country->ID);
            const auto names = CountryRoutes.find(id), weights = CountryChances.find(id);
            if (names == CountryRoutes.end() && weights == CountryChances.end()) continue;
            if (names == CountryRoutes.end() || weights == CountryChances.end()
                || Empty(names->second) || Empty(weights->second)) { Error(country->ID, "empty-route-or-chance-list"); continue; }
            const auto list = Split(names->second), chances = Split(weights->second);
            if (list.size() != chances.size()) { Error(country->ID, "list-length-mismatch"); continue; }
            auto& choice = Countries[country->ArrayIndex];
            const char* reason = nullptr;
			const char* invalidRoute = "none";
            int total = 0;
            for (std::size_t i = 0; i < list.size(); ++i)
            {
                const auto route = Indices.find(list[i]); int weight = 0;
				if (route == Indices.end()) { reason = "route-not-registered"; invalidRoute = list[i].c_str(); break; }
				if (!Routes[route->second].Valid) { reason = "route-definition-invalid"; invalidRoute = list[i].c_str(); break; }
                if (!Percent(chances[i], weight) || weight > TotalChance - total) { reason = "invalid-chance-or-sum"; break; }
                total += weight; choice.Routes.push_back(route->second); choice.Ends.push_back(total);
            }
            if (!reason && total != TotalChance) reason = "chance-sum-not-100-percent";
            if (reason) { choice = {}; Error(country->ID, reason, invalidRoute); continue; }
            choice.Valid = true; ++active;
            if (Reports++ < 64)
                Debug::Log("[AITechRoutes] revision=3 phase=config state=ready country=%s routes=%s chances=%s\n",
                    country->ID, names->second.c_str(), weights->second.c_str());
        }
        Debug::Log("[AITechRoutes] revision=3 state=%s routes=%u countries=%u pid=%lu tick=%lu\n",
            active ? "ready" : "disabled", unsigned(Routes.size()), active, GetCurrentProcessId(), GetTickCount());
    }

    const Route* Selected(HouseClass* house)
    {
        if (!Configured || !house || house->IsControlledByHuman()) return nullptr;
        auto* ext = HouseExt::TryFetch(house);
        if (!ext || !ext->AITechRouteResolved || ext->AITechRoute.empty()) return nullptr;
        Compile();
        if (ext->AITechRouteCacheRevision != Revision)
        {
            const auto found = Indices.find(ext->AITechRoute);
            ext->AITechRouteCacheIndex = found == Indices.end() ? -1 : found->second;
            ext->AITechRouteCacheRevision = Revision;
        }
        const int index = ext->AITechRouteCacheIndex;
        return index >= 0 && Routes[index].Valid ? &Routes[index] : nullptr;
    }

    void SaveMap(PhobosStreamWriter& stream, const TextMap& map)
    {
        const std::vector<std::pair<std::string, std::string>> values(map.begin(), map.end());
        stream.Process(values);
    }

    bool LoadMap(PhobosStreamReader& stream, TextMap& map)
    {
        std::vector<std::pair<std::string, std::string>> values; stream.Process(values);
        if (!stream.Success() || values.size() > 65536) return false;
        for (const auto& [id, text] : values)
            if (id.empty() || id.size() > 8192 || text.size() > 8192 || !map.emplace(id, text).second) return false;
        return true;
    }
}

void AITechRoutes::LoadRules(CCINIClass* ini)
{
	// Native section CRC lookup is case-sensitive. Fold internal identities only;
	// resolve every query back to the section's actual spelling in this INI layer.
	std::map<std::string, const char*> sections;
	for (auto* section = ini->Sections.First(); section && section->IsValid(); section = section->Next())
		if (section->Name) sections[Key(section->Name)] = section->Name;
	const auto sectionName = [&](const char* name)
	{
		const auto found = sections.find(Key(name));
		return found == sections.end() ? name : found->second;
	};
	const char* registrySection = sectionName("AITechRoutes");
    char buffer[8192] {};
    for (int i = 0; i < ini->GetKeyCount(registrySection); ++i)
    {
        const auto* key = ini->GetKeyName(registrySection, i);
        const int length = ini->ReadString(registrySection, key, "", buffer, sizeof(buffer));
        Registry[Key(key)] = length >= int(sizeof(buffer) - 1) ? "<INVALID-TOO-LONG>" : Key(buffer);
    }
    for (const auto& [slot, id] : Registry)
        if (!Empty(id)) Overlay(ini, sectionName(id.c_str()), "Buildings", Buildings, id);
    for (auto* country : HouseTypeClass::Array)
    {
        const auto id = Key(country->ID);
        const char* section = sectionName(country->ID);
        Overlay(ini, section, "AI.TechRoutes", CountryRoutes, id);
        Overlay(ini, section, "AI.TechRouteChances", CountryChances, id);
    }
    Configured = !CountryRoutes.empty() || !CountryChances.empty(); Dirty = true; Reports = 0;
    // Resolve after all type data of this rules/map layer, before house AI runs.
    Compile();
}

void AITechRoutes::EnsureSelected(HouseClass* house)
{
    if (!Configured || Phobos::IsLoadingSaveGame || !house || house->IsControlledByHuman()) return;
    auto* ext = HouseExt::TryFetch(house);
    if (!ext || ext->AITechRouteResolved) return;
    Compile();
    ext->AITechRouteResolved = true;
    const int country = house->Type->ArrayIndex;
    if (country < 0 || country >= int(Countries.size()) || !Countries[country].Valid)
	{
		if (Reports++ < 64)
		{
			const auto id = Key(house->Type->ID);
			const bool configured = CountryRoutes.contains(id) || CountryChances.contains(id);
			Debug::Log("[AITechRoutes] revision=3 phase=selection-skipped house=%d country=%s reason=%s frame=%d pid=%lu tick=%lu\n",
				house->ArrayIndex, house->Type->ID, configured ? "invalid-country-policy" : "country-not-configured",
				Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
		}
		return;
	}
    const auto& choice = Countries[country];
    const int roll = ScenarioClass::Instance->Random.RandomRanged(0, TotalChance - 1);
    const auto position = std::upper_bound(choice.Ends.begin(), choice.Ends.end(), roll) - choice.Ends.begin();
    const auto& route = Routes[choice.Routes[position]];
    ext->AITechRoute = route.ID;
    ext->AITechRouteCacheRevision = Revision; ext->AITechRouteCacheIndex = choice.Routes[position];
    Debug::Log("[AITechRoutes] revision=3 phase=selected house=%d country=%s route=%s roll=%d total=%d frame=%d pid=%lu tick=%lu\n",
        house->ArrayIndex, house->Type->ID, route.ID.c_str(), roll, TotalChance, Unsorted::CurrentFrame, GetCurrentProcessId(), GetTickCount());
}

bool AITechRoutes::Allows(HouseClass* house, const BuildingTypeClass* type)
{
    const auto* route = Selected(house);
    return !route || (type && type->ArrayIndex >= 0 && type->ArrayIndex < int(route->Allowed.size()) && route->Allowed[type->ArrayIndex]);
}

bool AITechRoutes::PreservesOwnedPlanningRoot(HouseClass* house, const BuildingTypeClass* type)
{
	if (!house || !type) return false;
	const auto& roots = RulesClass::Instance->BuildConst;
	if (std::find(roots.begin(), roots.end(), type) == roots.end()) return false;
	// Make_Base_Nodes seeds its dependency queue from BuildConst only if that
	// type survives the candidate pass. An existing yard is a planning fact even
	// when the production whitelist deliberately excludes rebuilding more yards.
	// Native construction is allowed here: the original planner also seeds its
	// yard before checking readiness. Selling, limbo or foreign yards are not facts.
	for (auto* building : house->Buildings)
	{
		if (!building || building->Owner != house || !building->IsAlive || building->Health <= 0
			|| building->InLimbo || !building->IsOnMap || building->CurrentMission == Mission::Selling
			|| !PlaceBuildingIdentity::Matches(building->Type, type)) continue;
		if (Reports++ < 64)
			Debug::Log("[AITechRoutes] revision=3 phase=planning-root house=%d type=%s owned-type=%s policy=owned-anchor-only frame=%d pid=%lu tick=%lu\n",
				house->ArrayIndex, type->ID, building->Type->ID, Unsorted::CurrentFrame,
				GetCurrentProcessId(), GetTickCount());
		return true;
	}
	return false;
}

bool AITechRoutes::Matches(HouseClass* house, const char* route)
{
    const auto* selected = Selected(house);
    return selected && !_stricmp(selected->ID.c_str(), route);
}

bool AITechRoutes::Registered(const char* route) { Compile(); return Indices.contains(Key(route)); }

void AITechRoutes::Clear()
{
    Registry.clear(); Buildings.clear(); CountryRoutes.clear(); CountryChances.clear();
    Routes.clear(); Countries.clear(); Indices.clear(); Dirty = true; Configured = false; Reports = 0;
    // Revision must remain monotonic so any surviving load-time house cache expires.
}

bool AITechRoutes::SaveGlobals(PhobosStreamWriter& stream)
{
    SaveMap(stream, Registry); SaveMap(stream, Buildings); SaveMap(stream, CountryRoutes); SaveMap(stream, CountryChances);
    return stream.Success();
}

bool AITechRoutes::LoadGlobals(PhobosStreamReader& stream)
{
    Clear();
    if (!LoadMap(stream, Registry) || !LoadMap(stream, Buildings) || !LoadMap(stream, CountryRoutes) || !LoadMap(stream, CountryChances)) return false;
    Configured = !CountryRoutes.empty() || !CountryChances.empty();
    return true;
}
