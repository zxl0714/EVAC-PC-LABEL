import csv
import io
import gzip
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import tomllib
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/collection'))
import ps2_game
import ps2_rtype


class Ps2GameTests(unittest.TestCase):
    def test_rtype_stage_one_object_callbacks_are_in_their_own_bank(self):
        for manifest, bank, callbacks in (
            (ps2_rtype.METADATA, 4, {0x5d79c0, 0x5d7d10}),
            (ps2_rtype.EU_METADATA, 7, {0x5e0b40, 0x5e0e90}),
        ):
            with self.subTest(manifest=manifest):
                stage = next(item for item in ps2_rtype.metadata(manifest)['programs'] if item.get('bank') == bank)
                rows = csv.DictReader(io.StringIO(ps2_game.read_map(manifest.parent, stage).decode()))
                entries = {int(row['Start'], 0) for row in rows}
                self.assertTrue(callbacks <= entries)
                self.assertTrue(callbacks <= set(stage['objectCallbacks']))

    def test_rtype_disc_selection_by_boot_program(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary).resolve()
            us, eu, other = (root / name for name in ('z.iso', 'a.iso', 'other.iso'))
            editions = {us: ps2_rtype.METADATA, eu: ps2_rtype.EU_METADATA}
            def inspect(path):
                sha = ps2_rtype.metadata(editions[path])['programs'][0]['elfSha256'] if path in editions else '0' * 64
                return dict(candidateGame='rtype-final', elf=dict(sha256=sha))
            with patch.object(ps2_rtype, 'inspect_disc', side_effect=inspect):
                other.touch()
                with self.assertRaisesRegex(ValueError, 'supported'):
                    ps2_rtype.find_discs(root)
                eu.touch()
                self.assertEqual(ps2_rtype.find_discs(root), [(eu, editions[eu])])
                us.touch()
                self.assertEqual(ps2_rtype.find_discs(root), list(editions.items()))
                self.assertEqual(ps2_rtype.find_discs(us), [(us, editions[us])])
                editions[other] = editions[eu]
                with self.assertRaisesRegex(ValueError, 'one R-Type Final ISO per region'):
                    ps2_rtype.find_discs(root)

    def test_boot_transform_callback_table_is_linked(self):
        spec=ps2_game.load_metadata()['modules'][0]
        required={int(pc,0) for pc in spec['extra']['requiredEntries']}
        self.assertTrue({0x1c28d0,0x1c28e0,0x1c29f0,0x1c2c00,0x1c9520,0x1c9160}<=required)
        rows=list(csv.DictReader(io.StringIO(ps2_game.read_map(ps2_game.METADATA.parent,spec['extra']).decode())))
        linked={int(row['Start'],0) for row in rows}
        self.assertTrue({0x1c28e0,0x1c29f0,0x1c2c00}<=linked)
        for pc in range(0x154e70,0x154ef0,16):
            self.assertIn(pc,required)
            row=next(row for row in rows if int(row['Start'],0)==pc)
            self.assertEqual(int(row['End'],0),pc+8)

    def test_practice_boss_tail_entry_is_linked(self):
        spec=ps2_game.load_metadata()['modules'][16]
        self.assertIn('0x733170',spec['extra']['requiredEntries'])
        rows=list(csv.DictReader(io.StringIO(ps2_game.read_map(ps2_game.METADATA.parent,spec['extra']).decode())))
        row=next(row for row in rows if int(row['Start'],0)==0x733170)
        self.assertEqual(int(row['End'],0),0x733178)

    def test_both_computed_reset_callback_families_are_complete(self):
        spec=ps2_game.load_metadata()
        for number,first in ((16,0x8bd8d0),(17,0x7d7fd0)):
            module=spec['modules'][number]
            required={int(pc,0) for pc in module['extra']['requiredEntries']}
            rows=[]
            for item in (module,module['extra']):
                rows.extend(csv.DictReader(io.StringIO(
                    ps2_game.read_map(ps2_game.METADATA.parent,item).decode())))
            for pc in range(first,first+4*0x90,0x90):
                with self.subTest(module=number,pc=hex(pc)):
                    self.assertIn(pc,required)
                    self.assertTrue(any(int(row['Start'],0)==pc and int(row['End'],0)>=pc+136 for row in rows))

    def test_frozen_analysis_has_every_module_and_no_machine_paths(self):
        spec=ps2_game.load_metadata()
        self.assertEqual(len(spec['modules']),18)
        self.assertEqual(sum('extra' in module for module in spec['modules']),13)
        text=json.dumps(spec)
        self.assertNotIn('E:',text)
        self.assertNotIn('Xiaolu',text)

    def test_config_roundtrips_unicode_paths_and_boolean_settings(self):
        root=Path(tempfile.gettempdir())/'espgaluda authored fixture'
        general=dict(patch_cop0=True,stubs=['sdk@0x100000'],skip=[],output_worker_threads=2)
        text=ps2_game.config_text(general,root/'原始.elf',root/'generated',root/'functions.csv',root/'sdk.cpp')
        value=tomllib.loads(text)['general']
        self.assertTrue(value['patch_cop0'])
        self.assertEqual(value['input'],(root/'原始.elf').as_posix())
        self.assertEqual(value['stubs'],general['stubs'])

    def test_maps_reject_wrong_hash_count_columns_and_traversal(self):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary)
            data=b'Name,Start,End,Size\nfixture,0x100000,0x100008,8\n'
            (root/'map.csv.gz').write_bytes(gzip.compress(data,mtime=0))
            spec=dict(map='map.csv.gz',mapSha256=hashlib.sha256(data).hexdigest(),rows=1)
            self.assertEqual(ps2_game.read_map(root,spec),data)
            for override in (dict(rows=2),dict(mapSha256='0'*64),dict(map='../map.csv.gz')):
                with self.subTest(override=override),self.assertRaises(ValueError):
                    ps2_game.read_map(root,dict(spec,**override))

    def test_iso_selection_checks_boot_identity_and_ambiguity(self):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary)
            first=root/'original name.iso';first.write_bytes(b'authored')
            other=root/'other game.iso';other.write_bytes(b'authored')
            expected=json.loads(ps2_game.METADATA.read_text())['bootSha256']
            def inspect(path):
                return dict(candidateGame='espgaluda' if path==first else 'ibara',elf=dict(sha256=expected))
            with patch.object(ps2_game,'inspect_disc',side_effect=inspect):
                self.assertEqual(ps2_game.find_iso(root),first)
            with patch.object(ps2_game,'inspect_disc',return_value=dict(candidateGame='espgaluda',elf=dict(sha256=expected))):
                with self.assertRaisesRegex(ValueError,'one supported'):
                    ps2_game.find_iso(root)


if __name__=='__main__':
    unittest.main()
