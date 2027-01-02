# Keep the window platform and JPEG decoder beside the executable so a player
# can launch without a Qt developer environment or a global plugin path.
function(evac_deploy_windows_launcher target)
  # Localized MSVC /showIncludes output can be misdecoded by Ninja. Keep
  # every copy of the inline translation table in sync across launcher TUs.
  if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    get_target_property(sources ${target} SOURCES)
    list(FILTER sources INCLUDE REGEX "[.]cpp$")
    set_property(SOURCE ${sources} APPEND PROPERTY OBJECT_DEPENDS
      "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../launcher/strings.h")
    list(FILTER sources INCLUDE REGEX "game_page[.]cpp$")
    set_property(SOURCE ${sources} APPEND PROPERTY OBJECT_DEPENDS
      "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../launcher/guide_sections.h"
      "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../launcher/mode_guides.h")
  endif()
  set_target_properties(${target} PROPERTIES qt_no_entrypoint TRUE)
  foreach(module Core Gui Widgets)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:Qt6::${module}>"
        "$<TARGET_FILE_DIR:${target}>" VERBATIM)
  endforeach()
  foreach(plugin QWindowsIntegrationPlugin QJpegPlugin)
    get_target_property(type Qt6::${plugin} QT_PLUGIN_TYPE)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>/${type}"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:Qt6::${plugin}>"
        "$<TARGET_FILE_DIR:${target}>/${type}" VERBATIM)
  endforeach()
endfunction()
