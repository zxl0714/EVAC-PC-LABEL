"""Exercise the CMake pre-build guard with authored caches, including a compiler reset."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PINNED = ROOT / 'tools/apps/cmake/bin/cmake.exe'
CMAKE = str(PINNED) if PINNED.is_file() else shutil.which('cmake')


@unittest.skipUnless(CMAKE, 'CMake is required to exercise the configuration guard')
class BuildConfigureTests(unittest.TestCase):
    def exercise(self, *, mismatch='', missing='', first_reset=False, configure_failure=False, reuse=False):
        with tempfile.TemporaryDirectory(prefix='evac configure ') as temporary:
            build = Path(temporary)
            harness = build / 'harness.cmake'
            harness.write_text(r"""
cmake_minimum_required(VERSION 3.25)
include("${root}/cmake/Configure.cmake")
function(run)
  file(APPEND "${build}/calls" "x")
  if(fail)
    message(FATAL_ERROR "authored configure failure")
  endif()
  file(READ "${build}/calls" calls)
  set(lines "")
  foreach(pair IN ITEMS "CMAKE_GENERATOR=Ninja" "CMAKE_HOME_DIRECTORY=${build}"
      "CMAKE_CXX_COMPILER=${build}/compiler.exe" "CMAKE_MAKE_PROGRAM=${build}/ninja.exe"
      "CMAKE_BUILD_TYPE=Release" "CMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG" "FEATURE_ENABLED=OFF")
    string(REGEX MATCH "^([^=]+)=(.*)$" _ "${pair}")
    set(key "${CMAKE_MATCH_1}")
    set(value "${CMAKE_MATCH_2}")
    if(key STREQUAL missing)
      continue()
    endif()
    if(key STREQUAL mismatch OR (reset AND calls STREQUAL "x" AND key STREQUAL "CMAKE_BUILD_TYPE"))
      set(value "wrong")
    endif()
    string(APPEND lines "${key}:STRING=${value}\n")
  endforeach()
  file(WRITE "${build}/CMakeCache.txt" "${lines}")
endfunction()
set(args "-DCMAKE_CXX_COMPILER=${build}/compiler.exe"
  "-DCMAKE_MAKE_PROGRAM=${build}/ninja.exe" "-DCMAKE_BUILD_TYPE=Release"
  "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG" "-DFEATURE_ENABLED:BOOL=OFF")
verified_configure("${build}" "${build}" ${args})
if(reuse)
  file(WRITE "${build}/build.ninja" "")
  set(CHECK_EXISTING_CACHE ON)
  verified_configure("${build}" "${build}" ${args})
endif()
""", encoding='utf-8')
            result = subprocess.run([CMAKE, '-Droot=' + ROOT.as_posix(), '-Dbuild=' + build.as_posix(), f'-Dreuse={int(reuse)}',
                                     '-Dmissing=' + missing, '-Dmismatch=' + mismatch,
                                     '-Dreset=' + str(int(first_reset)), '-Dfail=' + str(int(configure_failure)),
                                     '-P', str(harness)], capture_output=True, text=True, timeout=30)
            return result, len((build / 'calls').read_text())

    def test_matching_cache_needs_one_configuration(self):
        result, calls = self.exercise()
        self.assertEqual((result.returncode, calls), (0, 1), result.stderr)

    def test_compiler_reset_reapplies_settings(self):
        result, calls = self.exercise(first_reset=True)
        self.assertEqual((result.returncode, calls), (0, 2), result.stderr)

    def test_retained_mismatch_prevents_build(self):
        for key in ('CMAKE_BUILD_TYPE', 'CMAKE_CXX_FLAGS_RELEASE', 'FEATURE_ENABLED', 'CMAKE_GENERATOR',
                    'CMAKE_CXX_COMPILER', 'CMAKE_MAKE_PROGRAM'):
            with self.subTest(key=key):
                result, calls = self.exercise(mismatch=key)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(calls, 2)
                self.assertIn(key, result.stderr)

    def test_missing_compiler_prevents_build(self):
        result, calls = self.exercise(missing='CMAKE_CXX_COMPILER')
        self.assertEqual(calls, 2)
        self.assertIn('missing requested setting CMAKE_CXX_COMPILER', result.stderr)

    def test_configure_failure_is_not_retried(self):
        result, calls = self.exercise(configure_failure=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(calls, 1)
        self.assertIn('authored configure failure', result.stderr)

    def test_existing_generator_tree_reuses_the_verified_configuration(self):
        result, calls = self.exercise(reuse=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(calls, 1)
