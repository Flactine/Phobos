"""Extract the production draw callback and optionally verify its native ABI."""
import argparse
from pathlib import Path
import shutil
import struct

p = argparse.ArgumentParser()
p.add_argument('--out', type=Path, required=True)
p.add_argument('--engine', type=Path)
a = p.parse_args()
root = Path(__file__).resolve().parents[2]
source = (root / 'src/Misc/Hooks.AI.cpp').read_text(encoding='utf-8-sig')
start = source.index('DEFINE_HOOK(0x62CF65, ParticleClass_DrawIt_NaturalParticleSystem_SkipInFog, 0x6)')
end = source.index('\n}\n', start) + 3
a.out.mkdir(parents=True, exist_ok=True)
(a.out / 'callback.h').write_text(source[start:end], encoding='utf-8')
shutil.copyfile(Path(__file__).with_name('runtime-test.cpp'), a.out / 'runtime-test.cpp')
print('Prepared unmodified production particle draw callback.')

if a.engine:
    image = a.engine.read_bytes()
    pe = struct.unpack_from('<I', image, 0x3C)[0]
    assert image[pe:pe+4] == b'PE\0\0'
    count = struct.unpack_from('<H', image, pe + 6)[0]
    size = struct.unpack_from('<H', image, pe + 20)[0]
    assert struct.unpack_from('<H', image, pe + 24)[0] == 0x10B
    base = struct.unpack_from('<I', image, pe + 52)[0]
    sections = [struct.unpack_from('<8sIIII', image, pe + 24 + size + 40*i) for i in range(count)]

    def read(va, length):
        rva = va - base
        for _, _, address, rawsize, raw in sections:
            if address <= rva and rva + length <= address + rawsize:
                return image[raw + rva - address:raw + rva - address + length]
        raise ValueError('VA outside file sections')

    for va, expected, description in [
        (0x62CEC0, '83 EC 24 53 55 56 57 8B F9', 'DrawIt saves four registers and keeps this in EDI'),
        (0x62CF65, '8B 97 AC 00 00 00', 'hook covers one complete six-byte MOV without relative addressing'),
        (0x62D28B, '5F 5E 5D 5B 83 C4 24 C2 08 00', 'skip target restores the same native stack and returns eight argument bytes'),
        (0x440EE9, '6A 00 8B F8 68 48 C8 89 00 6A 00', 'natural constructor passes null OwnerHouse and Owner'),
        (0x440F22, '51 B9 E8 F7 87 00', 'natural target-cell lookup uses building coordinates'),
        (0x440F34, 'E8 F7 47 12 00 50', 'natural constructor receives the returned target cell'),
        (0x440F5B, '89 86 0C 03 00 00', 'building retains the exact natural-system identity'),
    ]:
        assert read(va, len(bytes.fromhex(expected))) == bytes.fromhex(expected), f'Unsupported native bytes at {va:08X}'
        print(f'PASS {va:08X}: {description}')
