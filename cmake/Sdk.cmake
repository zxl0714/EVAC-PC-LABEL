include("${CMAKE_CURRENT_LIST_DIR}/WindowsBuild.cmake")
restore_sources(sdk)
set(build "${ROOT}/out/sdk-build")
set(prefix "${ROOT}/.deps/sdk-install")
new_receipt(sdk)
run("${PYTHON}" "${build_tools}/build_receipt.py" begin sdk --state "${state}")
configure_component("${ROOT}/third_party/rexglue" "${build}" clang clang++
  -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=${prefix}" -DCMAKE_INSTALL_MESSAGE=LAZY
  -DREXGLUE_VERSION_OVERRIDE=0.9.0.0 "-DCMAKE_C_FLAGS_RELEASE=-O3 -DNDEBUG -g -gcodeview"
  "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG -g -gcodeview -mssse3 -msse4.1"
  "-DCMAKE_EXE_LINKER_FLAGS=${host_link_flags}" "-DCMAKE_SHARED_LINKER_FLAGS=${host_link_flags}"
  -DREXGLUE_USE_D3D12=ON -DREXGLUE_USE_VULKAN=ON -DREXGLUE_ENABLE_FIDELITYFX=OFF
  -DREXGLUE_ENABLE_TRACY=OFF -DREXGLUE_BUILD_TESTS=OFF "-DREXGLUE_BUILD_GPU_TRACE_BENCH=${TRACE_BENCH}")
run("${cmake}" --build "${build}" --parallel "${JOBS}")
run("${cmake}" --install "${build}")
file(GLOB symbols "${build}/bin/*.pdb")
foreach(pdb IN LISTS symbols)
  get_filename_component(name "${pdb}" NAME)
  file(COPY_FILE "${pdb}" "${prefix}/bin/${name}" ONLY_IF_DIFFERENT)
endforeach()
run("${PYTHON}" "${build_tools}/build_receipt.py" finish sdk --state "${state}")
