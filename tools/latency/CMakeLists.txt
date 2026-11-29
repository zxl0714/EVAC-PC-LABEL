cmake_minimum_required(VERSION 3.25)
project(EvacPresentBench LANGUAGES CXX)
add_executable(vulkan-present-bench vulkan_present_bench.cpp)
target_compile_features(vulkan-present-bench PRIVATE cxx_std_20)
target_include_directories(vulkan-present-bench PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/rexglue/thirdparty/vulkan-headers/include")
target_link_libraries(vulkan-present-bench PRIVATE user32)
