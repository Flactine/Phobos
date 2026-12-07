# 自然粒子半透明迷雾回归

原生 `ParticleClass::DrawIt` 只按粒子当前位置的高度投影判断迷雾。自然粒子升高或飘移到可见投影格时，完全被迷雾覆盖的建筑仍可能显示烟雾。新增绘制回调通过系统的目标格查找建筑，并核对 `NaturalParticleSystem` 指针；仅在对应建筑 `IsAllFogged()` 时跳过本次绘制。原生自然系统的 `Owner` 为空，不能据此查找建筑。

回调在原生粒子坐标可见性检查之后、SHP 与像素粒子分支之前运行。保留原生坐标检查，部分可见建筑和其他粒子系统继续原生绘制；不更改粒子生成、运动、寿命、伤害或存档。

在 x86 MSVC 开发者终端运行：

```powershell
python integration/fog-particles/prepare.py --out .private/fog-particles --engine <gamemd.exe>
Push-Location .private/fog-particles
cl /nologo /std:c++20 /EHsc /W4 runtime-test.cpp /Fe:runtime-test.exe
./runtime-test.exe
Pop-Location
```

准备脚本提取未经改写的生产回调，可选核对 YR 1.001 的入口、六字节指令、尾声及自然系统创建参数。运行测试覆盖全雾源的高空/飘移粒子、揭露/部分可见、关雾、同格其他系统、空目标及建筑移除。此替代引擎测试不能证明游戏中的像素表现；仍需观察建筑冒烟后撤走视野、重新揭露及迷雾边缘的效果。
