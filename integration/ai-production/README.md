# AI 生产与建筑放置

## 自适应建造第一版

新增可选 `[AI] AI.BuildingPlanner=no`（默认关闭）、`AI.BuildingPlanner.Compact=yes`、
`AI.BuildingPlanner.SearchBudget=128`（16–512）和 `AI.BuildingPlanner.RetryDelay=300`
（30–3600帧）。依据2026-12-02提供的《尤里的复仇 AI 建造逻辑深度报告》核对原版，
参考固定源码：[house.cpp](https://github.com/gibbo101/ra2-decomp/blob/df54b6a051f5383dd899d08971fa76ae402cf65c/src/house.cpp)、
[base.cpp](https://github.com/gibbo101/ra2-decomp/blob/df54b6a051f5383dd899d08971fa76ae402cf65c/src/base.cpp)。
报告中的设计建议与事实分开处理；未把整份报告当成必须实施的功能清单。

适用范围为非人类、非战役，且命中过原生Make_Base_Nodes完成标记的所属方；
因此未经过生成器的固定基地计划保持原样。复用4FE401/4FE493的现有共享选单，
只在空闲建筑目标槽内评分已有需求，不重建整张计划、不抢正在付款或交付的对象。
配套Telescope的只读`Kaleidoscope_ConstructionNodeReserved(owner,type,cell)`查询，
在原资格检查可能清空节点坐标之前跳过在途核心的精确预留。核心自身的类型查找也
跳过其他交付的预留，不限制同类型不同需求的并行数量；旧DLL没有查询时保留旧流程。
沿用原有CanPickNode的Is_Built、重建许可、LimboBuild、AIForbidConYard及防御占位处理。
补电／首经济／首兵营／首车厂／首雷达／首科技依次优先，其余按原相对顺序。
角色取自原Build*集合和发电属性，不按单位ID猜测。实际前置走505360宿主接口，
输入真实所属方建筑类型、虚拟建筑和多态身份；Telescope现有Prerequisites视图继续
排除未完成施工。FindFactory保留宿主生产者资格。4FEA3C还复查原生展开后的防御标记。

候选沿用586780区域检查、CanCreateHere、原中心高差小于3及50B760己方基地邻近检查。
不把它们替换成自制“可建”布尔值。不改全局AIBaseSpacing，紧凑阶段仅缩小额外查询的
通用间距，保留ProtectWithWall/WantsExtraSpace。每个锚点按原间距、折半、零间距尝试，
锚点取原生Base.Cells_24、己方建筑及基地中心；再查中心32格内空隙。按每House/帧共享
预算分批推进，1024次检查后可暂缓并在之后继续游标，不以预算耗尽宣称全图不存在落点。
基地数量、边界数量或中心改变后清除派生查询；已知临时阻塞点到期再查。生产建筑外围
使用4834A0 IsClearToMove，忽略移动单位，只保留通行面的几何余量和Bib；不猜测统一的
实际工厂出口，不将此启发式宣称为完整寻路。海军、升级、墙、覆盖物、PlaceAnywhere、
LimboBuild、CloakGenerator保留专属原落点。

原生506AAD失败出口增加7字节MOV/MOV入口，EBP+8为结果地址、EBP+0Ch为类型，
ESP+1Ch为House。找到额外候选后只补ESI、EDX及ESP+24h地格，转506ABE，让原生写回
结果并释放两份局部向量。没有接管其分配器或重入整个选址器。Core的既有四次选址重试
也可收到不同候选；车辆／飞行／空投的可达与恢复仍由Telescope的交付适配器决定。

4FE841完整CALL改用真实类型列表修正高级电厂前置的实例／类型混用，仅新策略生效。
4FE893覆盖完整MOV/MOV十字节：在局部类型向量清理完成后防止重复插入同一未完成电厂；
保留原阵营电厂选型。已暂缓的高级电厂按原分支回退常规电厂。等待中的耗电需求保留节点。
445249覆盖Session读取MOV六字节，原FailedToPlaceNode已经计数，不再重复增加；新策略
超过阈值时保留节点、返回原生失败清理。4454F0永久失败入口同样改为暂缓，普通与防御
退款仍走原Factory::Abandon；不手工加钱、不删除已落地施工、不改变产品所有权。
额外搜索Pending返回原生Busy，不计为放置失败，不移除需求。关闭策略保留已有旧分支。

同DLL存档保存配置、类型暂缓截止帧与空间快照；搜索游标和预算是无对象指针的派生状态，
读档重建，不序列化原生节点地址。逻辑只使用模拟帧和确定的向量顺序，不依赖本机视野、
鼠标、墙钟或非同步随机数。不新增按帧全图扫描、生产并行数量或为腾地自动出售行为。
存档头另加私有布局偏移0x02000000，并在现有GetFileInfo读取入口对称扣除，使旧布局
按原存档版本检查拒绝；公开Recloud5和SAVEGAME_ID的版本表达式均不改动。
原筹款与战役脚本不在本次策略重写范围。诊断使用 `[AIPlanner] revision=1`、PID/tick/frame，
配置在启动记录，实际事件最多192条；由开发者用新对局验证，依项目约定不增加独立回归套件。

重写来源：`wenrui1245/Phobos-Recloud` 提交
`c8d30b555111e21428e37873a65020857b36c420`（原 ai-building-placement 分支）。
保留飞机泊位检查、建筑放置失败降级、兜底落点搜索三项。公开版本仍为 Recloud5。

## 飞机泊位

`[AI]AI.AircraftDockGate=yes` 默认开启，仅影响 AI 的 AirportBound 飞机；
Dock 列表为空时保留原行为。容量按机型 Dock 中实际存在、已完成且未出售的
己方建筑 NumberOfDocks 计算，沿用精确类型匹配，不放宽原版停靠资格。
需求包含在场己方飞机（含外出飞机）、各唯一工厂的在建产品和等待队列；
临时空袭及借用飞机不按基地常驻飞机预留泊位。通过有容量的二分匹配重新分配
多机场兼容机型，避免 Dock 列表重叠时重复占额。已存在的生产订单不由此查询取消。

原生候选筛选 `4FF41A` 使用完整6字节 MOV，失败转 `4FF489` 下一机型；
沿用 EDI=house、ESI=type index。不保留原提交错误的5字节截断。
复用现有 `450319` 工厂分发入口复查开工容量，包含并行工厂先后接单的预留变化。
本查询不创建飞机、不修改生产对象、不读本机玩家状态或随机数。

## 建筑失败处理

`[AI]AI.BuildingPlacementFailureLimit=8` 表示节点累计失败超过8次后移除；
0或负数关闭新增处理，原生 MaximumBuildingPlacementFailures 继续生效。
搜索失败时在 KickOutUnit 内用当前确切节点调用 BaseClass::FailedToPlaceNode；
Busy 的 FlushForPlacement==1 已由原生增加 Attempts，不重复增加。
在共享放置入口复查确切节点的上限，超过后走原生节点清理。
修订4补上永久失败入口4454F0：普通建筑永久失败时保留已付费产品，增加确切
节点的次数并清空待重搜坐标，返回原生Busy等待；超过上限后用RemoveItem
移除确切节点，再走原生失败订单清理。不会每次失败都重新购买同一订单。
升级、墙和覆盖物保留专属原路径；已落地施工不计入失败。候选落点在4451F8
复查CellStruct::Empty及可用地图区域，防止无效(0,0)绕过原生CoordStruct空值
分支而直接尝试Unlimbo。无效落点先尝试有界兜底搜索，再进入同一计数流程。
不得在 KickOutUnit 返回后按产品类型重查节点：原节点可能已经被删除，
此时查到的是下一座同类型建筑，例如第二座矿场。
产品已经 Unlimbo 的 Busy 是万花镜施工等待，直接交回宿主，不弃单、不删除工厂。
结束失败订单沿用原生 AbandonProduction/虚析构清理路径。

`4501FF` 完整覆盖 MOV/MOV/间接CALL共7字节；`4501CB` 完整MOV共5字节。
不沿用原提交小于Syringe最小覆盖的2字节声明。以上均不绕过其他来源的对象销毁流程。

## 建筑兜底搜索

`[AI]AI.PlacementFallbackSearch=yes` 默认开启，
`AI.PlacementFallbackSearchRadius=10`，半径限制1–32格。
仅在原生 AI 建筑搜索失败时，以基地中心按固定顺序搜索；无额外全图遍历。
先保留原间距，失败后零间距重试，海军和建筑升级保留原路径。
接受判定复用原生 `586780` 的地基外扩检查、CanCreateHere、原高度差条件与
`50B760` 的 IsBaseSpacer（thiscall，RET8）。原提交误用 `50B750` 的提前RET，
会破坏调用方栈，不能继续使用。

空落点入口 `445614` 完整覆盖10字节 MOV/MOV；重搜失败入口改为 `44501E`
的完整MOV/TEST共7字节，保留后面的原生相对JE而不复制它。
成功写回原生 ESP+2C 的完整 CoordStruct 后返回 `445151`，由原生重载节点、
写入节点坐标并执行 FlushForPlacement/Unlimbo。原提交的 `445150` 位于上一条
指令中间，不能用作返回地址。

## 构建与验证边界

规则读取、同DLL存读档包含四个配置字段。debug.log 的 AIProduction revision=3
标记配置和最多256条实际放置事件，区分搜索、地基、清场、放置成功与工厂返回。
编译后核对新钩子完整指令范围、现有 Phobos、Ares、
万花镜登记冲突及实际DLL隐私；游戏验证由开发者完成，不新增独立回归测试。
源码已确认原提交的指令截断、栈不平衡和无效返回地址；没有本次崩溃转储，
不能把它们当作所有历史闪退的唯一原因。

## 虚拟建筑与中途解锁

原生 GenerateAIBuildList（5054B0–505F72）按可规划建筑的前提排序，再交给
Ares 处理 AIBuildCounts、额外数量和防御节点。这里查询的是计划类型列表，
不是 House 的实际拥有数量；AIBuildThis=no 的虚拟建筑不会自然进入该列表。

在四个计划检查 CALL（5058E0、507C4C、507E3C、50802C）补上本方仍存活的
OwnedLimboDeliveredBuildings 类型，再调用原有505360接口，保留 Ares 的
通用前提与可选前提语义。调用约定为 ECX=house、三个栈参数、RET 0Ch；
不覆盖 Ares 的函数入口。人类和没有虚拟建筑的查询保留原路径。

虚拟建筑授予仅设置待更新标记。原生 AI_Building 进入下次空闲选单阶段后，
临时保存当前 BaseNodes，调用同一个原生生成器，再恢复已有节点，插入新解锁
类型的节点（位于停止标记之前）。数量、排序和随机规则由安装的原版/Ares
生成器决定，不新增一套科技优先级；同步随机数正常推进。已经拥有的数量扣除，
此前计划过或放弃过的类型不重新添加，已有节点坐标、状态、次数及生产订单保留。
临时原生节点缓冲由游戏分配器释放，不能交给 DLL 容器析构释放。

仅处理曾使用原生生成器的 AI 基地；没有调用生成器的地图/战役脚本计划不自动
扩充。更新标记及已规划类型进入同 DLL 存档。没有虚拟授予事件时不重生成计划，
不增加每帧全图扫描。日志区分 virtual-plan-prerequisite、virtual-plan-added、
virtual-plan-refreshed。

双产线的节点挑选同时保留42EB65/42EB8E中的 AI.BasePlan.Rebuild、LimboBuild
和禁止重建建造场条件，避免虚拟已完成节点因没有实体地图格而反复被选中。

多态主体订单：505576候选入口保留原生AIBuildThis判定，跳过已有有效主体关联
的隐藏替代形态（TechLevel<0，存在TechLevel>=0且AIBuildThis=yes的祖先主体）。
关联沿用PlaceBuilding.CountAsMain；不按ID后缀猜测，不屏蔽无主体关联的AI专用
隐藏建筑，不影响手工地图基地节点。配置作者须实际填写OnLand/OnWater关联。
