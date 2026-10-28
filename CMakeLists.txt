cmake_minimum_required(VERSION 3.20)

# ONVITA_HOST builds only the engine for this machine, for the regression tests in test/.
option(ONVITA_HOST "Build the engine for the host instead of the PS Vita" OFF)

if(NOT ONVITA_HOST AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
  endif()
endif()

project(OnVita)

# The toolchain leaves CMAKE_CXX_FLAGS empty, so a build without a type
# compiles the engine at -O0. Default to an optimized build that keeps symbols.
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

if(ONVITA_HOST)
  add_subdirectory(src/onsjh)
  return()
endif()

include("${VITASDK}/share/vita.cmake" REQUIRED)
add_subdirectory(src/onsjh)
add_subdirectory(src/onsjh_vitagui)

set(VITA_APP_NAME "OnVita")
set(VITA_TITLEID  "ONVT00001")
set(VITA_VERSION  "00.01")

set(VITA_PACK_ARGS
  -s ${CMAKE_CURRENT_BINARY_DIR}/param.sfo
  -b ${CMAKE_CURRENT_BINARY_DIR}/src/onsjh_vitagui/onsjh_vitagui.self
  -a ${CMAKE_CURRENT_BINARY_DIR}/src/onsjh/onsjh.self=onsjh.bin
  -a ${CMAKE_CURRENT_SOURCE_DIR}/asset/NotoSansSC-Regular-subset.otf=default.ttf
  -a ${CMAKE_CURRENT_SOURCE_DIR}/asset/icon0.png=sce_sys/icon0.png
  -a ${CMAKE_CURRENT_SOURCE_DIR}/asset/icon1.png=sce_sys/icon1.png
  -a ${CMAKE_CURRENT_SOURCE_DIR}/asset/bg.png=sce_sys/livearea/contents/bg.png
  -a ${CMAKE_CURRENT_SOURCE_DIR}/asset/logo.png=sce_sys/livearea/contents/logo.png
  -a ${CMAKE_CURRENT_SOURCE_DIR}/asset/startup.png=sce_sys/livearea/contents/startup.png
  -a ${CMAKE_CURRENT_SOURCE_DIR}/asset/template.xml=sce_sys/livearea/contents/template.xml
)

add_custom_target(vpk
  COMMAND vita-mksfoex -s APP_VER=${VITA_VERSION} -s TITLE_ID=${VITA_TITLEID} ${VITA_APP_NAME} ${CMAKE_CURRENT_BINARY_DIR}/param.sfo
  COMMAND vita-pack-vpk ${VITA_PACK_ARGS} ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.vpk
  DEPENDS onsjh.self-self onsjh_vitagui.self-self
)
