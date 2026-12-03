#pragma once

class CCINIClass;
class TeamClass;
class PhobosStreamReader;
class PhobosStreamWriter;

class AITriggerScheduler final
{
public:
    static void LoadRules(CCINIClass* ini);
    static void Clear();
    static bool LoadGlobals(PhobosStreamReader& stream);
    static bool SaveGlobals(PhobosStreamWriter& stream);
    static void Created(TeamClass* team);
    // true: cancellation is still draining members; skip recruitment/script AI.
    static bool Update(TeamClass* team);
};
