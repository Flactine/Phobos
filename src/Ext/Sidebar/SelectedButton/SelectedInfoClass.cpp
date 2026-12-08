#include "SelectedInfoClass.h"

#include <algorithm>

#include <AircraftClass.h>
#include <FactoryClass.h>
#include <SpawnManagerClass.h>
#include <SuperClass.h>
#include <MessageListClass.h>
#include <CCINIClass.h>
#include <Drawing.h>
#include <FileFormats/SHP.h>
#include <Interop/CampaignCinematic.h>
#include <WWMouseClass.h>

#include <Ext/Side/Body.h>
#include <Ext/BuildingType/Body.h>

SelectedInfoClass SelectedInfoClass::Instance;

namespace
{
	class ProtocolFooterButton final : public GadgetClass
	{
	public:
		using StatusFn = HRESULT (__stdcall*)(int*, int*);
		using ToggleFn = void (__stdcall*)();

		ProtocolFooterButton(SHPStruct* shape, ConvertClass* palette, StatusFn status, ToggleFn toggle)
			: GadgetClass(0, 0, shape->Width, shape->Height, GadgetFlag::LeftPress | GadgetFlag::LeftRelease, true),
			Shape(shape), Palette(palette), Status(status), Toggle(toggle) { }

		bool Draw(bool) override { return true; }
		void OnMouseEnter() override
		{
			if (!Visible()) return;
			Hovered = true;
			SelectedInfoClass::Instance.IsHovering = true;
			MouseClass::Instance.UpdateCursor(MouseCursorType::Default, false);
		}
		void OnMouseLeave() override
		{
			if (Hovered) SelectedInfoClass::Instance.IsHovering = false;
			Hovered = Pressed = false;
		}
		bool Visible() const
		{
			return CanDraw() && Status(nullptr, nullptr) == S_OK;
		}
		bool Action(GadgetFlag flags, DWORD* key, KeyModifier modifier) override
		{
			if (!Visible()) { Pressed = false; return false; }
			if (flags & GadgetFlag::LeftPress) Pressed = true;
			const auto point = WWMouseClass::Instance->XY1;
			const bool inside = point.X >= X && point.X < X + Width && point.Y >= Y && point.Y < Y + Height;
			const bool activate = (flags & GadgetFlag::LeftRelease) && Pressed && inside;
			if (flags & GadgetFlag::LeftRelease) Pressed = false;
			GadgetClass::Action(flags, key, modifier);
			if (activate) Toggle();
			return true;
		}
		void DrawInfo()
		{
			int points = -1, progress = -1;
			if (!CanDraw() || Status(&points, &progress) != S_OK) return;

			auto* surface = DSurface::Composite;
			const Point2D position{X, Y};
			const RectangleStruct clip{0, 0, X + Width, Y + Height};
			const int frame = Pressed ? 1 : Hovered && Shape->Frames > 3 ? 3 : 0;
			surface->DrawSHP(Palette, Shape, frame, &position, &clip, BlitterFlags::bf_400,
				0, 0, ZGradient::Ground, 1000, 0, nullptr, 0, 0, 0);

			if (progress >= 0)
			{
				RectangleStruct bar{X + 3, Y + Height - 3, Width - 6, 1};
				surface->FillRect(&bar, Drawing::RGB_To_Int(ColorStruct(24, 24, 28)));
				bar.Width = bar.Width * progress / 1000;
				if (bar.Width > 0) surface->FillRect(&bar, Drawing::RGB_To_Int(ColorStruct(226, 192, 105)));
			}
			if (points >= 0)
			{
				wchar_t label[5];
				if (points <= 999) swprintf_s(label, L"%d", points);
				else wcscpy_s(label, L"999+");
				RectangleStruct bounds{X + 11, Y + 1, Width - 13, Height - 3};
				Point2D textPosition{bounds.Width - 1, 1};
				surface->DrawTextA(label, &bounds, &textPosition, Drawing::RGB_To_Int(248, 227, 171), 0,
					TextPrintType::Point6 | TextPrintType::Right | TextPrintType::FullShadow);
			}
		}
	private:
		bool CanDraw() const
		{
			return !Disabled && Game::SpecialDialog == 0 && !ScenarioClass::Instance->UserInputLocked
				&& !CampaignCinematicInterop::HideHud();
		}
		SHPStruct* Shape;
		ConvertClass* Palette;
		StatusFn Status;
		ToggleFn Toggle;
		bool Hovered = false;
		bool Pressed = false;
	};
	ProtocolFooterButton* ProtocolButton = nullptr;
	CustomPalette ProtocolButtonPalette;

	void LayoutProtocolButton(const SelectedInfoClass& info, int footerWidth)
	{
		if (!ProtocolButton || !info.MainBottom) return;
		ProtocolButton->X = info.MainBottom->X + footerWidth - 2;
		ProtocolButton->Y = info.MainBottom->Y + (info.MainBottom->Height - ProtocolButton->Height) / 2;
		ProtocolButton->Disabled = !Phobos::Config::SelectedDisplay_Enable || info.ObserverFooterOnly
			|| ProtocolButton->X + ProtocolButton->Width > DSurface::Composite->GetWidth() - 150;
	}

	void InitProtocolButton(const SideExt& side)
	{
		const auto companion = GetModuleHandleW(L"Kaleidoscope.dll");
		if (!companion) return;
		const auto status = reinterpret_cast<ProtocolFooterButton::StatusFn>(
			GetProcAddress(companion, "_Kaleidoscope_GetSelectedProtocolStatus@8"));
		const auto toggle = reinterpret_cast<ProtocolFooterButton::ToggleFn>(
			GetProcAddress(companion, "_Kaleidoscope_OpenSelectedProtocolButton@0"));
		if (!status || !toggle) return;

		char filename[64]{};
		if (!CCINIClass::INI_UIMD.ReadString("Sidebar", "SelectedDisplay.ProtocolButton", "", filename, sizeof(filename)))
			return;
		auto* shape = FileSystem::LoadSHPFile(filename);
		if (!shape || shape->Width < 24 || shape->Width > 80 || shape->Height < 13
			|| shape->Height > SelectedInfoClass::FooterHeight || shape->Frames < 3)
			return;
		ProtocolButtonPalette.LoadFromINI(&CCINIClass::INI_UIMD, "Sidebar", "SelectedDisplay.ProtocolButtonPalette");
		auto* palette = ProtocolButtonPalette.GetOrDefaultConvert(
			side.SelectedInfo_Palette.GetOrDefaultConvert(FileSystem::ANIM_PAL));
		if (!palette) return;
		shape->Load();
		ProtocolButton = GameCreate<ProtocolFooterButton>(shape, palette, status, toggle);
		ProtocolButton->Disabled = true;
		ProtocolButton->Zap();
		GScreenClass::Instance.AddButton(ProtocolButton);
	}

	bool UseObserverFooter(bool hasSelection)
	{
		return !hasSelection && (Game::ObserverMode || HouseClass::IsCurrentPlayerObserver());
	}

	UniqueGamePtr<BSurface> MakeFooterSkin(BSurface& panel, int extraWidth)
	{
		constexpr int footerHeight = SelectedInfoClass::FooterHeight;
		constexpr int endCapWidth = 15;
		const int width = panel.GetWidth();
		const int bodyWidth = width - endCapWidth;
		const int sourcePitch = panel.GetPitch();
		if (panel.GetBytesPerPixel() != sizeof(WORD) || sourcePitch < width * int(sizeof(WORD)))
			return {};

		UniqueGamePtr<BSurface> footer(GameCreate<BSurface>(width + extraWidth, footerHeight));
		const int destPitch = footer->GetPitch();
		if (destPitch < (width + extraWidth) * int(sizeof(WORD)))
			return {};
		const auto* source = static_cast<const unsigned char*>(panel.Lock(0, 0));
		if (!source)
			return {};
		auto* dest = static_cast<unsigned char*>(footer->Lock(0, 0));

		if (dest)
		{
			for (int y = 0; y < footerHeight; ++y)
			{
				const auto* row = reinterpret_cast<const WORD*>(
					source + (panel.GetHeight() - footerHeight + y) * sourcePitch);
				auto* output = reinterpret_cast<WORD*>(dest + y * destPitch);
				std::copy_n(row, bodyWidth, output);
				// Extend the trim before its right end cap, leaving room for
				// the expand and paging buttons.
				std::fill_n(output + bodyWidth, extraWidth, row[bodyWidth - 1]);
				std::copy_n(row + bodyWidth, endCapWidth, output + bodyWidth + extraWidth);
			}
			footer->Unlock();
		}
		panel.Unlock();
		if (!dest)
			return {};
		return footer;
	}
}

DEFINE_EXPORT(HRESULT, Phobos_GetSelectedProtocolButton, RectangleStruct* bounds)
{
	if (bounds) *bounds = {};
	if (!ProtocolButton) return S_FALSE;
	if (bounds && ProtocolButton->Visible())
		*bounds = {ProtocolButton->X, ProtocolButton->Y, ProtocolButton->Width, ProtocolButton->Height};
	return S_OK;
}

void SelectedInfoClass::InitClear()
{
	if (ProtocolButton)
	{
		GScreenClass::Instance.RemoveButton(ProtocolButton);
		GameDelete(ProtocolButton);
		ProtocolButton = nullptr;
	}
	ProtocolButtonPalette = {};
	if (this->MainColumn)
	{
		GScreenClass::Instance.RemoveButton(this->MainColumn);
		GameDelete(this->MainColumn);
		this->MainColumn = nullptr;
	}

	if (this->PushButton)
	{
		GScreenClass::Instance.RemoveButton(this->PushButton);
		GameDelete(this->PushButton);
		this->PushButton = nullptr;
	}

	if (this->AmmoButton)
	{
		GScreenClass::Instance.RemoveButton(this->AmmoButton);
		GameDelete(this->AmmoButton);
		this->AmmoButton = nullptr;
	}

	if (this->MainCameo)
	{
		GScreenClass::Instance.RemoveButton(this->MainCameo);
		GameDelete(this->MainCameo);
		this->MainCameo = nullptr;
	}

	if (this->InfoIconA)
	{
		GScreenClass::Instance.RemoveButton(this->InfoIconA);
		GameDelete(this->InfoIconA);
		this->InfoIconA = nullptr;
	}

	if (this->InfoIconD)
	{
		GScreenClass::Instance.RemoveButton(this->InfoIconD);
		GameDelete(this->InfoIconD);
		this->InfoIconD = nullptr;
	}

	if (this->InfoIconS)
	{
		GScreenClass::Instance.RemoveButton(this->InfoIconS);
		GameDelete(this->InfoIconS);
		this->InfoIconS = nullptr;
	}

	if (this->MainBottom)
	{
		GScreenClass::Instance.RemoveButton(this->MainBottom);
		GameDelete(this->MainBottom);
		this->MainBottom = nullptr;
	}

	if (this->ToggleV)
	{
		GScreenClass::Instance.RemoveButton(this->ToggleV);
		GameDelete(this->ToggleV);
		this->ToggleV = nullptr;
	}

	if (this->ToggleE)
	{
		GScreenClass::Instance.RemoveButton(this->ToggleE);
		GameDelete(this->ToggleE);
		this->ToggleE = nullptr;
	}

	if (this->ScrollL)
	{
		GScreenClass::Instance.RemoveButton(this->ScrollL);
		GameDelete(this->ScrollL);
		this->ScrollL = nullptr;
	}

	if (this->ScrollR)
	{
		GScreenClass::Instance.RemoveButton(this->ScrollR);
		GameDelete(this->ScrollR);
		this->ScrollR = nullptr;
	}

	for (int i = 0; i < 20; ++i)
	{
		if (auto& pButton = this->Cameos[i])
		{
			GScreenClass::Instance.RemoveButton(pButton);
			GameDelete(pButton);
			pButton = nullptr;
		}
	}

	this->CompactFooterSkin.reset();
	this->MultiFooterSkin.reset();
	this->PanelSkin = nullptr;
	this->IdleEmblem = nullptr;
	this->ExtraWidth = 0;
	this->MaxCameo = 0;
	this->Current = 0;
	this->ShouldUpdate = false;
	this->SingleSelect = true;
	this->ObtainSelect = false;
	this->IsHovering = false;
	this->ObserverFooterOnly = false;
}

void SelectedInfoClass::InitIO()
{
	if (Unsorted::ArmageddonMode)
		return;

	const auto pSideExt = SideExt::Fetch(SideClass::Array.Items[ScenarioClass::Instance->PlayerSideIndex]);
	const auto pBottomSHP = pSideExt->SelectedInfo_Bottom.Get();

	if (!pBottomSHP || pBottomSHP->Frames < 3)
		return;

	const auto viewportWidth = DSurface::Composite->GetWidth() - 150;
	const auto pPanel = pSideExt->SelectedInfo_PanelPCX.GetSurface();
	if (pPanel && pPanel->GetWidth() >= CompactFooterWidth && pPanel->GetWidth() <= viewportWidth
		&& pPanel->GetHeight() == MainHeight + FooterHeight)
	{
		this->PanelSkin = pPanel;
		this->ExtraWidth = pPanel->GetWidth() - CompactFooterWidth;
		this->CompactFooterSkin = MakeFooterSkin(*pPanel, 0);
		if (pPanel->GetWidth() + MultiControlsWidth <= viewportWidth)
			this->MultiFooterSkin = MakeFooterSkin(*pPanel, MultiControlsWidth);
	}

	const auto pEmblem = pSideExt->SelectedInfo_EmblemPCX.GetSurface();
	if (pEmblem && pEmblem->GetWidth() == CameoWidth && pEmblem->GetHeight() == CameoHeight)
		this->IdleEmblem = pEmblem;

	// The command bar reserves 32 pixels. Its art starts below the transparent
	// top edge, so bring the skinned footer down into that padding.
	const auto bottom = DSurface::Composite->GetHeight() - 32 + (this->PanelSkin ? 4 : 0);
	const auto extra = this->ExtraWidth;

	if (pSideExt->SelectedInfo_Main.Get() || this->PanelSkin || this->IdleEmblem)
	{
		{
			const auto pButton = GameCreate<SelectedColumnClass>(0, bottom - MainHeight - FooterHeight,
				this->PanelSkin ? this->PanelSkin->GetWidth() : MainWidth, MainHeight);
			pButton->Zap();
			GScreenClass::Instance.AddButton(pButton);
			this->MainColumn = pButton;
		}

		if (const auto pButtonSHP = pSideExt->SelectedInfo_Button.Get())
		{
			if (pButtonSHP->Frames >= 7)
			{
				{
					const auto pButton = GameCreate<SelectedButtonClass>(0, 197 + extra, bottom - 79);
					pButton->Zap();
					GScreenClass::Instance.AddButton(pButton);
					this->PushButton = pButton;
				}

				{
					const auto pButton = GameCreate<SelectedButtonClass>(1, 197 + extra, bottom - 50);
					pButton->Zap();
					GScreenClass::Instance.AddButton(pButton);
					this->AmmoButton = pButton;
				}
			}
		}

		{
			const auto pButton = GameCreate<SelectedMainCameoClass>(6, bottom - 95);
			pButton->Zap();
			GScreenClass::Instance.AddButton(pButton);
			this->MainCameo = pButton;
		}

		if (const auto pBuffSHP = pSideExt->SelectedInfo_Buff.Get())
		{
			if (pBuffSHP->Frames >= 15)
			{
				{
					const auto pButton = GameCreate<SelectedNotButtonClass>(0, 179 + extra, bottom - 93);
					pButton->Zap();
					GScreenClass::Instance.AddButton(pButton);
					this->InfoIconA = pButton;
				}

				{
					const auto pButton = GameCreate<SelectedNotButtonClass>(1, 179 + extra, bottom - 77);
					pButton->Zap();
					GScreenClass::Instance.AddButton(pButton);
					this->InfoIconD = pButton;
				}

				{
					const auto pButton = GameCreate<SelectedNotButtonClass>(2, 179 + extra, bottom - 61);
					pButton->Zap();
					GScreenClass::Instance.AddButton(pButton);
					this->InfoIconS = pButton;
				}
			}
		}
	}

	InitProtocolButton(*pSideExt);
	{
		const auto pButton = GameCreate<SelectedBottomClass>(0, bottom - 21, 289, 21);
		pButton->Zap();
		GScreenClass::Instance.AddButton(pButton);
		this->MainBottom = pButton;
	}

	{
		const auto pButton = GameCreate<SelectedToggleClass>(0, Phobos::Config::SelectedDisplay_Enable ? 238 + extra : 2, bottom - 17);
		pButton->Zap();
		GScreenClass::Instance.AddButton(pButton);
		this->ToggleV = pButton;
	}

	{
		const auto pButton = GameCreate<SelectedToggleClass>(1, 250, bottom - 17);
		pButton->Zap();
		GScreenClass::Instance.AddButton(pButton);
		this->ToggleE = pButton;
	}

	{
		const auto pButton = GameCreate<SelectedScrollClass>(0, 262, bottom - 17);
		pButton->Zap();
		GScreenClass::Instance.AddButton(pButton);
		this->ScrollL = pButton;
	}

	{
		const auto pButton = GameCreate<SelectedScrollClass>(1, 274, bottom - 17);
		pButton->Zap();
		GScreenClass::Instance.AddButton(pButton);
		this->ScrollR = pButton;
	}

	Point2D position { 0, (bottom - 69) };

	for (int i = 0; i < 20; ++i)
	{
		const auto pButton = GameCreate<SelectedCameoClass>(i, position.X, position.Y);
		position.X += 60;

		pButton->Zap();
		GScreenClass::Instance.AddButton(pButton);
		this->Cameos[i] = pButton;
	}

	this->ShouldUpdate = true;
	this->MaxCameo = std::min(Phobos::Config::SelectedDisplay_MaxCameo, (DSurface::Composite->GetWidth() - 150) / 60);

	for (int i = this->GetMaxCameo(); i < 20; ++i)
	{
		if (const auto& pButton = this->Cameos[i])
			pButton->Disabled = true;
	}
	if (UseObserverFooter(this->ObtainSelect))
		this->UpdateVisible();
}

void SelectedInfoClass::SwitchExpand()
{
	if (!Phobos::Config::SelectedDisplay_Enable)
		return;

	if (this->ShouldUpdate)
		this->UpdateSelected();

	if (this->ObserverFooterOnly)
		return;

	Phobos::Config::SelectedDisplay_Expand = !Phobos::Config::SelectedDisplay_Expand;
	VocClass::PlayGlobal(RulesClass::Instance->GUIMainButtonSound, 0x2000, 1.0);
	this->UpdateVisible();
	this->ShouldUpdate = true;
}

void SelectedInfoClass::SwitchVisible()
{
	Phobos::Config::SelectedDisplay_Enable = !Phobos::Config::SelectedDisplay_Enable;
	VocClass::PlayGlobal(RulesClass::Instance->GUIMainButtonSound, 0x2000, 1.0);
	this->UpdateVisible();

	if (Phobos::Config::SelectedDisplay_Enable)
		this->ShouldUpdate = true;
}

void SelectedInfoClass::UpdateVisible()
{
	const bool enable = Phobos::Config::SelectedDisplay_Enable;
	const bool footerOnly = UseObserverFooter(this->ObtainSelect);
	if (this->ObserverFooterOnly != footerOnly)
	{
		this->ObserverFooterOnly = footerOnly;
		this->IsHovering = false;
	}

	auto disabled = !enable || !this->SingleSelect || !this->ObtainSelect;

	if (const auto& pButton = this->MainColumn)
		pButton->Disabled = footerOnly || (disabled && (!enable || !this->SingleSelect || (!this->PanelSkin && !this->IdleEmblem)));

	if (const auto& pButton = this->PushButton)
		pButton->Disabled = disabled;

	if (const auto& pButton = this->AmmoButton)
		pButton->Disabled = disabled;

	if (const auto& pButton = this->MainCameo)
		pButton->Disabled = disabled;

	if (const auto& pButton = this->InfoIconA)
		pButton->Disabled = disabled;

	if (const auto& pButton = this->InfoIconD)
		pButton->Disabled = disabled;

	if (const auto& pButton = this->InfoIconS)
		pButton->Disabled = disabled;

	disabled = !enable || this->SingleSelect;
	int size = this->CurrentSelectCameo.size();
	int cameoCount = 0;

	if (size == 1 || Phobos::Config::SelectedDisplay_Expand)
		size = this->CurrentSelectTechno.size();

	for (int i = 0; i < this->GetMaxCameo(); ++i)
	{
		if (const auto& pButton = this->Cameos[i])
			pButton->Disabled = disabled || (i >= size);
	}

	const int overflow = size - this->GetMaxCameo();

	if (overflow > 0)
	{
		if (this->Current > overflow)
			this->Current = overflow;

		cameoCount = this->GetMaxCameo();
	}
	else
	{
		this->Current = 0;
		cameoCount = size;
	}

	const bool compact = footerOnly || this->SingleSelect;
	const bool hasSkin = footerOnly ? bool(this->CompactFooterSkin)
		: (this->SingleSelect ? this->PanelSkin != nullptr : bool(this->MultiFooterSkin));
	const int extra = hasSkin ? this->ExtraWidth : 0;
	const int footerWidth = CompactFooterWidth + extra + (compact ? 0 : MultiControlsWidth);
	if (const auto& pButton = this->MainBottom)
		pButton->Width = std::max(enable ? footerWidth : 17, cameoCount * CameoWidth);
	LayoutProtocolButton(*this, footerWidth);

	if (const auto& pButton = this->ToggleV)
		pButton->X = enable ? 238 + extra : 2;

	if (const auto& pButton = this->ToggleE)
	{
		pButton->X = 250 + extra;
		pButton->Disabled = disabled;
	}

	if (const auto& pButton = this->ScrollL)
	{
		pButton->X = 262 + extra;
		pButton->Disabled = disabled;
	}

	if (const auto& pButton = this->ScrollR)
	{
		pButton->X = 274 + extra;
		pButton->Disabled = disabled;
	}
}

void SelectedInfoClass::UpdateSelected()
{
	this->ShouldUpdate = false;

	if (this->CurrentSelectCameo.size())
		this->CurrentSelectCameo.clear();

	if (this->CurrentSelectTechno.size())
		this->CurrentSelectTechno.clear();

	{
		std::map<int, SelectRecordStruct> CurrentSelectBuffer;

		for (const auto& pCurrent : ObjectClass::CurrentObjects)
		{
			if (const auto pType = pCurrent->GetTechnoType())
			{
				const auto count = CurrentSelectBuffer.contains(pType->UniqueID) ? CurrentSelectBuffer.at(pType->UniqueID).Count : 0;
				CurrentSelectBuffer[pType->UniqueID] = SelectRecordStruct { TechnoTypeExt::Fetch(pType), count + 1 };
				this->CurrentSelectTechno.emplace_back(TechnoExt::Fetch(static_cast<TechnoClass*>(pCurrent)));
			}
		}

		if (CurrentSelectBuffer.size())
		{
			for (const auto& [ID, Record] : CurrentSelectBuffer)
				this->UpdateRecordCameo(Record);
		}
	}

	std::sort(this->CurrentSelectTechno.begin(), this->CurrentSelectTechno.end(),
		[](const TechnoExt* const pSelectA, const TechnoExt* const pSelectB)
		{
			const auto uniqueA = pSelectA->TypeExtData->OwnerObject()->UniqueID;
			const auto uniqueB = pSelectB->TypeExtData->OwnerObject()->UniqueID;
			if (uniqueA < uniqueB) return true;
			if (uniqueA > uniqueB) return false;
			return pSelectA->OwnerObject()->UniqueID < pSelectB->OwnerObject()->UniqueID;
		});

	const auto size = this->CurrentSelectTechno.size();
	this->SingleSelect = size <= 1;
	this->ObtainSelect = size > 0;
	this->UpdateVisible();
}

void SelectedInfoClass::UpdateRecordCameo(const SelectRecordStruct& Record)
{
	const auto groupID = Record.TypeExt->GetSelectionGroupID();
	const int currentCounts = this->CurrentSelectCameo.size();

	for (int i = 0; i < currentCounts; ++i)
	{
		if (this->CurrentSelectCameo[i].TypeExt->GetSelectionGroupID() == groupID)
		{
			this->CurrentSelectCameo[i].Count += Record.Count;
			return;
		}
	}

	this->CurrentSelectCameo.push_back(Record);
}

void SelectedInfoClass::DrawInfo()
{
	const bool enabled = Phobos::Config::SelectedDisplay_Enable;
	if (enabled && this->ShouldUpdate)
		this->UpdateSelected();
	else if (this->ObserverFooterOnly != UseObserverFooter(this->ObtainSelect))
		this->UpdateVisible();

	const bool drawAll = enabled && !this->ObserverFooterOnly;
	if (drawAll)
	{
		if (this->SingleSelect && this->MainColumn && (this->ObtainSelect || this->PanelSkin || this->IdleEmblem))
			this->MainColumn->DrawInfo();

		if (this->ObtainSelect)
		{
			if (this->SingleSelect)
			{
				if (const auto& pButton = this->PushButton)
					pButton->DrawInfo();

				if (const auto& pButton = this->AmmoButton)
					pButton->DrawInfo();

				if (const auto& pButton = this->InfoIconA)
					pButton->DrawInfo();

				if (const auto& pButton = this->InfoIconD)
					pButton->DrawInfo();

				if (const auto& pButton = this->InfoIconS)
					pButton->DrawInfo();
			}
			else
			{
				for (int i = 0; i < this->GetMaxCameo(); ++i)
				{
					if (const auto& pButton = this->Cameos[i])
						pButton->DrawInfo();
				}
			}
		}
	}

	if (const auto& pButton = this->MainBottom)
		pButton->DrawInfo();
	if (ProtocolButton)
		ProtocolButton->DrawInfo();

	if (const auto& pButton = this->ToggleV)
		pButton->DrawInfo();

	if (drawAll && !this->SingleSelect)
	{
		if (const auto& pButton = this->ToggleE)
			pButton->DrawInfo();

		if (const auto& pButton = this->ScrollL)
			pButton->DrawInfo();

		if (const auto& pButton = this->ScrollR)
			pButton->DrawInfo();
	}
}

BSurface* SelectedInfoClass::SearchMissingCameo(AbstractType absType, SHPStruct* pSHP)
{
	const auto pRulesExt = RulesExt::Global();
	const auto pCameoRef = pSHP->AsReference();
	char pFilename[0x20];
	strcpy_s(pFilename, pRulesExt->MissingCameo.data());
	_strlwr_s(pFilename);

	if (!_stricmp(pCameoRef->Filename, GameStrings::XXICON_SHP))
	{
		if (absType == AbstractType::InfantryType)
		{
			if (const auto MissingCameoPCX = pRulesExt->SelectedInfantryMissingPCX.GetSurface())
				return MissingCameoPCX;
		}
		else if (absType == AbstractType::UnitType)
		{
			if (const auto MissingCameoPCX = pRulesExt->SelectedVehicleMissingPCX.GetSurface())
				return MissingCameoPCX;
		}
		else if (absType == AbstractType::AircraftType)
		{
			if (const auto MissingCameoPCX = pRulesExt->SelectedAircraftMissingPCX.GetSurface())
				return MissingCameoPCX;
		}
		else if (absType == AbstractType::BuildingType)
		{
			if (const auto MissingCameoPCX = pRulesExt->SelectedBuildingMissingPCX.GetSurface())
				return MissingCameoPCX;
		}

		if (strstr(pFilename, ".pcx"))
		{
			PCX::Instance.LoadFile(pFilename);

			if (const auto MissingCameoPCX = PCX::Instance.GetSurface(pFilename))
				return MissingCameoPCX;
		}
	}

	return nullptr;
}

void SelectedInfoClass::GetValuesForDisplay(TechnoClass* pThis, ObjectTypeClass* pFakeType, DisplayInfoType infoType, int& value, int& maxValue, int infoIndex)
{
	const auto pTrueType = pThis->GetTechnoType();

	if (pTrueType == pFakeType)
	{
		TechnoExt::GetValuesForDisplay(pThis, pTrueType, infoType, value, maxValue, infoIndex);
		return;
	}

	const auto pType = TechnoTypeExt::GetTechnoType(pFakeType);
	int fakeValue = 0;

	if (infoType == DisplayInfoType::Health)
	{
		value = pThis->Health;
		maxValue = pTrueType->Strength;
		fakeValue = pFakeType->Strength;
	}
	else if (pType)
	{
		TechnoExt::GetValuesForDisplay(pThis, pType, infoType, value, maxValue, infoIndex);
		fakeValue = maxValue;
	}

	if (fakeValue <= 0)
	{
		maxValue = fakeValue;
	}
	else if (value >= 0 && maxValue > 0 && fakeValue != maxValue)
	{
		value = (value * fakeValue / maxValue);
		maxValue = fakeValue;
	}
}

TechnoStatus SelectedInfoClass::GetCurrentStatus(TechnoClass* pThis)
{
	const auto pOwner = pThis->Owner;
	ObjectTypeClass* pDisguise = nullptr;

	if ((!pOwner || !pOwner->IsAlliedWith(HouseClass::CurrentPlayer)) && !HouseClass::IsCurrentPlayerObserver())
	{
		pDisguise = pThis->Disguise;

		if (!abstract_cast<TechnoClass*>(pDisguise))
			return TechnoStatus::Unknown;
	}

	const auto mission = pThis->CurrentMission;

	if (pThis->IsUnderEMP() || pThis->Deactivated)
		return TechnoStatus::Deactive;

	if (pDisguise)
	{
		if (const auto pFoot = abstract_cast<FootClass*, true>(pThis))
		{
			if (pFoot->LocomotorSource)
				return TechnoStatus::Locomotor;

			if (pFoot->Locomotor->Is_Moving_Now())
				return TechnoStatus::Move;
		}

		return TechnoStatus::Guard;
	}

	if (const auto pBuilding = abstract_cast<BuildingClass*, true>(pThis))
	{
		if (!pOwner->IsControlledByHuman())
		{
			if (const auto pFactory = pBuilding->Factory)
			{
				if (const auto pProduct = pFactory->Object)
					return TechnoStatus::Produce;
			}
		}
		else if (pBuilding->IsPrimaryFactory)
		{
			const auto pBuildingType = pBuilding->Type;
			const auto factoryType = pBuildingType->Factory;

			if (const auto pFactory = pOwner->GetPrimaryFactory(factoryType, pBuildingType->Naval, BuildCat::DontCare))
			{
				if (const auto pProduct = pFactory->Object)
					return TechnoStatus::Produce;
			}

			if (factoryType == AbstractType::BuildingType)
			{
				if (const auto pFactory = pOwner->Primary_ForDefenses)
				{
					if (const auto pProduct = pFactory->Object)
						return TechnoStatus::Produce;
				}
			}
		}
	}
	else if (const auto pFoot = abstract_cast<FootClass*, true>(pThis))
	{
		if (pFoot->LocomotorSource)
			return TechnoStatus::Locomotor;
		else if (pFoot->MegaMission == Mission::AttackMove)
			return TechnoStatus::AttackMove;
		else if (mission == Mission::Area_Guard && abstract_cast<FootClass*>(pFoot->ArchiveTarget))
			return TechnoStatus::FollowGuard;
	}

	switch (mission)
	{
	case Mission::ParadropApproach:
		return TechnoStatus::Paradrop;
	case Mission::ParadropOverfly:
	case Mission::SpyplaneApproach:
	case Mission::SpyplaneOverfly:
		return TechnoStatus::Move;
	default:
		break;
	}

	const auto status = static_cast<TechnoStatus>(mission);

	return (status > TechnoStatus::None || status < TechnoStatus::Sleep) ? TechnoStatus::Unknown : status;
}

int SelectedInfoClass::GetMaxCameo() const
{
	return this->MaxCameo;
}

bool SelectedInfoClass::CanScrollLeft() const
{
	if (this->SingleSelect)
		return false;

	return this->Current > 0;
}

bool SelectedInfoClass::CanScrollRight() const
{
	if (this->SingleSelect)
		return false;

	int size = this->CurrentSelectCameo.size();

	if (size == 1 || Phobos::Config::SelectedDisplay_Expand)
		size = this->CurrentSelectTechno.size();

	const int overflow = size - this->GetMaxCameo();

	return this->Current < overflow;
}

bool SelectedInfoClass::ScrollLeft()
{
	if (this->CanScrollLeft())
	{
		--this->Current;
		return true;
	}

	return false;
}

bool SelectedInfoClass::ScrollRight()
{
	if (this->CanScrollRight())
	{
		++this->Current;
		return true;
	}

	return false;
}

// ----------------------------------------

namespace
{
	bool SelectYardSkin(BuildingTypeClass* type)
	{
		if (RulesClass::Instance->BuildConst.FindItemIndex(type) < 0)
			return false;

		const auto module = GetModuleHandleA("Kaleidoscope.dll");
		if (!module)
			return false;

		using SelectSkin = HRESULT(__stdcall*)(const BuildingTypeClass*);
		static const auto select = reinterpret_cast<SelectSkin>(
			GetProcAddress(module, "_Kaleidoscope_Sidebar_SelectYardSkin@4"));
		return select && select(type) == S_OK;
	}

	bool SelectKaleidoscopeFactoryTab(int page)
	{
		const auto module = GetModuleHandleA("Kaleidoscope.dll");
		if (!module)
			return false;

		using SelectTab = HRESULT(__stdcall*)(int);
		const auto select = reinterpret_cast<SelectTab>(
			GetProcAddress(module, "_Kaleidoscope_Sidebar_SelectFactoryTab@4"));
		// S_OK also consumes requests for empty pages.
		return select && select(page) == S_OK;
	}

	void SelectFactoryProductionTab(const BuildingTypeClass* type, int configuredTab)
	{
		int page = configuredTab;
		if (configuredTab < 0)
		{
			switch (type->Factory)
			{
			case AbstractType::BuildingType:
				page = SidebarClass::Instance.ActiveTabIndex == 0 ? 1 : 0;
				break;
			case AbstractType::InfantryType:
				page = 2;
				break;
			case AbstractType::UnitType:
				page = type->Naval ? 4 : 3;
				break;
			case AbstractType::AircraftType:
				page = 5;
				break;
			default:
				return;
			}
		}

		if (page >= 6 || SelectKaleidoscopeFactoryTab(page))
			return;

		if (page < 4)
			TabClass::Instance.SetTab(page);
		else if (configuredTab < 0)
			TabClass::Instance.SetTab(3);
	}
}

DEFINE_HOOK_AGAIN(0x5F4718, ObjectClass_Select, 0x7)
DEFINE_HOOK(0x5F46AE, ObjectClass_Select, 0x7)
{
	GET(ObjectClass*, pThis, ESI);

	pThis->IsSelected = true;

	SelectedInfoClass::Instance.ShouldUpdate = true;

	if (pThis->WhatAmI() == AbstractType::Building && pThis->GetOwningHouse()->IsCurrentPlayer())
	{
		const auto type = specific_cast<BuildingClass*>(pThis)->Type;
		if (!SelectYardSkin(type) && RulesExt::Global()->SetTabBySelectingFactory)
			SelectFactoryProductionTab(type, BuildingTypeExt::Fetch(type)->SetTabBySelecting);
	}

	if (!Phobos::Config::ShowFlashOnSelecting)
		return 0;

	auto const duration = RulesExt::Global()->SelectionFlashDuration;

	if (duration > 0 && pThis->GetOwningHouse()->IsControlledByCurrentPlayer())
		pThis->Flash(duration);

	return 0;
}

DEFINE_HOOK(0x5F44FC, ObjectClass_Deselect, 0x7)
{
	GET(ObjectClass*, pThis, ESI);

	pThis->IsSelected = false;

	SelectedInfoClass::Instance.ShouldUpdate = true;

	return 0;
}
