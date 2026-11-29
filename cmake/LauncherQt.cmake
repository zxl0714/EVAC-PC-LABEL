# Keep the window platform and JPEG decoder beside the executable so a player
# can launch without a Qt developer environment or a global plugin path.
function(evac_deploy_windows_launcher target)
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
