#pragma once
#include "SWColumnClass.h"
#include "ToggleSWButtonClass.h"
#include <CommandClass.h>

struct SWSkinImage {
	BSurface* Layout;
	BSurface* From;
	BSurface* To;
	int Edge;
	bool Draw(RectangleStruct rect) const;
};

struct SWSidebarSkin {
	using BandFn=void(__stdcall*)(Surface*,const RectangleStruct*);
	const SideExt* Home;
	const SideExt* From;
	const SideExt* To;
	int Edge;
	BandFn DrawBand;
	static SWSidebarSkin Read();
	SWSkinImage Image(PhobosPCXFile SideExt::* file) const;
};

class SWSidebarClass
{
public:
	bool AddColumn();
	bool RemoveColumn();

	void InitClear();
	void InitIO();

	void DrawInfo() const;
	bool AddButton(int superIdx);
	void SortButtons();

	int GetMaximumButtonCount();

	static bool Before(int left, int right);
	static bool IsEnabled();
	static void RecheckCameo();

	static SWSidebarClass Instance;

public:
	std::vector<SWColumnClass*> Columns {};
	SWColumnClass* CurrentColumn { nullptr };
	SWButtonClass* CurrentButton { nullptr };
	ToggleSWButtonClass* ToggleButton { nullptr };
	bool DisableEntry { false };

	static CommandClass* Commands[10];
};
