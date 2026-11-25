project(onsjh)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fno-rtti -fno-exceptions")

set(ONSJH_SOURCES
  AnimationInfo.cpp
  DirectReader.cpp
  DirtyRect.cpp
  FontInfo.cpp
  LUAHandler.cpp
  NsaReader.cpp
  ONScripter.cpp
  ONScripter_animation.cpp
  ONScripter_command.cpp
  ONScripter_directdraw.cpp
  ONScripter_effect.cpp
  ONScripter_effect_breakup.cpp
  ONScripter_event.cpp
  ONScripter_file.cpp
  ONScripter_file2.cpp
  ONScripter_image.cpp
  ONScripter_lut.cpp
  ONScripter_rmenu.cpp
  ONScripter_sound.cpp
  ONScripter_text.cpp
  Parallel.cpp
  Perf.cpp
  SarReader.cpp
  ScriptHandler.cpp
  ScriptParser.cpp
  ScriptParser_command.cpp
  coding2utf16.cpp
  gbk2utf16.cpp
  onscripter_main.cpp
  resize_image.cpp
  sjis2utf16.cpp
  builtin_dll/layer_snow.cpp
  builtin_dll/layer_oldmovie.cpp
  builtin_dll/ONScripter_effect_trig.cpp
  builtin_dll/ONScripter_effect_cascade.cpp
)

find_package(PkgConfig REQUIRED)

if(VITA)
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -fno-lto")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fno-optimize-sibling-calls")
  set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d PARENTAL_LEVEL=1")
  set(VITA_MAKE_FSELF_FLAGS "${VITA_MAKE_FSELF_FLAGS} -a 0x2808000000000001")

  pkg_check_modules(ENGINE_LIBS REQUIRED SDL2_mixer vorbisfile SDL2_image SDL2_ttf luajit bzip2)

  # vita_sbrk.c lifts newlib's 32 MiB heap limit.
  add_executable(${PROJECT_NAME} ../common/vita_sbrk.c ../common/devlink.c Launcher.cpp ${ONSJH_SOURCES})
  target_link_libraries(${PROJECT_NAME}
    ${ENGINE_LIBS_STATIC_LIBRARIES}
    jpeg
    SceAppMgr_stub
    SceAppUtil_stub
    SceAvPlayer_stub
    SceKernelThreadMgr_stub
    ScePower_stub
    SceRtc_stub
    SceSblSsMgr_stub
    taihen_stub
    pthread
  )
  target_compile_definitions(${PROJECT_NAME} PRIVATE PSV ONVITA_FONT="app0:default.ttf")
  vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME})
else()
  pkg_check_modules(ENGINE_LIBS REQUIRED IMPORTED_TARGET sdl2 SDL2_mixer vorbisfile SDL2_image SDL2_ttf luajit bzip2)

  add_executable(${PROJECT_NAME} ${ONSJH_SOURCES})
  target_link_libraries(${PROJECT_NAME} PkgConfig::ENGINE_LIBS)
  target_compile_definitions(${PROJECT_NAME} PRIVATE $<IF:$<BOOL:${APPLE}>,MACOSX,LINUX>
    ONVITA_FONT="${CMAKE_SOURCE_DIR}/asset/NotoSansSC-Regular.otf")
endif()

target_include_directories(${PROJECT_NAME} BEFORE PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/../common
  ${ENGINE_LIBS_INCLUDE_DIRS}
)
target_compile_definitions(${PROJECT_NAME} PRIVATE ONVITA_VERSION="${CMAKE_PROJECT_VERSION}")
