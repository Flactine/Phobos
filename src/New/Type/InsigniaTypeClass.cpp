#include "InsigniaTypeClass.h"

#include <cstring>

template<>
const char* Enumerable<InsigniaTypeClass>::GetMainSection()
{
	return "InsigniaTypes";
}

void InsigniaTypeClass::LoadFromINI(CCINIClass* pINI)
{
	const char* section = this->Name;

	if (!pINI->GetSection(section))
		return;

	INI_EX exINI(pINI);

	this->Shape.Read(exINI, section, "Insignia.%s");
	this->Palette.LoadFromINI(pINI, section, "InsigniaPalette");
	this->Palette_Rookie.LoadFromINI(pINI, section, "InsigniaPalette.Rookie");
	this->Palette_Veteran.LoadFromINI(pINI, section, "InsigniaPalette.Veteran");
	this->Palette_Elite.LoadFromINI(pINI, section, "InsigniaPalette.Elite");

	// InsigniaFrame is a single frame index; a comma-separated list is silently
	// truncated to its first element by the integer parser, so warn instead of
	// letting the user believe per-rank frames were applied.
	if (exINI.ReadString(section, "InsigniaFrame") && strchr(exINI.value(), ','))
	{
		Debug::Log("[Developer warning][%s] InsigniaFrame only accepts a single frame index! "
			"Use InsigniaFrames or InsigniaFrame.Rookie/Veteran/Elite for per-rank frames.\n", section);
	}

	this->Frame.Read(exINI, section, "InsigniaFrame.%s");
	this->Frames.Read(exINI, section, "InsigniaFrames");
}

template <typename T>
void InsigniaTypeClass::Serialize(T& Stm)
{
	Stm
		.Process(this->Shape)
		.Process(this->Palette)
		.Process(this->Palette_Rookie)
		.Process(this->Palette_Veteran)
		.Process(this->Palette_Elite)
		.Process(this->Frame)
		.Process(this->Frames)
		;
};

void InsigniaTypeClass::LoadFromStream(PhobosStreamReader& Stm)
{
	this->Serialize(Stm);
}

void InsigniaTypeClass::SaveToStream(PhobosStreamWriter& Stm)
{
	this->Serialize(Stm);
}
