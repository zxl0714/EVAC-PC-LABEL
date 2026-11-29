import json
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/collection'))
import ps2_build_receipt as receipt
import ps2_codegen as codegen
import stage_ps2 as staging


class Ps2ReceiptTests(unittest.TestCase):
    def setUp(self):
        temporary=tempfile.TemporaryDirectory(prefix='evac-ps2-receipt-')
        self.addCleanup(temporary.cleanup)
        self.root=Path(temporary.name)

    def test_generated_identity_tracks_bodies_names_and_additions_but_not_mtime(self):
        source=self.root/'generated';source.mkdir()
        a=source/'a.cpp';a.write_text('void authored_a() {}\n')
        (source/'table.h').write_text('void authored_a();\n')
        before=receipt.tree_identity(source)
        self.assertEqual(before['files'],2)
        a.touch()
        self.assertEqual(receipt.tree_identity(source),before)
        a.write_text('void authored_a() { return; }\n')
        self.assertNotEqual(receipt.tree_identity(source)['sha256'],before['sha256'])
        a.write_text('void authored_a() {}\n')
        a.rename(source/'renamed.cpp')
        self.assertNotEqual(receipt.tree_identity(source)['sha256'],before['sha256'])
        a.write_text('void authored_extra() {}\n')
        self.assertEqual(receipt.tree_identity(source)['files'],3)
        with self.assertRaises(ValueError):receipt.tree_identity(self.root/'empty')

    def test_daioujou_certificate_requires_all_disc_programs(self):
        values = {key: name for name, key in receipt.DAIOUJOU_KEYS.items()}
        self.assertEqual(receipt.configured_games(values), ['daioujou-ps2'])
        self.assertEqual(receipt.output_names(['daioujou-ps2']),
                         ('daioujou-ps2.exe', 'daioujou-ps2.pdb', 'daioujou-ps2-runtime.dll',
                          'daioujou-ps2-runtime.pdb', 'SDL3.dll', 'SDL3.pdb'))
        for key in values:
            with self.subTest(missing=key), self.assertRaisesRegex(ValueError, 'all three DaiOuJou'):
                receipt.configured_games({k: v for k, v in values.items() if k != key})

    def test_package_reuses_certificate_but_checks_actual_payload_bytes(self):
        source=dict(files={'authored.cpp':'original-source-identity'},game='espgaluda')
        source['sha256']=hashlib.sha256(json.dumps(source,sort_keys=True).encode()).hexdigest()
        outputs=[]
        for name in receipt.OUTPUTS:
            path=self.root/'out/ps2-tools/bin'/name
            path.parent.mkdir(parents=True,exist_ok=True)
            path.write_bytes(('authored '+name).encode())
            outputs.append(dict(path=path.relative_to(self.root).as_posix(),bytes=path.stat().st_size,
                                sha256=receipt.digest(path)))
        value=dict(format=1,backend='ps2',games=['espgaluda'],sourceCommit='frozen',sourceDirty=False,
                   sourceSnapshot=source,outputs=outputs)
        record=self.root/'receipt.json';record.write_text(json.dumps(value))
        original_digest=receipt.digest
        def payload_digest(path):
            self.assertNotEqual(Path(path).suffix,'.pdb','Packaging reread an excluded PDB')
            return original_digest(path)
        with patch.object(receipt,'ROOT',self.root),patch.object(receipt,'RECEIPT',record), \
             patch.object(receipt,'snapshot',side_effect=AssertionError('Rescanned generated source')), \
             patch.object(receipt,'digest',side_effect=payload_digest), \
             patch.object(receipt.subprocess,'check_output',side_effect=lambda args:
                          b'frozen' if 'rev-parse' in args else b''):
            self.assertEqual(receipt.verify_package(),value)
            (self.root/'out/ps2-tools/bin/espgaluda.exe').write_bytes(b'changed executable')
            with self.assertRaisesRegex(ValueError,'output differs'):
                receipt.verify_package()
            value['sourceCommit']='different';record.write_text(json.dumps(value))
            with self.assertRaisesRegex(ValueError,'clean source commit'):
                receipt.verify_package()

    def test_configuration_requires_release_symbols_lto_and_pinned_tools(self):
        tools={name:self.root/name for name in ('clang-cl','ninja')}
        values=dict(CMAKE_C_COMPILER=str(tools['clang-cl']),CMAKE_CXX_COMPILER=str(tools['clang-cl']),
                    CMAKE_MAKE_PROGRAM=str(tools['ninja']),CMAKE_BUILD_TYPE='Release',
                    PS2_GAME_GENERATED='espgaluda/generated', PS2_GAME_SYMBOLS='ON',
                    PS2_RUNTIME_THINLTO='ON',PS2_ESPGALUDA_INPUT_ORDER='late-v1')
        def save(changes=None):
            state=dict(values,**(changes or {}))
            (self.root/'CMakeCache.txt').write_text(''.join(k+':STRING='+v+'\n' for k,v in state.items()))
        with patch.object(receipt,'tool_path',side_effect=lambda name,root:tools[name]):
            save();self.assertEqual(receipt.configuration(self.root),values)
            for key,value in (('PS2_GAME_SYMBOLS','OFF'),('PS2_RUNTIME_THINLTO','OFF'),
                              ('CMAKE_BUILD_TYPE','Debug'),('CMAKE_CXX_COMPILER','outside/clang-cl'),
                              ('PS2_EXPERIMENTAL_LATE_INPUT','ON'),('PS2_ESPGALUDA_INPUT_ORDER','original')):
                save({key:value})
                with self.subTest(key=key),self.assertRaises(ValueError):receipt.configuration(self.root)

    def test_parallel_source_hash_is_identical_and_propagates_read_errors(self):
        source=self.root/'parallel';source.mkdir()
        for index in range(1031):
            folder=source/str(index%3);folder.mkdir(exist_ok=True)
            (folder/(str(index)+'.cpp')).write_text('authored '+str(index))
        (source/'ignored.txt').write_text('not compiled')
        expected=codegen.tree_identity(source,workers=1)
        self.assertEqual(codegen.tree_identity(source,workers=8),expected)
        changed=source/'1/1.cpp';changed.write_text('changed bytes')
        self.assertNotEqual(codegen.tree_identity(source)['sha256'],expected['sha256'])
        original=codegen.digest
        def read(path):
            if Path(path)==changed:raise OSError('authored unreadable source')
            return original(path)
        with patch.object(codegen,'digest',side_effect=read),self.assertRaises(OSError):
            codegen.tree_identity(source)
        with self.assertRaises(ValueError):codegen.tree_identity(source,workers=32)

    def test_finish_stages_only_after_same_process_source_and_output_checks(self):
        state=self.root/'before.json';before=dict(sha256='authored')
        state.write_text(json.dumps(before))
        target=self.root/'receipt.json'
        with patch.object(receipt,'RECEIPT',target),patch.object(receipt,'snapshot',return_value=before), \
             patch.object(receipt,'completed_outputs',return_value=['checked binary and PDB']), \
             patch.object(receipt.subprocess,'check_output',side_effect=[b'authored-commit',b'']), \
             patch.object(staging,'_stage_verified',return_value={}) as stage, \
             patch.object(sys,'argv',['receipt','finish','--state',str(state),'--stage']):
            receipt.main()
            completed=json.loads(target.read_text())
            stage.assert_called_once_with(completed)
        target.unlink()
        with patch.object(receipt,'RECEIPT',target),patch.object(receipt,'snapshot',return_value=dict(sha256='changed')), \
             patch.object(staging,'_stage_verified') as stage, \
             patch.object(sys,'argv',['receipt','finish','--state',str(state),'--stage']),self.assertRaises(ValueError):
            receipt.main()
        stage.assert_not_called()
        self.assertFalse(target.exists())

    def test_combined_staging_rechecks_output_bytes(self):
        source=self.root/'out/espgaluda.exe';source.parent.mkdir();source.write_bytes(b'authored executable')
        entry=dict(path='out/espgaluda.exe',bytes=source.stat().st_size,sha256=receipt.digest(source))
        record=dict(outputs=[entry])
        with patch.object(staging,'ROOT',self.root),patch.object(staging,'write_manifest') as manifest:
            staging._stage_verified(record)
            self.assertEqual((self.root/'runtime/ps2/espgaluda.exe').read_bytes(),source.read_bytes())
            manifest.assert_called_once()
            source.write_bytes(b'changed output')
            with self.assertRaises(ValueError):staging._stage_verified(record)

    def test_verifier_rejects_stale_sources_missing_symbols_and_changed_outputs(self):
        path=self.root/'receipt.json';snapshot=dict(sha256='authored-snapshot')
        outputs=[]
        for name in receipt.OUTPUTS:
            file=self.root/'out/ps2-tools/bin'/name;file.parent.mkdir(parents=True,exist_ok=True)
            file.write_bytes(('authored '+name).encode())
            outputs.append(dict(path=file.relative_to(self.root).as_posix(),bytes=file.stat().st_size,
                                sha256=receipt.digest(file)))
        record=dict(format=1,backend='ps2',games=['espgaluda'],sourceSnapshot=snapshot,outputs=outputs)
        def save(value):path.write_text(json.dumps(value))
        with patch.object(receipt,'ROOT',self.root),patch.object(receipt,'RECEIPT',path), \
             patch.object(receipt,'snapshot',return_value=snapshot):
            save(record);self.assertEqual(receipt.verify(),record)
            save(dict(record,sourceSnapshot=dict(sha256='stale')))
            with self.assertRaises(ValueError):receipt.verify()
            save(dict(record,outputs=outputs[:-1]))
            with self.assertRaises(ValueError):receipt.verify()
            save(record);(self.root/outputs[0]['path']).write_bytes(b'changed')
            with self.assertRaises(ValueError):receipt.verify()


if __name__=='__main__':unittest.main()
