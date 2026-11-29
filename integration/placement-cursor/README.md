# 建筑放置预览初始化

用户确认触发方式为原版 Q/W。原生535D90、535E50分别取得已就绪的普通/防御建筑与其生产者，调用 House::BeginPlacement（4FB840，thiscall、两个建筑指针、ret8）。该函数验证本机房屋及当前未持有建筑后，设置 CurrentBuilding/Type/Owner、调用原生 SetActiveFoundation，然后在4FB8EB通过生产者虚表+1B8取得生产者格坐标，4FB8FE将其传入4A91B0更新预览。

4A91B0在输入格等于原生空格标记时进入4A91E2分支，调用 WWMouse::GetCoords，并以DSurface::ViewBounds（886FA0）判断主战场。战场内走653760，继续调用Tactical::ClientToCoords、CoordsToCell等原生流程；正常后续鼠标更新也使用这条路径。空格全局8A03F8/FA由4A85E0初始化为0,0，与SDK CellStruct::Empty一致。

新增标准Syringe回调4FB8F3/5，仅当WWMouse存在、指针在主战场内时，将EAX改为静态CellStruct::Empty的地址。完整覆盖字节为 `8D 54 24 14 50`：LEA EDX,[ESP+14h]、PUSH EAX。返回0重放原指令，不修改栈、不替换解析函数、不重复计算世界坐标或地形高度。随后PUSH EDX/CALL4A91B0及生产者选择虚调用+124保留；其他寄存器由Syringe保持。

范围限定为实际开始放置的本机UI流程；鼠标在侧栏/小地图等主战场之外、鼠标对象缺失时完全透传生产者坐标。该公共初始化也供侧栏和万花镜调用，因此不依赖调用栈中必须出现Q/W返回地址：万花镜已在4FB840入口安装ConstructionReady串联，独立队列也可能调用此入口。原生/Ares/Phobos原有就绪、施工、工厂选择、PlaceBuilding.Extra及放置限制仍执行。没有移动产品对象、发送同步事件或改生产过程；只改变第一帧预览选址。

已核对原版1.001指令和完整覆盖区间，以及当前游戏目录各DLL的Syringe/静态补丁清单；构建后检查新增声明及实际分发DLL隐私。守卫不保证第三方未公开的后续写入。无需独立回归测试，开发者自行验证Q/W取出普通/防御建筑、不同高度、静止及移动鼠标、侧栏/小地图、PlaceBuilding.Extra和Construction.PlaceFirst组合；未进行游戏实测。
