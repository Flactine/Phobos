# SHP 单位缩放

支持 UnitClass 且 Voxel=no；不包含步兵、建筑、SHP 飞机或独立动画。art SHP.Scale／SHP.Scale.Max、弹头 SHPScale.Factor／Min／Duration／Transition、AE SHPScale.Multiplier／Transition 独立于 VXL 配置。

## 状态与行为

VoxelScale.cpp 仅在车辆层扩展表示类型资格。每个对象复用已有缩放计时／插值字段；配置按 Voxel 分流，VoxelScaling::Get 对 SHP 仍返回1，SHPScaling::Get仅对SHP车辆生效。WH资格、一次爆炸一次目标、CellSpread、AE活动实例与乘法叠层沿用原路径。只改变图像、炮塔局部偏移和FLH，不写位置、寻路、占格或战斗参数。

新增配置字段参与原有序列化，VERSION_EX_PATCH从4升为5以拒绝旧布局存档。临时像素缓存不存档，载入／场景清理清空。

## 原生 ABI 与入口

- 73C5F0/6：SUB ESP,118h，ECX是Unit。三个ADD ESP,118h出口73CE04／73CE68／73CEB7各6字节，进入／退出维护可嵌套绘制上下文。未缩放对象清空内层上下文，防止继承外层倍率。
- 既有73C602回调中，Ares的水面图像和本地受损图像选择完成后登记EAX图像。只接纳该本体图或UnitTypeExt.TurretShape，不缩放pips和动画。
- 4AED70/6：SUB ESP,94h；CC_Draw_Shape为fastcall，ECX=surface，EDX=palette。原栈4=shape，8=frame，2C=ZShape，30=ZFrame。仅替换图像与帧为自有单帧图，不改调色盘、位置、裁剪、flags、光照、Z、所属色。覆盖Ares手动阴影、原生影子和Phobos炮塔绘制。
- 缓存以原始图像指针、帧和取整后几何为键，最近邻索引采样，保留透明0和remap索引。GetData复用69E580引用解析，压缩位复用69E900所用Flags&2语义；行编码同原生零游程。输出为32字节头加原始索引像素，Flags=0走原生未压缩blitter。64MiB／512项LRU，不把自有字节交给引擎析构。
- 69E100/7：PUSH EDI; MOV EDI,ECX; CMP WORD PTR[EDI],-1。源SHP卸载前删对应缓存，防止同一引用重新加载后复用旧像素。
- Unit虚表7F5D98／7F5D9C分别替换为fastcall包装，先调用原生5F4730／5F4870一次，放大时合并放大的完整画布范围；其他类型不改共享Object函数。缩小时保留原生保守重绘范围。
- 原生元数据为16位有符号字段。超出32767或单帧约32MiB限制时保留原生图像并限量记录blocked，不吞异常。

## 构建与验证

成功编译Release；实际DLL执行隐私检查。新增6个Syringe区间及2个虚表补丁，核对安装的Phobos、Ares、Kaleidoscope公开注册区间无新增重叠。无需独立回归测试，开发者新开局检查DRON、MECH的站立／移动／攻击／阴影、缩放叠层恢复、放大后移出视口以及SHP炮塔。尚未宣称游戏验证通过。
