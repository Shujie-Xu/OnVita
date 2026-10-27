project(onsjh_vitagui)

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -Wno-unused-variable -Wno-unused-but-set-variable -Wno-format-truncation -fno-lto")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++11 -fno-rtti -fno-exceptions")

include_directories(
  ${CMAKE_CURRENT_SOURCE_DIR}/
  ${CMAKE_CURRENT_SOURCE_DIR}/../common
  $ENV{VITASDK}/include
  $ENV{VITASDK}/arm-vita-eabi/include
  $ENV{VITASDK}/arm-vita-eabi/include
  $ENV{VITASDK}/share/gcc-arm-vita-eabi/samples/common/
)

link_directories(
  ${CMAKE_CURRENT_BINARY_DIR}
)

add_executable(${PROJECT_NAME}
  GUI_Main.cpp
  GUI_Utils.cpp
  vitaPackage.cpp
  ./../common/filesystem.cpp
  ./../common/dictionary.c
  ./../common/iniparser.c
  ./../common/sha1.cpp
)

find_package(PkgConfig REQUIRED)
pkg_check_modules(FREETYPE REQUIRED freetype2)

target_link_libraries(${PROJECT_NAME}
  SceLibKernel_stub
  SceKernelModulemgr_stub
  ScePromoterUtil_stub 
  
  vita2d 
  vita2d_ext
  SceAppMgr_stub
  SceAppUtil_stub
  SceShellSvc_stub 
  SceDisplay_stub
  SceCommonDialog_stub 
  SceTouch_stub
  SceCtrl_stub
  SceGxm_stub
  ScePgf_stub 
  ScePaf_stub_weak 
  SceHid_stub
  ${FREETYPE_STATIC_LIBRARIES}
  c
)

vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME})