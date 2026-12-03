# Phobos 辐射性能采集

仅增加观测，不改辐射资格、地基、衰减周期、强度叠加、目标顺序、伤害或光照设置。
源实现：`Ext/RadSite/Body.cpp`、`Ext/RadSite/Hooks.cpp`、
`BulletExt::ApplyRadiationToCell`。这些路径不同于 Telescope 的 `Radiation.New`。

## 配置和日志

配套两侧新版 DLL，在 rules 中填写：

```ini
[GlobalControls]
Performance.Diagnostics=yes
Performance.Diagnostics.Standalone=yes
Performance.Diagnostics.SampleFrames=1
Performance.Diagnostics.ReportSeconds=5
```

独立模式写游戏目录的 `Kaleidoscope-performance.log`，不要求 `Debug.Recording=yes`。
沿用普通记录模式时写 `Kaleidoscope.log`。不改游戏现有配置，也不自动开启辐射实现。
Phobos 的 rules 读取阶段只连接接口并报告 connected/partial/unavailable；连接本身不会启用采样。
收集器启动及每个窗口都有 `performance-phobos-radiation: revision=1`、PID/start_tick。
正常配套的 `state=connected native-call-mask=3`；partial 表示两个原生调用至少一项未确认，
unavailable 表示没有完成 ABI 握手。连接状态不是已测到辐射事件的证明。

## 计时范围

统一前缀 `Phobos.Radiation.`，复用 Telescope 的固定栈和高精度时钟：

| 项目 | 实际覆盖 |
| --- | --- |
| BulletApply | 弹头向地格应用辐射，含已有场匹配、创建或叠加 |
| SiteCreate / SiteAdd | Phobos 建场／叠加强度函数全体 |
| LightSetup | Phobos CreateLight，包括原生创建／激活光源及其嵌套扩散 |
| Spread / Deactivate | Phobos 调用的原生 Radiate／Deactivate 全体 |
| Decay | 原生 RadSite AI 到 DecreaseRadiation 的完整调用，包含格子维护 |
| LightChange | 原生 AI 的 ChangeLevels，以及 Phobos LightDirty 刷新 |
| FootApply / BuildingApply | 原有单位／建筑辐射回调，包括资格、筛选、分组、排序、伤害 |
| FootGather / BuildingGather | 有辐射的接触格上，列表筛选、类型分组及排序；不含后续伤害 |
| Damage | ApplyRadiationDamage 全体，含其嵌套原生伤害或弹头引爆 |
| SiteCleanup | Phobos 析构回调中的格子关联删除和扩展清理 |
| DeployCheck | 辐射步兵部署时已有辐射场检查 |

原生 AI 本身的计时器判断、原生析构中删除光源的剩余部分，以及之后的整帧地面重绘
不在这15项的完整范围内；不要把所有渲染开销归给 LightChange。光照项是同步CPU调用，
不是GPU时间。未接管原生AI虚表，也不在返回地址上搭建跨回调计时栈。

`calls/inclusive_ms/self_ms/max_ms/slow_calls` 遵循原收集器规则。
父子 inclusive 不能相加；self 去除已计时子调用，仍包括未单独计时的宿主调用。
share 只代表所有已计时作用域的自身耗时比例，不是整游戏CPU比例。
深度上限仍为64，拒绝的辐射作用域在 `dropped-scopes` 报告，不以零耗时冒充成功采集。

## 工作量

`radiation-work` 的 `sampled_count` 与计时使用相同帧采样和线程条件，不读取高精度时钟：

- CellUpdate.Callbacks：现有三种原生格子维护回调的执行次数，含距离检查未通过的调用。
- CellUpdate.ListItems：实际进入有效格维护时，已有RadLevels列表的长度之和。
- Foot.Checks / Building.Checks：原辐射检查回调数，含资格或周期提前返回。
- Foot.ListItems / Building.ListItems：进入分组前的辐射列表长度之和。
- Building.FoundationCells：实际遍历到的地基格数，含无辐射格。
- Damage.Direct / Area / Full：原来三条伤害路径的调用数，非命中或死亡数。

列表长度是准确的输入工作量，不是 find_if 的实际比较次数。计数不额外遍历列表。
短时间排查用 SampleFrames=1，避免固定采样周期与辐射周期产生混叠。任何插桩都有开销，
细小函数应结合调用数量、峰值和未启用采样的同场景表现判断；不做无依据的自动外推。

## 接口和原生契约

`Interop/RadiationPerformanceABI.h` 在两项目保持逐字节相同。ABI 1仅供32位进程，
结构24字节，两个uint32、一个只读1字节bool地址、三个cdecl回调。
`_Kaleidoscope_RadiationPerformanceAPI@12` 使用stdcall，校验版本与完整大小，返回只读接口。
Phase/Work的稳定ID独立于Telescope内部Feature编号。规则载入时查找模块与导出，
热路径只检查接口和启用标志；缺失或不匹配时仅采样失效，原功能继续。
成功Begin才配对End，提前return也通过RAII关闭作用域；关闭期间不读高精度时钟。

两个新增补丁均为原生完整5字节E8：65B82F原目标65BD00，ECX=this，无栈参数、RET；
65B8A4原目标554AA0，ECX=LightSource，栈参数为强度、三个int色值、一个DWORD大小mode，
RET 14h。fastcall适配仅增加未使用EDX参数，保留原栈清理并调用原方法一次。
配置阶段核对E8当前目的地址确为对应适配器，形成native-call-mask；不逐格检查代码或模块。
没有改变已有辐射钩子的地址、长度或返回位置。两侧构建、范围清点和隐私检查后交付，
开发者进入游戏验证实际采集；不增加独立回归套件。
