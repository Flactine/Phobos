#include "Body.h"

#include <Utilities/AresHelper.h>
#include <Ext/Techno/Body.h>
#include <Ext/Scenario/Body.h>
#include <Interop/AIRecruitIdentityABI.h>

namespace AIRecruitHost {
unsigned long After(unsigned stage,REGISTERS* registers,unsigned long next);
}

enum class AttachCargoMode
{
	SingleObject,
	ObjectChain,

	DefaultBehavior = SingleObject,
};

namespace TechnoAttachmentTemp
{
	AttachCargoMode currentAttachMode = AttachCargoMode::DefaultBehavior;
}

#define DEFINE_ATTACH_WRAPPER(mode) \
void __fastcall CargoClass_Attach_##mode(PassengersClass* pThis, void*, FootClass* pThat) \
{ \
	TechnoAttachmentTemp::currentAttachMode = AttachCargoMode::mode; \
	pThis->AddPassenger(pThat); \
	TechnoAttachmentTemp::currentAttachMode = AttachCargoMode::DefaultBehavior; \
}

DEFINE_ATTACH_WRAPPER(SingleObject);
DEFINE_ATTACH_WRAPPER(ObjectChain);

DEFINE_FUNCTION_JUMP(CALL, 0x65DF88, CargoClass_Attach_ObjectChain);  // Create_Group
DEFINE_FUNCTION_JUMP(CALL, 0x65DCF0, CargoClass_Attach_ObjectChain);  // Do_Reinforcements, paradrop loading

DEFINE_HOOK(0x4733BD, CargoClass_Attach_HandleCurrentAttachMode, 0x6)
{
	enum { SkipAttachingChain = 0x4733FA, Continue = 0x0 };

	return TechnoAttachmentTemp::currentAttachMode == AttachCargoMode::SingleObject
		? SkipAttachingChain
		: Continue;
}

// Bugfix: TAction 7,80,107.
DEFINE_HOOK(0x65DF67, TeamTypeClass_CreateMembers_LoadOntoTransport, 0x6)
{
	if(!AresHelper::CanUseAres) // If you're not using Ares you don't deserve a fix
		return 0;

	GET(FootClass* const, pPayload, EAX);
	GET(FootClass* const, pTransport, ESI);
	GET(TeamClass* const, pTeam, EBP);
	GET(TeamTypeClass const*, pThis, EBX);

	auto unmarkPayloadCreated = [](FootClass* member){reinterpret_cast<char*>(member->align_154)[0x9E] = false;};

	if (!pTransport)
	{
		for (auto pNext = pPayload;
		pNext && pNext != pTransport && pNext->Team == pTeam;
		pNext = abstract_cast<FootClass*>(pNext->NextObject))
			unmarkPayloadCreated(pNext);

		return 0x65DFE8;
	}

	unmarkPayloadCreated(pTransport);

	if (!pPayload || !pThis->Full)
		return 0x65E004;

	const auto pType = pTransport->GetTechnoType();
	const bool isTransportOpenTopped = pType->OpenTopped;
	FootClass* pGunner = nullptr;

	for (auto pNext = pPayload;
		pNext && pNext != pTransport && pNext->Team == pTeam;
		pNext = abstract_cast<FootClass*>(pNext->NextObject))
	{
		pGunner = pNext;
		pNext->IsInPlayfield = true;
		pNext->Transporter = pTransport;

		if (isTransportOpenTopped)
			pTransport->EnteredOpenTopped(pNext);

		ScenarioExt::Global()->RegisterAutoDeath(pNext);
	}

	// Add to transport - this will load the payload object and everything linked to it (rest of the team) in reverse order
	TechnoAttachmentTemp::currentAttachMode = AttachCargoMode::ObjectChain;
	pTransport->Passengers.AddPassenger(pPayload);
	TechnoAttachmentTemp::currentAttachMode = AttachCargoMode::DefaultBehavior;

	// Handle gunner change - this is the 'last' passenger because of reverse order
	if (pType->Gunner && pGunner)
		pTransport->ReceiveGunner(pGunner);

	return 0x65DF8D;
}

DEFINE_HOOK(0x6EA6BE, TeamClass_CanAddMember_Consideration, 0x6)
{
	enum { SkipGameCode = 0x6EA6F2 };

	GET(TeamClass*, pTeam, EBP);
	GET(FootClass*, pFoot, ESI);
	GET(int*, idx, EBX);
	const auto pFootTypeExt = TechnoExt::Fetch(pFoot)->TypeExtData;
	const auto pFootType = pFootTypeExt->OwnerObject();
	const auto pTaskForce = pTeam->Type->TaskForce;

	do
	{
		const auto pType = pTaskForce->Entries[*idx].Type;

		if (pType == pFootType || pFootTypeExt->TeamMember_ConsideredAs.Contains(pType))
			break;

		*idx = *idx + 1;
	}
	while (pTaskForce->CountEntries > *idx);

	return AIRecruitHost::After(0,R,SkipGameCode);
}

DEFINE_HOOK(0x6EA8E7, TeamClass_LiberateMember_Consideration, 0x5)
{
	enum { SkipGameCode = 0x6EA91B };

	GET(TeamClass*, pTeam, EDI);
	GET(FootClass*, pMember, EBP);
	int idx = 0;
	const auto pMemberTypeExt = TechnoExt::Fetch(pMember)->TypeExtData;
	const auto pMemberType = pMemberTypeExt->OwnerObject();
	const auto pTaskForce = pTeam->Type->TaskForce;

	do
	{
		const auto pSearchType = pTaskForce->Entries[idx].Type;

		if (pSearchType == pMemberType || pMemberTypeExt->TeamMember_ConsideredAs.Contains(pSearchType))
			break;

		++idx;
	}
	while (pTaskForce->CountEntries > idx);

	R->Stack(STACK_OFFSET(0x14, 0x8), idx);
	return AIRecruitHost::After(1,R,SkipGameCode);
}

DEFINE_HOOK(0x6EAD73, TeamClass_RecruitMember_Consideration, 0x7)
{
	enum { ContinueCheck = 0x6EAD8F, SkipThisMember = 0x6EADB3 };

	GET(TeamClass*, pTeam, ECX);
	GET(UnitClass*, pMember, ESI);
	GET_STACK(const int, idx, STACK_OFFSET(0x3C, 0x4));
	const auto pMemberType = pMember->Type;
	const auto pTaskForce = pTeam->Type->TaskForce;
	const auto pSearchType = pTaskForce->Entries[idx].Type;

	const auto next=pSearchType == pMemberType || TechnoTypeExt::Fetch(pMemberType)->TeamMember_ConsideredAs.Contains(pSearchType) ? ContinueCheck : SkipThisMember;
	return AIRecruitHost::After(2,R,next);
}

DEFINE_HOOK(0x6EF57F, TeamClass_GetTaskForceMissingMemberTypes_Consideration, 0x5)
{
	enum { ContinueIn = 0x6EF584, SkipThisMember = 0x6EF5A5 };

	GET(int, idx, EAX);

	if (idx != -1)
		return AIRecruitHost::After(3,R,ContinueIn);

	GET(DynamicVectorClass<TechnoTypeClass*>*, vector, ESI);
	GET(FootClass*, pMember, EDI);
	const auto pMemberTypeExt = TechnoExt::Fetch(pMember)->TypeExtData;

	for (const auto pConsideType : pMemberTypeExt->TeamMember_ConsideredAs)
	{
		idx = vector->FindItemIndex(pConsideType);

		if (idx != -1)
		{
			R->EAX(idx);
			return AIRecruitHost::After(3,R,ContinueIn);
		}
	}

	return AIRecruitHost::After(3,R,SkipThisMember);
}

DEFINE_HOOK(0x6EA870, TeamClass_LiberateMember_Start, 0x6)
{
	GET_STACK(FootClass*, pMember, 0x4);
	GET(TeamClass*, pTeam, ECX);

	const auto pTeamTypeExt = TeamTypeExt::Fetch(pTeam->Type);
	const int value = pTeamTypeExt->SetRecruitableOnLiberate.Get(RulesExt::Global()->SetRecruitableOnLiberate);

	if (value > 0)
		pMember->RecruitableB = true;
	else if (value == 0)
		pMember->RecruitableB = false;

	return 0;
}

namespace AIRecruitHost {
AIRecruitIdentityABI::Handler IdentityHandler=nullptr;
unsigned long After(unsigned stage,REGISTERS* r,unsigned long next) {
    const auto handler=IdentityHandler;
    if(!handler || stage>=4)return next;
    constexpr unsigned long success[]={0x6EA6F2,0x6EA91B,0x6EAD8F,0x6EF584};
    constexpr unsigned long failure[]={0x6EA6F2,0x6EA91B,0x6EADB3,0x6EF5A5};
    if(next!=success[stage] && next!=failure[stage])return next;
    AIRecruitIdentityABI::Event event{};
    event.Size=sizeof(event);event.Stage=stage;
    event.Team=stage==0 || stage==3?r->EBP<TeamClass*>():stage==1?r->EDI<TeamClass*>():r->ECX<TeamClass*>();
    event.Member=stage==0 || stage==2?r->ESI<FootClass*>():stage==1?r->EBP<FootClass*>():r->EDI<FootClass*>();
    if(!event.Team || !event.Team->Type || !event.Team->Type->TaskForce || !event.Member)return next;
    const auto task=event.Team->Type->TaskForce;
    if(task->CountEntries<=0 || task->CountEntries>6)return next;
    event.RequestedSlot=-1;
    if(stage==0) {
        event.HostSlot=*r->EBX<int*>();event.ForceAdd=r->Stack<BYTE>(0x24)!=0;
    } else if(stage==1)event.HostSlot=r->Stack<int>(0x1C);
    else if(stage==2) {
        if(next==success[stage])return next;
        event.HostSlot=-1;event.RequestedSlot=r->Stack<int>(0x40);
    } else {
        event.HostSlot=r->EAX<int>();
        if(event.HostSlot!=-1)return next;
        event.MissingTypes=r->ESI<DynamicVectorClass<TechnoTypeClass*>*>();
        if(!event.MissingTypes)return next;
    }
    const int slot=handler(&event);
    if(slot<0)return next;
    if(stage==3) {
        const auto pending=static_cast<const DynamicVectorClass<TechnoTypeClass*>*>(event.MissingTypes);
        if(slot>=pending->Count)return next;
        r->EAX(slot);
    } else {
        if(slot>=task->CountEntries || (stage==2 && slot!=event.RequestedSlot))return next;
        if(stage<2) {
            if(stage==0 && event.ForceAdd)return next;
            if(stage==1?event.Team->CountObjects[slot]<=0:event.Team->CountObjects[slot]>=task->Entries[slot].Amount)return next;
        }
        if(stage==0)*r->EBX<int*>()=slot;
        else if(stage==1)r->Stack<int>(0x1C,slot);
        else r->EBP(slot);
    }
    return success[stage];
}
}
DEFINE_EXPORT(int,Phobos_SetAIRecruitIdentityHandler,std::uint32_t version,std::uint32_t eventSize,AIRecruitIdentityABI::Handler handler) {
    if(version!=AIRecruitIdentityABI::Version || eventSize!=sizeof(AIRecruitIdentityABI::Event)
        || !handler || (AIRecruitHost::IdentityHandler && AIRecruitHost::IdentityHandler!=handler))return 0;
    AIRecruitHost::IdentityHandler=handler;return 1;
}
