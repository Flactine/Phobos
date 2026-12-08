#pragma once

class TeamClass;
class FootClass;
class TechnoClass;
class CCINIClass;
class PhobosStreamReader;
class PhobosStreamWriter;
class AbstractClass;

// Opt-in, incremental combat review. Existing scripts retain target ownership
// and completion semantics. Scratch work is derived and discarded on load.
class AIRetarget final
{
public:
    static void LoadRules(CCINIClass* ini);
    static void Clear();
    static bool LoadGlobals(PhobosStreamReader& stream);
    static bool SaveGlobals(PhobosStreamWriter& stream);
    static void PointerGotInvalid(void* object, bool removed);
    static void Forget(TeamClass* team);
    static bool Update(TeamClass* team); // true: hold this attack action, not its script line
    static double DamagePerFrame(TechnoClass* firer, TechnoClass* target);
    static bool AllowOrders(TeamClass* team, FootClass* member);
    static void RedirectSupport(TeamClass* team, AbstractClass* target);
    static bool TakeSupportOrderBudget();
};
