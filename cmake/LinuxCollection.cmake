find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
find_program(EVAC_CLANGXX NAMES clang++-20 clang++-19 clang++-18 clang++ REQUIRED)
get_filename_component(compiler_directory "${EVAC_CLANGXX}" DIRECTORY)
get_filename_component(compiler_name "${EVAC_CLANGXX}" NAME)
string(REPLACE "clang++" "clang" compiler_name "${compiler_name}")
find_program(EVAC_CLANG NAMES "${compiler_name}" HINTS "${compiler_directory}" REQUIRED)
set(EVAC_JOBS 4 CACHE STRING "Parallel compilation jobs per component")
set(EVAC_LINUX_WORK_DIR "${CMAKE_BINARY_DIR}" CACHE PATH "Native component builds and package output")
set(data_root "$ENV{EVAC_GAME_DATA_ROOT}")
if(NOT data_root)
  set(data_root "${PROJECT_SOURCE_DIR}/game-data")
endif()
set(EVAC_LINUX_GAMES "futari;guwange;espgaluda2;sdoj;ketsui;daioujou;esprade;feveron;garegga;ibara;daioujou-ps2;espgaluda;rtype-final"
  CACHE STRING "Native titles to build")
set(prefix "${EVAC_LINUX_WORK_DIR}/sdk-install")
set(collection "${EVAC_LINUX_WORK_DIR}/collection")
add_custom_target(rexglue
  COMMAND "${CMAKE_COMMAND}" -S "${PROJECT_SOURCE_DIR}/third_party/rexglue" -B "${EVAC_LINUX_WORK_DIR}/sdk"
    -G Ninja "-DCMAKE_C_COMPILER=${EVAC_CLANG}" "-DCMAKE_CXX_COMPILER=${EVAC_CLANGXX}"
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=${prefix}"
    "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG -msse4.1" -DREXGLUE_VERSION_OVERRIDE=0.9.0.0
    -DREXGLUE_USE_VULKAN=ON -DREXGLUE_ENABLE_TRACY=OFF
  COMMAND "${CMAKE_COMMAND}" --build "${EVAC_LINUX_WORK_DIR}/sdk" --parallel "${EVAC_JOBS}"
  COMMAND "${CMAKE_COMMAND}" --install "${EVAC_LINUX_WORK_DIR}/sdk"
  USES_TERMINAL VERBATIM)
if(NOT EVAC_LINUX_GAMES)
  message(FATAL_ERROR "Select at least one game in EVAC_LINUX_GAMES")
endif()
include(cmake/PackageGames.cmake)
set(xbox_titles espgaluda2 futari guwange sdoj)
set(ps2_titles daioujou-ps2 espgaluda ibara rtype-final)
set(requested_inputs)
foreach(game IN LISTS EVAC_LINUX_GAMES)
  set(EVAC_DATA_${game} "${data_root}/${game}" CACHE PATH "Game data for ${game}")
  if(game IN_LIST xbox_titles OR game IN_LIST ps2_titles)
    list(APPEND requested_inputs "${game}")
  endif()
endforeach()
evac_select_games(available ${requested_inputs})
set(generation_targets)
foreach(game IN LISTS EVAC_LINUX_GAMES)
  if(game IN_LIST requested_inputs AND NOT game IN_LIST available)
    continue()
  endif()
  if(game MATCHES "^(ibara|espgaluda|daioujou-ps2|rtype-final)$")
    list(APPEND ps2_games "${game}")
    list(APPEND ps2_data "-DDATA_${game}=${EVAC_DATA_${game}}")
    continue()
  elseif(game MATCHES "^(ketsui|daioujou|esprade|feveron|garegga)$")
    list(APPEND ps4_games "${game}")
    continue()
  elseif(NOT game MATCHES "^(guwange|espgaluda2|futari|sdoj)$")
    message(FATAL_ERROR "Native Linux runtime unavailable for ${game}")
  endif()
  set(update_args)
  if(game STREQUAL "sdoj" AND EVAC_SDOJ_TITLE_UPDATE)
    list(APPEND update_args --title-update "${EVAC_SDOJ_TITLE_UPDATE}")
  endif()
  list(APPEND xbox_games "${game}")
  add_custom_target(generate-${game}
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/collection/generate_game.py"
      --game "${game}" --data-dir "${EVAC_DATA_${game}}" --linux-sdk "${prefix}" ${update_args}
    DEPENDS rexglue USES_TERMINAL VERBATIM)
  list(APPEND generation_targets generate-${game})
endforeach()
set(package_games ${xbox_games} ${ps4_games} ${ps2_games})
list(JOIN package_games "," package_csv)
message(STATUS "Package game runtimes: ${package_csv}")
if(ps4_games OR "rtype-final" IN_LIST ps2_games)
  include("${CMAKE_CURRENT_LIST_DIR}/LinuxMedia.cmake")
  set(media_target linux-media)
endif()
if(ps4_games)
  add_custom_target(ps4-linux
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/collection/ps4_sources.py" restore
    COMMAND "${CMAKE_COMMAND}" -S "${PROJECT_SOURCE_DIR}/backends/ps4" -B "${EVAC_LINUX_WORK_DIR}/ps4-collection"
      -G Ninja "-DCMAKE_CXX_COMPILER=${EVAC_CLANGXX}" "-DCMAKE_C_COMPILER=${EVAC_CLANG}" "-DEVAC_REXGLUE_PREFIX=${prefix}" "-DEVAC_MEDIA_PREFIX=${media_prefix}" -DCMAKE_BUILD_TYPE=Release
      "-DEVAC_PS4_RESIDENT_LIBRARY=${EVAC_LINUX_WORK_DIR}/ps4-resident/libKetsuiGpuRuntime.so"
    COMMAND "${CMAKE_COMMAND}" --build "${EVAC_LINUX_WORK_DIR}/ps4-collection" --target Ps4NativePlayer --parallel "${EVAC_JOBS}"
    COMMAND "${CMAKE_COMMAND}" -S "${PROJECT_SOURCE_DIR}/third_party/ps4/gpu_core" -B "${EVAC_LINUX_WORK_DIR}/ps4-resident"
      -G Ninja "-DCMAKE_CXX_COMPILER=${EVAC_CLANGXX}" "-DCMAKE_C_COMPILER=${EVAC_CLANG}" -DCMAKE_BUILD_TYPE=Release
    COMMAND "${CMAKE_COMMAND}" --build "${EVAC_LINUX_WORK_DIR}/ps4-resident" --target KetsuiGpuRuntime --parallel "${EVAC_JOBS}"
    DEPENDS rexglue ${media_target} USES_TERMINAL VERBATIM)
  list(APPEND generation_targets ps4-linux)
endif()
if(ps2_games)
  add_custom_target(ps2-linux
    COMMAND "${CMAKE_COMMAND}" "-DROOT=${PROJECT_SOURCE_DIR}" "-DWORK=${EVAC_LINUX_WORK_DIR}"
      "-DCC=${EVAC_CLANG}" "-DCXX=${EVAC_CLANGXX}" "-DPYTHON=${Python3_EXECUTABLE}"
      "-DJOBS=${EVAC_JOBS}" "-Dgames=${ps2_games}" "-DMEDIA_PREFIX=${media_prefix}" ${ps2_data}
      -P "${CMAKE_CURRENT_LIST_DIR}/LinuxPs2.cmake"
    DEPENDS ${media_target} USES_TERMINAL VERBATIM)
  list(APPEND generation_targets ps2-linux)
endif()
if(NOT xbox_games AND NOT ps4_games)
  set(prefix "")
endif()
add_custom_target(collection
  COMMAND "${CMAKE_COMMAND}" -S "${PROJECT_SOURCE_DIR}" -B "${collection}" -G Ninja
    "-DCMAKE_CXX_COMPILER=${EVAC_CLANGXX}" -DCMAKE_BUILD_TYPE=Release
    "-DEVAC_REXGLUE_PREFIX=${prefix}" "-DCAVE_GAMES=${xbox_games}"
    "-DEVAC_MEDIA_PREFIX=${media_prefix}" "-DEVAC_MEDIA_ARCHIVE=${media_archive}"
    "-DEVAC_PS4_BUILD=${EVAC_LINUX_WORK_DIR}/ps4-collection" "-DEVAC_PS4_GPU_BUILD=${EVAC_LINUX_WORK_DIR}/ps4-resident" "-DEVAC_PS4_GAMES=${ps4_games}"
    "-DEVAC_PS2_BUILD=${EVAC_LINUX_WORK_DIR}/ps2-collection" "-DEVAC_PS2_GAMES=${ps2_games}" -DCAVE_BUILD_GAME=ON -DCAVE_BUILD_LAUNCHER=ON -DBUILD_TESTING=ON
  COMMAND "${CMAKE_COMMAND}" --build "${collection}" --parallel "${EVAC_JOBS}"
  DEPENDS ${generation_targets} USES_TERMINAL VERBATIM)
# Execute the same runtime contracts on the two CI distributions without ROMs.
if(ps4_games)
  add_custom_target(runtime-checks
    COMMAND "${CMAKE_COMMAND}" "-DROOT=${PROJECT_SOURCE_DIR}" "-DWORK=${EVAC_LINUX_WORK_DIR}/checks"
      "-DCC=${EVAC_CLANG}" "-DCXX=${EVAC_CLANGXX}" "-DPYTHON=${Python3_EXECUTABLE}" "-DJOBS=${EVAC_JOBS}"
      -P "${CMAKE_CURRENT_LIST_DIR}/LinuxPs2.cmake"
    COMMAND "${CMAKE_COMMAND}" --build "${EVAC_LINUX_WORK_DIR}/ps4-collection" --parallel "${EVAC_JOBS}"
      --target Ps4CompatibilityTests Ps4ImageReservationTests Ps4ThreadTests Ps4SaveTests Ps4MediaTests Ps4VideoTests
               Ps4GuestLibcTests Ps4CommunityTests
    COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${EVAC_LINUX_WORK_DIR}/ps4-collection"
      --no-tests=error --output-on-failure -R "^ps4_(compatibility|image_reservation|guest_threads|guest_libc|community_loopback|save_recovery|movie)$"
    COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${EVAC_LINUX_WORK_DIR}/ps4-collection"
      --no-tests=error --output-on-failure -R "^ps4_guest_video$"
    COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${EVAC_LINUX_WORK_DIR}/ps4-collection"
      --no-tests=error --output-on-failure -R "^ps4_death_label_window$"
    COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${EVAC_LINUX_WORK_DIR}/ps4-collection"
      --no-tests=error --output-on-failure -R "^ps4_death_label_wayland$"
    DEPENDS collection USES_TERMINAL VERBATIM)
endif()
add_custom_target(package-linux
  COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${collection}" --output-on-failure
  COMMAND "${CMAKE_COMMAND}" --build "${collection}" --target package
  DEPENDS collection USES_TERMINAL VERBATIM)
