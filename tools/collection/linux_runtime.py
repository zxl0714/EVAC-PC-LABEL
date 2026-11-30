"""Stage native dependencies and verify ELF lookup in a relocatable Linux package."""
import argparse
from collections import deque
from functools import cache
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from product import REPOSITORY_URL


# Keep the host's driver and GL dispatch. Qt also needs libOpenGL.so.0, a
# separate vendor-neutral entry library that a working Mesa desktop may omit.
SYSTEM = frozenset("""
ld-linux-x86-64.so.2 libc.so.6 libdl.so.2 libm.so.6 libmvec.so.1 libpthread.so.0
librt.so.1 libutil.so.1 libresolv.so.2 libanl.so.1 libgcc_s.so.1 libstdc++.so.6
libGL.so.1 libGLX.so.0 libGLdispatch.so.0 libEGL.so.1
libGLESv1_CM.so.1 libGLESv2.so.2 libvulkan.so.1 libdrm.so.2 libgbm.so.1 libudev.so.1
libX11.so.6 libX11-xcb.so.1 libxcb.so.1 libwayland-client.so.0 libwayland-egl.so.1
""".split())


def output(*args):
    return subprocess.check_output(args, text=True, env={**os.environ, 'LC_ALL': 'C'})


def elfs(root):
    for path in root.rglob('*'):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open('rb') as stream:
            if stream.read(4) == b'\x7fELF':
                yield path


def dynamic(readelf, path):
    text = output(readelf, '-dW', path)
    needed = re.findall(r'\(NEEDED\).*?\[(.*?)\]', text)
    search = re.findall(r'\((?:RPATH|RUNPATH)\).*?\[(.*?)\]', text)
    return needed, [part for line in search for part in line.split(':')]


def search_dirs(root, path, entries):
    directories = []
    for entry in entries:
        if entry != '$ORIGIN' and not entry.startswith('$ORIGIN/'):
            raise ValueError(f'{path.relative_to(root)} has a non-relocatable library path: {entry!r}')
        directory = (path.parent / entry.removeprefix('$ORIGIN').lstrip('/')).resolve()
        if not directory.is_relative_to(root):
            raise ValueError(f'{path.relative_to(root)} searches outside the package: {entry}')
        directories.append(directory)
    return directories


def verify(root, readelf):
    for link in root.rglob('*'):
        if link.is_symlink() and (not link.resolve(strict=True).is_relative_to(root) or link.readlink().is_absolute()):
            raise ValueError(f'External runtime link: {link}')
    files = sorted(elfs(root))
    if root / 'EVAC PC LABEL' not in files:
        raise ValueError('The native launcher is missing from the package')
    required = ['qt.conf', 'share/fonts/NotoSansCJK-Regular.ttc', 'runtime/qt/plugins/platforms/libqxcb.so',
                'runtime/qt/plugins/imageformats/libqjpeg.so', 'licenses/linux-runtime/packages.json']
    if (root / 'runtime/ps4/evac-ps4').is_file():
        required.extend(['runtime/ps4-pkg/bin/mono-sgen', 'runtime/ps4-pkg/lib/mono/4.5/ImportPkg.exe',
                         'runtime/ps4-pkg/lib/mono/4.5/LibOrbisPkg.dll', 'licenses/pkgtool/LICENSE.txt',
                         'licenses/mono/copyright'])
    for name in required:
        if not (root / name).is_file():
            raise ValueError(f'Package is missing {name}')
    if not list((root / 'runtime/qt/plugins/platforms').glob('libqwayland*.so')):
        raise ValueError('Package is missing the Qt Wayland platform plugin')
    @cache
    def soname(library):
        text = output(readelf, '-dW', library)
        match = re.search(r'\(SONAME\).*?\[(.*?)\]', text)
        return match[1] if match else library.name

    loader_env = {k:v for k,v in os.environ.items() if not k.startswith('LD_')}
    loader_env['LC_ALL'] = 'C'
    for path in files:
        needed, entries = dynamic(readelf, path)
        directories = search_dirs(root, path, entries)
        resolved = {}
        if needed:
            loaded = subprocess.check_output(['/lib64/ld-linux-x86-64.so.2', '--list', path],
                                             env=loader_env, text=True)
            resolved = dict(re.findall(r'^\s*(\S+) => (.*?) \(0x[\da-f]+\)$', loaded, re.MULTILINE))
        for name in needed:
            if name in SYSTEM:
                continue
            target = next((d / name for d in directories if (d / name).is_file()), None)
            if '/' in name or target is None:
                raise ValueError(f'{path.relative_to(root)} cannot load {name} from its package search path')
            if name not in resolved or Path(resolved[name]).resolve() != target.resolve():
                raise ValueError(f'{path.relative_to(root)} expected {name} at {target}, loader found {resolved.get(name)}')
            actual_name = soname(target)
            if actual_name != name:
                raise ValueError(f'{path.relative_to(root)} needs {name}, but {target.relative_to(root)} provides {actual_name}')
    print(f'Verified package-relative dependencies for {len(files)} ELF files.')


def host_libraries():
    libraries = {}
    for name, abi, path in re.findall(r'^\s*(\S+) \(([^)]*)\) => (.+)$',
                                      output('ldconfig', '-p'), re.MULTILINE):
        if 'x86-64' in abi and 'hwcap:' not in abi:
            libraries.setdefault(name, Path(path))
    return libraries


def copy_qt_plugins(root, source):
    required = ['platforms/libqxcb.so', 'platforms/libqoffscreen.so', 'imageformats/libqjpeg.so']
    # Qt 6 versions use different filenames for the Wayland platform plugin.
    wayland = sorted((source / 'platforms').glob('libqwayland*.so'))
    if not wayland:
        raise ValueError(f'Missing Qt Wayland platform plugin in {source}; install the Qt Wayland runtime')
    plugins = [source / name for name in required] + wayland
    for directory in ('platforminputcontexts', 'xcbglintegrations', 'wayland-shell-integration',
                      'wayland-decoration-client', 'wayland-graphics-integration-client'):
        plugins.extend(sorted((source / directory).glob('*.so')))
    origins = {}
    for plugin in plugins:
        target = root / 'runtime/qt/plugins' / plugin.relative_to(source)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(plugin, target)
        origins[target] = plugin.resolve(strict=True)
    (root / 'qt.conf').write_text('[Paths]\nPrefix=runtime/qt\nPlugins=plugins\n')
    return origins


def deploy(root, plugins, readelf, patchelf):
    origins = copy_qt_plugins(root, plugins)
    private = root / 'runtime/lib'
    private.mkdir(exist_ok=True)
    files = sorted(elfs(root))
    packaged = {}
    for path in (root / 'runtime').rglob('*.so*'):
        if not path.is_file():
            continue
        if path.name in packaged and path.resolve() != packaged[path.name].resolve():
            raise ValueError(f'Ambiguous packaged library {path.name}: {path} and {packaged[path.name]}')
        packaged[path.name] = path
    host = host_libraries()
    pending = deque(files)
    while pending:
        path = pending.popleft()
        needed, entries = dynamic(readelf, path)
        if path in origins:
            # Distro-built binaries may refer to the SDK's plugin or library directories.
            entries = []
        directories = search_dirs(root, path, entries)
        desired = list(entries)
        for name in needed:
            if name in SYSTEM:
                continue
            if '/' in name:
                raise ValueError(f'{path.name} links to an absolute or relative file: {name}')
            if name not in packaged:
                source = host.get(name)
                if not source:
                    raise ValueError(f'{path.relative_to(root)} needs {name}; the build host cannot supply it')
                target = private / name
                shutil.copyfile(source, target)
                origins[target] = source.resolve(strict=True)
                packaged[name] = target
                pending.append(target)
            directory = packaged[name].parent
            if directory not in directories:
                rel = os.path.relpath(directory, path.parent)
                desired.append('$ORIGIN' if rel == '.' else f'$ORIGIN/{rel}')
                directories.append(directory)
        # Only edit the staged copy. Preserve relative dlopen paths in project libraries.
        if path in origins or desired != entries:
            subprocess.run([patchelf, '--set-rpath', ':'.join(desired), path], check=True)
    return origins


@cache
def package_owner(path):
    # Merged-/usr systems can record files under either spelling.
    alternate = str(path).removeprefix('/usr') if str(path).startswith('/usr/lib/') else str(path)
    queries = {'dpkg-query': ['-S'], 'rpm': ['-qf', '--queryformat', '%{NAME}'],
               'pacman': ['-Qoq']}
    for tool, args in queries.items():
        if not shutil.which(tool):
            continue
        for name in dict.fromkeys([str(path), alternate]):
            result = subprocess.run([tool, *args, name], text=True, capture_output=True)
            if result.returncode == 0:
                return tool, result.stdout.strip().split(': ', 1)[0]
    raise ValueError(f'Cannot find package ownership for {path}')


def package_info(tool, owner):
    if tool == 'dpkg-query':
        version, src, src_version = output(tool, '-W',
            '-f=${Version}\t${source:Package}\t${source:Version}', owner).split('\t')
        return dict(version=version, source=src, source_version=src_version), [
            Path('/usr/share/doc') / owner.split(':')[0] / 'copyright']
    if tool == 'rpm':
        version, source = output(tool, '-q', '--queryformat', '%{VERSION}-%{RELEASE}\t%{SOURCERPM}', owner).split('\t')
        files = [Path(line) for line in output(tool, '-q', '--licensefiles', owner).splitlines()]
        # Split subpackages can share a license directory with the source package.
        parent = source.removesuffix(f'-{version}.src.rpm')
        files.extend((Path('/usr/share/licenses') / parent).glob('*'))
        return dict(version=version, source_rpm=source), files
    _, version = output('pacman', '-Q', owner).strip().split(maxsplit=1)
    db = Path(output('pacman-conf', 'DBPath').strip()) / 'local' / f'{owner}-{version}' / 'desc'
    fields = dict(section.split('\n', 1) for section in db.read_text().strip().split('\n\n') if '\n' in section)
    src = fields.get('%BASE%', owner)
    files = []
    for package in {owner, src}:
        files.extend((Path('/usr/share/licenses') / package).rglob('*'))
    for license_id in re.findall(r'[\w.\-+]+', fields.get('%LICENSE%', '')):
        standard = Path('/usr/share/licenses/spdx') / (license_id+'.txt')
        if standard.is_file():
            files.append(standard)
    return dict(version=version, source=src), files


def notices(root, origins):
    destination = root / 'licenses/linux-runtime'
    destination.mkdir(parents=True, exist_ok=True)
    packages = {}
    for target, source in sorted(origins.items()):
        tool, owner = package_owner(source)
        if owner not in packages:
            metadata, documents = package_info(tool, owner)
            documents = sorted({doc for doc in documents if doc.is_file()})
            if not documents:
                raise ValueError(f'No installed license file for {owner} ({source})')
            for doc in documents:
                copy = destination / doc.relative_to('/usr/share')
                copy.parent.mkdir(parents=True, exist_ok=True)
                if not copy.is_file():
                    shutil.copyfile(doc, copy)
            packages[owner] = dict(**metadata, notices=[str(doc.relative_to('/usr/share')) for doc in documents], files=[])
        packages[owner]['files'].append(str(target.relative_to(root)))
    common = Path('/usr/share/common-licenses')
    if common.is_dir():
        shutil.copytree(common, destination / 'common-licenses', dirs_exist_ok=True)
    record = dict(distribution=platform.freedesktop_os_release()['PRETTY_NAME'], packages=packages)
    (destination / 'packages.json').write_text(json.dumps(record, indent=2, sort_keys=True)+'\n')


def release_files(root):
    for path in sorted(root.rglob('*')):
        name = path.relative_to(root).as_posix()
        if name == 'release.json' or (path.is_dir() and not path.is_symlink()):
            continue
        if path.is_symlink():
            yield dict(path=name, link=str(path.readlink()))
        else:
            with path.open('rb') as stream:
                digest = hashlib.file_digest(stream, 'sha256').hexdigest()
            yield dict(path=name, bytes=path.stat().st_size, sha256=digest, executable=bool(path.stat().st_mode & 0o111))


def source_fields(commit, dirty):
    if commit is None and dirty is None:
        return dict(sourceCommit=None, sourceDirty=None, sourceUrl=REPOSITORY_URL)
    if not isinstance(commit, str) or not re.fullmatch(r'[0-9a-f]{40}|[0-9a-f]{64}', commit) or not isinstance(dirty, bool):
        raise ValueError('Invalid Linux package source revision')
    return dict(sourceCommit=commit, sourceDirty=dirty, sourceUrl=f'{REPOSITORY_URL}/tree/{commit}')


def checkout_source(checkout, configured_commit):
    if not (checkout / '.git').exists():
        if configured_commit not in (None, 'unknown'):
            raise ValueError('The configured Git checkout is missing')
        return source_fields(None, None)
    def git(*args):
        return subprocess.check_output(['git', '--no-optional-locks', *args], cwd=checkout).strip()

    commit = git('rev-parse', '--verify', 'HEAD').decode('ascii')
    if configured_commit is not None and commit != configured_commit:
        raise ValueError('Source revision changed since configure. Rebuild with the linux-public workflow.')
    dirty = bool(git('status', '--porcelain', '--untracked-files=normal', '--ignore-submodules=none'))
    return source_fields(commit, dirty)


def release_manifest(root, version, edition, source=None):
    return dict(schema=1, platform='linux-x64', version=version, edition=edition,
                **(source or {}), files=list(release_files(root)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('operation', choices=['bundle', 'verify', 'verify-archive'])
    parser.add_argument('root', type=Path)
    parser.add_argument('--qt-plugins', type=Path)
    parser.add_argument('--font', type=Path)
    parser.add_argument('--version')
    parser.add_argument('--edition', choices=['full', 'partial'])
    parser.add_argument('--source-revision', help='Git revision recorded by CMake at configure time')
    parser.add_argument('--readelf', default='readelf')
    parser.add_argument('--patchelf', default='patchelf')
    args = parser.parse_args()
    root = args.root.resolve(strict=True)
    checkout = Path(__file__).resolve().parents[2]
    if args.operation == 'verify-archive':
        with tempfile.TemporaryDirectory(prefix='EVAC package check ') as temporary:
            with tarfile.open(root, 'r:gz') as archive:
                archive.extractall(temporary, filter='data')
            extracted = Path(temporary)
            verify(extracted, args.readelf)
            manifest = json.loads((extracted / 'release.json').read_text())
            source = None
            if args.source_revision is not None:
                source = checkout_source(checkout, args.source_revision)
            elif 'sourceCommit' in manifest:
                source = source_fields(manifest['sourceCommit'], manifest.get('sourceDirty'))
            if manifest != release_manifest(extracted, args.version, args.edition, source):
                raise ValueError('Linux release manifest does not match the packaged files')
        return
    if args.operation == 'bundle':
        if not args.qt_plugins or not args.font:
            parser.error('bundle requires --qt-plugins and --font')
        origins = deploy(root, args.qt_plugins, args.readelf, args.patchelf)
        font = root / 'share/fonts/NotoSansCJK-Regular.ttc'
        shutil.copyfile(args.font, font)
        origins[font] = args.font.resolve(strict=True)
        notices(root, origins)
        if not args.version or not args.edition:
            parser.error('bundle requires --version and --edition')
        source = checkout_source(checkout, args.source_revision)
        (root / 'release.json').write_text(json.dumps(release_manifest(root, args.version, args.edition, source),
                                                       ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    else:
        verify(root, args.readelf)


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f'Linux runtime packaging: {error}')
