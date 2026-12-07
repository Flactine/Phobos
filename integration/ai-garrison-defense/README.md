# AI 驻防联合规划

此模块位于 Phobos。默认关闭，仅影响非战役 AI 和显式绑定驻防方案的建筑。规则读取及地图覆盖、存读档、对象失效均接入现有全局生命周期；公开版本号不变。

## 参考路径与行为变化

- `ra2-decomp/src/foot.cpp`：`Is_Recruitable`（4DA230）、`EnterBattleBunker`（4DFCB0）、`EnterTankBunker`（4DFF40）。沿用本方、无 Team、可招募任务等资格；优先分配附近无目标、无目的地的空闲单位，不抢脚本队员。采用精确目标的 Capture/Enter，避免最近建筑搜索把成员分到另一方案。
- `ra2-decomp/src/building.cpp`：`CanBeOccupiedBy`（457CE0）、`Factory_AI`（4500F0）。步兵最终准入走原生查询；坦克最终准入走 70FB50，包含现有 Phobos 70FB73 扩展。方案 Role 是作者声明的驻军能力，不能由室外主武器推断。
- 原版生产在没有已付费 Factory 时才查询下一类型。本模块只在此处返回缺少的驻军类型；原生 Set/Start/Exit/JustBuilt 处理费用、进度、退出和失败。不生成免费单位、不改 Team/TaskForce、不取消已有付费产品。生产产品在 limbo 中即预约；出口回调为立即完成提供同样的预约。
- 新建前预检方案国家、单位类型、容量和生产/拥有条件；已有未达编成的建筑、付费产品和在途 Core 计入未就绪上限。负防御节点仍由原版展开，在实际类型确定后再次检查；被暂缓节点由原有选择器跳过，保留需求，不卖建筑。
- 使用 House 缓存的敌军兵种预测和近期建筑受袭类别选择方案，以已有完成方案数作平衡。不增加敌军全图扫描或随机数调用。已完成和正在补员的方案保持稳定，不自动撤换合法驻军。

## 多用途与原版防御值（修订 2）

- `Role=AntiInfantry,AntiArmor` 支持用途列表，以位掩码去重（Air=1、Infantry=2、Armor=4）。未知用途仍使整份方案无效；单值方案的评分与原来相同。多值方案累加各用途的需求评分，每份完整方案为所有声明用途各贡献一次覆盖。
- 原版 `ra2-decomp/src/house.cpp` 的 `Get_Anti_*_Defense_Buildings` 和 `AI_Build_Defense` 分别读取类型字段作资格与抽样权重；`building.cpp` 的 `Anti_Air/Anti_Armor/Anti_Infantry` 又用于已有建筑覆盖及基地分区。仅在驻军选择器忽略字段不足以覆盖这些路径。
- 对 Enabled 且非战役、非玩家、非被动国家的受管类型，原版候选与权重均改为按本国合法方案的用途并集取 0/1。保留候选前面的 Ownable、科技等级及后面的原有／虚拟前提检查，不增加新的候选来源，也不调用额外 RNG。方案驻军的可生产性仍由原有准入检查处理。
- 已有受管建筑的三个查询改为读取实际完成方案的用途（各 0/1）；优先使用当前合法完成项目，否则按原顺序匹配完成编成。未就绪、建造／出售／未完成施工或没有完整合法编成时均为 0。不叠加类型的 Anti*Value，也不因多个可匹配方案重复计数。
- 原生 `Calculate_Defense_Values` 会把 value<=0 改为 1，必须对受管类型的零渠道额外跳过热图贡献。否则仅覆盖防空的建筑仍会被算作反装甲、反步兵覆盖。未受管建筑与功能关闭时保留原版钳制。
- 类型用途按 Country/BuildingType 缓存；已有建筑用途按帧、所属方、国家、类型、驻军数量和坦克链接缓存。均不序列化；读档完成后重新编译与计算，读档指针转换阶段不检查未完成的驻军记录。对象失效与场景清理释放派生记录。
- 诊断修订为 2，`phase=plan` 输出用途掩码；汇总增加 `type-values`、`building-values`、`zero-coverage`，只作累计计数，不逐次输出日志。

新增原生入口（仅改各自注明的值）：

| 入口 | ABI 与继续位置 |
| --- | --- |
| 459870/459880/459890 / 6 | ECX=Building，完整 MOV EAX,[ECX+520h]；接管后 EAX=0/1，跳到 origin+0Ch 的 plain RET，原入口 ESP 不变 |
| 507C36/507E26/508016 / 6 | EDI=House、ESI=BuildingType；替换 MOV EAX,[ESI+1524h/1528h/152Ch]，继续 origin+6 的原生 TEST/JLE |
| 5076EF / 7 | EBP=House、EAX=BuildingType、EBX=原生 air/armor/infantry 分类、EDI=权重；仅替换 EDI，再重放 MOV [ESP+A4h],EAX |
| 506D50 / 6 | ECX=House、[ESP+4]=Building、[ESP+8]=value；覆盖 PUSH EBP/MOV EBP,ESP/AND ESP,-8。受管零值在尚未执行序言时跳到 506EE3 的 RET 10h，按原调用约定清理四个参数；其他调用重放原序言 |

实际构建对上述完整覆盖、继续地址和 RET 指令做二进制核对，并检查各已安装扩展的登记范围。源头字段保持原值，避免影响同类型玩家建筑与关闭功能后的原路径。

## 入口与 ABI

复用现有入口，原有分发顺序和重放保持：

| 入口 | 原指令/作用 | 新调用 |
| --- | --- | --- |
| 4F8440 / 5 | 原生 House 更新入口；Ares 同址既有链保留 | 每逻辑帧至多一次 Tick |
| 450319 / 6 | MOV EDX,[ESI+520h]；既有 hook 返回 450332 | 只替换尚未付费的下一移动单位候选 |
| 444113 / 6 | MOV ECX,[ESI+21Ch] | 产品退出前确认预约，保留海军生产修复 |
| 4FEA3C / 12 | MOV EAX,[ESP+10h]; MOV ECX,[EAX]; MOV [EBP+564Ch],ECX | 准入失败返回原生平衡的 4FEA48 尾部 |
| 701900 / 6 | 既有伤害入口 | 只记录 AI 建筑遭受正伤害的兵种类别 |

初版新增 Syringe 入口为 `6EA61D / 6`，完整 `CMP EBP,[ESI+5D4h]`，ESI=Foot、EBP=Team。预约成员直接进入原生 false 尾部 `6EA856`（POP EDI/ESI/EBP; XOR AL,AL; POP EBX; ADD ESP,8; RET 0Ch）；关闭时重放原指令。修订 2 的防御值入口另见上表。实际 DLL 的完整 hook/static patch 覆盖及万花镜 runtime 写入声明需核验，不只比较起点。

万花镜新增只读 `_Kaleidoscope_ConstructionBuildingPending@4`，stdcall，一个 const Techno 指针，返回 unsigned。调用现有 `ConstructionBlocksProduction`，不猜测 Core/PlaceFirst 的 Mission。旧 DLL 缺此导出时保留原生 Mission 判断；完整独特建造交互使用配套新 DLL。在途核心查询和原生 Base::Get_Building（42E820、thiscall Base/int）仅用于已登记需求去重。

## 生命周期、确定性与开销

- 原生 UniqueID 决定项目、预约、生产和轮询顺序；不按指针地址决策，不调用额外 RNG。
- 每帧最多检查 64 个库存对象、更新 8 份预约；只扫描当前缺少的类型，完成一轮后才允许生产。每 House 约 90 帧复核一次，仅遍历己方建筑；建造准入事实按 House/帧缓存。已完成项目不参与库存轮询。生产至少间隔 150 帧，有原生普通订单时与驻军补员轮换，矿车/采矿车订单优先。
- 初始空闲单位仅在建筑周围曼哈顿距离 20 格内寻找，避免抽空远处守军；专用生产单位不受此搜索半径约束。移动与可达性由原版处理；1800 帧没有距离进展则释放预约，仍持有本模块命令的单位转 Guard，项目冷却 300 帧。普通改令优先。生产期间和出口堵塞期间不因超时重复生产。
- 撤销项目不销毁已付费产品，不给正在执行任务的 Team 拆队。目标被摧毁/易主、成员被移除/易主/被其他运输载入时释放预约。指针失效回调只清理记录，不调用宿主对象方法。
- 存档先写普通值和稳定 vector 记录；读档在 vector 元素中登记 swizzle，所有原生对象加载完成后再建立 map 索引。保存方案、预约、待生产关联及生产冷却；库存扫描游标重新计算。仅保证同 DLL 的存读档。
- `AI.GarrisonDefense.Diagnostics=yes` 记录配置 pending/ready、限量事件和每 300 帧汇总；`work-us` 为已覆盖调度入口的累计时间（含其中调用的宿主方法），不代表全游戏耗时。无诊断时不读取性能时钟。

## 构建与游戏验证

构建两个配套 DLL，保留构建内置检查和实际产物隐私检查；不新增独立回归测试。开发者在游戏中验证：按国家选方案、Units/Counts 混编、已有空闲优先/付费补员、防空/地面威胁切换、新建上限、坦克进驻、占用/不可达/摧毁/易主、独特建造与多态、存读档。非法方案只报原因并不生成单位。

## Plan section lookup correction

Plan IDs are normalized only for internal maps. LoadRules resolves each ID back
to the actual INI section spelling before Exists/ReadString: native section CRC
lookup is case-sensitive. This preserves mixed-case plan names and map overlays
without requiring INI changes or per-frame section scans.

## Revision 3: reservation outcome trace

The existing Diagnostics switch now arms `[AIGarrisonTrace] revision=2` at rules
loading, with a fresh segment at load-game. No new hook, static patch or gameplay
rule is introduced. Original gate order, call count and command order are kept.
Native references are Foot::EnterTankBunker (4DFF40) for destination/radio/Enter,
70FB50 for tank admission, and Mission::QueueMission (5B35E0) for task queuing.
The local header declares a bool QueueMission result, but the native reference
has void semantics: the trace deliberately records task fields instead of EAX.
Radio responses are recorded from the original call, without a second query.

A shared task ID (or the legacy diagnostic serial with the registry disabled)
plus native unit/building IDs ties
reserve/wait, command before/after and ending records together. Snapshot reads
occur only on normal update/reserve paths. Waiting rows are emitted on reason
changes or a 300-frame heartbeat. No extra Ready, CanEnter, HasAnyLink, path,
weapon or RNG queries run for diagnostics. Commands remain the original three
calls, regardless of diagnostic settings.

Normal releases retain the existing short-circuit predicate order and report
arrived, nonliving unit/target, inactive owner, ownership change, Team/transport
assignment, changed destination/mission or no-progress timeout. Invalidation
records use only the last cached POD and report which tracked pointer was
removed. No host dereference, allocation or ordinary logging is added to that
callback. Existing Released excludes invalidation, so separate invalid-* counts
must be consulted when reconciling reservations.

A fixed 192-event ring reserves its last 64 slots for terminal events. Lifetime
caps are 256 stage and 128 terminal records; reason totals continue after the
caps. Tick flushes at most two rows per logical frame. Snapshot-frame, event-frame
and flush frame distinguish cached invalidation state from current state.
Remaining rows can be lost at scene clear. A missing post-call record never
proves a native crash; use the identity, invalidation and quota evidence.

Order diagnostic caches are not serialized. The shared task stage additionally
saves pending/order IDs and transfers their producer/unit/target-slot claims;
Assisted admission can reject conflicting managed requests. Native qualification,
production, missions and original timeout rules remain in this module. See
`../ai-task-reservations/README.md` for mode boundaries and release behavior.
The complete current build uses layout 0x10000000,
so deployment over an older game DLL requires a new game. Build Release,
retain privacy checks and compare declared hook/patch spans with the installed
baseline; verify actual installed hash. Developer game validation covers idle
stock, paid limbo products, tank bunker/infantry entry, command override, Team or
transport reassignment, target loss, unit loss and same-build load-game. No
independent regression suite is added.
