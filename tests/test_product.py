import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/collection'))
import product
import release_package as release


class ProductTests(unittest.TestCase):
    def test_ps4_build_test_and_package_entrypoints(self):
        graph = (ROOT / 'cmake/Collection.cmake').read_text()
        self.assertIn('set(ps4_titles daioujou esprade feveron garegga ketsui)', graph)
        self.assertIn('add_custom_target(${game} DEPENDS ps4)', graph)
        self.assertIn('ps4-native ps4-gpu', graph)
        presets = json.loads((ROOT / 'CMakePresets.json').read_text())
        workflows = {p['name']: [s['name'] for s in p['steps']] for p in presets['workflowPresets']}
        self.assertEqual(workflows['windows-public'], ['windows', 'windows-full', 'package-public'])
        self.assertNotIn('windows-internal', workflows)
        self.assertNotIn('package-internal', {p['name'] for p in presets['buildPresets']})
        self.assertIn('garegga', release.release_games(product.VERSION))

    def test_current_release_docs_and_component_notices(self):
        for name, feedback_label in (('README.md', 'Feedback / Bug'), ('README.zh-CN.md', '反馈 / 提交 Bug')):
            text = (ROOT / name).read_text(encoding='utf-8')
            self.assertIn(product.REPOSITORY_URL + '/releases/latest', text)
            self.assertIn('SHA-256', text)
            self.assertIn(feedback_label, text)
            self.assertNotIn('v0.4-win-x64.zip', text)
        player = (ROOT / 'config/README.player-v09.txt').read_text(encoding='utf-8')
        self.assertTrue(player.startswith(product.NAME + ' v' + product.VERSION + '\n'))
        self.assertIn(ROOT / 'third_party/ps4/THIRD_PARTY_NOTICES.txt', release.license_files())
        self.assertIn(ROOT / 'third_party/rexglue/thirdparty/inja/third_party/include/nlohmann/LICENSE.MIT', release.license_files())
        self.assertIn('git submodule update --init -- third_party/rexglue/thirdparty/inja',
                      (ROOT / 'FOR_AGENT.md').read_text(encoding='utf-8'))

    def test_current_build_executable_bat_and_windows_captions_agree(self):
        self.assertEqual(product.NAME, 'EVAC PC LABEL')
        self.assertEqual(product.LAUNCHER, 'EVAC PC LABEL.exe')
        self.assertEqual(product.REMOTE, 'git@github.com:zxl0714/EVAC-PC-LABEL.git')
        self.assertEqual(product.REPOSITORY_URL, 'https://github.com/zxl0714/EVAC-PC-LABEL')
        cmake = (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8')
        self.assertIn('OUTPUT_NAME "'+product.NAME+'"', cmake)
        self.assertIn('project(EVACPCLabel VERSION '+product.VERSION+' ', cmake)
        graph = (ROOT / 'cmake/Collection.cmake').read_text()
        self.assertIn('"-DVERSION=${PROJECT_VERSION}"', graph)
        self.assertIn('"%~dp0'+product.LAUNCHER+'" %*', (ROOT/'Launch.bat').read_text(encoding='utf-8'))
        ignored = (ROOT/'.gitignore').read_text(encoding='utf-8').splitlines()
        self.assertIn('/'+product.LAUNCHER, ignored)
        self.assertIn('/'+product.NAME+'.pdb', ignored)
        for file in ('backends/ps4/collection_config.cpp', 'backends/xbox360/host.cpp'):
            text = (ROOT/file).read_text(encoding='utf-8')
            self.assertIn('"'+product.NAME+' — ', text)
            self.assertNotIn('CAVE PC Collection — ', text)
        self.assertIn('kWindowTitle[]=L"'+product.NAME+'"', (ROOT/'launcher/main.cpp').read_text(encoding='utf-8'))

    def test_versioned_names_keep_frozen_archives_and_native_alias_mapping(self):
        for version in ('0.1','0.2','0.3','0.3.1','0.3.2'):
            self.assertEqual(product.launcher(version), 'CAVE-PC-Collection.exe')
            self.assertEqual(product.slug(version), 'CAVE-PC-Collection')
        self.assertEqual(release.DEFAULT_VERSION, product.VERSION)
        self.assertEqual(release.certified_name(product.LEGACY_LAUNCHER), product.LAUNCHER)
        self.assertEqual(release.certified_name('other.exe'), 'other.exe')
        self.assertEqual(release.UPDATE_PRESERVED, ('config.ini','user-data/','game-data/','prepared/','cache/','logs/','source/'))

    def test_game_data_guides_have_matching_language_routes(self):
        for readme_name, guide_name in (('README.md', 'GAME_DATA.en.md'), ('README.zh-CN.md', 'GAME_DATA.md')):
            guide = ROOT / 'docs' / guide_name
            text = guide.read_text(encoding='utf-8')
            readme = (ROOT / readme_name).read_text(encoding='utf-8')
            self.assertIn('docs/' + guide.name, readme)
            self.assertIn('(GAME_DATA.md)', text)
            self.assertIn('(GAME_DATA.en.md)', text)
            self.assertNotIn('.header', text)
            for game in ('futari','espgaluda2','sdoj','guwange','ketsui','daioujou','esprade','feveron','garegga'):
                self.assertIn('game-data/' + game + '/', text)
        english = (ROOT / 'README.md').read_text(encoding='utf-8')
        self.assertNotIn('docs/GAME_DATA.md', english)
        data_guide = (ROOT / 'docs/GAME_DATA.en.md').read_text(encoding='utf-8')
        self.assertIn('The game extracts the files automatically', data_guide)
        for relative in ('README.md','README.zh-CN.md','docs/GAME_DATA.md','docs/GAME_DATA.en.md',
                         'config/game-data/futari.txt','config/README.player-v08.txt'):
            text = (ROOT / relative).read_text(encoding='utf-8')
            self.assertNotIn('Extract-Dlc.ps1 -InputPackage', text)
