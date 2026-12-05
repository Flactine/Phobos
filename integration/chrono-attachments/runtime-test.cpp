#include <windows.h>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <vector>

struct ObjectClass { void* VTable = nullptr; bool IsTechno = false; bool IsUnit = false; };
struct TechnoExt;
struct TechnoClass : ObjectClass { TechnoExt* Ext = nullptr; };
struct FootClass : TechnoClass { FootClass() { IsTechno = true; } };
struct UnitClass : FootClass { UnitClass() { IsUnit = true; } };
struct AttachmentTypeClass { bool OccupiesCell = true; };
struct AttachmentClass
{
	TechnoClass* Parent;
	AttachmentTypeClass Type;
	AttachmentTypeClass* GetType() { return &Type; }
};
struct TechnoExt
{
	AttachmentClass* ParentAttachment = nullptr;
	static TechnoExt* TryFetch(TechnoClass* p) { return p ? p->Ext : nullptr; }
	static TechnoClass* GetTopLevelParent(TechnoClass*);
	static bool AreRelatives(TechnoClass*, TechnoClass*);
	static bool DoesntOccupyCellAsChild(TechnoClass*);
	static bool IsChildOf(TechnoClass*, TechnoClass*, bool deep = true);
};
template<class T, bool> T abstract_cast(ObjectClass* p)
{
	if constexpr (std::is_same_v<T, UnitClass*>)
		return p && p->IsUnit ? static_cast<T>(p) : nullptr;
	else
		return p && p->IsTechno ? static_cast<T>(p) : nullptr;
}
struct LocomotionClass { FootClass* LinkedTo; };
struct Registers { void* ESI; void* EBP; void* EDI = nullptr; };
#define DEFINE_HOOK(addr, name, size) DWORD name(Registers* R)
#define GET(type, name, reg) type name = reinterpret_cast<type>(R->reg)
struct Debug
{
	inline static int Messages = 0;
	static void LogDeferred(const char*, ...) { ++Messages; }
};
struct AresHelper { inline static DWORD AresBaseAddress; };
struct Patch
{
	inline static int Calls = 0;
	static void Apply_LJMP(DWORD address, DWORD destination)
	{
		++Calls;
		*reinterpret_cast<unsigned char*>(address) = 0xE9;
		const DWORD relative = destination - address - 5;
		std::memcpy(reinterpret_cast<void*>(address + 1), &relative, 4);
	}
};
#include "production.inc"
#include "fixture.inc"
namespace TechnoAttachmentTemp { byte storedVehicleFlag; }
#include "occupation.inc"

static ObjectClass* BridgeOccupier;
static FootClass* BridgeMoving;
static DWORD BridgeNext = 0x1234ABCD;
static DWORD ExpectedESP, ExpectedFlags;
static DWORD ActualESP, ActualFlags, ActualNext, ActualMoving;
static DWORD ActualEAX, ActualEBX, ActualECX, ActualEDX, ActualESI, ActualEDI, ActualEBP;
static DWORD Route;

// Resume stubs capture the machine state exactly where the real Ares code resumes.
__declspec(naked) void Capture()
{
	__asm {
		mov ActualESP, esp
		mov ActualEAX, eax
		mov ActualEBX, ebx
		mov ActualECX, ecx
		mov ActualEDX, edx
		mov ActualESI, esi
		mov ActualEDI, edi
		mov ActualEBP, ebp
		pushfd
		pop ActualFlags
		mov eax, [esp + 20h]
		mov ActualNext, eax
		mov eax, [esp + 14h]
		mov ActualMoving, eax
		add esp, 40h
		pop edi
		pop esi
		pop ebx
		pop ebp
		ret
	}
}
__declspec(naked) void CaptureContinue()
{
	__asm { mov Route, 0
		jmp Capture }
}
__declspec(naked) void CaptureNext()
{
	__asm { mov Route, 1
		jmp Capture }
}
__declspec(naked) void RunBridge()
{
	__asm {
		push ebp
		push ebx
		push esi
		push edi
		sub esp, 40h
		mov ExpectedESP, esp
		mov eax, BridgeMoving
		mov [esp + 14h], eax
		mov dword ptr [esp + 20h], 0DEADBEEFh
		mov esi, BridgeOccupier
		mov edi, BridgeNext
		mov eax, 13579BDFh
		mov ebx, 11223344h
		mov ecx, 23456789h
		mov edx, 3456789Ah
		mov ebp, 55667788h
		push 247h
		popfd
		pushfd
		pop ExpectedFlags
		jmp AresChronoSkipAttachmentRelative
	}
}

static int Checks = 0;
static void CheckPair(ObjectClass* occupier, FootClass* moving, bool relative)
{
	assert(IsChronoAttachmentRelative(occupier, moving) == relative);
	LocomotionClass locomotor { moving };
	Registers regs { occupier, &locomotor };
	assert(TeleportLocomotionClass_MakeRoom_SkipAttachmentRelatives(&regs) == (relative ? 0x71842Fu : 0u));
	assert(regs.ESI == occupier && regs.EBP == &locomotor);
	Registers unwarp { &locomotor, nullptr, occupier };
	assert(TeleportLocomotionClass_Unwarp_SkipAttachmentRelatives(&unwarp) == (relative ? 0x71880Au : 0u));
	assert(unwarp.ESI == &locomotor && unwarp.EDI == occupier);
	if (occupier)
	{
		BridgeOccupier = occupier;
		BridgeMoving = moving;
		aresChronoContinue = reinterpret_cast<DWORD>(&CaptureContinue);
		aresChronoNext = reinterpret_cast<DWORD>(&CaptureNext);
		RunBridge();
		assert(Route == unsigned(relative));
		assert(ActualESP == ExpectedESP && ActualFlags == ExpectedFlags);
		assert(ActualNext == BridgeNext && ActualMoving == reinterpret_cast<DWORD>(moving));
		assert(ActualESI == reinterpret_cast<DWORD>(occupier) && ActualEDI == BridgeNext);
		assert(ActualEBX == 0x11223344 && ActualEDX == 0x3456789A && ActualEBP == 0x55667788);
		assert(ActualEAX == (relative ? 0x13579BDF : reinterpret_cast<DWORD>(occupier->VTable)));
		assert(ActualECX == (relative ? 0x23456789 : reinterpret_cast<DWORD>(occupier)));
	}
	++Checks;
}

static void TestRelationshipsAndBridge()
{
	FootClass parent, child, sibling, grandchild, otherParent, otherChild, ordinary;
	AttachmentClass childLink { &parent }, siblingLink { &parent }, grandchildLink { &child }, otherLink { &otherParent };
	TechnoExt childExt { &childLink }, siblingExt { &siblingLink }, grandchildExt { &grandchildLink }, otherExt { &otherLink };
	child.Ext = &childExt;
	sibling.Ext = &siblingExt;
	grandchild.Ext = &grandchildExt;
	otherChild.Ext = &otherExt;
	// Parent/child in either direction, siblings and nested attachment trees.
	CheckPair(&child, &parent, true);
	CheckPair(&parent, &child, true);
	CheckPair(&child, &sibling, true);
	CheckPair(&sibling, &child, true);
	CheckPair(&grandchild, &parent, true);
	CheckPair(&parent, &grandchild, true);
	CheckPair(&grandchild, &sibling, true);
	// Foreign trees/ordinary units still use the original collision logic.
	CheckPair(&otherChild, &parent, false);
	CheckPair(&grandchild, &otherParent, false);
	CheckPair(&ordinary, &parent, false);
	CheckPair(&ordinary, &otherChild, false);
	CheckPair(&parent, &parent, false);
	ObjectClass scenery;
	scenery.VTable = reinterpret_cast<void*>(0x10203040);
	CheckPair(&scenery, &parent, false);
	CheckPair(nullptr, &parent, false);
	CheckPair(&parent, nullptr, false);
	CheckPair(nullptr, nullptr, false);
	childExt.ParentAttachment = nullptr;
	CheckPair(&child, &parent, false);
	// A missing extension must not be dereferenced during load/teardown.
	child.Ext = nullptr;
	CheckPair(&child, &sibling, false);
	// Regression: a child arrives after MakeRoom, before the Unwarp collision pass.
	FootClass lateChild;
	TechnoExt lateExt;
	lateChild.Ext = &lateExt;
	CheckPair(&lateChild, &parent, false);
	lateExt.ParentAttachment = &childLink;
	CheckPair(&lateChild, &parent, true);
	std::printf("PASS: %d production MakeRoom/Unwarp/Ares relationship cases, including child arriving between passes; x86 registers, flags, stack and NextObject preserved.\n", Checks);
}

static void TestInstaller(DWORD loopOffset, DWORD advanceOffset,
	const unsigned char (&loopFixture)[11], const unsigned char (&nextFixture)[9], const char* version)
{
	std::vector<unsigned char> memory(0x4C800, 0xCC);
	AresHelper::AresBaseAddress = reinterpret_cast<DWORD>(memory.data());
	auto* loop = memory.data() + loopOffset;
	auto* advance = memory.data() + advanceOffset;
	std::memcpy(loop, loopFixture, sizeof loopFixture);
	std::memcpy(advance, nextFixture, sizeof nextFixture);
	Patch::Calls = 0;
	// Every protected byte must reject an incompatible binary without patching.
	for (unsigned i = 0; i < sizeof loopFixture + sizeof nextFixture; ++i)
	{
		auto* byte = i < sizeof loopFixture ? loop + i : advance + i - sizeof loopFixture;
		*byte ^= 1;
		const auto before = memory;
		PatchAresChronoAttachmentRelatives(loopOffset, advanceOffset);
		assert(Patch::Calls == 0 && before == memory);
		*byte ^= 1;
	}
	const auto before = memory;
	PatchAresChronoAttachmentRelatives(loopOffset, advanceOffset);
	assert(Patch::Calls == 1 && *loop == 0xE9);
	assert(aresChronoContinue == AresHelper::AresBaseAddress + loopOffset + 8);
	assert(aresChronoNext == AresHelper::AresBaseAddress + advanceOffset);
	DWORD destination;
	std::memcpy(&destination, loop + 1, 4);
	assert(destination + AresHelper::AresBaseAddress + loopOffset + 5 == reinterpret_cast<DWORD>(&AresChronoSkipAttachmentRelative));
	for (size_t i = 0; i < memory.size(); ++i)
		if (i < loopOffset || i >= loopOffset + 5)
			assert(memory[i] == before[i]);
	std::printf("PASS: production Ares %s installer accepts verified bytes, rejects all 20 single-byte signature mismatches, changes only the 5-byte jump.\n", version);
}

static void TestOccupyingPartsRemainSolid()
{
	UnitClass front, body, rear, top, outsider;
	AttachmentClass frontLink { &body }, rearLink { &body }, topLink { &body };
	TechnoExt frontExt { &frontLink }, rearExt { &rearLink }, topExt { &topLink };
	front.Ext = &frontExt;
	rear.Ext = &rearExt;
	top.Ext = &topExt;
	topLink.Type.OccupiesCell = false;
	// At each cell of a front/body/rear 1x3 arrangement, an outsider must still
	// see an occupying vehicle. Run the real ordinary cell-entry functions,
	// before and after the teleport-only filter, instead of simulating them.
	for (auto* part : { &front, &body, &rear })
	{
		for (bool afterTeleportFilter : { false, true })
		{
			if (afterTeleportFilter && part != &body)
				CheckPair(part, &body, true);
			assert(!TechnoExt::DoesntOccupyCellAsChild(part));
			byte flags = 0x20;
			bool vehicle = true;
			AssumeNoVehicleByDefault(flags, vehicle);
			assert(!IsOccupierIgnorable(&outsider, part, flags, vehicle));
			assert(flags == 0x20 && vehicle);
		}
	}
	// A configured non-occupying top part keeps that setting; it neither gains
	// nor loses physical occupation because of the teleport collision filter.
	CheckPair(&top, &body, true);
	assert(TechnoExt::DoesntOccupyCellAsChild(&top));
	byte flags = 0x20;
	bool vehicle = true;
	AssumeNoVehicleByDefault(flags, vehicle);
	assert(IsOccupierIgnorable(&outsider, &top, flags, vehicle));
	assert(flags == 0 && !vehicle);
	// An occupying top part can intentionally share the body's cell too.
	topLink.Type.OccupiesCell = true;
	CheckPair(&top, &body, true);
	flags = 0x20;
	vehicle = true;
	AssumeNoVehicleByDefault(flags, vehicle);
	assert(!IsOccupierIgnorable(&outsider, &top, flags, vehicle));
	assert(flags == 0x20 && vehicle);
	std::puts("PASS: real cell-entry logic still blocks outsiders at all three occupying parts; same-cell top parts retain their configured occupation and avoid internal teleport damage.");
}

int __cdecl main()
{
	static_assert(sizeof(void*) == 4, "Compile as Win32/x86");
	TestInstaller(0x4BA10, 0x4BB01, Ares30Loop, Ares30Next, "3.0");
	TestInstaller(0x4C670, 0x4C761, AresLoop, AresNext, "3.0p1");
	TestRelationshipsAndBridge();
	TestOccupyingPartsRemainSolid();
}
