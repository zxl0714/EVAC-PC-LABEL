"""Build an offline audio test from the translated title and sound-bank routines."""
from pathlib import Path
import re
import sys

root, output = map(Path, sys.argv[1:])
blocks = []
cases = []


def function(source, name):
    start = source.index(f'DEFINE_REX_FUNC({name}) {{')
    return source[start:source.index('\n}', start) + 2]


def data_address(source, high, low):
    upper = int(re.search(rf'// lis {high},(-?\d+)', source)[1])
    lower = int(re.search(rf'// addi {low},{high},(-?\d+)', source)[1])
    return ((upper << 16) + lower) & 0xFFFFFFFF


def fixture(name, bodies, stubs):
    blocks.append(f'namespace {name} {{')
    for stub in sorted(stubs):
        blocks.append(f'void {stub}(PPCContext& ctx, uint8_t*) {{ ctx.r3.u64 = 0; }}')
    for body in bodies:
        blocks.append(re.sub(r'(\b(?:sub_\w+|__\w+gprlr_\d+))\(ctx, base\)',
                             rf'{name}::\1(ctx, base)', body))
    blocks.append('}')


abi = (root / 'default/futari_recomp.0.cpp').read_text()
resident = function((root / 'default/futari_recomp.4.cpp').read_text(), 'sub_820EEE00')
assert 'FutariApplyInitialShotMatrix(ctx, base);' in resident
helpers = sorted(set(re.findall(r'(__\w+gprlr_\d+)\(ctx, base\)', resident)))
fixture('resident', [function(abi, h) for h in helpers] + [resident], {'sub_820E6A10'})

for path in sorted(root.glob('*/futari_recomp.1.cpp')):
    if path.parent.name == 'default':
        continue
    source = path.read_text()
    play = next(body for body in re.findall(r'DEFINE_REX_FUNC\(sub_\w+\) \{.*?\n\}', source, re.S)
                if '// stw r26,12(r31)' in body and '// mr r4,r26' in body and '// lwz r11,16(r8)' in body)
    name = re.match(r'DEFINE_REX_FUNC\((\w+)\)', play)[1]
    gain_name = re.findall(r'\b(sub_\w+)\(ctx, base\);', play)[-1]
    gain = function(source, gain_name)
    bank_base = data_address(play, 'r10', 'r30')
    mixer = data_address(play, 'r11', 'r29')
    scale = data_address(gain[gain.index('// clrldi r11,r28,32'):], 'r10', 'r9') + 8
    helpers = sorted(set(re.findall(r'(__\w+gprlr_\d+)\(ctx, base\)', play + gain)))
    stubs = set(re.findall(r'\b(sub_\w+)\(ctx, base\);', play)) - {gain_name}
    fixture(path.parent.name, [function(abi, h) for h in helpers] + [gain, play], stubs)
    cases.append(f'{{"{path.parent.name}", {path.parent.name}::{name}, {bank_base}u, {mixer}u, {scale}u}}')

assert len(cases) == 8
output.write_text('\n'.join(blocks) + '\nconst Mode modes[] = {\n' + ',\n'.join(cases) + '\n};\n')
