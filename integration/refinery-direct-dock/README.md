# Direct entry to an idle refinery

## Reference and behavior

Native UnitClass::Mission_Harvest return status 2 selects a refinery through the existing FindDock interface. In the actual executable, the far approach branch at 0x73ECDF computes a destination from BuildingType.QueueingCell (1618h/161Ch), while the near branch at 0x73EE51 sends RequestLink (2). A positive response changes MissionStatus to 3 at 0x73EE68; status 3 queues Enter at 0x73EE8A. Thus even an idle refinery can receive a far harvester at its waiting cell first.

The change attempts exactly the same RequestLink before generating a waiting-cell route. It applies only to the selected Refinery/Weeder and only when it has no radio link belonging to another object. RequestLink remains the authority for mutual reservation and House eligibility: the native RadioClass receiver (0x65A820, command 2) checks ownership, existing links and free slots, then completes the counterpart handshake. A rejected request or busy refinery retains the original QueueingCell path. No direct link edits, new dock selectors, forced unloading, accounting changes, per-frame/global scans or save fields.

Successful early reservation enters the existing status-3 Enter/unload path. Custom Ares DockUnloadCell/Facing remain resolved by the normal building radio and unit unload code; no fixed offset or duplicated movement command is added. The pre-existing HarvesterQuickUnloader return hook at 0x73EB2C owns its own path and exits before this hook, unchanged. Manual Enter commands retain their native flow.

## Hook contract

- 0x73ECDF/6 overwrites full LEA ECX,[ESI+9Ch]. EBP is the UnitClass; ESI the selected BuildingClass. Native far-approach selection and path eligibility have already run. This entry is reached without an active destination.
- On success set MissionStatus=3 and EAX=AnswerPositive, then return 0x73EF77, the same continuation as 0x73EE68. It performs native mission timing and preserves the function epilogue, with no outstanding stack arguments or x87 values.
- On rejection or other building kinds return 0 to replay the original instruction once. QueueingCell coordinates and the existing Phobos pathfinding fix at 0x73ED66 remain untouched.
- Inspect complete registered hook/static patch spans in actual prepared Phobos/Ares/Kaleidoscope DLLs, plus Kaleidoscope runtime declarations, before delivery. No public version or private stream layout change.

## Developer validation

Build Release and run built-in artifact/privacy checks. Developer verifies one returning miner at an idle refinery, two simultaneous returning miners, busy/reserved refinery, blocked approach, custom DockUnloadCell and unload facing, teleporter miner, manual return order, and unchanged quick-unloader behavior. No independent regression tests are added.
