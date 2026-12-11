#include <Misc/AIFailureDiagnostics.h>
#include <Misc/AIBaseGrowth.h>
#include "Body.h"
#include <Misc/AIPermanentDefense.h>

#include <algorithm>
#include <array>
#include <Misc/AIGarrisonDefense.h>
#include <Misc/AIMapAdaptation.h>

#include <BuildingClass.h>
#include <BuildingTypeClass.h>
#include <FactoryClass.h>
#include <HouseClass.h>
#include <MapClass.h>
#include <ScenarioClass.h>

#include <Ext/BuildingType/Body.h>
#include <Ext/Rules/Body.h>
#include <Misc/AIProduction.h>
#include <Misc/AITechRoutes.h>
#include <Interop/Construction.h>

namespace DualBuildingTemp
{
	// 放置尝试次数上限：超过即放弃该节点
	constexpr int MaxPlaceAttempts = 8;
	constexpr int PlaceRetryInterval = 30;
	struct PreparedReview {int Cursor=0,LastFrame=-1;};
	std::array<PreparedReview,64> PreparedReviews{};
	int PreparedFrame=-1,PreparedNodeBudget=0,PreparedStartBudget=0;

	// UnitFromFactory is also the native Place-event handler. The YRpp declaration
	// discards its bool return. Verified at 0x4FB512 (AL = success, ret 0x10),
	// with a false return at 0x4FB5BA. Use that result, not a possibly freed factory.
	inline bool IsHostedUpgradeType(BuildingTypeClass*);
	inline BuildingClass* FindUpgradeHost(HouseClass*,BuildingTypeClass*);
	inline bool PlaceDefense(HouseClass* pHouse, BuildingTypeClass* pType, const CellStruct& coords)
	{
		auto location=coords;
		if(IsHostedUpgradeType(pType)) {
			auto* host=FindUpgradeHost(pHouse,pType);if(!host)return AIFailureDiagnostics::Rejected(AIFailureDiagnostics::Reject::Host,coords);
			location=host->GetMapCoords();
		}
		// Sentinel placement (-1,-1) reaches KickOutUnit. Its native 444F3F
		// clears the MAIN building target before placement can succeed or fail.
		// This call owns only the defense job: preserve the ordinary order just
		// as the separate naval queue preserves its unrelated native unit slot.
		const int mainBuilding = pHouse->ProducingBuildingTypeIndex;
		const bool placed = reinterpret_cast<bool(__thiscall*)(HouseClass*, AbstractType, int, bool, const CellStruct*)>(0x4FB0E0)
			(pHouse, AbstractType::BuildingType, pType->ArrayIndex, pType->Naval, &location);
		pHouse->ProducingBuildingTypeIndex = mainBuilding;
		return placed;
	}

	inline bool UsesDefenseLine(HouseClass* pHouse)
	{
		return !pHouse->IsControlledByHuman() && pHouse->Production;
	}

	inline bool CanPickNode(HouseClass* pHouse, int index)
	{
		auto& node = pHouse->Base.BaseNodes.Items[index];
		if (node.BuildingTypeIndex >= 0 && node.BuildingTypeIndex < BuildingTypeClass::Array.Count
			&& !AITechRoutes::Allows(pHouse, BuildingTypeClass::Array[node.BuildingTypeIndex])) return false;
		// This selector replaces Base::GetBaseNode(-1), so it must retain the
		// policies in our 42EB65 / 42EB8E hooks as well as the native checks.
		// A virtual building has no physical cell for GetBuildingForNode to find.
		if (node.Placed && node.BuildingTypeIndex >= 0
			&& node.BuildingTypeIndex < BuildingTypeClass::Array.Count)
		{
			const auto type = BuildingTypeClass::Array.Items[node.BuildingTypeIndex];
			const auto ext = BuildingTypeExt::Fetch(type);
			if (!ext->AI_BasePlan_Rebuild.Get(RulesExt::Global()->AI_BasePlan_Rebuild))
				return false;
		}

		if (reinterpret_cast<bool(__thiscall*)(BaseClass*, int)>(0x42E780)(&pHouse->Base, index))
			return false;

		if (!*reinterpret_cast<const DWORD*>(0xA8B238) || !node.Placed)
			return true;

		if (node.BuildingTypeIndex >= 0 && node.BuildingTypeIndex < BuildingTypeClass::Array.Count)
		{
			const auto type = BuildingTypeClass::Array.Items[node.BuildingTypeIndex];
			if (BuildingTypeExt::Fetch(type)->LimboBuild
				|| (type->ConstructionYard && RulesExt::Global()->AIForbidConYard))
				return false;
		}

		if (!pHouse->IsValidBaseNode(&node))
			return false;

		node.MapCoords = *reinterpret_cast<const CellStruct*>(0x89C310);
		return true;
	}

	inline bool IsHostedUpgradeType(BuildingTypeClass* pType)
	{
		return pType->PowersUpBuilding[0] || !BuildingTypeExt::Fetch(pType)->PowersUp_Buildings.empty();
	}
	// Match native/host upgrade placement eligibility instead of treating the
	// upgrade's base-plan coordinates as an empty foundation to build on.
	inline BuildingClass* FindUpgradeHost(HouseClass* house,BuildingTypeClass* type)
	{
		for(auto* host:house->Buildings)
			if(host && host->IsAlive && host->Health>0 && host->IsOnMap && !host->InLimbo
 && !HouseExt::Fetch(house)->OwnsLimboDeliveredBuilding(host)
 && host->CanUpgradeBuilding(type,house) && host->GetMapCoords()!=CellStruct::Empty
				&& host->CurrentMission!=Mission::Selling)return host;
		return nullptr;
	}
	inline bool IsDefenseLineType(BuildingTypeClass* pType)
	{
		return pType->BuildCat == BuildCat::Combat;
	}

	inline bool IsDefenseLineNode(const BaseNodeClass& node)
	{
		if (node.BuildingTypeIndex < 0 || node.BuildingTypeIndex >= BuildingTypeClass::Array.Count)
			return false;

		return IsDefenseLineType(BuildingTypeClass::Array.GetItem(node.BuildingTypeIndex));
	}

	// Skip only the exact defense job already accepted by the native scheduler,
	// or a job abandoned after its placement retries. Future Combat nodes must
	// remain in the native sequence, including -1 defense / -2 stop / -3 wall.
	inline bool AvailableBuildingNode(HouseClass* pHouse,int i)
	{
		auto& nodes = pHouse->Base.BaseNodes;
		{
			auto& node = nodes.Items[i];

			if (UsesDefenseLine(pHouse) && IsDefenseLineNode(node))
			{
				auto const pExt = HouseExt::Fetch(pHouse);
				if (pExt->AIDefenseFactory
					&& pExt->ProducingDefenseBuildingTypeIndex == node.BuildingTypeIndex
					&& pExt->AIDefenseNodeCoords == node.MapCoords)
				{
					return false;
				}
				// In adaptive mode the ordinary slot may develop while the
				// independent defense slot owns its already accepted product.
				if(AIConstructionPlanner::Enabled(pHouse) && pExt->AIDefenseFactory)return false;

				if (std::find(pExt->AIDefenseAbandonedNodes.begin(), pExt->AIDefenseAbandonedNodes.end(),
					node.MapCoords) != pExt->AIDefenseAbandonedNodes.end())
				{
					return false;
				}
			}

			// 节点位置已有建筑 → 跳过（与原版一致）
			if (!CanPickNode(pHouse,i)) return false;
			return node.BuildingTypeIndex < 0 || node.BuildingTypeIndex >= BuildingTypeClass::Array.Count
				|| AIGarrisonDefense::CanStartBuilding(pHouse, BuildingTypeClass::Array[node.BuildingTypeIndex]);
		}
	}
	inline BaseNodeClass* PickAvailableBuildingNode(HouseClass* pHouse)
	{
		AITechRoutes::EnsureSelected(pHouse);
		if(AIConstructionPlanner::Enabled(pHouse)) {
            auto* selected=AIConstructionPlanner::Select(pHouse,AvailableBuildingNode);
            AIPermanentDefense::Snapshot(pHouse,selected);return selected;
        }
		for(int i=0;i<pHouse->Base.BaseNodes.Count;++i)
			if(AvailableBuildingNode(pHouse,i))return &pHouse->Base.BaseNodes.Items[i];
		return nullptr;
	}
    // Only concrete work whose site was already published (or a placed node
    // awaiting rebuild). Never resolve negative markers or invent late-SW work
    // from CanBuild alone; native selection still owns those decisions.
    void DispatchPrepared(HouseClass* house) {
        const int now=Unsorted::CurrentFrame,index=house->ArrayIndex;
        auto* ext=HouseExt::Fetch(house);
        if(!AIConstructionPlanner::Enabled(house)
            || index<0 || index>=int(PreparedReviews.size()) || ext->AIDefenseFactory
            || ext->ProducingDefenseBuildingTypeIndex!=-1 || house->Primary_ForDefenses
            || now<ext->AIDefenseNextPlaceFrame || (unsigned(now)+unsigned(index))%8)return;
        auto& review=PreparedReviews[index];
        if(review.LastFrame==now)return;
        if(now<review.LastFrame)review={};
        review.LastFrame=now;
        if(PreparedFrame!=now){PreparedFrame=now;PreparedNodeBudget=32;PreparedStartBudget=2;}
        if(PreparedStartBudget<=0)return;
        auto& nodes=house->Base.BaseNodes;
        const int count=nodes.Count;
        for(int step=0;step<std::min(16,count) && PreparedNodeBudget>0;++step) {
            --PreparedNodeBudget;
            if(review.Cursor>=count)review.Cursor=0;
            const int nodeIndex=review.Cursor++;
            auto& node=nodes.Items[nodeIndex];
            if(node.BuildingTypeIndex==-2){review.Cursor=0;return;}
            if(!IsDefenseLineNode(node))continue;
            // A nonempty position records an existing planned placement. A
            // concrete unprepared (0,0) node still goes through native planning.
            if(!node.Placed && node.MapCoords==CellStruct::Empty)continue;
            if(ConstructionInterop::NodeReserved(house,node.BuildingTypeIndex,node.MapCoords))continue;
            if(reinterpret_cast<bool(__thiscall*)(BaseClass*,int)>(0x42E780)(&house->Base,nodeIndex))continue;
            if(PreparedStartBudget<=0)return;
            --PreparedStartBudget;
            auto* type=BuildingTypeClass::Array[node.BuildingTypeIndex];
            if(!CanPickNode(house,nodeIndex) || !AIGarrisonDefense::CanStartBuilding(house,type)
                || !AITechRoutes::Allows(house,type) || AIConstructionPlanner::Deferred(house,type->ArrayIndex)
                || !AIConstructionPlanner::PrerequisitesReady(house,type))return;
            bool isConst=false;
            for(auto* constType:RulesClass::Instance->BuildConst)if(constType==type){isConst=true;break;}
            // Same current-power reserve gate as native AI_Building. Do not
            // insert another power node or overwrite an active ordinary order.
            if(type->PowerDrain>0 && !isConst && house->PowerBlackoutTimer.GetTimeLeft()==0 && !house->IsBeingDrained
                && type->PowerDrain+house->PowerDrain>house->PowerOutput-house->PowerSurplus)return;
            if(ext->TryStartAIDefenseProduction(node))AIPermanentDefense::Trace(house,type,"prepared-dispatch");
            return; // At most one expensive attempt per house review.
        }
    }
}

void HouseExt::ResetAIDefenseDispatch() {
    DualBuildingTemp::PreparedReviews={};DualBuildingTemp::PreparedFrame=-1;
    DualBuildingTemp::PreparedNodeBudget=DualBuildingTemp::PreparedStartBudget=0;
}

// AI 双建筑产线（主建筑 + 防御建筑并行）
//
// 原版 AI 的建筑生产只有单一产槽（HouseClass::ProducingBuildingTypeIndex），
// 主建筑与防御建筑（BuildCat::Combat）共用，AI 无法像玩家那样同时建造主要
// 建筑物与防御建筑物。
//
// Native AI_Building chooses and prepares the next node first. Only its final
// dispatch is split into ordinary and Combat production. The refill worker
// accepts only prepared/rebuild nodes; CanBuild alone is not development order,
// and doing so can start a late superweapon before the first defense marker.
// The ordinary line may pass the exact defense job already in progress, while
// the next unclaimed defense node waits for the defense slot to become free.

// Run in the deterministic simulation on every peer. Do not enqueue AI Place
// commands in OutList: it is a local input queue, not a placement acknowledgement.
void HouseExt::UpdateAIDefenseProduction()
{
	auto const pThis = this->OwnerObject();
	const int defIdx = this->ProducingDefenseBuildingTypeIndex;
	if (pThis->IsControlledByHuman() || pThis->Defeated || pThis->ConYards.Count <= 0)
	{
		this->ClearAIDefenseFactory();
		return;
	}

	if (!pThis->Production)
	{
		if (this->AIDefenseFactory && this->AIDefenseFactory->Object)
			this->AIDefenseFactory->Suspend(false);
		return;
	}

	// —— 既有任务的生命周期 ——
	if (defIdx != -1)
	{
		if (defIdx < 0 || defIdx >= BuildingTypeClass::Array.Count || !this->AIDefenseFactory)
		{
			// A factory removed by the game is invalidated through Detach. Never
			// recreate an unpaid/default-position job from only its saved type index.
			this->ClearAIDefenseFactory();
			return;
		}

		auto const pType = BuildingTypeClass::Array.GetItem(defIdx);
		auto const pFactory = this->AIDefenseFactory;
		// The first successful placement only starts Kaleidoscope construction.
		// Its completion transaction owns payment and eventual queue teardown.
		if (pFactory->Owner==pThis && ConstructionInterop::FactoryState(pFactory)==2) { AIPermanentDefense::Trace(pThis,pType,"core-delivery-active");return; }
		if (pFactory->Owner != pThis || !pFactory->Object || pFactory->Object->GetType() != pType)
		{
			this->ClearAIDefenseFactory();
			return;
		}


		// Match native factory startup and BuildingExt::UpdateFactoryQueues.
		// A disabled/unpowered yard suspends progress without losing paid work.
		auto const pBuilder = pType->FindFactory(true, true, true, pThis);
		if (!pBuilder || pBuilder->Deactivated || !pBuilder->HasPower
			|| (pThis->Primary_ForDefenses && pThis->Primary_ForDefenses != pFactory))
		{
			pFactory->Suspend(false);
			return;
		}

		pThis->SetPrimaryFactory(pFactory, AbstractType::BuildingType, false, BuildCat::Combat);
		if (!pFactory->IsDone())
		{
			if (pFactory->IsSuspended && !pFactory->IsManual)
				pFactory->Unsuspend(false);
			return;
		}

		if (Unsorted::CurrentFrame < this->AIDefenseNextPlaceFrame)
			return;
		const unsigned product = pFactory->Object->UniqueID;
		AIFailureDiagnostics::Placement diagnostic(pThis, pType, product, this->AIDefenseNodeCoords);
		if (AIConstructionPlanner::Manages(pThis,pType)
			&& AIMapAdaptation::PaidPlacementExpired(pThis,pFactory->Object->UniqueID,true))
		{
			diagnostic.Finish("paid-timeout");
			AIMapAdaptation::DeferPaid(pThis,defIdx);
			AIConstructionPlanner::Defer(pThis,defIdx,"defense-paid-placement-timeout",this->AIDefenseNodeCoords);
			this->ClearAIDefenseFactory();
			return;
		}

		// 基地计划的节点坐标可能落在可视边界之外：在该位置放置的建筑会成为
		// 不可见、不可选中、无法被攻击的"幽灵建筑"，使战败计数永远无法归零。
		// (-1,-1) 是原版重建任务哨兵，由 UnitFromFactory 从工厂出口找位，不受影响。
		const bool managed = AIConstructionPlanner::Manages(pThis,pType)
			&& this->AIDefenseNodeCoords != CellStruct{-1,-1};
		if (!managed && this->AIDefenseNodeCoords.X != -1 && this->AIDefenseNodeCoords.Y != -1
			&& !MapClass::Instance.IsWithinUsableArea(this->AIDefenseNodeCoords, false))
		{
			AIFailureDiagnostics::Rejected(AIFailureDiagnostics::Reject::Outside, this->AIDefenseNodeCoords);
			diagnostic.Finish("outside-map");
			this->AIDefenseAbandonedNodes.push_back(this->AIDefenseNodeCoords);
			this->ClearAIDefenseFactory();
			return;
		}

		this->AIDefenseNextPlaceFrame = Unsorted::CurrentFrame + DualBuildingTemp::PlaceRetryInterval;
		// Native placement can delete the factory, including through Phobos hooks.
		// OnDetach clears our pointer; do not dereference pFactory after this call.
		const auto planned = this->AIDefenseNodeCoords;
		auto site = planned;
		const bool clearingSite = this->Combat.Type==pType && this->Combat.TopLeft==planned;
		const bool relocate = managed && !clearingSite && (this->AIDefensePlaceAttempts>0
			|| !AIConstructionPlanner::DefenseSiteReady(pThis,pType,planned,true));
        bool hasSite = true;
        if (relocate)
        {
            const int pass=std::max(1,this->AIDefensePlaceAttempts);
            if(pass<DualBuildingTemp::MaxPlaceAttempts)
                hasSite=AIConstructionPlanner::RelocateDefense(pThis,pType,planned,pass,site);
            else
            {
                const auto result=AIConstructionPlanner::FindSite(pThis,pType,site);
                if(result==AIConstructionPlanner::SiteResult::Pending)return;
                hasSite=result==AIConstructionPlanner::SiteResult::Found;
            }
        }
        const int attempt=this->AIDefensePlaceAttempts;
        const bool placed=hasSite && DualBuildingTemp::PlaceDefense(pThis,pType,site);
        const bool movingBlocker = !placed && hasSite && this->Combat.Type==pType
            && this->Combat.TopLeft==site && this->Combat.Timer.HasTimeLeft();
        if(hasSite && !placed && !movingBlocker)AIFailureDiagnostics::Rejected(AIFailureDiagnostics::Reject::Native,site);
        AIPermanentDefense::Placement(pThis,pType,product,planned,hasSite?site:CellStruct::Empty,attempt,placed);
        if (placed)
		{
			diagnostic.Finish("placed");
			AIPermanentDefense::Trace(pThis,pType,relocate ? "placement-relocated" : "placement-accepted");
			for (auto& node : pThis->Base.BaseNodes)
			{
				if (node.BuildingTypeIndex != defIdx || node.MapCoords != planned)continue;
				node.MapCoords=site;
				node.Placed=true;
				node.Attempts=0;
				break;
			}
			if (relocate)AIBaseGrowth::RecordSite(pThis,pType,site);
			if (this->AIDefenseFactory && ConstructionInterop::FactoryState(this->AIDefenseFactory))return;
			this->ClearAIDefenseFactory();
		}
		else if(managed && movingBlocker)
		{
			if (site != planned)
			{
				for (auto& node : pThis->Base.BaseNodes)
					if (node.BuildingTypeIndex == defIdx && node.MapCoords == planned)
					{
						node.MapCoords = site;
						break;
					}
				this->AIDefenseNodeCoords = site;
			}
			diagnostic.Finish("waiting-for-site-clearance");
			this->AIDefenseNextPlaceFrame = Unsorted::CurrentFrame + 8;
		}
		else if(AIConstructionPlanner::Manages(pThis,pType) && AIConstructionPlanner::Deferred(pThis,defIdx))
		{
			diagnostic.Finish("deferred");
			this->ClearAIDefenseFactory();
		}
		else if(!relocate && planned.X<=0 && AIConstructionPlanner::Searching(pThis,defIdx))
		{
			// Search is resumable, not a failed placement attempt.
		}
		else if (++this->AIDefensePlaceAttempts >= DualBuildingTemp::MaxPlaceAttempts + int(managed))
		{
            diagnostic.Finish("retries-exhausted");
            AIPermanentDefense::Trace(pThis,pType,"placement-retries-exhausted");
			if(AIConstructionPlanner::Manages(pThis,pType))
				AIConstructionPlanner::Defer(pThis,defIdx,"defense-demand-deferred",this->AIDefenseNodeCoords);
			else this->AIDefenseAbandonedNodes.push_back(this->AIDefenseNodeCoords);
			this->ClearAIDefenseFactory();
		}

		return;
	}

	// The native planner returns early while the ordinary slot is occupied.
	// Resume only already prepared/rebuild work through the existing paid slot.
	DualBuildingTemp::DispatchPrepared(pThis);
}

bool HouseExt::TryStartAIDefenseProduction(BaseNodeClass& node)
{
	auto const pThis = this->OwnerObject();
	if (!DualBuildingTemp::UsesDefenseLine(pThis) || pThis->Defeated || pThis->ConYards.Count <= 0
		|| this->ProducingDefenseBuildingTypeIndex != -1 || this->AIDefenseFactory
		|| pThis->Primary_ForDefenses || !DualBuildingTemp::IsDefenseLineNode(node)
		|| Unsorted::CurrentFrame < this->AIDefenseNextPlaceFrame)
	{
		AIPermanentDefense::Trace(pThis,nullptr,"dispatch-slot-unavailable");return false;
	}

	if (std::find(this->AIDefenseAbandonedNodes.begin(), this->AIDefenseAbandonedNodes.end(),
		node.MapCoords) != this->AIDefenseAbandonedNodes.end())
	{
		return false;
	}

	// 同 UpdateAIDefenseProduction：越界节点会导致幽灵建筑，直接废弃。
	// (-1,-1) 是原版重建任务哨兵，由 UnitFromFactory 从工厂出口找位，不受影响。
	if (!AIConstructionPlanner::Manages(pThis,BuildingTypeClass::Array[node.BuildingTypeIndex])
		&& node.MapCoords.X != -1 && node.MapCoords.Y != -1
		&& !MapClass::Instance.IsWithinUsableArea(node.MapCoords, false))
	{
		this->AIDefenseAbandonedNodes.push_back(node.MapCoords);
		return false;
	}

	auto const pType = BuildingTypeClass::Array.GetItem(node.BuildingTypeIndex);
 if(DualBuildingTemp::IsHostedUpgradeType(pType) && !DualBuildingTemp::FindUpgradeHost(pThis,pType))return false;
	if (pThis->CanBuild(pType, false, false) == CanBuildResult::Unbuildable) {
        AIPermanentDefense::Trace(pThis,pType,"can-build-rejected");return false;
    }

	auto const pBuilder = pType->FindFactory(true, true, true, pThis);
	if (!pBuilder || pBuilder->Deactivated || !pBuilder->HasPower) {
        AIPermanentDefense::Trace(pThis,pType,"builder-unavailable");return false;
    }

	if (pType->GetActualCost(pThis) > pThis->Available_Money())
	{
		this->AIDefenseNextPlaceFrame = Unsorted::CurrentFrame + DualBuildingTemp::PlaceRetryInterval;
        AIPermanentDefense::Trace(pThis,pType,"funds-delayed");return false;
	}

	// Keep native node and tech selection. Revalidate this concrete foundation
	// before charging, since prepared nodes may have waited behind another job.
	auto site=node.MapCoords;
	if (AIConstructionPlanner::Manages(pThis,pType) && site!=CellStruct{-1,-1}
		&& !AIConstructionPlanner::DefenseSiteReady(pThis,pType,site))
	{
		if (AIConstructionPlanner::FindSite(pThis,pType,site)!=AIConstructionPlanner::SiteResult::Found)
		{
			this->AIDefenseNextPlaceFrame = Unsorted::CurrentFrame + 8;
			AIPermanentDefense::Trace(pThis,pType,"dispatch-awaiting-site");
			return false;
		}
	}
	this->ProducingDefenseBuildingTypeIndex = node.BuildingTypeIndex;
	this->AIDefenseNodeCoords = site;
	this->AIDefensePlaceAttempts = 0;
	auto const pFactory = GameCreate<FactoryClass>();
	if (!pFactory->DemandProduction(pType, pThis, false))
	{
		GameDelete(pFactory);
		this->ClearAIDefenseFactory();
		return false;
	}

	this->AIDefenseFactory = pFactory;
	node.MapCoords = site;
	pThis->SetPrimaryFactory(pFactory, AbstractType::BuildingType, false, BuildCat::Combat);
	pFactory->Unsuspend(false);
    AIPermanentDefense::Trace(pThis,pType,"production-accepted");
	return true;
}

void HouseExt::ClearAIDefenseFactory()
{
	const int defense = this->ProducingDefenseBuildingTypeIndex;
	if(defense>=0 && defense<BuildingTypeClass::Array.Count && this->Combat.Type==BuildingTypeClass::Array[defense]
		&& this->Combat.TopLeft==this->AIDefenseNodeCoords)
		this->Combat = {};
	auto const pFactory = this->AIDefenseFactory;
	if (pFactory)
	{
		if (this->OwnerObject()->Primary_ForDefenses == pFactory)
			this->OwnerObject()->SetPrimaryFactory(nullptr, AbstractType::BuildingType, false, BuildCat::Combat);

		// Keep the identity until AbandonProduction returns: the abandon hooks
		// must distinguish this line from the native building production slot.
		// If ownership has changed, only relinquish our reference. Its new owner
		// (or native teardown) is responsible for destroying that factory.
		if (pFactory->Owner == this->OwnerObject())
		{
			if (pFactory->Object)
				pFactory->AbandonProduction();

			GameDelete(pFactory);
		}
		this->AIDefenseFactory = nullptr;
	}

	this->ProducingDefenseBuildingTypeIndex = -1;
	this->AIDefenseNodeCoords = CellStruct::Empty;
	this->AIDefensePlaceAttempts = 0;
}

void HouseExt::OnDetach(FactoryClass* pTarget, bool removed)
{
	if (removed && this->AIDefenseFactory == pTarget)
		this->AIDefenseFactory = nullptr;
}

// AI_Building（0x4FE3E0）中的待建节点挑选调用（lea ecx,[ebp+0x5700]; push -1;
// call 0x42EB20，共 0xD 字节），只跳过已接单的防御节点。
// 注意必须整体替换这三条指令——若只替换 call 本身，自定义路径返回时原版
// push 的 -1 参数会残留在栈上，导致函数尾声 ret 读到野地址（实测崩溃）。
DEFINE_HOOK(0x4FE401, HouseClass_AI_BuildingProduction_PickNode, 0xD)
{
	enum { AfterPick = 0x4FE40E };

	GET(HouseClass* const, pThis, EBP);

	AIProduction::RefreshVirtualBuildingPlan(pThis);
	R->EAX(DualBuildingTemp::PickAvailableBuildingNode(pThis));
	return AfterPick;
}

// AI_Building 中"挑选的节点已在生产队列中则移除并重新挑选"的再挑选调用
// （push -1; lea ecx,[ebp+0x5700]; call 0x42EB20，共 0xD 字节），同样换成
// 过滤版挑选循环。
DEFINE_HOOK(0x4FE493, HouseClass_AI_BuildingProduction_RepickNode, 0xD)
{
	enum { AfterRepick = 0x4FE4A0 };

	GET(HouseClass* const, pThis, EBP);

	R->EAX(DualBuildingTemp::PickAvailableBuildingNode(pThis));
	return AfterRepick;
}

// Original: mov eax,[esp+10h]; mov ecx,[eax]; mov [ebp+564Ch],ecx.
// This is AFTER native wall/defense-marker expansion and power-node insertion.
// Non-Combat buildings/upgrades replay all three instructions. Combat jobs are
// handed to the independent slot without touching ProducingBuildingTypeIndex.
DEFINE_HOOK(0x4FEA3C, HouseClass_AI_BuildingProduction_DispatchDefense, 0xC)
{
	enum { AfterDispatch = 0x4FEA48 };
	GET(HouseClass* const, pThis, EBP);
	GET_STACK(BaseNodeClass* const, pNode, 0x10);
	if (pNode && pNode->BuildingTypeIndex >= 0 && pNode->BuildingTypeIndex < BuildingTypeClass::Array.Count
		&& !AITechRoutes::Allows(pThis, BuildingTypeClass::Array[pNode->BuildingTypeIndex])) return AfterDispatch;
	if (pNode && pNode->BuildingTypeIndex >= 0 && pNode->BuildingTypeIndex < BuildingTypeClass::Array.Count
		&& !AIGarrisonDefense::CanStartBuilding(pThis, BuildingTypeClass::Array[pNode->BuildingTypeIndex]))
		return AfterDispatch;
	// A negative defense marker was only expanded by native code after Select.
	// Validate its resolved type before accepting a paid product as well.
	if(AIConstructionPlanner::Enabled(pThis) && pNode && pNode->BuildingTypeIndex>=0
		&& pNode->BuildingTypeIndex<BuildingTypeClass::Array.Count
		&& !AIConstructionPlanner::PrerequisitesReady(pThis,BuildingTypeClass::Array.Items[pNode->BuildingTypeIndex]))
		return AfterDispatch;
	if (!pNode || !DualBuildingTemp::UsesDefenseLine(pThis) || !DualBuildingTemp::IsDefenseLineNode(*pNode))
		return 0;

	HouseExt::Fetch(pThis)->TryStartAIDefenseProduction(*pNode);
	return AfterDispatch;
}
