"""Bind the ROM-free PS4 build to its own sources, dependencies, tools and symbols."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import uuid

from analysis_paths import private_output
from build_receipt import signature
from generate_catalogue import relative
from project import ROOT, digest, reject_link, write_json_new
from ps4_sources import locked_dependencies, verify_checkout
from sdk_sources import git, locked_modules
from toolchain import tool_path, tool_snapshot

OUTPUTS = {
    'out/ps4-native': ('KetsuiNativeProbe', 'KetsuiResourcePrepareCheck', 'Ps4CompatibilityTests', 'Ps4CpuCompatibilityTests', 'Ps4ImageReservationTests'),
    'out/ps4-gpu': ('KetsuiGpuCoreSmoke', 'KetsuiGpuRuntimeSmoke', 'KetsuiGpuCompileMetricsSmoke',
                    'KetsuiPipelineDiskCacheTests', 'KetsuiGpuRuntime'),
}
RECEIPT = ROOT / 'out/ps4/build-receipt.json'


def upstream(root=ROOT):
    verified = 0
    for component, prefix in (('gcn', ''), ('gpu_core', 'upstream')):
        vendor = Path(root) / 'third_party/ps4' / component
        inventory = json.loads((vendor / 'upstream-files.json').read_text(encoding='utf-8'))
        changes = {}
        for item in inventory.get('localChanges', []):
            name = relative(item['path'])
            if name in changes:
                raise ValueError('Duplicate maintained PS4 source change')
            changes[name] = item['sha256']
        names = set()
        for item in inventory['files']:
            name = relative(item['path'])
            if name in names:
                raise ValueError('Duplicate PS4 source inventory path')
            names.add(name)
            path = vendor / prefix / name
            reject_link(path)
            if digest(path) != changes.get(name, item['sha256']):
                raise ValueError('PS4 upstream source differs; record the maintained change: ' + name)
            verified += 1
        if set(changes) - names:
            raise ValueError('PS4 change is not declared in upstream inventory')
    return verified


def snapshot():
    upstream()
    dependencies = locked_dependencies()
    for item in dependencies:
        verify_checkout(ROOT / '.deps/ps4' / item['name'], item)
    simde = next(item for item in locked_modules(ROOT) if item['name'] == 'rex-simde')
    checkout = ROOT / simde['path']
    if (git(checkout, 'rev-parse', 'HEAD').decode().strip() != simde['commit'] or
            git(checkout, 'status', '--porcelain', '--untracked-files=normal').strip()):
        raise ValueError('SIMDe checkout differs from the pinned SDK dependency')
    raw = subprocess.check_output(['git', '--no-optional-locks', '-C', str(ROOT),
                                   'ls-files', '-z', '--cached', '--others', '--exclude-standard'])
    explicit = {'CMakeLists.txt', 'CMakePresets.json', 'cmake/Collection.cmake', 'cmake/Ps4.cmake', 'tools/collection/stage_ps4.py',
                'cmake/Configure.cmake', 'cmake/WindowsBuild.cmake', 'tools/collection/ps4_build_receipt.py',
                'cmake/Bootstrap.cmake', 'tools/collection/prepare_tools.py', 'tests/ps4/run_native_checks.py',
                'tools/collection/ps4/run_offline_bench.py', 'tests/test_ps4_offline_bench.py',
                'tools/collection/ps4_sources.py', 'tools/collection/build_receipt.py', 'tools/collection/project.py',
                'tools/ps4-source.lock.json', 'tools/collection/toolchain.py', 'tools/python-tools.lock.txt',
                'tools/packages.lock.json', 'config/default.ini', 'games/catalogue.json', 'tools/collection/generate_catalogue.py',
                'tests/ps4/run_prepare_checks.py', 'tools/collection/ps4/native_elf.py', 'tools/collection/ps4/prepare_native.py',
                'tests/ps4_elf_fixtures.py', 'tools/collection/ps4_inventory.py', 'tools/collection/ketsui/verify_preparation.py'}
    explicit.update({'tests/ps4_compatibility_test.cpp', 'tests/ps4_cpu_test.cpp', 'tests/ps4_image_memory_test.cpp', 'tests/test_ps4_compatibility.py',
                     'tests/ps4/run_resource_checks.py', 'tools/collection/ketsui/game_fixes.py', 'tools/collection/daioujou/resource_fixes.py',
                     'tools/collection/feveron/resource_fixes.py', 'tools/collection/garegga/resource_fixes.py',
                     'tests/ps4_resource_fixtures.py', 'tests/ketsui/test_game_fixes.py', 'tests/ketsui/test_native.py',
                     'tests/ps4/run_cache_checks.py', 'tests/ps4/run_community_checks.py', 'tests/ps4/run_replay_checks.py',
                     'tests/replay_fixture.py',
                     'server/games/ketsui.py', 'server/games/daioujou.py', 'server/games/esprade.py', 'server/games/feveron.py',
                     'tests/test_feveron_community.py', 'server/games/garegga.py', 'tests/test_garegga_community.py',
                     'server/ps4_replay.py', 'tests/test_esprade_community.py', 'tests/test_ps4_community_profiles.py',
                     'tests/ketsui/test_community_replay.py'})
    explicit.update({'tests/ps4_vector_test.cpp', 'tools/collection/sdk_sources.py'})
    explicit.update({'backends/ps2/iso_disc.cpp', 'backends/ps2/iso_disc.h',
                     'backends/ps2/disc_image.cpp', 'backends/ps2/disc_image.h'})
    files = {}
    for name in sorted({value.decode('utf-8') for value in raw.split(b'\0') if value}):
        if name in explicit or name.startswith(('backends/ps4/', 'third_party/ps4/', 'third_party/ps2/libchdr/', 'common/')) or (name.startswith('games/') and name.endswith('/data.json')):
            path = ROOT / name
            reject_link(path)
            files[name] = digest(path)
    tools = tool_snapshot(ROOT)
    audio_codec = {}
    for name in ('libavcodec.lib', 'libavutil.lib'):
        path = ROOT / '.deps/sdk-install/lib' / name
        reject_link(path)
        audio_codec[name] = digest(path)
    state = dict(files=files, dependencies=dependencies, simde=simde, tools=tools, sharedXmaCodec=audio_codec,
                 buildType='RelWithDebInfo', gameDataRequired=False)
    state['sha256'] = hashlib.sha256(json.dumps(state, sort_keys=True).encode()).hexdigest()
    return state


def completed_outputs():
    pairs = []
    readobj, pdbutil = tool_path('readobj', ROOT), tool_path('pdbutil', ROOT)
    for directory, names in OUTPUTS.items():
        for name in names:
            binary = ROOT / directory / (name + ('.dll' if name == 'KetsuiGpuRuntime' else '.exe'))
            symbols = binary.with_suffix('.pdb')
            pe_text = subprocess.check_output([str(readobj),
                                              '--coff-debug-directory', str(binary)]).decode('utf-8')
            pdb_text = subprocess.check_output([str(pdbutil),
                                               'dump', '-summary', str(symbols)]).decode('utf-8')
            identity = signature(pe_text)
            if identity != signature(pdb_text, pdb=True):
                raise ValueError('PS4 binary/PDB identity differs: ' + name)
            for path in (binary, symbols):
                pairs.append(dict(path=path.relative_to(ROOT).as_posix(), bytes=path.stat().st_size,
                                  sha256=digest(path), symbols=identity))
    return pairs


def verify():
    record = json.loads(RECEIPT.read_text())
    if type(record.get('format')) is not int or record['format'] != 1 or record.get('backend') != 'ps4':
        raise ValueError('Invalid PS4 build receipt identity')
    if record['sourceSnapshot'] != snapshot():
        raise ValueError('PS4 sources/tools changed; rebuild before using outputs')
    expected = {f'{folder}/{name}.{extension}' for folder, names in OUTPUTS.items() for name in names
                for extension in (('dll', 'pdb') if name == 'KetsuiGpuRuntime' else ('exe', 'pdb'))}
    if {item['path'] for item in record['outputs']} != expected or len(record['outputs']) != len(expected):
        raise ValueError('Incomplete PS4 build receipt')
    for item in record['outputs']:
        path = ROOT / relative(item['path'])
        reject_link(path)
        if digest(path) != item['sha256']:
            raise ValueError('PS4 output differs: ' + item['path'])
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['begin', 'finish', 'verify'])
    parser.add_argument('--state', type=Path)
    args = parser.parse_args()
    if args.action == 'verify':
        record = verify()
    elif args.action == 'begin':
        if not args.state:
            parser.error('--state required')
        write_json_new(private_output(args.state), snapshot())
        return
    else:
        if not args.state:
            parser.error('--state required')
        before = json.loads(args.state.read_text())
        after = snapshot()
        if before != after:
            raise ValueError('PS4 source/tool input changed during the build')
        record = dict(format=1, backend='ps4', sourceSnapshot=after, outputs=completed_outputs(),
                      sourceCommit=subprocess.check_output(['git', '-C', str(ROOT), 'rev-parse', 'HEAD']).decode().strip(),
                      sourceDirty=bool(subprocess.check_output(['git', '-C', str(ROOT), 'status', '--porcelain'])))
        RECEIPT.parent.mkdir(parents=True, exist_ok=True)
        temporary = RECEIPT.with_name('receipt-' + uuid.uuid4().hex + '.json')
        write_json_new(temporary, record)
        os.replace(temporary, RECEIPT)
    print(f'PS4 source/tool/dependency receipt verified; {len(record["outputs"]) // 2} binary/PDB pairs.')


if __name__ == '__main__':
    main()
