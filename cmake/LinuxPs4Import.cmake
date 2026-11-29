# Keep the managed reader and its assemblies private to the import helper.
# Both Linux CI distributions supply the build tools through mono-devel.
find_program(EVAC_MCS mcs REQUIRED)
find_program(EVAC_MONO mono-sgen REQUIRED)
pkg_get_variable(mono_lib mono-2 libdir)
pkg_get_variable(mono_config mono-2 sysconfdir)
if(NOT EXISTS "${mono_lib}/mono/4.5/mscorlib.dll")
  message(FATAL_ERROR "Install mono-devel to build the Linux PS4 PKG importer.")
endif()

set(pkg_lock "${PROJECT_SOURCE_DIR}/tools/ps4-extract.lock.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${pkg_lock}")
file(READ "${pkg_lock}" spec)
string(JSON pkg_version_dir GET "${spec}" directory)
set(pkg_lib "${PROJECT_SOURCE_DIR}/tools/apps/${pkg_version_dir}")
set(pkg_source "${PROJECT_SOURCE_DIR}/tools/ps4-extract/ImportPkg.cs")
set(pkg_exe "${CMAKE_CURRENT_BINARY_DIR}/ImportPkg.exe")
add_custom_command(OUTPUT "${pkg_exe}"
  COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/collection/ps4_extract_tools.py" prepare
  COMMAND "${EVAC_MCS}" -optimize+ "-r:${pkg_lib}/LibOrbisPkg.dll" "-out:${pkg_exe}" "${pkg_source}"
  DEPENDS "${pkg_source}" "${pkg_lock}" "${PROJECT_SOURCE_DIR}/tools/collection/ps4_extract_tools.py" VERBATIM)
add_custom_target(ps4-import-tool DEPENDS "${pkg_exe}")
add_dependencies(evac_linux_launcher ps4-import-tool)
if(BUILD_TESTING)
  add_test(NAME ps4_pkg_import COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/tests/launcher_ps4_import.py" "${EVAC_MCS}" "${EVAC_MONO}"
    "${pkg_lib}/LibOrbisPkg.dll" "${pkg_exe}" "${CMAKE_CURRENT_BINARY_DIR}/Testing/ps4-import-base.pkg")
endif()

set(import_dir runtime/ps4-pkg)
set(framework "${import_dir}/lib/mono/4.5")
install(PROGRAMS "${EVAC_MONO}" DESTINATION "${import_dir}/bin")
install(FILES "${pkg_exe}" "${pkg_lib}/LibOrbisPkg.dll" DESTINATION "${framework}")
foreach(assembly IN ITEMS mscorlib System.Core System System.Configuration System.Xml System.Security
    System.Numerics Mono.Security I18N.West I18N)
  file(REAL_PATH "${mono_lib}/mono/4.5/${assembly}.dll" resolved)
  install(FILES "${resolved}" DESTINATION "${framework}")
endforeach()
foreach(library IN ITEMS libMonoPosixHelper.so libmono-native.so)
  file(REAL_PATH "${mono_lib}/${library}" resolved)
  install(FILES "${resolved}" DESTINATION "${import_dir}/lib" RENAME "${library}")
endforeach()
install(FILES "${mono_config}/mono/config" DESTINATION "${import_dir}/etc/mono")
install(FILES "${mono_config}/mono/4.5/machine.config" DESTINATION "${import_dir}/etc/mono/4.5")
install(FILES "${pkg_lib}/LICENSE.txt" /usr/share/common-licenses/GPL-3 DESTINATION licenses/pkgtool)
string(JSON pkg_url GET "${spec}" sourceUrl)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/pkgtool-source.txt"
  CONTENT "LibOrbisPkg, used for PS4 game data import. Source: @pkg_url@\n" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/pkgtool-source.txt" DESTINATION licenses/pkgtool)
install(FILES /usr/share/doc/mono-runtime-sgen/copyright DESTINATION licenses/mono)
