# CPack calls this after it has staged all component installs, including PS2.
find_program(EVAC_PATCHELF patchelf REQUIRED)
find_program(EVAC_READELF readelf REQUIRED)
get_target_property(qtpaths Qt6::qtpaths LOCATION)
execute_process(COMMAND "${qtpaths}" --query QT_INSTALL_PLUGINS
  OUTPUT_VARIABLE qt_plugins OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
find_file(EVAC_CJK_FONT NotoSansCJK-Regular.ttc
  PATH_SUFFIXES fonts/opentype/noto fonts/noto-cjk fonts/noto PATHS /usr/share /usr/local/share REQUIRED)
set(edition full)
if(game_count LESS 13)
  set(edition partial)
endif()
set(runtime_tool "${PROJECT_SOURCE_DIR}/tools/collection/linux_runtime.py")
set(package_revision unknown)
if(EXISTS "${PROJECT_SOURCE_DIR}/.git")
  execute_process(COMMAND git rev-parse --verify HEAD WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    OUTPUT_VARIABLE package_revision OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
endif()
configure_file("${CMAKE_CURRENT_LIST_DIR}/LinuxRuntimeStage.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/LinuxRuntimeStage.cmake" @ONLY)
list(APPEND CPACK_PRE_BUILD_SCRIPTS "${CMAKE_CURRENT_BINARY_DIR}/LinuxRuntimeStage.cmake")
configure_file("${CMAKE_CURRENT_LIST_DIR}/LinuxRuntimeVerify.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/LinuxRuntimeVerify.cmake" @ONLY)
list(APPEND CPACK_POST_BUILD_SCRIPTS "${CMAKE_CURRENT_BINARY_DIR}/LinuxRuntimeVerify.cmake")
