# AI 生产与建筑放置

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
永久失败调用原生 BaseClass::FailedToPlaceNode；Busy 的 FlushForPlacement==1
已由原生增加 Attempts，只观察而不重复增加。节点按产品 ArrayIndex 解析，
使用 DynamicVector 的按索引删除接口，不直接改写 Count。
产品已经 Unlimbo 的 Busy 是万花镜施工等待，直接交回宿主，不弃单、不删除工厂。
结束失败订单仅跳转原生 `450226` 的 AbandonProduction/虚析构清理路径。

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

规则读取、同DLL存读档包含四个配置字段。debug.log 的 AIProduction revision=2
标记配置和限量阻止/弃单事件。编译后核对新钩子完整指令范围、现有 Phobos、Ares、
万花镜登记冲突及实际DLL隐私；游戏验证由开发者完成，不新增独立回归测试。
源码已确认原提交的指令截断、栈不平衡和无效返回地址；没有本次崩溃转储，
不能把它们当作所有历史闪退的唯一原因。
