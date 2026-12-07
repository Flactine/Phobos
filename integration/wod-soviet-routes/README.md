# 曙光之战：苏俄工业／电磁线路 AI 配置

此目录提供针对当前游戏规则的配置生成器和审计工具，作者：凌风之云awa。
不增加引擎钩子、逐帧回调、同步随机数或存档字段。需要已支持
`AITriggerConditions` 和 `AITechRoutes` 的 Phobos；不会自动启用到其他模组。

## 输入口径

- 单位线路取自用户提供的注册名词典“所属”列。
- 用户明确修正：`NARADR` 两线共用，优先于词典的工业线描述。
- 用户选择按现行建造前提限制通用高级单位。`ZEP_AI1`、`DRED_AI1`、
  `DESO`、`SPY2` 等仍需要工业科技，不为电磁线放宽。
- `HELI_AI1/ZEP_AI1/DRED_AI1` 的 `CAMISC03` 是 AI 变体技术占位，
  应检查词典原型 `HELI/ZEP/DRED` 的科技前提，不能把占位建筑当正常科技。
- `ALPHA`、`REPTNK`、`DTRUCK` 的雷达前提可由两线各自建造的 `NARADR` 满足；
  `DTRUCK` 本身仍按词典仅属电磁线。
- 玩家单位属性、武器、造价、国家所属及两线 60%/40% 选择概率不改。

## 行为

同名触发器在 rules 的 `Conditions` 替换主条件，依次检查所选线路、原始目标／数量条件、
主队及副队所有成员的实际建筑前提。正负前提与 GenericPrerequisites 编译为可复用的
`Count/All/Any/Not` 节点；多态建筑形式按 `PlaceBuilding.OnLand/OnWater` 展开。
敌方／中立对象、比较方式和数量保留。旧电磁步兵触发器误用的本方
`NACTC/NATECH/NAINDP` 门槛改为 `CAEMPT`，共用的 `NARADR` 门槛保留。
铁幕触发器只对工业线开放，保持当前 70% 就绪门槛。

旧混编队按角色拆为工业、电磁版本，例如工业用 V3/APOC，电磁用 BM13/TTNK。
电磁脚本移除等待工业铁幕的 `55` 动作，其余目标与步骤保持原顺序；含跳转的脚本
不会未经重映射直接改写。新增收割机甲、磁能堡垒和契特卡伊小队，限量单位采用
单成员、`Max=1`。拆分后的运输编队按单位 Size 缩减载荷，保留每种角色并遵守船舱容量。

关闭所有能凑齐完整苏俄成员的旧苏军队伍 `Autocreate`，包含无触发引用的遗留队伍，
防止自动成队绕过线路条件。**其中有共享苏军队伍，因此使用这些模板的其他苏军国家也
改由触发器成队。** 共享触发器对未配置这两条路线的国家保留原始主条件及原科技等级行为，
不会把整个苏军阵营限制成工业或电磁线。地图专有触发／增援仍由地图作者维护。

当前结果：176 个绑定入口，28 条新增电磁／专属触发，39 个新 TeamType，
86 个旧自动成队入口关闭。非活动路线先短路；单个入口最多引用 25 个去重条件节点，
无 `Type=Prerequisite` 的建筑数组扫描。配置检查不能代替对局耗时测量。

## 生成与审计

使用 Python 和只读 openpyxl。将输出写到独立候选目录，审计通过后部署：

```powershell
python integration/wod-soviet-routes/generate.py --game <游戏目录> --dictionary <注册名词典.xlsx> --output <候选目录>
python integration/wod-soviet-routes/audit.py --game <游戏目录> --dictionary <注册名词典.xlsx> --output <候选目录>
```

生成器输出 `wod-soviet-routes.ini` 和 `wod-soviet-teams.ini` 作为独立候选，注册号接在现有注册表最大数字之后，全部 ID 小于 32 字节；原生节名与键名保留实际大小写，使用 UTF-8 无 BOM、CRLF，不删除旧队伍／脚本／注册项。

2026-12-07 的实际游戏配置已按用户要求合并：`wod-ai-map.ini`、`wod-ai-conditions.ini`、`wod-soviet-routes.ini`、`wod-ai-combat.ini` 合入 `rulesmod.ini`，`wod-soviet-teams.ini` 合入 `aimd.ini`。已有同名 Section 的键值归并到原节，重复键按原覆盖顺序保留最终值；新增 Section 才放到末尾。TeamTypes、TaskForces、ScriptTypes、AITriggerTypes 注册项合并到原有注册表节，每个文件内的 Section 和键均唯一。五个独立文件及对应加载项已移除，保留 rulesmd 原有的 rulesmod 加载项。合并前后的 rules／aimd 有效键值及继承关系已核对一致，并通过独立严格 INI 解析器复核；本次不更改 DLL 或存档结构。

后续使用生成器时，在独立候选目录审计后更新对应合并区块，不再把这两个候选文件直接加回游戏的 Include 列表。

审计包括：352 个线路组合、343 个共享触发的数量边界、133 个缺科技拒绝，
主副队引用、国家可造性、科技等级、权重、Max、自动成队旁路、运输容量、
电磁脚本铁幕依赖及原生键名大小写。使用任意数量谓词真值验证所选线路不能被
俘获建筑或敌方数量条件绕过。调用游戏自带审计脚本检查合并候选，须为 0 问题。

需要新开一局，旧存档保存的触发条件和队伍定义不会因修改文件自动重载。
建议分别使用 Electric／Industry AI 验证前期经济、科技解锁、三种难度、混编替换、
运输装载及同构建存读档，并结合 `[AITechRoutes] selected` 和
`[AITriggerConditions]` 日志核对。日志记录有上限，未记录不代表未执行。
修改单位前提、建筑形式、注册表或词典后应重新生成、审计。
