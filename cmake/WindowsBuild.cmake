cmake_minimum_required(VERSION 3.25)
file(MAKE_DIRECTORY "${ROOT}/out/collection")
# The per-backend receipts describe shared staging paths, also across two
# independent invocations of cmake --build in the same checkout.
file(LOCK "${ROOT}/out/collection/staging.lock" GUARD PROCESS)
set(tool_dir "${ROOT}/tools/apps")
set(build_tools "${ROOT}/tools/collection")
include("${CMAKE_CURRENT_LIST_DIR}/Configure.cmake")

function(run)
  if(ARGV1 STREQUAL "--build")
    execute_process(COMMAND "${PYTHON}" -c
      "import subprocess,sys\nsys.exit(subprocess.call(sys.argv[1:], creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS))"
      ${ARGV} WORKING_DIRECTORY "${ROOT}" COMMAND_ERROR_IS_FATAL ANY)
  else()
    execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${ROOT}" COMMAND_ERROR_IS_FATAL ANY)
  endif()
endfunction()

function(capture variable)
  execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${ROOT}" OUTPUT_VARIABLE output
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  set(${variable} "${output}" PARENT_SCOPE)
endfunction()

# Match the compiler and SDK of an x64 VS 2022 Developer Command Prompt,
# including when Ninja is started directly from a normal terminal.
if(NOT "$ENV{VSCMD_ARG_TGT_ARCH}" STREQUAL "x64" OR NOT "$ENV{VisualStudioVersion}" STREQUAL "17.0")
  set(program_files_x86 "ProgramFiles(x86)")
  execute_process(COMMAND "$ENV{${program_files_x86}}/Microsoft Visual Studio/Installer/vswhere.exe"
    -latest -products * -version "[17.0,18.0)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64
    -property installationPath OUTPUT_VARIABLE vs OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  if(NOT EXISTS "${vs}/VC/Auxiliary/Build/vcvars64.bat")
    message(FATAL_ERROR "Install Visual Studio 2022 C++ Build Tools and Windows SDK.")
  endif()
  # A real batch file avoids cmd /c quoting problems with spaces in the VS path.
  set(setup "${ROOT}/out/collection/vs-environment.cmd")
  file(MAKE_DIRECTORY "${ROOT}/out/collection")
  file(TO_NATIVE_PATH "${vs}/VC/Auxiliary/Build/vcvars64.bat" vcvars)
  file(CONFIGURE OUTPUT "${setup}" CONTENT "@echo off\ncall \"@vcvars@\" >nul || exit /b 1\nset\n" @ONLY NEWLINE_STYLE CRLF)
  capture(env_text "$ENV{ComSpec}" /d /c call "${setup}")
  string(REPLACE ";" "\\;" env_lines "${env_text}")
  string(REPLACE "\n" ";" env_lines "${env_lines}")
  foreach(line IN LISTS env_lines)
    if(line MATCHES "^([A-Za-z_][A-Za-z0-9_()]*)=(.*)$")
      set(ENV{${CMAKE_MATCH_1}} "${CMAKE_MATCH_2}")
    endif()
  endforeach()
endif()

function(pinned_tool name var)
  capture(path "${PYTHON}" "${build_tools}/toolchain.py" path "${name}")
  file(TO_CMAKE_PATH "${path}" path)
  set(${var} "${path}" PARENT_SCOPE)
endfunction()
pinned_tool(cmake cmake)
pinned_tool(ninja ninja)

function(configure_component src build cc cxx)
  pinned_tool("${cc}" c_compiler)
  if(cc STREQUAL cxx)
    set(cxx_compiler "${c_compiler}")
  else()
    pinned_tool("${cxx}" cxx_compiler)
  endif()
  verified_configure("${src}" "${build}" "-DCMAKE_MAKE_PROGRAM=${ninja}"
    "-DCMAKE_C_COMPILER=${c_compiler}" "-DCMAKE_CXX_COMPILER=${cxx_compiler}" ${ARGN})
endfunction()

function(restore_sources backend)
  set(args)
  if(CACHE_FROM)
    if(backend STREQUAL sdk)
      list(APPEND args --cache-from "${CACHE_FROM}")
    else()
      list(APPEND args --cache-from "${CACHE_FROM}/.deps/${backend}")
    endif()
  endif()
  run("${PYTHON}" "${build_tools}/${backend}_sources.py" restore ${args})
endfunction()

set(host_link_flags "-Xlinker /DEBUG:FULL -Xlinker /OPT:REF -Xlinker /OPT:ICF")
set(host_flags -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG -g -gcodeview"
  "-DCMAKE_EXE_LINKER_FLAGS=${host_link_flags}" "-DCMAKE_SHARED_LINKER_FLAGS=${host_link_flags}")

function(new_receipt kind)
  string(RANDOM LENGTH 24 ALPHABET 0123456789abcdef id)
  set(state "${ROOT}/.local/build-inputs/${kind}-${id}.json" PARENT_SCOPE)
endfunction()
