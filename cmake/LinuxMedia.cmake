# Private shared libraries used by the PS4 movie player and PS2 MPEG decoder.
include(ExternalProject)
find_program(EVAC_MAKE NAMES gmake make REQUIRED)
find_program(EVAC_NASM nasm)
if(NOT EVAC_NASM)
  set(media_asm_option --disable-x86asm)
endif()
set(media_prefix "${EVAC_LINUX_WORK_DIR}/media")
set(media_archive "ffmpeg-6.1.6.tar.xz")
set(media_build "${media_prefix}/build")
# A linker response file preserves the literal dollar sign through configure and make.
file(MAKE_DIRECTORY "${media_build}")
file(WRITE "${media_build}/evac-rpath.rsp" "-rpath\n$ORIGIN\n")
ExternalProject_Add(linux-media
  URL "https://ffmpeg.org/releases/${media_archive}"
  URL_HASH SHA256=d4fcb164028dd3beee5d92c0ac72e46aac6973c75ea12dc14de07bf8f407370a
  TLS_VERIFY ON DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  PREFIX "${media_prefix}/project" DOWNLOAD_DIR "${media_prefix}/download"
  SOURCE_DIR "${media_prefix}/source" BINARY_DIR "${media_build}"
  CONFIGURE_COMMAND <SOURCE_DIR>/configure "--prefix=${media_prefix}" "--cc=${EVAC_CLANG}"
    --enable-shared --disable-static --build-suffix=-evac --extra-ldsoflags=-Wl,@evac-rpath.rsp
    --disable-autodetect --disable-network --disable-doc --disable-programs
    --disable-avdevice --disable-avfilter --disable-postproc --disable-everything
    --enable-demuxer=mov --enable-parser=h264,aac,mpegvideo
    --enable-decoder=h264,aac,mpeg1video,mpeg2video ${media_asm_option}
  BUILD_COMMAND "${EVAC_MAKE}" "-j${EVAC_JOBS}"
  INSTALL_COMMAND "${EVAC_MAKE}" install-libs install-headers)
