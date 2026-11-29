import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools/collection'))
from package_receipt import PackageInputs, relevant


class PackageReceiptTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.git('init', '-b', 'main')
        self.git('config', 'user.email', 'test@example.invalid')
        self.git('config', 'user.name', 'Fixture')
        for name in ('backends/ps2/runtime.cpp', 'backends/ps4/input/pad.cpp',
                     'common/shared.h', 'launcher/main.cpp', 'README.md'):
            self.write(name, 'authored input\n')
        self.save()
        self.origin = self.git('rev-parse', 'HEAD').strip().decode()
        self.record = self.root/'receipt.json'
        # Keep certificate outside the tracked checkout, just like out/.
        self.git('config', 'core.excludesfile', str(self.root/'ignore'))
        (self.root/'ignore').write_text('receipt.json\nignore\n')

    def git(self, *args):
        return subprocess.check_output(['git', '-C', str(self.root), *args], stderr=subprocess.DEVNULL)

    def write(self, name, value):
        path = self.root/name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(value)

    def save(self):
        self.git('add', '.')
        self.git('commit', '-m', 'fixture')

    def receipt(self, backend='ps2'):
        files = ('backends/ps2/runtime.cpp', 'backends/ps4/input/pad.cpp', 'common/shared.h')
        if backend == 'xbox360':
            files += ('README.md', 'launcher/main.cpp')
        source = dict(files={name:hashlib.sha256((self.root/name).read_bytes()).hexdigest() for name in files},
                      generated={'private': 'unchanged build evidence'}, tools={'private': 'build tool identity'})
        source['sha256'] = hashlib.sha256(json.dumps(source, sort_keys=True).encode()).hexdigest()
        record = dict(format=1, backend=backend, sourceCommit=self.origin, sourceDirty=False,
                      sourceSnapshot=source, outputs=[dict(path='out/ps2-tools/bin/espgaluda.exe', bytes=10, sha256='a'*64)])
        if backend == 'xbox360':
            record.pop('backend');record['kind']='host'
            record['outputs'][0]['path']='futari.exe'
        self.record.write_text(json.dumps(record))
        return record

    def test_docs_commit_reuses_original_build_without_generated_files_or_symbols(self):
        original = self.receipt()
        self.write('README.md', 'updated docs');self.save()
        inputs = PackageInputs(self.root)
        result = inputs.load(self.record, 'ps2')
        self.assertEqual(result['sourceCommit'], self.origin)
        self.assertNotEqual(inputs.commit, self.origin)
        self.assertEqual(result, original)

    def test_relevant_edit_delete_and_new_nested_source_require_rebuild(self):
        self.receipt()
        self.write('common/shared.h', 'changed shared input');self.save()
        with self.assertRaisesRegex(ValueError, 'Rebuild ps2'):
            PackageInputs(self.root).load(self.record, 'ps2')
        self.git('reset', '--hard', self.origin)
        self.write('backends/ps2/new-directory/new.cpp', 'new implementation');self.save()
        with self.assertRaisesRegex(ValueError, 'Rebuild ps2'):
            PackageInputs(self.root).load(self.record, 'ps2')
        self.git('reset', '--hard', self.origin)
        (self.root/'backends/ps2/runtime.cpp').unlink();self.save()
        with self.assertRaisesRegex(ValueError, 'Rebuild ps2'):
            PackageInputs(self.root).load(self.record, 'ps2')

    def test_build_from_dirty_source_is_not_reused_as_clean(self):
        self.write('common/shared.h', 'temporary source used for build')
        self.receipt()
        self.git('restore', 'common/shared.h')
        with self.assertRaisesRegex(ValueError, 'source differs'):
            PackageInputs(self.root).load(self.record, 'ps2')

    def test_historical_host_whole_repository_scope_excludes_launcher_and_ps2_changes(self):
        self.receipt('xbox360')
        self.write('launcher/main.cpp', 'new launcher UI');self.save()
        PackageInputs(self.root).load(self.record, 'xbox360')
        self.write('backends/ps2/runtime.cpp', 'new PS2 implementation');self.save()
        PackageInputs(self.root).load(self.record, 'xbox360')
        self.write('common/shared.h', 'shared implementation');self.save()
        with self.assertRaisesRegex(ValueError, 'Rebuild xbox360'):
            PackageInputs(self.root).load(self.record, 'xbox360')

    def test_shared_ps4_input_used_by_ps2_is_not_ignored(self):
        self.receipt()
        self.write('backends/ps4/input/pad.cpp', 'new pad');self.save()
        with self.assertRaisesRegex(ValueError, 'Rebuild ps2'):
            PackageInputs(self.root).load(self.record, 'ps2')

    def test_death_label_abi_only_requires_ps2_and_ps4_rebuilds(self):
        header = 'common/death_label_host.h'
        for backend in ('ps2', 'ps4', 'xbox360', 'launcher'):
            with self.subTest(backend=backend):
                self.assertEqual(relevant(backend, header, {header}), backend in ('ps2', 'ps4'))

    def test_data_import_only_requires_launcher_rebuild(self):
        for name in ('common/data_import.cpp', 'common/data_import.h'):
            for backend in ('ps2', 'ps4', 'xbox360', 'launcher'):
                with self.subTest(backend=backend, name=name):
                    self.assertEqual(relevant(backend, name, {name}), backend == 'launcher')

    def test_project_source_audit_can_change_without_changing_build_helpers(self):
        name = 'tools/collection/project.py'
        before = 'DOC_SCREENSHOTS = {}\ndef audit_source(): return 1\ndef digest(path): return path\n'
        self.write(name, before)
        self.save()
        inputs = PackageInputs(self.root)
        expected = hashlib.sha256(self.git('show', f'{inputs.commit}:{name}')).hexdigest()
        after = before.replace('return 1', 'return 2').replace('{}', '{"cover.png": "hash"}')
        self.write(name, after)
        self.assertTrue(inputs.project_helpers_equivalent(inputs.commit, expected))
        self.write(name, after.replace('return path', 'return ""'))
        self.assertFalse(inputs.project_helpers_equivalent(inputs.commit, expected))

    def test_inconsistent_receipt_and_output_traversal_are_rejected(self):
        record = self.receipt()
        record['sourceSnapshot']['files']['common/shared.h']='changed'
        self.record.write_text(json.dumps(record))
        with self.assertRaisesRegex(ValueError, 'Inconsistent'):
            PackageInputs(self.root).load(self.record, 'ps2')
        record = self.receipt()
        record['outputs'][0]['path']='out/../private.exe'
        self.record.write_text(json.dumps(record))
        with self.assertRaises(ValueError):
            PackageInputs(self.root).load(self.record, 'ps2')

    def test_dirty_worktree_rejected_before_receipt_read(self):
        self.write('common/shared.h', 'dirty')
        with self.assertRaisesRegex(ValueError, 'Commit source'):
            PackageInputs(self.root)

    def test_xbox_catalogue_reuse_only_allows_ibara_availability_changes(self):
        catalog = {'games': [dict(id='ibara', backend='ps2', integrated=True, comingSoon=False),
                             dict(id='futari', backend='xbox360', integrated=True, comingSoon=False)]}
        self.write('games/catalogue.json', json.dumps(catalog)); self.save()
        origin = self.git('rev-parse', 'HEAD').strip().decode()
        expected = hashlib.sha256((self.root/'games/catalogue.json').read_bytes()).hexdigest()
        catalog['games'][0].update(integrated=False, comingSoon=True)
        self.write('games/catalogue.json', json.dumps(catalog)); self.save()
        self.assertTrue(PackageInputs(self.root).xbox_catalogue_equivalent(origin, expected))
        catalog['games'][1]['integrated'] = False
        self.write('games/catalogue.json', json.dumps(catalog)); self.save()
        self.assertFalse(PackageInputs(self.root).xbox_catalogue_equivalent(origin, expected))
