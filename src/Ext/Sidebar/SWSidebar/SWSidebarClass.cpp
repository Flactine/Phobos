#include "SWSidebarClass.h"
#include "StrictOrder.h"

#include <Ext/House/Body.h>

SWSidebarClass SWSidebarClass::Instance;
CommandClass* SWSidebarClass::Commands[10];

// =============================
// functions

bool SWSidebarClass::AddColumn()
{
	auto& columns = this->Columns;
	const int columnsCount = static_cast<int>(columns.size());

	if (columnsCount >= Phobos::UI::SuperWeaponSidebar_MaxColumns)
		return false;

	const int firstColumn = Phobos::UI::SuperWeaponSidebar_Max;
	const int maxButtons = Phobos::UI::SuperWeaponSidebar_Pyramid ? firstColumn - columnsCount : firstColumn;

	if (maxButtons <= 0)
		return false;

	const int cameoWidth = 60;
	const auto column = GameCreate<SWColumnClass>(maxButtons, 0, 0, cameoWidth + Phobos::UI::SuperWeaponSidebar_Interval, Phobos::UI::SuperWeaponSidebar_CameoHeight);
	column->Zap();
	GScreenClass::Instance.AddButton(column);
	return true;
}

bool SWSidebarClass::RemoveColumn()
{
	auto& columns = this->Columns;

	if (columns.empty())
		return false;

	if (const auto backColumn = columns.back())
	{
		AnnounceInvalidPointer(SWSidebarClass::Instance.CurrentColumn, backColumn);
		GScreenClass::Instance.RemoveButton(backColumn);
		GameDelete(backColumn);

		columns.erase(columns.end() - 1);
		return true;
	}

	return false;
}

void SWSidebarClass::InitClear()
{
	this->CurrentColumn = nullptr;
	this->CurrentButton = nullptr;

	if (const auto toggleButton = this->ToggleButton)
	{
		this->ToggleButton = nullptr;
		GScreenClass::Instance.RemoveButton(toggleButton);
		GameDelete(toggleButton);
	}

	auto& columns = this->Columns;

	for (const auto column : columns)
	{
		column->ClearButtons();
		GScreenClass::Instance.RemoveButton(column);
		GameDelete(column);
	}

	columns.clear();
}

void SWSidebarClass::InitIO()
{
	if (!Phobos::UI::SuperWeaponSidebar || Unsorted::ArmageddonMode)
		return;

	if (const auto pSideExt = SideExt::TryFetch(SideClass::Array.Items[ScenarioClass::Instance->PlayerSideIndex]))
	{
		const auto pOnPCX = pSideExt->SuperWeaponSidebar_OnPCX.GetSurface();
		const auto pOffPCX = pSideExt->SuperWeaponSidebar_OffPCX.GetSurface();
		int width = 0, height = 0;

		if (pOnPCX)
		{
			if (pOffPCX)
			{
				width = std::max(pOnPCX->GetWidth(), pOffPCX->GetWidth());
				height = std::max(pOnPCX->GetHeight(), pOffPCX->GetHeight());
			}
			else
			{
				width = pOnPCX->GetWidth();
				height = pOnPCX->GetHeight();
			}
		}
		else if (pOffPCX)
		{
			width = pOffPCX->GetWidth();
			height = pOffPCX->GetHeight();
		}

		if (width > 0 && height > 0)
		{
			const auto toggleButton = GameCreate<ToggleSWButtonClass>(0, 0, width, height);
			toggleButton->Zap();
			GScreenClass::Instance.AddButton(toggleButton);
			this->ToggleButton = toggleButton;
			toggleButton->UpdatePosition();
		}
	}

	if (!this->ToggleButton)
	{
		const auto toggleButton = GameCreate<ToggleSWButtonClass>(0, 0, 1, 1);
		toggleButton->Flags = GadgetFlag(0);
		toggleButton->IsFake = true;
		toggleButton->Zap();
		GScreenClass::Instance.AddButton(toggleButton);
		this->ToggleButton = toggleButton;
	}

	for (const auto superIdx : ScenarioExt::Global()->SWSidebar_Indices)
		SWSidebarClass::Instance.AddButton(superIdx);
}

SWSidebarSkin SWSidebarSkin::Read()
{
	const int home=ScenarioClass::Instance->PlayerSideIndex;
	const auto* native=SideExt::Fetch(SideClass::Array.GetItem(home));
	SWSidebarSkin skin {native,native,native,0,nullptr};
	static const auto module=GetModuleHandleA("Kaleidoscope.dll");
	using Query=HRESULT(__stdcall*)(int*,int*,int*);
	static const auto query=module ? reinterpret_cast<Query>(GetProcAddress(module,"_Kaleidoscope_Sidebar_QueryYardSkin@12")) : nullptr;
	static const auto band=module ? reinterpret_cast<BandFn>(GetProcAddress(module,"_Kaleidoscope_Sidebar_DrawYardBand@8")) : nullptr;
	int from=home,to=home;
	if (query && query(&from,&to,&skin.Edge)==S_OK && from>=0 && from<SideClass::Array.Count && to>=0 && to<SideClass::Array.Count) {
		skin.From=SideExt::Fetch(SideClass::Array.GetItem(from));
		skin.To=SideExt::Fetch(SideClass::Array.GetItem(to));
		if (from!=to) skin.DrawBand=band;
	}
	return skin;
}

SWSkinImage SWSidebarSkin::Image(PhobosPCXFile SideExt::* file) const
{
	auto* original=(Home->*file).GetSurface();
	auto resolve=[&](const SideExt* side) {
		auto* p=side==Home ? original : (side->*file).GetSurface();
		return p ? p : original;
	};
	auto* from=resolve(From);
	auto* to=To==From ? from : resolve(To);
	return {original ? original : (from ? from : to),from,to,Edge};
}

bool SWSkinImage::Draw(RectangleStruct rect) const
{
	auto* dest=DSurface::Composite;
	if (!dest || rect.Width<=0 || rect.Height<=0) return false;
	const int left=std::max(0,rect.X), top=std::max(0,rect.Y);
	const int right=std::min(dest->Width,rect.X+rect.Width), bottom=std::min(dest->Height,rect.Y+rect.Height);
	if (left>=right || top>=bottom) return false;
	auto draw=[&](BSurface* image,int y0,int y1) {
		if (!image || y1<=y0) return false;
		if (left==rect.X && right-left==image->Width && rect.Width==image->Width &&
			y0==rect.Y && y1-y0==image->Height && rect.Height==image->Height)
			return PCX::Instance.BlitToSurface(&rect,dest,image);
		// The native PCX drawer ignores rectangle size and always paints the entire
		// image. Clip the source rows here, preserving its magenta color key.
		auto* src=static_cast<const WORD*>(image->Lock(0,0));
		if (!src) return false;
		auto* dst=static_cast<WORD*>(dest->Lock(left,y0));
		if (dst) {
			const int sp=image->GetPitch()/2, dp=dest->GetPitch()/2;
			for (int y=y0;y<y1;++y) {
				const WORD* row=src+((y-rect.Y)*image->Height/rect.Height)*sp;
				for (int x=left;x<right;++x) {
					const WORD pixel=row[(x-rect.X)*image->Width/rect.Width];
					if (pixel!=PCX::DefaultTransparentColor) dst[x-left]=pixel;
				}
				dst+=dp;
			}
			dest->Unlock();
		}
		image->Unlock();
		return dst!=nullptr;
	};
	if (From==To || bottom<=Edge || top>=Edge) return draw(bottom<=Edge ? To : From,top,bottom);
	const bool upper=draw(To,top,Edge);
	return draw(From,Edge,bottom) || upper;
}

void SWSidebarClass::DrawInfo() const
{
	if (Columns.empty() || !ScenarioClass::Instance || ScenarioClass::Instance->PlayerSideIndex<0
		|| ScenarioClass::Instance->PlayerSideIndex>=SideClass::Array.Count) return;
	const auto skin=SWSidebarSkin::Read();
	if (SWSidebarClass::IsEnabled())
	{
		for (const auto column : this->Columns)
		{
			column->DrawInfo(skin);

			for (const auto button : column->Buttons)
				button->DrawInfo();
			if (skin.DrawBand) {
				const RectangleStruct area {column->X,column->Y,column->Width,column->Height};
				skin.DrawBand(DSurface::Composite,&area);
			}
		}
	}

	if (const auto toggle = this->ToggleButton)
		toggle->DrawInfo(skin);
}

bool SWSidebarClass::AddButton(int superIdx)
{
	if (!Phobos::UI::SuperWeaponSidebar || this->DisableEntry)
		return false;

	const auto pSWType = SuperWeaponTypeClass::Array.GetItemOrDefault(superIdx);

	if (!pSWType)
		return false;

	const auto pSWExt = SWTypeExt::Fetch(pSWType);

	if (!pSWExt->SW_ShowCameo)
		return false;

	if (!pSWExt->SuperWeaponSidebar_Allow.Get(RulesExt::Global()->SuperWeaponSidebar_AllowByDefault))
		return false;

	const unsigned int ownerBits = 1u << HouseClass::CurrentPlayer->Type->ArrayIndex;

	if ((pSWExt->SuperWeaponSidebar_RequiredHouses & ownerBits) == 0)
		return false;

	if (pSWExt->SuperWeaponSidebar_Significance < Phobos::Config::SuperWeaponSidebar_RequiredSignificance)
		return false;

	auto& columns = this->Columns;

	if (columns.empty() && !this->AddColumn())
		return false;

	if (std::ranges::any_of(columns, [superIdx](SWColumnClass* column) { return std::ranges::any_of(column->Buttons, [superIdx](SWButtonClass* button) { return button->SuperIndex == superIdx; }); }))
		return true;

	return columns.back()->AddButton(superIdx);
}

bool SWSidebarClass::Before(int left, int right)
{
 const unsigned int ownerBits = 1u << HouseClass::CurrentPlayer->Type->ArrayIndex;
 const auto a = SWTypeExt::TryFetch(SuperWeaponTypeClass::Array.GetItemOrDefault(left));
 const auto b = SWTypeExt::TryFetch(SuperWeaponTypeClass::Array.GetItemOrDefault(right));
 return SWSidebarOrder::Before(left, right,
  a && (a->SuperWeaponSidebar_PriorityHouses & ownerBits),
  b && (b->SuperWeaponSidebar_PriorityHouses & ownerBits),
  [](int x, int y) { return BuildType::SortsBefore(AbstractType::Special, x, AbstractType::Special, y); });
}

void SWSidebarClass::SortButtons()
{
	auto& columns = this->Columns;

	if (columns.empty())
	{
		if (const auto toggleButton = this->ToggleButton)
			toggleButton->UpdatePosition();

		return;
	}

	std::vector<SWButtonClass*> vec_Buttons;
	vec_Buttons.reserve(this->GetMaximumButtonCount());

	for (const auto column : columns)
	{
		for (const auto button : column->Buttons)
			vec_Buttons.emplace_back(button);

		column->ClearButtons(false);
	}

	std::stable_sort(vec_Buttons.begin(), vec_Buttons.end(), [](const auto a, const auto b)
		{ return Before(a->SuperIndex, b->SuperIndex); });

	const auto pTopPCX = SideExt::Fetch(SideClass::Array.Items[ScenarioClass::Instance->PlayerSideIndex])->SuperWeaponSidebar_TopPCX.GetSurface();
	const int buttonCount = static_cast<int>(vec_Buttons.size());
	const int cameoWidth = 60, cameoHeight = 48;
	const int firstColumn = Phobos::UI::SuperWeaponSidebar_Max;
	const int cameoHarfInterval = (Phobos::UI::SuperWeaponSidebar_CameoHeight - cameoHeight) / 2;
	int location_Y = (DSurface::ViewBounds.Height - std::min(buttonCount, firstColumn) * Phobos::UI::SuperWeaponSidebar_CameoHeight) / 2;
	Point2D location = { Phobos::UI::SuperWeaponSidebar_LeftOffset, location_Y + cameoHarfInterval };
	int rowIdx = 0, columnIdx = 0;

	for (const auto button : vec_Buttons)
	{
		const auto column = columns[columnIdx];

		if (rowIdx == 0)
			column->SetPosition(location.X - Phobos::UI::SuperWeaponSidebar_LeftOffset, location_Y - (pTopPCX ? pTopPCX->GetHeight() : 0));

		column->Buttons.emplace_back(button);
		button->SetColumn(columnIdx);
		button->SetPosition(location.X, location.Y);
		rowIdx++;

		const int currentCapacity = Phobos::UI::SuperWeaponSidebar_Pyramid ? firstColumn - columnIdx : firstColumn;

		if (rowIdx >= currentCapacity)
		{
			rowIdx = 0;
			columnIdx++;

			if (Phobos::UI::SuperWeaponSidebar_Pyramid)
				location_Y += Phobos::UI::SuperWeaponSidebar_CameoHeight / 2;

			location.X += cameoWidth + Phobos::UI::SuperWeaponSidebar_Interval;
			location.Y = location_Y + cameoHarfInterval;
		}
		else
		{
			location.Y += Phobos::UI::SuperWeaponSidebar_CameoHeight;
		}
	}

	for (const auto column : columns)
		column->SetHeight(column->Buttons.size() * Phobos::UI::SuperWeaponSidebar_CameoHeight);
}

int SWSidebarClass::GetMaximumButtonCount()
{
	const int firstColumn = Phobos::UI::SuperWeaponSidebar_Max;

	if (Phobos::UI::SuperWeaponSidebar_Pyramid)
	{
		const int columns = std::min(firstColumn, Phobos::UI::SuperWeaponSidebar_MaxColumns);
		return (firstColumn + (firstColumn - (columns - 1))) * columns / 2;
	}

	return firstColumn * Phobos::UI::SuperWeaponSidebar_MaxColumns;
}

bool SWSidebarClass::IsEnabled()
{
	return ScenarioExt::Global()->SWSidebar_Enable;
}

void SWSidebarClass::RecheckCameo()
{
	auto& sidebar = SWSidebarClass::Instance;
	auto& super = HouseClass::CurrentPlayer->Supers;
	bool& recheckTechTree = HouseClass::CurrentPlayer->RecheckTechTree;

	for (const auto& column : sidebar.Columns)
	{
		std::vector<int> removeButtons;
		removeButtons.reserve(column->Buttons.size());

		for (const auto& button : column->Buttons)
		{
			if (super[button->SuperIndex]->IsPresent)
				continue;

			removeButtons.push_back(button->SuperIndex);
		}

		if (removeButtons.size())
			recheckTechTree = true;

		for (const auto& index : removeButtons)
			column->RemoveButton(index);
	}

	sidebar.SortButtons();
	int removes = 0;

	for (const auto& column : sidebar.Columns)
	{
		if (column->Buttons.empty())
			++removes;
	}

	for (; removes > 0; --removes)
		sidebar.RemoveColumn();

	if (const auto toggleButton = sidebar.ToggleButton)
		toggleButton->UpdatePosition();
}

// Hooks

DEFINE_HOOK(0x4F92FB, HouseClass_UpdateTechTree_SWSidebar, 0x7)
{
	enum { SkipGameCode = 0x4F9302 };

	GET(HouseClass*, pHouse, ESI);

	pHouse->AISupers();

	if (pHouse->IsCurrentPlayer())
		SWSidebarClass::RecheckCameo();

	return SkipGameCode;
}

DEFINE_HOOK(0x6A6316, SidebarClass_AddCameo_SuperWeapon_SWSidebar, 0x6)
{
	enum { ReturnFalse = 0x6A65FF };

	GET_STACK(AbstractType, whatAmI, STACK_OFFSET(0x14, 0x4));

	if (whatAmI != AbstractType::Special && whatAmI != AbstractType::SuperWeaponType && whatAmI != AbstractType::Super)
		return 0;

	GET_STACK(const int, index, STACK_OFFSET(0x14, 0x8));

	if (SWSidebarClass::Instance.AddButton(index))
	{
		ScenarioExt::Global()->SWSidebar_Indices.emplace_back(index);
		return ReturnFalse;
	}

	return 0;
}

DEFINE_HOOK(0x6AA790, StripClass_RecheckCameo_RemoveCameo, 0x6)
{
	enum { ShouldRemove = 0x6AA7B6, ShouldNotRemove = 0x6AAA68 };

	GET(BuildType*, pItem, ESI);
	const auto pCurrent = HouseClass::CurrentPlayer;
	const auto& supers = pCurrent->Supers;

	if (supers.ValidIndex(pItem->ItemIndex) && supers[pItem->ItemIndex]->IsPresent)
	{
		if (SWSidebarClass::Instance.AddButton(pItem->ItemIndex))
			ScenarioExt::Global()->SWSidebar_Indices.emplace_back(pItem->ItemIndex);
		else
			return ShouldNotRemove;
	}

	return ShouldRemove;
}
