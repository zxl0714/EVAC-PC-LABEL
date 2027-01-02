function(evac_launcher_fonts target)
  set(FONT_ROOT "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../launcher/fonts")
  set(resource "${CMAKE_CURRENT_BINARY_DIR}/launcher_fonts.rc")
  configure_file("${FONT_ROOT}/fonts.rc.in" "${resource}" @ONLY)
  set_source_files_properties("${resource}" PROPERTIES OBJECT_DEPENDS
    "${FONT_ROOT}/wenyuan/WenYuanRoundedSC-Regular.ttf;${FONT_ROOT}/saira/Saira.ttf")
  target_sources(${target} PRIVATE "${resource}")
endfunction()
