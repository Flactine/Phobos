#pragma once

class CCINIClass;
class PhobosStreamReader;
class PhobosStreamWriter;

// Rules-owned, named predicate graphs. No engine objects or process pointers
// are persisted; native AI scheduling and team creation retain ownership.
class AITriggerConditions final
{
public:
    static void LoadRules(CCINIClass* ini);
    static void Clear();
    static bool LoadGlobals(PhobosStreamReader& stream);
    static bool SaveGlobals(PhobosStreamWriter& stream);
};
