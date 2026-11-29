get_filename_component(CAVE_COMMON_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
enable_language(C)
add_subdirectory("${CAVE_COMMON_ROOT}/third_party/ps2/libchdr" "${CMAKE_CURRENT_BINARY_DIR}/chdr")
find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CAVE_COMMON_ROOT}/config/default.ini")
file(READ "${CAVE_COMMON_ROOT}/config/default.ini" CAVE_DEFAULT_INI)
configure_file(default_config.h.in "${CMAKE_BINARY_DIR}/include/default_config.h" @ONLY)
set(CATALOGUE "${CAVE_COMMON_ROOT}/games/catalogue.json")
file(GLOB_RECURSE DATA_MANIFESTS CONFIGURE_DEPENDS "${CAVE_COMMON_ROOT}/games/*/data.json")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/include/catalogue_generated.h"
  COMMAND "${Python3_EXECUTABLE}" "${CAVE_COMMON_ROOT}/tools/collection/generate_catalogue.py"
    "${CATALOGUE}" "${CMAKE_BINARY_DIR}/include/catalogue_generated.h"
  DEPENDS "${CATALOGUE}" ${DATA_MANIFESTS} "${CAVE_COMMON_ROOT}/tools/collection/generate_catalogue.py" VERBATIM)
add_library(cave_common STATIC game_list.cpp catalogue.cpp ps4_program.cpp "${CAVE_COMMON_ROOT}/backends/ps4/content/sfo.cpp"
  title_update.cpp daioujou_music.cpp content_inspection.cpp stfs.cpp stfs_inspection.cpp
  data_import.cpp verification_store.cpp ps2_data.cpp ps2_prepare.cpp "${CAVE_COMMON_ROOT}/backends/ps2/iso_disc.cpp" ini.cpp paths.cpp settings.cpp
  config_update.cpp nickname.cpp "${CMAKE_BINARY_DIR}/include/catalogue_generated.h")
if(WIN32)
  target_sources(cave_common PRIVATE
    verification_cache.cpp launch.cpp crash_details.cpp)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(COMMON_GLIB REQUIRED IMPORTED_TARGET glib-2.0)
  target_sources(cave_common PRIVATE file_hash_linux.cpp verification_cache_linux.cpp game_session_linux.cpp)
  target_link_libraries(cave_common PRIVATE PkgConfig::COMMON_GLIB)
endif()
target_compile_features(cave_common PRIVATE cxx_std_23 PUBLIC cxx_std_20)
target_include_directories(cave_common PUBLIC "${CAVE_COMMON_ROOT}" PRIVATE "${CMAKE_BINARY_DIR}/include")
target_compile_definitions(cave_common PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_sources(cave_common PRIVATE "${CAVE_COMMON_ROOT}/backends/ps2/disc_image.cpp")
target_link_libraries(cave_common PRIVATE cave_chdr)
if(WIN32)
  target_link_libraries(cave_common PUBLIC bcrypt normaliz)
endif()
if(MSVC)
  target_compile_options(cave_common PUBLIC /utf-8 /W4)
else()
  target_compile_options(cave_common PUBLIC -Wall -Wextra -Wpedantic)
endif()
