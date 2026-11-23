# bench: five compute kernels, run natively and as x87 and SSE2 x86 guest code, to measure the emulator's overhead.
add_executable(foreign foreign.c)
target_link_libraries(foreign xp)
if(VITA)
    include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
    add_executable(bench bench.c main_vita.c)
    target_link_libraries(bench xp SceAppMgr_stub SceIofilemgr_stub SceKernelThreadMgr_stub)
    vita_create_self(bench.bin bench UNSAFE)
else()
    add_executable(bench bench.c main_host.c)
    target_link_libraries(bench xp)
endif()

# insn: differential instruction test against a real x86 CPU (x86 hosts) or its recorded digests (ARM).
if(NOT VITA)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "86")
        add_executable(insn insn.c insn.S)
    else()
        add_executable(insn insn.c)
    endif()
    target_link_libraries(insn xp)
endif()

# Configure with XP_BUILD_WIN32_TESTS=OFF to build just the original benchmark.
option(XP_BUILD_WIN32_TESTS "Build synthetic i686 PE fixtures when MinGW is installed" ON)
if(NOT XP_BUILD_WIN32_TESTS OR VITA)
    return()
endif()
find_program(MINGW_CC i686-w64-mingw32-gcc)
find_program(MINGW_CXX i686-w64-mingw32-g++)
find_program(MINGW_DLLTOOL i686-w64-mingw32-dlltool)
if(NOT MINGW_CC OR NOT MINGW_CXX OR NOT MINGW_DLLTOOL)
    message(STATUS "i686 MinGW-w64 toolchain absent. Skipping Win32 fixtures")
    return()
endif()
set(FIXTURES ${CMAKE_CURRENT_BINARY_DIR})
set(SOURCES ${CMAKE_CURRENT_SOURCE_DIR})
if(Freetype_FOUND)
    find_file(XP_TEST_FONT DejaVuSans.ttf PATHS /usr/share/fonts/truetype/dejavu NO_CMAKE_FIND_ROOT_PATH)
    find_file(XP_TEST_BOLD_FONT DejaVuSans-Bold.ttf PATHS /usr/share/fonts/truetype/dejavu NO_CMAKE_FIND_ROOT_PATH)
    find_file(XP_TEST_CJK_FONT DroidSansFallbackFull.ttf PATHS /usr/share/fonts/truetype/droid NO_CMAKE_FIND_ROOT_PATH)
    if(XP_TEST_FONT)
        list(APPEND GD_TEXT_DEFINES -DGD_TEXT_FONT="${XP_TEST_FONT}")
        if(XP_TEST_BOLD_FONT)
            list(APPEND GD_TEXT_DEFINES -DGD_TEXT_BOLD_FONT="${XP_TEST_BOLD_FONT}")
        endif()
        if(XP_TEST_CJK_FONT)
            list(APPEND GD_TEXT_DEFINES -DGD_TEXT_CJK_FONT="${XP_TEST_CJK_FONT}")
        endif()
    endif()
endif()
add_custom_command(OUTPUT ${FIXTURES}/xp_c.dll ${FIXTURES}/xp_dep.dll
    COMMAND ${MINGW_DLLTOOL} -d ${SOURCES}/absent.def -l ${FIXTURES}/libabsent.a
    COMMAND ${MINGW_CC} -shared -O2 -o ${FIXTURES}/xp_c.dll ${SOURCES}/plugin.c
            ${FIXTURES}/libabsent.a -lole32 -loleaut32 -ladvapi32
    COMMAND ${MINGW_CC} -shared -O2 -o ${FIXTURES}/xp_dep.dll ${SOURCES}/dependency.c
    DEPENDS plugin.c dependency.c absent.def VERBATIM)
add_custom_command(OUTPUT ${FIXTURES}/xp_static.dll
    COMMAND ${MINGW_CXX} -shared -static -O2 -o ${FIXTURES}/xp_static.dll ${SOURCES}/plugin_static.cpp
    DEPENDS plugin_static.cpp VERBATIM)
add_custom_command(OUTPUT ${FIXTURES}/xp_input.dll
    COMMAND ${MINGW_CC} -shared -O2 -o ${FIXTURES}/xp_input.dll ${SOURCES}/plugin_input.c
            -ldxguid -luuid -lole32 -lwbemuuid
    DEPENDS plugin_input.c VERBATIM)
add_custom_target(win32_fixtures DEPENDS ${FIXTURES}/xp_c.dll ${FIXTURES}/xp_dep.dll
                                         ${FIXTURES}/xp_static.dll ${FIXTURES}/xp_input.dll)
add_executable(win32_runner win32_runner.c)
target_link_libraries(win32_runner PRIVATE xp)
add_dependencies(win32_runner win32_fixtures)
add_test(NAME xp_win32_c COMMAND win32_runner ${FIXTURES}/xp_c.dll xp_test)
add_test(NAME xp_win32_static_cpp COMMAND win32_runner ${FIXTURES}/xp_static.dll xp_static)
add_test(NAME xp_win32_input COMMAND win32_runner ${FIXTURES}/xp_input.dll xp_input)
set_tests_properties(xp_win32_input PROPERTIES TIMEOUT 15)

find_program(MINGW_WINDRES i686-w64-mingw32-windres)
if(MINGW_WINDRES)
    add_custom_command(OUTPUT ${FIXTURES}/xp_window.dll
        COMMAND ${Python3_EXECUTABLE} ${SOURCES}/plugin_window_resources.py ${FIXTURES}
        COMMAND ${MINGW_WINDRES} -I ${FIXTURES} -i ${SOURCES}/plugin_window.rc -o ${FIXTURES}/window_res.o
        COMMAND ${MINGW_CC} -shared -O2 -o ${FIXTURES}/xp_window.dll ${SOURCES}/plugin_window.c
                ${FIXTURES}/window_res.o -luser32 -lgdi32 -lcomdlg32 -lwinmm
        DEPENDS plugin_window.c plugin_window.rc plugin_window_resources.py VERBATIM)
    add_custom_target(win32_window_fixture DEPENDS ${FIXTURES}/xp_window.dll)
    add_dependencies(win32_runner win32_window_fixture)
    add_test(NAME xp_win32_window COMMAND win32_runner ${FIXTURES}/xp_window.dll xp_window)
    set_tests_properties(xp_win32_window PROPERTIES TIMEOUT 15)
endif()

add_custom_command(OUTPUT ${FIXTURES}/gdiplus_scenes.dll
    COMMAND ${MINGW_CC} -shared -O2 -Wall -Wextra -Wl,--kill-at -o ${FIXTURES}/gdiplus_scenes.dll
            ${GD_TEXT_DEFINES} ${SOURCES}/gdiplus_scenes.c -lgdiplus
    DEPENDS gdiplus_scenes.c gdiplus_digest.h VERBATIM)
add_custom_target(gdiplus_fixtures DEPENDS ${FIXTURES}/gdiplus_scenes.dll)
add_executable(gdiplus_test gdiplus_test.c)
target_link_libraries(gdiplus_test PRIVATE xp)
target_compile_options(gdiplus_test PRIVATE -Wall -Wextra)
target_compile_options(gdiplus_test PRIVATE ${GD_TEXT_DEFINES})
add_dependencies(gdiplus_test gdiplus_fixtures)
add_test(NAME xp_gdiplus COMMAND gdiplus_test ${FIXTURES}/gdiplus_scenes.dll ${SOURCES}/gdiplus_expected.txt)

set(XP_XWIN_ROOT "" CACHE PATH "xwin splat directory with x86 MSVC CRT and Windows SDK libraries")
if(XP_XWIN_ROOT)
    find_program(XP_CLANG NAMES clang)
    find_program(XP_LLD_LINK NAMES lld-link)
    if(NOT XP_CLANG OR NOT XP_LLD_LINK)
        message(FATAL_ERROR "XP_XWIN_ROOT requires clang and lld-link to build the Microsoft CRT fixture")
    endif()
    set(CRT ${XP_XWIN_ROOT}/crt)
    set(SDK ${XP_XWIN_ROOT}/sdk)
    add_custom_command(OUTPUT ${FIXTURES}/xp_mt.dll
        COMMAND ${XP_CLANG} --driver-mode=cl --target=i686-pc-windows-msvc /c /MT /O2 /GS /EHsc
                -imsvc ${CRT}/include -imsvc ${SDK}/include/ucrt
                /Fo${FIXTURES}/plugin_mt.obj ${SOURCES}/plugin_mt.cpp
        COMMAND ${XP_LLD_LINK} /dll /out:${FIXTURES}/xp_mt.dll /safeseh:no
                /libpath:${CRT}/lib/x86 /libpath:${SDK}/lib/ucrt/x86 /libpath:${SDK}/lib/um/x86
                ${FIXTURES}/plugin_mt.obj kernel32.lib
        DEPENDS plugin_mt.cpp VERBATIM)
    add_custom_target(win32_mt_fixture DEPENDS ${FIXTURES}/xp_mt.dll)
    add_dependencies(win32_runner win32_mt_fixture)
    add_test(NAME xp_win32_msvc_mt COMMAND win32_runner ${FIXTURES}/xp_mt.dll xp_mt)
    add_test(NAME xp_win32_msvc_exception COMMAND win32_runner ${FIXTURES}/xp_mt.dll xp_msvc_exception)
endif()
