# AI 招募身份语义接口

为配套 Telescope 的 `AI.RecruitAs` 提供稳定的原判断后补充匹配入口，
本项目不读取这个配置、不改写类型、不复制对方身份表。

`_Phobos_SetAIRecruitIdentityHandler@12` 使用 stdcall，参数为 ABI版本1、事件大小32、
cdecl处理器指针。事件定义在 `src/Interop/AIRecruitIdentityABI.h`，与Telescope保持一致。
事件只在回调期间有效；不得保留队伍、成员或缺员列表指针。处理器返回补充槽位或-1，
不能指定引擎续点、修改REGISTERS或直接增减人数。

四个原 `TeamClass_*_Consideration` 回调完成原有类型／TeamMember.ConsideredAs判定后，
复用当前保存寄存器上下文构造语义事件：

| 阶段 | 输入 | Phobos接受返回后的动作 |
| --- | --- | --- |
| Admission | EBP队伍、ESI成员、EBX索引指针、ESP+24强制标志 | 只写合法且未满的槽位索引；强制入队不覆盖 |
| Release | EDI队伍、EBP成员、ESP+1C宿主索引 | 只写实际计数大于0的合法槽位索引 |
| Recruit | ECX队伍、ESI候选、ESP+40需求索引 | 宿主已匹配则保留；补充结果须为原需求索引，写EBP后走原后续资格检查 |
| Missing | EBP队伍、EDI成员、ESI缺员向量、EAX宿主索引 | 宿主已匹配则保留；补充结果须在原向量范围内，只写EAX |

原资格／距离／所属／容量判断、人数增减与向量删除仍由原引擎执行。接口不新增扫描、
TaskForce槽位或跨类型集合，回调未注册／返回-1时保持原返回位置与寄存器结果。
无效索引不应用；未知原生返回位置也不调用处理器。只允许一个处理器，重复注册同一个
处理器幂等，版本／大小／空处理器／冲突处理器拒绝注册，保留已有注册。

Telescope使用同一AdditionalIdentitySlot处理语义后端和旧MinHook后端，继续保留原精确
及宿主匹配优先、同类别、人数上限和AI所属过滤。该接口不依赖回调机器码指纹，
不改游戏钩子地址、长度或注册数量。无此接口的旧Phobos仍由Telescope原契约校验。
未关闭任何钩子守卫；新接口本身不安装或修改函数入口。

配套Telescope日志应为 `AIRecruitIdentity: revision=3 state=ready backend=phobos-api`，
实际补充身份仍有最多24条成员事件。ready只表示连接成功，招募、入队、退队和缺员
行为由开发者在游戏内验证。公开Phobos版本和存档字段不改变。
