"""Extract the production relationship predicate/bridges and verify engine bytes."""
import argparse
from pathlib import Path
import struct


def function(text, signature):
    start = text.index(signature)
    opening = text.index("{", start)
    depth = 0
    for end in range(opening, len(text)):
        if text[end] == "{":
            depth += 1
        elif text[end] == "}":
            depth -= 1
            if depth == 0:
                return text[start:end + 1] + "\n"
    raise AssertionError(signature)


class PE:
    def __init__(self, path):
        self.data = Path(path).read_bytes()
        pe = struct.unpack_from("<I", self.data, 0x3C)[0]
        assert self.data[pe:pe + 4] == b"PE\0\0"
        machine, count, self.timestamp = struct.unpack_from("<HHI", self.data, pe + 4)
        assert machine == 0x14C
        opt = pe + 24
        self.base = struct.unpack_from("<I", self.data, opt + 28)[0]
        self.sections = []
        start = opt + struct.unpack_from("<H", self.data, pe + 20)[0]
        for i in range(count):
            size, rva, raw_size, raw = struct.unpack_from("<IIII", self.data, start + i * 40 + 8)
            self.sections.append((rva, size, raw_size, raw))

    def at(self, rva, size):
        for start, _, raw_size, raw in self.sections:
            if start <= rva and rva + size <= start + raw_size:
                offset = raw + rva - start
                return self.data[offset:offset + size]
        raise AssertionError(hex(rva))


def array(name, data):
    return f"constexpr unsigned char {name}[] {{" + ",".join(hex(b) for b in data) + "};\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--game", type=Path, required=True)
    parser.add_argument("--ares", type=Path, required=True)
    parser.add_argument("--ares30", type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    hooks = (args.root / "src/Misc/Hooks.BugFixes.cpp").read_text(encoding="utf-8-sig")
    techno = (args.root / "src/Ext/Techno/Body.cpp").read_text(encoding="utf-8-sig")
    relationships = function(techno, "TechnoClass* TechnoExt::GetTopLevelParent(")
    relationships += function(techno, "bool TechnoExt::AreRelatives(")
    relationships += function(techno, "bool TechnoExt::DoesntOccupyCellAsChild(")
    relationships += function(techno, "bool TechnoExt::IsChildOf(")
    start = hooks.rfind("namespace", 0, hooks.index("bool __fastcall IsChronoAttachmentRelative("))
    bridge = function(hooks[start:], "namespace")
    bridge += function(hooks, "void PatchAresChronoAttachmentRelatives(")
    bridge += function(hooks, "DEFINE_HOOK(0x7182DC, TeleportLocomotionClass_MakeRoom_SkipAttachmentRelatives,")
    bridge += function(hooks, "DEFINE_HOOK(0x7187C1, TeleportLocomotionClass_Unwarp_SkipAttachmentRelatives,")
    (args.out / "production.inc").write_text(relationships + bridge, encoding="utf-8")
    occupation_hooks = (args.root / "src/Ext/Techno/Hooks.TechnoAttachment.cpp").read_text(encoding="utf-8-sig")
    occupation = function(occupation_hooks, "void AssumeNoVehicleByDefault(")
    occupation += function(occupation_hooks, "bool IsOccupierIgnorable(")
    (args.out / "occupation.inc").write_text(occupation, encoding="utf-8")

    game, ares, ares30 = PE(args.game), PE(args.ares), PE(args.ares30)
    assert game.base == 0x400000
    assert ares.timestamp == 0x61DAA114, "Regression fixture requires Ares 3.0p1"
    assert ares30.timestamp == 0x5FC37EF6, "Regression fixture requires Ares 3.0"
    # Native entry: EBP is the locomotor, not a stack frame pointer.
    assert game.at(0x318260, 15) == bytes.fromhex("8A 44 24 10 83 EC 28 84 C0 53 55 56 57 8B E9")
    assert game.at(0x3182DC, 10) == bytes.fromhex("8B 16 8B CE FF 92 60 01 00 00")
    assert game.at(0x31842F, 11) == bytes.fromhex("8B 76 30 3B F7 0F 85 A2 FE FF FF")
    # Unwarp's second collision pass: ESI=locomotor, EDI=current occupant.
    assert game.at(0x3187A7, 6) == bytes.fromhex("53 56 8B F1 57 50")
    assert game.at(0x3187C1, 10) == bytes.fromhex("8B 17 8B CF FF 92 60 01 00 00")
    assert game.at(0x31880A, 7) == bytes.fromhex("8B 7F 30 85 FF 75 B0")
    # Ares moving Foot at ESP+14h: EBX=locomotor->LinkedTo then saved there.
    assert ares.at(0x4C60D, 12) == bytes.fromhex("8B 58 0C 89 5C 24 18 E8 F7 59 FC FF")
    loop = ares.at(0x4C670, 11)
    advance = ares.at(0x4C761, 9)
    assert loop == bytes.fromhex("8B 06 8B CE 89 7C 24 20 FF 50 2C")
    assert advance == bytes.fromhex("8B C7 85 FF 74 03 8B 7F 30")
    assert ares30.at(0x4B9AD, 7) == bytes.fromhex("8B 58 0C 89 5C 24 18")
    loop30, advance30 = ares30.at(0x4BA10, 11), ares30.at(0x4BB01, 9)
    assert loop30 == loop and advance30 == advance
    # Both version initializers must enable the matching, binary-verified loop.
    initializers = (args.root / "src/Utilities/AresAddressInit.cpp").read_text(encoding="utf-8-sig")
    assert "PatchAresChronoAttachmentRelatives(0x4BA10, 0x4BB01);" in function(initializers, "void AresFunctions::InitAres3_0()")
    assert "PatchAresChronoAttachmentRelatives(0x4C670, 0x4C761);" in function(initializers, "void AresFunctions::InitAres3_0p1()")
    fixtures = array("AresLoop", loop) + array("AresNext", advance)
    fixtures += array("Ares30Loop", loop30) + array("Ares30Next", advance30)
    (args.out / "fixture.inc").write_text(fixtures, encoding="utf-8")
    print("PASS: native hook/return boundaries and Ares 3.0/3.0p1 bridge signatures/stack slots match actual binaries; both initializers wired.")


if __name__ == "__main__":
    main()
