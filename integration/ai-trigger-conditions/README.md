# Named AI trigger conditions

## Configuration and compatibility

The existing 18-field AITriggerTypes entry remains in aimd. Rules (and map rules overlays) bind an extension by the same trigger ID. Conditions explicitly replaces only the native primary predicate, not the enable/owner/side/difficulty, base-defense, TaskForce tech, reachability, Can_Create_Team, Max, scheduling, weight or feedback paths. An absent Conditions key preserves the native predicate; Conditions=<none> explicitly restores it. An empty/unknown Conditions value is invalid, not an unconditional predicate.

Conditions registers entry predicates; Subtype registers predicates which groups may reference through Subtype=. A child may itself be All, Any or Not. An ID can be registered in both lists. Definitions and trigger options overlay per present key, with the same registry key replacing its earlier registration. Missing overlay keys inherit earlier rules values. Configuration is case-insensitive. Bindings are recognized only for IDs registered in AITriggerTypes; an unrelated section's Conditions key is not an AI trigger.

Only explicit RespectTechLevel=yes activates the discarded fourth aimd field. TechLevel.Min/Max are independent, optional additional House TechLevel bounds. The native TaskForce-derived gate always remains. Values compare the calling House's game tech level, not the presence of a technology building; use Count or Prerequisite for the latter. The public Recloud5 version is unchanged. The private save layout revision is advanced to reject older layouts. A dedicated framed global block saves canonical rules, registry overlays, bindings and captured numeric fields; compiled type pointers and memoization are rebuilt after loading.

## Predicate semantics

- All/Any: Subtype is a nonempty comma-separated list registered in Subtype. Not accepts exactly one child. Graphs must be acyclic, with at most 128 nested edges. Validate every branch before evaluating any branch, so Not cannot turn an invalid reference into success.
- Count: Object is an existing infantry, unit, aircraft or building type, House=Self/Enemy/Neutral (default Self), Operator=<,<=,==,>=,>,!= (default >=), Value is a required nonnegative integer. Use native CountOwnedAndPresent and the existing Phobos GetUpgradesAmount for building upgrades, matching the existing AITrigger hooks. It does not introduce AI.RecruitAs or new deployment equivalence counting.
- Prerequisite: Object is a product type whose prerequisites are checked, not the prerequisite itself. Value=yes/no defaults yes. Pass the House's surviving, non-selling, non-construction building types and separately owned LimboDelivered buildings, including existing PlaceBuilding identities, to the public AllPrerequisitesAvailable entry. This retains Ares generic/alternative prerequisites. It checks prerequisites only, not money, build limit, owner availability or a working factory.
- Money: Available_Money (cash plus spendable resource storage), numeric Value and Operator.
- PowerSurplus: PowerOutput-PowerDrain, numeric Value and Operator. LowPower: the native HasLowPower helper, Value=yes/no (default yes).
- SuperWeapon: Object is a specific SuperWeaponType ID, not its Type= enum. It must be present in the selected House. Value is a required percentage 0..100; Operator defaults >=. Use IsReady or the native recharge timer/GetRechargeTime, as existing Phobos percentage rendering does. This is charge progress, not CanFire, targeting legality or power availability. Missing House/super is false even when comparing with zero.

Enemy is the current TargetHouse passed by native ConditionMet. All leaves in a group use the same House context. Neutral uses the existing FindCivilianSide helper, matching the native first Civilian Side selection; it does not sum passive countries. Native restrictions before the primary dispatch, including offensive triggers when no enemy exists, continue to apply.

## Verified native boundaries

- Native 41F717..41F71C: ADD ESP,8 / TEST EAX,EAX, five bytes. EAX is the fourth unmodified strtok token; EBP is the AITriggerType object. Copy the token without invoking strtok or altering the parser cursor. The native instruction at 41F728 clears B0h and later computes TaskForce requirements; leave it intact.
- Native 41E8F0..41E8F6: MOV EAX,[ESI+98h], six bytes. ESI=trigger, EDI=calling House, EBX=current enemy. The native tech gate at 41E8D7..41E8ED and all earlier qualification ran. No bound extension returns 0 to replay. An explicit predicate's failure goes to the native false epilogue 41E9E1 (four pops/RET 0Ch); success goes to 41E9EA and retains reachability, production and team limits. No synthetic AITrigger is constructed, no native object is temporarily mutated, and no final-success return bypass is used.

The local YRpp AITrigger condition enum's 0/1 labels disagree with verified native dispatch. Named House subjects do not use those misleading labels. Existing Phobos Side/upgrade and reachability hooks remain at their original boundaries. Check the actual prepared binaries' complete registered spans against both new intervals before delivery; the pre-existing whole-Phobos overlaps are not relaxed or changed.

## Cost and diagnostics

Read/overlay configuration only during rules loading. Compile and bind once after native trigger/type definitions are available, with rebuilds after a real rules reload or load-game. Evaluation happens at the existing native AI scheduling point, with All/Any short circuit and per-invocation shared-node memoization. There is no per-frame map scan or cross-House result cache. Build a borrowed prerequisite type vector only when needed and reuse it inside that invocation; ownership remains with the STL vector, never the game allocator.

Phobos debug.log prefixes diagnostics with [AITriggerConditions], revision=1, process/tick readiness, then the first configuration errors (64) and bounded predicate results (four per binding, 128 overall). The result reports are predicate/tech eligibility, not proof of weighted selection or team creation. Rules-loaded state is explicitly pending-validation until compilation; old native gates can prevent reaching this stage. Save/load persists only configuration, never pointers, memoization or diagnostic quotas.

Build and run built-in artifact/privacy checks. Game validation is manual: unchanged old trigger; supplied spy trigger at low/high House tech; Self Count and upgrade; nested All/Any/Not; missing enemy; money/power/super charge; virtual prerequisite; invalid/cyclic references including below Not; map override; same-DLL save/load. No independent regression suite is added.
