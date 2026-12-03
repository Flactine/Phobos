# 建造范围填色移植

来源为 IronShock 的 [Phobos-Global-Crisis](https://github.com/IronShock/Phobos-Global-Crisis)。核对 main 的 `e321564c0bc68c16c6079c21b7c238ef3fda9e5a`，功能主体位于 `src/Ext/BuildingType/Hooks.cpp`；引入提交为 `2fe688bdf5317b986a9639b2afc36654918fd7da`，性能改进为 `40052229e48e68a80808ab736f37293b30a6ee86`。沿用 GPL-3.0，保留原作者归属。

## 语义与入口

- 沿用原生 `DisplayClass::PassesProximityCheck`、`BuildingTypeClass::CanPlaceHere` 和 `CellClass::CanThisExistHere`，不自行拼装可建造资格。黄为实际范围，绿为合法候选地基覆盖，红为单格判定失败；颜色折叠与刷新参数与上游相同。
- 用户选择本分支默认关闭 `BuildRange.Fill`；其他默认值沿用上游。配置在 RulesExt 读取和保存。规则重读、存档加载和场景清理均撤销派生缓存，缓存本身不写入存档。
- 复用既有 `6D528A/6` 放置绘制回调，在可选 Building 预览对象判断之前绘制，支持只有 CurrentBuildingType 和 CurrentBuildingOwnerArrayIndex 的原生路径。原始六字节 `8B 0D 90 09 88 00` 为完整 MOV 指令；不增加或改写钩子覆盖区间，既有预览和 DrawAdjacentBoundary 流程保持。
- 用 PreviewScope 保存/恢复 Hooks.Placing 的 ProximityTemp 全部字段和 BaseNormalCells。范围预览的任意位置查询不应替换实际鼠标放置上下文。
- 按当前所属方和实际目标类型查询 ConstructionPlacement 策略，适配阵营/建筑无限放置以及提供者 Adjacent。范围边界包含己方/允许盟友的建筑及现有 ExtraBaseNormal 索引，再由原生查询决定是否入选；移除上游 Adjacent 的30格硬截断。不因范围填色修改原生规则。

## 精简与修正

- 上游 `WORD Lut[4][65536]` 占524288字节，其中第0组没有使用。按相同 RGB565 整数混色公式分解成3种颜色的32个红、64个绿、32个蓝通道，共768字节；仍保留上游的舍入与低不透明度可见性处理。32bpp分支保留原式及高字节。
- 填色最终是直接处理像素，不调用矩形引擎混色器，因此移除多余的跨度向量与哈希矩形纵向合并，直接缓存不相交的逐行色段。保留投影、色段和轮廓缓存，以及按格子快照检测变动、候选地基脏标记和覆盖计数。候选地基的3×3邻域即使位于着色范围外也记录快照，保证附近岸边等变化可以触发重新判定，但不把这些跟踪格额外着色。
- 移除每个候选地基临时分配的格子向量，直接遍历已有稳定地基数组。基地签名仅检查己方和允许盟友的房屋建筑列表与现有额外范围单位索引，不扫敌方建筑或地图；每个刷新间隔检查一次，保证移动范围提供者和建造阶段变化能够更新。
- 上游 Fogged/HasFogged 缓冲只写不读，无法实现其文字描述的迷雾遮蔽。移除死缓冲，使用原生 IsShrouded（487950最终调用586360）遮蔽黑幕输出，同时纳入格子快照比较；可见性或高度改变时使投影缓存失效，避免旧像素残留。修订3移除额外的 Foggedness==-1 条件：Foggedness 是绘制边缘帧，不能代替原生放置的黑幕判定，否则会少画引擎仍允许放置的格子。不改变地图可见性或实际放置资格。
- 本分支没有上游 ZoomManager，使用现有原生 Tactical/DSurface 投影和视口缓存，不引入另一套缩放模块。
- 所有范围仅计算视口及原生地形高度范围反投影得到的窗口，并与基地范围边界相交；窗口外保留完整地基与岸边依赖边距，覆盖可能影响可见格的候选。使用 TacticalClass 原生投影公式、MapClass::MaxLevel、LevelHeight 和 BridgeHeight。滚动视口后更新，不扫描整张地图。

## 验证边界

填色修订3在启动日志标记 visibility=native-shroud；cursor 记录原版当前范围结果、对应缓存格的范围/合法覆盖计数/显示类型及引擎黑幕与 Foggedness 状态，限32条、间隔至少500ms、同类型同落点不重复，且不额外调用放置查询。用于区分范围计算、可见性裁切和绘制问题；native-adjacent 不是完整的地形/占用可放置结果。

范围诊断 revision=3：启动阶段在 debug.log 标记 ready；provider-input 复用填色边界现有建筑遍历，限64条，记录所属方 SideIndex、有效策略、建筑实际 Adjacent/BaseNormal；provider-decision 记录普通鼠标查询的反转判定及首个放行者（或 no-provider/unlimited/native-path-result-pending），限192条且间隔至少250ms。填色探针通过 PreviewScope 深度排除，不消耗鼠标诊断预算。该诊断不改变资格和放置结果；provider-decision 是提供者分支的结果，不表示整个放置事务成功。缺少上述数据时不能仅凭配置文本认定 BaseNormal 越过了 Adjacent=-1。

AdjacentProvider 开启时，建筑自身 Adjacent=-1 不提供范围。实际放置的 ConstructionProviderProximity 已按 Adjacent+1<=0 排除；填色的工作边界也执行同一条件，避免为禁用提供者生成无用计算区域。非反转模式、额外范围单位和无限放置沿用原规则。

当前实际放置形态的有效 `Construction.UnlimitedPlacement` 为 yes 时，在派生范围生成前直接跳过 BuildRange.Fill 的填色与轮廓，并撤销旧缓存及未完成任务。使用既有 ConstructionPlacement::Policy 查询，保留建筑显式 yes/no 覆盖 Side 的优先级；PlaceBuilding.Extra 按 CurrentBuildingType 的实际形态判断。恢复有限放置后重新生成范围。原生放置网格、放置资格与其他预览不变；不修改全局 BuildRange.Fill 配置、不增加钩子或扫描。

构建实际 Phobos.dll，检查产物隐私及既有钩子登记，记录相对移植前同配置 Release DLL 的文件大小和 PE 数据段变化。源码对照不等于游戏实测，不编写独立回归测试。开发者需在新对局验证陆地/水上、移动阻挡、大/自定义地基、盟友及 ExtraBaseNormal、迷雾更新、反转 Adjacent、建筑覆盖无限放置和滚动视口。

初始化日志为 `[BuildRange] revision=2 state=ready/disabled`，带 PID/tick 和实际 opacity/refresh；派生范围重建与绘制失败日志限频。无同次运行的游戏记录时不宣称视觉效果已经验证。

## 多形态与首次计算（本分支修正）

- 缓存身份使用主体、所属方、当前方向选择出的陆地/水面类型及各自地基；不再用主体的地基检查水面，也不因鼠标从陆地滑到水面而重建相同形态组合。
- 距离查询分别调用两种形态的原生 PassesProximityCheck，取交集；完整候选以相同鼠标中心对齐各自地基，按该中心地形选择对应形态验证 CanPlaceHere。单格红色检查也使用该格地形对应形态。重复类型仅计算一次；未配置列表继承主体，沿用 GetAnotherPlacingType 的资格过滤。
- 地基中心偏移使用 DisplayClass::FoundationBoundsSize（4A94F0）和 SetActiveFoundation（4A8BF0）的整数居中规则，不改动实际鼠标地基。候选记录类型、地基和中心格依赖，地格变化后重验同一规则。
- 初次计算改为地格快照、距离区域、完整候选、汇总四阶段，主线程每次绘制按约2ms预算推进，在原生查询之间让出控制。一个原生查询和最后的轮廓整理不可中途打断，故该预算不承诺严格的单帧耗时上限。只在完整结果就绪后绘制，避免把未验证格误标绿色；实际建造操作不等待该任务。
- 每种类型的单格阻挡结果在构建阶段缓存复用；候选依赖格去重。无有效放置预览时撤销未完成任务，规则重读、加载、场景清理继续清空派生缓存。
- 完成日志限频记录 revision=2、类型、形态数、候选数、elapsed-ms、slices、max-slice-us、PID/tick；elapsed-ms 包含分帧等待时间，不是CPU自耗时。当前尚无本轮游戏性能数据，不据编译结果承诺提升比例。

## DeploysInto 形态统一

车辆的部署光标、实际空间检查、失败清场、部署朝向、Building 构造参数及等待部署的预览统一通过 UnitExt::GetDeployBuildingType。按主体的原生 DeployFacing 换算方向索引、车辆当前格的 LandType 选择列表，避免车辆转身时反复切换形态；不修改共享 UnitType::DeploysInto，不将本地鼠标方向引入同步逻辑。未开启 Extra 时仍选择原类型。

复用现有 73946C/6 空间检查、73FEC1/6 部署光标和 6D504C/6 等待预览入口；新增三处仅替换原生重读 DeploysInto 的 MOV：

| 入口/覆盖 | 原生指令 | 参数与返回 |
| --- | --- | --- |
| 73952F/6 | MOV ECX,[ECX+404h] | EBP=Unit；ECX=形态，返回739535；保留已压入的owner及后续位置参数 |
| 7395C0/6 | MOV ECX,[EAX+404h] | EBP=Unit；ECX=形态，返回7395C6调用原生DeployFacing getter |
| 7396BA/6 | MOV EDX,[ECX+404h] | EBP=Unit；EDX=形态，返回7396C0；EAX仍是原生分配的Building内存 |

73946C 的非 Extended 分支只在形态改变时替代空间检查，使用所选类型尺寸计算同一个原生左上角，并保持原生 CanCreateHere 的空owner参数、车辆占用移除/恢复、原有失败与成功分支。Extended 分支仍沿用 CheckBuildingFoundation 和清场等待。原有7396AD的原始所属方传递及7396D2的部署效果转移均保留。三处新钩子的完整指令长度、寄存器、栈及续点已对照原版gamemd.exe。

由开发者验证：普通/大范围船坞首次选取与滚动画面；同一主体陆地/水上形态不同Adjacent或不同Foundation；水面部署及失败重试；ExtendedBuildingPlacing开/关；转向、多人、AI、同版本存读档。
