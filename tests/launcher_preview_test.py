"""Render the real launcher without opening a window or requiring game data."""
from pathlib import Path
import argparse
import shutil
import struct
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('--output-dir', type=Path)
    args = parser.parse_args()
    executable = args.executable.resolve(strict=True)
    flags = getattr(subprocess, 'CREATE_NO_WINDOW', 0)
    if args.output_dir:
        args.output_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='evac-preview-') as directory:
        root = Path(directory)
        for name, language, mode in (('zh', 'zh', []), ('en', 'en', []),
                                     ('ja', 'ja', []), ('ko', 'ko', []), ('big', 'en', ['--big-picture']),
                                     ('portrait', 'en', ['--big-picture'])):
            output = root / f'{name}.png'
            if name == 'portrait':
                (root / 'user-data' / 'config.ini').write_text(
                    '[collection]\nbig_picture_layout=vertical\n', encoding='utf-8')
            command = [str(executable), '--root', str(root), '--select', 'feveron',
                       '--language', language, '--render-preview', str(output), *mode]
            result = subprocess.run(command, capture_output=True, timeout=15,
                                    creationflags=flags)
            assert result.returncode == 0, (language, result.stderr)
            png = output.read_bytes()
            assert png[:8] == b'\x89PNG\r\n\x1a\n'
            size = (720, 1280) if name == 'portrait' else (1080, 900)
            assert struct.unpack_from('>II', png, 16) == size
            # A failed preview must return without blocking on a modal dialog.
            repeated = subprocess.run(command, capture_output=True, timeout=5,
                                      creationflags=flags)
            assert repeated.returncode == 2
            assert output.read_bytes() == png
            if args.output_dir:
                shutil.copyfile(output, args.output_dir / output.name)
    print('Desktop previews in four languages, Big Picture and existing-file checks passed')


if __name__ == '__main__':
    main()
