# 大视野边缘缓存刷新

反馈条件为 GACNST、启用战争迷雾、ExtraSight加成后Sight大于20，镜头移走再返回可恢复。revision=1 游戏反馈未改善；revision=2 开发者已确认原复现场景画面正常。以下说明包含日志证据与已核实的原生分支，不将这次游戏验证扩大为所有场景均已验证。

## 已核实参考与差异

- 本地Ares/Antares参考的 `Ext/Techno/Hooks.Sight.cpp` 和 `Misc/MapRevealer.cpp`：5673A0/5678E0/567DA0由Ares接管，大范围枚举保留高度、边界、房屋资格和计数规则。安装的Ares为时间戳61DAA114，其导出MapClass_RevealArea0/1在RVA4F530/4F5C0，UpdateShroud在6A580；静态反汇编与参考一致，末尾ret0Ch。
- Ares的UpdateShroud在fog为false时统一补算黑幕Visibility，没有对应的最终Foggedness补算。Phobos的4A9CA0逐格更新计数、标志及邻格缓存，4A9DF1则在原生雾化路径更新标志。较早处理的格子可能缓存邻格尚未完成时的中间影格。
- 原生Tactical::GetOcclusion（6D8700）分别从AltFlags与Flags读取3×3邻域决定黑幕和迷雾影格，修改Visibility/Foggedness缓存不会反过来改变揭示资格、计数或邻域标志。
- 原生RegisterCellAsVisible（6DA7D0）在6DA7EE有同帧标记去重，6DA7F7还检查映射/VisibilityChanged，6DA93E有799条阈值及溢出回退。它不能作为最终修正缓存必然重新绘制的保证；不认定截图已经证实发生队列溢出。
- 2026.11.29 16:29 的同次运行日志已确认 revision=1 执行：frame=0 登记701格、frame=78 登记1384格；黑幕缓存差异均为0，后者迷雾差异8格。不能把这些工作量直接等同原生可见队列长度，也不能继续认定仅补算缓存就能修复画面。
- 已核实上次遗漏：Cell::MarkForRedraw（486E70）以 false 调用 RegisterDirtyArea（6D2790）。Tactical 绘制在6D380C读取每个脏区域的+10标志；false 分支6D3812直接跳过6D3835的A-buffer清理与6D3841的DrawShroud（6D71E0）。因此 revision=1 的几何重绘没有请求遮罩重建。原生可见队列的另一分支6D3716会重画这些遮罩，队列遗漏的地格不能靠 false 脏区域补齐。
- revision=2 同次运行（pid=28244）记录两批刷新：frame=0 为701格、遮罩矩形1320×660、native-visible=0；frame=71 为1384格、遮罩矩形1752×1019、native-visible=799，确实达到原生增量队列阈值。两批均为mask-dirty=1；黑幕缓存差异均0，迷雾差异分别0和8，与开发者确认的画面恢复相符。
- 本次日志的事件数少于24条记录限额，未见持续逐帧刷新的证据；Pending为空时Flush立即返回。日志没有SightEdges专项耗时，不能用截图FPS或其他Render计时声称本功能耗时或优化收益。保留已经游戏验证的revision=2 DLL，不为这次性能复查修改刷新范围、跳过格子或遮罩标志；仅更新此说明中的验证记录。

## 实现

保留Ares的揭示算法，不替换原Syringe处理器或写入Ares私有地址，仅接管最终显示缓存维护：

- 4A9CA0现有回调结束时，发生重绘需求或相关Flags/AltFlags变化的格子，将自身和周围一圈加入去重队列；保留原有FogOwner过滤、计数、CleanFog、雷达及对象快照处理。
- 4A9DF1/6现有回调中，EDI是原生4A9DE2设置的Cell指针，EAX是将写回的Flags。该回调改变揭示标志时同样登记邻域，不提前写回或改变其原有返回4A9DFE。
- 队列使用32 KiB位图和格子索引向量；不保留Cell指针。只处理事件登记的区域，不扫描世界/全部单位，不按半径硬编码截断，不用全图强制刷新。
- 在既有4F4480/8绘制入口中，保留Phobos跳帧规则，非跳帧时执行Flush。此时早于原生4F44A5读取/清除重绘锁存，也早于万花镜观察者视角的渲染投影作用域，避免修正被推迟到下一次相机滚动或将观察者投影写入全局缓存。
- Flush用原生GetOcclusion分别取得最终Visibility及Foggedness。只有缓存不同时写入并设置VisibilityChanged；所有登记格仍走原生Cell::MarkForRedraw登记地形几何脏区域。
- revision=2 额外把这些格子的遮罩矩形合成一个可视范围内的矩形，以 true 调用原生RegisterDirtyArea，触发遮罩清理与DrawShroud。按6D3693..6D3716的平面投影，格子中心Z固定为0，转换后减(30,15)，大小60×30；这与随地形高度偏移的地形图像矩形不同。矩形输入是相对战场视口的坐标，由原生绘制加回ViewBounds偏移。不手绘遮罩、不扩大揭示、不改变Ares二进制；不依赖799条增量地格列表容纳全部变化。
- 不写ShroudCounter/Gaps、房屋可见性、Flags/AltFlags，不执行第二次揭示，不删除快照。不逐帧全屏刷新；只在有登记变化时提交覆盖这些变化的局部矩形（大范围揭示本身可能覆盖当前视口）。
- 场景清理、存档读取清空队列，不增加存档字段；没有新增钩子或覆盖区间。自然边缘仍按引擎素材呈现，本功能不是像素抗锯齿。

## 交付验证

构建Phobos.dll并检查实际安装文件隐私，比较注册的Syringe/静态补丁区间，保持数量及区间不变。不编写独立回归测试。开发者验证GACNST的大视野、无需移动镜头的初次揭示、移动视野/离开后迷雾、普通Sight、地形起伏、盟友和观察者视角。

正常初始化输出 `[SightEdges] revision=2 state=ready`、PID/tick；前24个有处理工作的绘制批次记录同次运行的frame、queued、shroud/fog缓存差异、repainted、native-visible（提交前的原生队列长度）、mask-dirty及矩形宽高。mask-dirty表示本次向原生提交了带遮罩重绘标志的区域，不表示截图已经验证修复。差异数量为0仍可能需要补重绘。
