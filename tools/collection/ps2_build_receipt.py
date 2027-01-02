"""Certify the PS2 runtime, reviewed generated inputs and matching symbols."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import uuid

from analysis_paths import private_output
from build_receipt import signature
from project import ROOT, digest, reject_link, write_json_new
from ps2_game import generate_all
from ps2_daioujou import GAME as DAIOUJOU, generate_all as generate_daioujou
from ps2_rtype import GAME as RTYPE, generate_all as generate_rtype
from ps2_codegen import tree_identity
from ps2_gs_sources import digests as gs_digests
from ps2_input_order import POLICY as INPUT_ORDER_POLICY, verify as verify_input_order
from ps2_function_table import verify as verify_function_table
from ps2_movie import DLLS as MOVIE_DLLS, verify as verify_movie_sdk
from ps4_sources import locked_dependencies, verify_checkout
from toolchain import tool_path, tool_snapshot

BUILD = ROOT / 'out/ps2-tools'
RECEIPT = ROOT / 'out/ps2/build-receipt.json'
OUTPUTS = ('espgaluda.exe', 'espgaluda.pdb', 'SDL3.dll', 'SDL3.pdb')
DAIOUJOU_KEYS = {'boot': 'PS2_DAIOUJOU_GENERATED', 'death': 'PS2_DAIOUJOU_DEATH_GENERATED',
                 'gallery': 'PS2_DAIOUJOU_GALLERY_GENERATED'}
RTYPE_KEYS = {'boot': 'PS2_RTYPE_FINAL_GENERATED', 'banks': 'PS2_RTYPE_FINAL_BANKS', 'vu': 'PS2_RTYPE_FINAL_VU'}
RTYPE_EU_KEYS = {name: key.replace('_FINAL_', '_FINAL_EU_') for name, key in RTYPE_KEYS.items()}


def rtype_inputs(values):
    yield RTYPE, RTYPE_KEYS
    if values.get(RTYPE_EU_KEYS['boot']):
        yield RTYPE + '-eu', RTYPE_EU_KEYS


GAME_KEYS = {'espgaluda': 'PS2_GAME_GENERATED', 'ibara': 'PS2_IBARA_GENERATED', DAIOUJOU: DAIOUJOU_KEYS['boot'],
             RTYPE: RTYPE_KEYS['boot']}


def configured_games(values):
    programs = [values.get(key) for key in DAIOUJOU_KEYS.values()]
    if any(programs) and not all(programs):
        raise ValueError('PS2 certification requires all three DaiOuJou programs')
    rtype = [values.get(key) for key in RTYPE_KEYS.values()]
    if any(rtype) and not all(rtype):
        raise ValueError('PS2 certification requires the R-Type Final boot program, all banks and VU1 sources')
    european = [values.get(key) for key in RTYPE_EU_KEYS.values()]
    if any(european) and not (all(rtype) and all(european)):
        raise ValueError('Incomplete secondary R-Type Final program set')
    games = [game for game, key in GAME_KEYS.items() if values.get(key)]
    if not games:
        raise ValueError('PS2 certification requires a configured game')
    return games


def binary_outputs(games):
    if not games or games != [game for game in GAME_KEYS if game in games]:
        raise ValueError('Invalid PS2 game selection')
    binaries = [game+'.exe' for game in games]
    if DAIOUJOU in games:
        binaries.append(DAIOUJOU+'-runtime.dll')
    return (*binaries, 'SDL3.dll')


def output_names(games):
    native = tuple(part for binary in binary_outputs(games)
                   for part in (binary, str(Path(binary).with_suffix('.pdb'))))
    return (*native, *MOVIE_DLLS) if RTYPE in games else native


def configuration(build=BUILD):
    values = {}
    for line in (Path(build) / 'CMakeCache.txt').read_text(encoding='utf-8').splitlines():
        if line and not line.startswith(('#', '//')) and ':' in line and '=' in line:
            key, value = line.split('=', 1)
            values[key.split(':', 1)[0]] = value
    if (values.get('PS2_GAME_SYMBOLS') != 'ON' or values.get('PS2_RUNTIME_THINLTO') != 'ON'
            or values.get('CMAKE_BUILD_TYPE') != 'Release'):
        raise ValueError('PS2 certification requires the Release runtime with full game symbols and ThinLTO')
    if values.get('PS2_EXPERIMENTAL_LATE_INPUT') == 'ON':
        raise ValueError('Reconfigure the PS2 build to replace its retired experimental input policy')
    if values.get('PS2_GAME_GENERATED') and values.get('PS2_ESPGALUDA_INPUT_ORDER') != INPUT_ORDER_POLICY:
        raise ValueError('PS2 certification requires the reviewed ESPGaluda input order')
    for key, tool in (('CMAKE_C_COMPILER', 'clang-cl'), ('CMAKE_CXX_COMPILER', 'clang-cl'),
                      ('CMAKE_MAKE_PROGRAM', 'ninja')):
        if Path(values.get(key, '')).resolve() != tool_path(tool, ROOT).resolve():
            raise ValueError('PS2 build does not use the pinned toolchain: ' + key)
    return values


def espgaluda_generation(values, refresh=False):
    output = Path(values['PS2_GAME_GENERATED']).parent.parent
    identities = {}
    inputs = generate_all(output, source_identities=identities, refresh=refresh)
    expected = dict(PS2_GAME_GENERATED=inputs['boot'], PS2_ARCADE_GENERATED=inputs['arcade'],
                    PS2_ARRANGE_GENERATED=inputs['arrange'], PS2_STAGE_MODULES_MANIFEST=inputs['stages'],
                    PS2_MODE_EXTRAS_MANIFEST=inputs['extras'])
    if any(Path(values[key]).resolve() != Path(path).resolve() for key, path in expected.items()):
        raise ValueError('PS2 build mixes different generated input sets')
    directories = sorted(output.glob('module-*/base-generated')) + sorted(output.glob('module-*/extra-generated'))
    if len(directories) != 31:
        raise ValueError('PS2 build requires all reviewed base and extension modules')
    return dict(plan=digest(output / 'plan.json'), stages=digest(Path(inputs['stages'])),
                extras=digest(Path(inputs['extras'])), sources=[identities[str(p)] for p in directories])


def generation(values, refresh=False):
    games = configured_games(values)
    result = {}
    if 'espgaluda' in games:
        result['espgaluda'] = espgaluda_generation(values, refresh)
    if 'ibara' in games:
        from ps2_ibara import generate_all as generate_ibara
        output = Path(values['PS2_IBARA_GENERATED']).parent
        identities = {}
        generated = generate_ibara(output, refresh=refresh, source_identities=identities)
        if Path(generated['ibara']).resolve() != Path(values['PS2_IBARA_GENERATED']).resolve():
            raise ValueError('PS2 build mixes different Ibara inputs')
        result['ibara'] = dict(plan=digest(output/'plan.json'), sources=[identities[str(output/'generated')]])
    if DAIOUJOU in games:
        output = Path(values[DAIOUJOU_KEYS['boot']]).parent.parent
        identities = {}
        programs = generate_daioujou(output, refresh=refresh, source_identities=identities)
        if any(Path(values[key]).resolve() != Path(programs[name]).resolve() for name, key in DAIOUJOU_KEYS.items()):
            raise ValueError('PS2 build mixes different DaiOuJou disc program inputs')
        result[DAIOUJOU] = dict(plan=digest(output/'plan.json'), programs=identities)
    if RTYPE in games:
        for edition, keys in rtype_inputs(values):
            output = Path(values[keys['boot']]).parent.parent
            identities = {}
            programs = generate_rtype(output, refresh=refresh, source_identities=identities)
            if any(Path(values[key]).resolve() != Path(programs[name]).resolve() for name, key in keys.items()):
                raise ValueError('PS2 build mixes different R-Type Final disc program inputs')
            result[edition] = dict(plan=digest(output/'plan.json'), banks=digest(Path(programs['banks'])),
                                 staticEdges=digest(output/'static-edges.json'), programs=identities,
                                 vu=digest(Path(programs['vu']).parent/'receipt.json'))
    return result


def snapshot(refresh=False):
    dependencies = locked_dependencies(ROOT, 'ps2')
    for item in dependencies:
        verify_checkout(ROOT / '.deps/ps2' / item['name'], item)
    names = subprocess.check_output(['git', '--no-optional-locks', '-C', str(ROOT), 'ls-files', '-z',
                                     '--cached', '--others', '--exclude-standard']).split(b'\0')
    explicit = {'CMakePresets.json', 'CMakeLists.txt', 'cmake/Collection.cmake', 'cmake/Bootstrap.cmake',
                'cmake/Configure.cmake', 'cmake/Ps2.cmake', 'cmake/Ps2Movie.cmake', 'cmake/WindowsBuild.cmake',
                'tools/collection/project.py', 'tools/collection/build_receipt.py',
                'tools/collection/toolchain.py', 'tools/collection/generate_catalogue.py', 'tools/collection/product.py',
                'tools/collection/ps4_sources.py', 'tools/packages.lock.json',
                'tools/python-tools.lock.txt', 'tools/ps2-source.lock.json', 'config/default.ini',
                'tools/latency/latency_probe.h', 'tools/latency/test_pad.h',
                'games/catalogue.json', 'tools/collection/stage_ps2.py'}
    files = {}
    for raw in sorted(set(names)):
        name = raw.decode('utf-8')
        if name and (name in explicit or name.startswith(('backends/ps2/', 'third_party/ps2/',
                'tools/ps2/', 'tools/ps2-gs/', 'common/', 'games/espgaluda/', 'games/ibara/', 'games/daioujou-ps2/', 'games/rtype-final/', 'backends/ps4/input/'))
                or name.startswith(('tools/collection/ps2_', 'tests/ps2_', 'tests/test_ps2_'))
                or name in ('backends/ps4/community/protocol.cpp','backends/ps4/community/protocol.h',
                            'backends/ps4/config/ini_sections.h')
                or (name.startswith('games/') and name.endswith('/data.json'))):
            path = ROOT / name
            reject_link(path)
            files[name] = digest(path)
    values = configuration()
    view = Path(values['PS2_GS_SOURCE'])
    declared = json.loads((view / 'collection-source.json').read_text(encoding='utf-8'))
    if declared.get('files') != gs_digests(view):
        raise ValueError('PS2 graphics build view differs from its pinned sources')
    flags={key:values.get(key,'') for key in ('CMAKE_C_FLAGS_RELEASE','CMAKE_CXX_FLAGS_RELEASE',
                                             'CMAKE_EXE_LINKER_FLAGS','CMAKE_SHARED_LINKER_FLAGS')}
    games = configured_games(values)
    state = dict(files=files, dependencies=dependencies, tools=tool_snapshot(ROOT), flags=flags,
                 generated=generation(values,refresh=refresh), graphics=declared, buildType='Release', games=games)
    if 'espgaluda' in games:
        state['inputOrder'] = verify_input_order(values['PS2_GAME_GENERATED'],BUILD/'espgaluda-input-order')
        generated_root = Path(values['PS2_GAME_GENERATED']).parent.parent
        state['functionTables'] = [verify_function_table(path/'register_functions.cpp', BUILD/'function-tables')
                                   for path in sorted(generated_root.glob('module-*/base-generated'))]
    if 'ibara' in games:
        state['ibaraFunctionTable'] = verify_function_table(Path(values['PS2_IBARA_GENERATED'])/'register_functions.cpp', BUILD/'function-tables')
    if DAIOUJOU in games:
        state['daioujouFunctionTables'] = {name: verify_function_table(Path(values[key])/'register_functions.cpp', BUILD/'function-tables')
                                           for name, key in DAIOUJOU_KEYS.items()}
    if RTYPE in games:
        state['rtypeFunctionTables'] = {}
        for edition, keys in rtype_inputs(values):
            output = Path(values[keys['boot']]).parent.parent
            state['rtypeFunctionTables'][edition] = {
                name: verify_function_table(output/name/'generated/register_functions.cpp', BUILD/'function-tables')
                for name in state['generated'][edition]['programs']}
        state['movieDecoder'] = verify_movie_sdk(values['PS2_RTYPE_FINAL_FFMPEG'])
    state['sha256'] = hashlib.sha256(json.dumps(state, sort_keys=True).encode()).hexdigest()
    return state


def completed_outputs():
    values = configuration()
    games = configured_games(values)
    outputs = []
    for name in binary_outputs(games):
        binary = BUILD / 'bin' / name
        symbols = binary.with_suffix('.pdb')
        pe = subprocess.check_output([str(tool_path('readobj', ROOT)), '--coff-debug-directory', str(binary)]).decode()
        pdb = subprocess.check_output([str(tool_path('pdbutil', ROOT)), 'dump', '-summary', str(symbols)]).decode()
        identity = signature(pe)
        if identity != signature(pdb, pdb=True):
            raise ValueError('PS2 binary/PDB identity differs: ' + binary.stem)
        for path in (binary, symbols):
            reject_link(path)
            outputs.append(dict(path=path.relative_to(ROOT).as_posix(), bytes=path.stat().st_size,
                                sha256=digest(path), symbols=identity))
    if RTYPE in games:
        movie_files = verify_movie_sdk(values['PS2_RTYPE_FINAL_FFMPEG'])['files']
        for name in MOVIE_DLLS:
            path = BUILD / 'bin' / name
            reject_link(path)
            if digest(path) != movie_files['bin/' + name]:
                raise ValueError('PS2 movie decoder differs from the linked SDK: ' + name)
            outputs.append(dict(path=path.relative_to(ROOT).as_posix(), bytes=path.stat().st_size,
                                sha256=movie_files['bin/' + name]))
    return outputs


def verify():
    record = json.loads(RECEIPT.read_text(encoding='utf-8'))
    if record.get('format') != 1 or record.get('backend') != 'ps2':
        raise ValueError('Invalid PS2 build receipt identity')
    expected = {'out/ps2-tools/bin/' + name for name in output_names(record.get('games'))}
    if record['sourceSnapshot'] != snapshot():
        raise ValueError('PS2 inputs changed; rebuild before staging')
    if len(record['outputs']) != len(expected) or {item['path'] for item in record['outputs']} != expected:
        raise ValueError('Incomplete PS2 build receipt')
    for item in record['outputs']:
        path = ROOT / item['path']
        reject_link(path)
        if path.stat().st_size != item['bytes'] or digest(path) != item['sha256']:
            raise ValueError('PS2 output differs: ' + item['path'])
    return record


def verify_package():
    """Verify release payloads against a completed, frozen build certificate.

    Full source/dependency/PDB validation belongs to build finish. Packaging
    requires that exact clean commit and rechecks the bytes it will distribute.
    """
    record = json.loads(RECEIPT.read_text(encoding='utf-8'))
    commit = subprocess.check_output(['git','-C',str(ROOT),'rev-parse','HEAD']).decode().strip()
    dirty = subprocess.check_output(['git','-C',str(ROOT),'status','--porcelain'])
    if (record.get('format') != 1 or record.get('backend') != 'ps2' or
            record.get('sourceCommit') != commit or
            record.get('sourceDirty') is not False or dirty):
        raise ValueError('PS2 package requires its certified clean source commit')
    source = dict(record['sourceSnapshot'])
    declared = source.pop('sha256', None)
    if declared != hashlib.sha256(json.dumps(source,sort_keys=True).encode()).hexdigest():
        raise ValueError('PS2 source certificate is inconsistent')
    expected = {'out/ps2-tools/bin/' + name for name in output_names(record.get('games'))}
    if len(record['outputs']) != len(expected) or {item['path'] for item in record['outputs']} != expected:
        raise ValueError('Incomplete PS2 build receipt')
    for item in record['outputs']:
        if Path(item['path']).suffix == '.pdb':
            continue
        path = ROOT / item['path']
        reject_link(path)
        if path.stat().st_size != item['bytes'] or digest(path) != item['sha256']:
            raise ValueError('PS2 package output differs: ' + item['path'])
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['begin', 'finish', 'verify'])
    parser.add_argument('--state', type=Path)
    parser.add_argument('--stage',action='store_true',help='Stage directly after successful finish verification')
    args = parser.parse_args()
    if args.stage and args.action!='finish':
        parser.error('--stage requires finish')
    if args.action == 'verify':
        record = verify()
    elif args.action == 'begin':
        if not args.state:
            parser.error('--state required')
        write_json_new(private_output(args.state), snapshot(refresh=True))
        return
    else:
        if not args.state:
            parser.error('--state required')
        before = json.loads(args.state.read_text(encoding='utf-8'))
        after = snapshot()
        if before != after:
            raise ValueError('PS2 inputs changed during build')
        record = dict(format=1, backend='ps2', games=after.get('games', ['espgaluda']), sourceSnapshot=after,
            outputs=completed_outputs(), sourceCommit=subprocess.check_output(
                ['git', '-C', str(ROOT), 'rev-parse', 'HEAD']).decode().strip(),
            sourceDirty=bool(subprocess.check_output(['git', '-C', str(ROOT), 'status', '--porcelain'])))
        RECEIPT.parent.mkdir(parents=True, exist_ok=True)
        temporary = RECEIPT.with_name('receipt-' + uuid.uuid4().hex + '.json')
        write_json_new(temporary, record)
        os.replace(temporary, RECEIPT)
        if args.stage:
            from stage_ps2 import _stage_verified
            print(json.dumps(_stage_verified(record),indent=2))
    print('PS2 runtime receipt verified; matching player binaries and private symbols.')


if __name__ == '__main__':
    main()
