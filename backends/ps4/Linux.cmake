if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
    message(FATAL_ERROR "The native Linux PS4 runtime requires x86-64.")
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()
add_subdirectory("${CAVE_PS4_ROOT}/common" "${CMAKE_BINARY_DIR}/common")
include(Content.cmake)
include(PreparedInputs.cmake)
pkg_check_modules(PS4_PREPARE REQUIRED IMPORTED_TARGET gdk-pixbuf-2.0 gio-2.0 cairo)
target_link_libraries(KetsuiPreparedInputs PRIVATE PkgConfig::PS4_PREPARE)

add_library(Ps4ImageMemory STATIC loader/image_memory.cpp loader/image_reader.cpp loader/stack_guard.cpp loader/import_bindings_linux.cpp)
target_compile_options(Ps4ImageMemory PRIVATE -Wall -Wextra -Wpedantic)
add_executable(Ps4ImageReservationTests "${CAVE_PS4_ROOT}/tests/ps4_image_memory_linux_test.cpp")
target_include_directories(Ps4ImageReservationTests PRIVATE "${CAVE_PS4_ROOT}")
target_link_libraries(Ps4ImageReservationTests PRIVATE Ps4ImageMemory)
add_test(NAME ps4_image_reservation COMMAND Ps4ImageReservationTests)

include(Audio.cmake)
# Death Label borrows the PS4 SDL_Window and must share its SDL instance.
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory("${CAVE_PS4_DEPS}/SDL" sdl EXCLUDE_FROM_ALL)
set_target_properties(SDL3-shared PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
include(Graphics.cmake)
target_compile_definitions(KetsuiGraphics PRIVATE VK_NO_PROTOTYPES)
target_link_libraries(KetsuiGraphics PRIVATE SDL3::SDL3)
target_sources(KetsuiAudio PRIVATE audio/sdl_engine.cpp native_audio.cpp)
target_link_libraries(KetsuiAudio PRIVATE SDL3::SDL3)
add_executable(Ps4AudioTests "${CAVE_PS4_ROOT}/tests/ps4_audio_linux_test.cpp")
target_include_directories(Ps4AudioTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(Ps4AudioTests PRIVATE KetsuiAudio)
add_test(NAME ps4_audio COMMAND Ps4AudioTests)

add_executable(Ps4GraphicsTests "${CAVE_PS4_ROOT}/tests/ps4_graphics_linux_test.cpp")
target_include_directories(Ps4GraphicsTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(Ps4GraphicsTests PRIVATE KetsuiGraphics SDL3::SDL3)
add_test(NAME ps4_graphics COMMAND Ps4GraphicsTests)

add_library(Ps4GuestLibc STATIC guest_heap.cpp native_cxx.cpp native_math.cpp native_text.cpp
    native_libc.cpp sysv_jump.s native_sync.cpp native_time.cpp native_threads.cpp native_semaphore.cpp native_event_flag.cpp native_display_clock.cpp native_equeue.cpp native_user.cpp native_host_timing.cpp native_async_log.cpp)
set_source_files_properties(sysv_jump.s PROPERTIES COMPILE_OPTIONS "-Wa,-defsym,KT_ELF=1")
target_link_libraries(Ps4GuestLibc PRIVATE PkgConfig::PS4_CONTENT_GLIB)
target_include_directories(Ps4GuestLibc PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(Ps4GuestLibcTests "${CAVE_PS4_ROOT}/tests/ps4_guest_libc_linux_test.cpp")
target_link_libraries(Ps4GuestLibcTests PRIVATE Ps4GuestFormat)
add_test(NAME ps4_guest_libc COMMAND Ps4GuestLibcTests)
add_executable(Ps4ThreadTests "${CAVE_PS4_ROOT}/tests/ps4_threads_linux_test.cpp")
target_link_libraries(Ps4ThreadTests PRIVATE Ps4GuestLibc)
add_test(NAME ps4_guest_threads COMMAND Ps4ThreadTests)
set_tests_properties(ps4_guest_threads PROPERTIES TIMEOUT 15)

pkg_check_modules(PS4_GTK REQUIRED IMPORTED_TARGET gtk+-3.0)
add_library(Ps4Dialogs STATIC native_dialogs.cpp)
target_include_directories(Ps4Dialogs SYSTEM PRIVATE "${CAVE_PS4_DEPS}/nlohmann-json/single_include")
target_link_libraries(Ps4Dialogs PRIVATE PkgConfig::PS4_GTK)

find_package(PNG REQUIRED)
add_library(Ps4GameContent STATIC native_content.cpp native_screenshot.cpp)
target_link_libraries(Ps4GameContent PUBLIC KetsuiContent PRIVATE PNG::PNG)
target_link_libraries(Ps4Dialogs PRIVATE Ps4GameContent)

add_library(KetsuiSave STATIC storage/save_store.cpp storage/save_io_linux.cpp)
target_link_libraries(KetsuiSave PUBLIC KetsuiContent PRIVATE PkgConfig::PS4_CONTENT_GLIB)

add_library(Ps4GuestStorage STATIC native_storage.cpp native_files.cpp native_fios.cpp)
target_link_libraries(Ps4GuestStorage PUBLIC KetsuiSave Ps4GameContent PRIVATE Ps4GuestLibc PkgConfig::PS4_CONTENT_GLIB)
add_executable(Ps4SaveTests "${CAVE_PS4_ROOT}/tests/ps4_save_linux_test.cpp")
target_include_directories(Ps4SaveTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(Ps4SaveTests PRIVATE KetsuiSave)
add_test(NAME ps4_save_recovery COMMAND Ps4SaveTests)

add_library(Ps4DirectMemory STATIC native_memory.cpp native_mspace.cpp memory/write_tracker.cpp memory/host_pages.cpp)
target_include_directories(Ps4DirectMemory PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(Ps4GuestStorage PUBLIC Ps4DirectMemory)

target_link_libraries(Ps4DirectMemory PRIVATE Ps4GuestLibc)
add_library(Ps4GuestFormat STATIC format_arguments.cpp native_format_linux.cpp)
target_link_libraries(Ps4GuestFormat PUBLIC Ps4GuestLibc Ps4DirectMemory)
add_executable(Ps4DirectMemoryTests "${CAVE_PS4_ROOT}/tests/ps4_direct_memory_linux_test.cpp")
target_link_libraries(Ps4DirectMemoryTests PRIVATE Ps4DirectMemory)
add_test(NAME ps4_direct_memory COMMAND Ps4DirectMemoryTests)

add_library(Ps4ResidentGpu STATIC native_profile.cpp native_resident_gpu.cpp gpu_core/native_memory_backend.cpp)
target_include_directories(Ps4ResidentGpu PRIVATE "${CAVE_PS4_ROOT}" "${CAVE_PS4_COMPONENTS}/gpu_core/host")
target_link_libraries(Ps4ResidentGpu PUBLIC Ps4DirectMemory PRIVATE SDL3::SDL3 PkgConfig::PS4_PREPARE ${CMAKE_DL_LIBS})

find_package(CURL 7.66 REQUIRED)
find_package(ZLIB REQUIRED)
add_library(Ps4Community STATIC community/protocol.cpp community/client.cpp community/curl_response.cpp
    community/replay.cpp community/round_journal.cpp community/round_delivery.cpp
    "${CAVE_PS4_ROOT}/common/community/curl_transfer.cpp")
target_include_directories(Ps4Community PUBLIC "${CAVE_PS4_DEPS}/nlohmann-json/single_include" PRIVATE "${CAVE_PS4_ROOT}")
target_link_libraries(Ps4Community PRIVATE KetsuiSave cave_common PkgConfig::PS4_CONTENT_GLIB CURL::libcurl ZLIB::ZLIB)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_executable(Ps4CommunityTests "${CAVE_PS4_ROOT}/tests/ps4_community_linux_test.cpp" community/client_tests.cpp)
target_include_directories(Ps4CommunityTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(Ps4CommunityTests PRIVATE Ps4Community)
add_test(NAME ps4_community_loopback COMMAND "${Python3_EXECUTABLE}"
    "${CAVE_PS4_ROOT}/tests/ps4/community_linux_loopback.py" $<TARGET_FILE:Ps4CommunityTests>)
set_tests_properties(ps4_community_loopback PROPERTIES TIMEOUT 120)

find_package(EXPAT REQUIRED)
add_library(Ps4Ngs2 STATIC native_ngs2.cpp)
target_link_libraries(Ps4Ngs2 PUBLIC KetsuiAudio Ps4DirectMemory Ps4GuestLibc)

add_library(Ps4Network STATIC native_np.cpp native_np_score.cpp native_trophy.cpp native_community_rounds.cpp)
target_include_directories(Ps4Network PRIVATE "${CAVE_PS4_ROOT}")
target_link_libraries(Ps4Network PUBLIC Ps4Community Ps4GuestStorage Ps4GameContent PRIVATE PkgConfig::PS4_CONTENT_GLIB EXPAT::EXPAT)

add_library(Ps4Video STATIC native_rtc.cpp native_libc_time.cpp native_video.cpp video/sdl_window.cpp native_pad.cpp input/sdl_gamepad.cpp
    input/keyboard_config.cpp)
target_include_directories(Ps4Video PRIVATE "${CAVE_PS4_ROOT}" "${CAVE_PS4_DEPS}/nlohmann-json/single_include")
target_link_libraries(Ps4Video PUBLIC Ps4Community Ps4ResidentGpu Ps4GuestLibc KetsuiGraphics KetsuiAudio SDL3::SDL3 cave_common PRIVATE PkgConfig::PS4_CONTENT_GLIB)

include("${CAVE_PS4_ROOT}/cmake/LinuxMovieDecoder.cmake")
add_library(ps4_movie_decoder INTERFACE)
evac_movie_decoder(ps4_movie_decoder avformat avcodec avutil swscale swresample)
add_library(Ps4AvPlayer STATIC native_avplayer.cpp media/playback_session.cpp media/ffmpeg_reader.cpp)
target_link_libraries(Ps4AvPlayer PUBLIC Ps4DirectMemory Ps4GameContent PRIVATE ps4_movie_decoder)
add_executable(Ps4MediaTests "${CAVE_PS4_ROOT}/tests/ps4_media_linux_test.cpp")
target_link_libraries(Ps4MediaTests PRIVATE Ps4AvPlayer)
add_test(NAME ps4_movie COMMAND Ps4MediaTests "${CAVE_PS4_ROOT}/tests/fixtures/media/red-aac-v1.mp4")

add_library(Ps4Gnm STATIC native_gnm.cpp native_gpu.cpp memory/tracked_texture.cpp memory/tracked_texture_gpu_tests.cpp)
target_link_libraries(Ps4Gnm PUBLIC Ps4Video)

add_executable(Ps4VideoTests "${CAVE_PS4_ROOT}/tests/ps4_video_linux_test.cpp")
target_link_libraries(Ps4VideoTests PRIVATE Ps4Video)
find_program(EVAC_XVFB_RUN xvfb-run)
if(EVAC_XVFB_RUN)
    add_test(NAME ps4_guest_video COMMAND "${EVAC_XVFB_RUN}" -a $<TARGET_FILE:Ps4VideoTests>)
    if(EVAC_PS4_RESIDENT_LIBRARY)
        add_test(NAME ps4_death_label_window COMMAND "${EVAC_XVFB_RUN}" -a
            $<TARGET_FILE:Ps4VideoTests> "${EVAC_PS4_RESIDENT_LIBRARY}")
        set_tests_properties(ps4_death_label_window PROPERTIES TIMEOUT 45
            ENVIRONMENT "SDL_VIDEO_DRIVER=x11;SDL_AUDIO_DRIVER=dummy")
    endif()
    set_tests_properties(ps4_guest_video PROPERTIES TIMEOUT 30 ENVIRONMENT "SDL_VIDEO_DRIVER=x11")
endif()

find_program(EVAC_WESTON weston)
if(EVAC_WESTON AND EVAC_PS4_RESIDENT_LIBRARY)
    add_test(NAME ps4_death_label_wayland COMMAND "${Python3_EXECUTABLE}"
        "${CAVE_PS4_ROOT}/tests/ps4_wayland_window.py" "${EVAC_WESTON}"
        $<TARGET_FILE:Ps4VideoTests> "${EVAC_PS4_RESIDENT_LIBRARY}")
    set_tests_properties(ps4_death_label_wayland PROPERTIES TIMEOUT 50)
endif()

add_executable(Ps4NativePlayer collection_player_linux.cpp collection_config.cpp daioujou_death_label.cpp loader/guest_process_linux.cpp)
target_link_libraries(Ps4NativePlayer PRIVATE Ps4Gnm Ps4AvPlayer Ps4Network Ps4Ngs2 Ps4GuestStorage
    Ps4Dialogs Ps4ImageMemory Ps4GuestFormat KetsuiPreparedInputs)
set_target_properties(Ps4NativePlayer PROPERTIES OUTPUT_NAME evac-ps4 BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "$ORIGIN;$ORIGIN/../ps2")
if(EVAC_MEDIA_PREFIX)
    set_property(TARGET Ps4NativePlayer APPEND PROPERTY INSTALL_RPATH "$ORIGIN/../media/lib")
endif()
