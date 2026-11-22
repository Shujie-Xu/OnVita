# xp: runs 32-bit Windows plugin DLLs through box86's x86 emulator.
#   32-bit x86 host: interpreter only, for debugging on a desktop.
#   32-bit ARM (Linux or Vita): interpreter plus box86's ARM dynarec.
cmake_minimum_required(VERSION 3.16)
project(xp C ASM)

set(BOX86 ${CMAKE_CURRENT_SOURCE_DIR}/third_party/box86)
file(GLOB BOX86_SOURCES ${BOX86}/emu/*.c)
add_library(xp STATIC src/xp_core.c src/xp_pe.c src/xp_box86.c src/xp_win32.c src/xp_memory.c src/xp_sync.c src/xp_modules.c src/xp_text.c src/xp_files.c src/xp_crt.c src/xp_system.c)
target_sources(xp PRIVATE src/xp_user.c src/xp_gdi.c src/xp_desktop.c src/xp_input.c)
target_include_directories(xp PUBLIC include PRIVATE src ${BOX86}/include ${BOX86} ${BOX86}/emu ${BOX86}/dynarec)
target_sources(xp PRIVATE src/gdiplus/geom.c src/gdiplus/raster.c src/gdiplus/paint.c src/gdiplus/image.c src/gdiplus/graphics.c src/gdiplus/text.c)
find_package(Freetype QUIET)
if(Freetype_FOUND)
    target_sources(xp PRIVATE src/gdiplus/font.c)
    target_compile_definitions(xp PRIVATE XP_FREETYPE)
    target_link_libraries(xp PUBLIC Freetype::Freetype)
    if(VITA)
        target_link_libraries(xp PUBLIC png16 bz2 z)
    endif()
endif()
target_compile_definitions(xp PRIVATE _GNU_SOURCE)
target_compile_options(xp PRIVATE -Wall -Wextra)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^arm")
    target_compile_definitions(xp PRIVATE DYNAREC ARM mprotect=xp_mprotect)
    set(XP_ARM -marm)  # translated code calls into this library as ARM, never Thumb
    target_compile_options(xp PRIVATE ${XP_ARM})
    list(APPEND BOX86_SOURCES ${BOX86}/custommem.c ${BOX86}/rbtree.c ${BOX86}/dynarec/dynablock.c ${BOX86}/dynarec/dynarec.c
        ${BOX86}/dynarec/dynarec_arm.c ${BOX86}/dynarec/dynarec_arm_functions.c ${BOX86}/dynarec/dynarec_arm_jmpnext.c
        ${BOX86}/dynarec/arm_printer.c ${BOX86}/dynarec/x86test.c ${BOX86}/dynarec/arm_prolog.S ${BOX86}/dynarec/arm_epilog.S
        ${BOX86}/dynarec/arm_next.S ${BOX86}/dynarec/arm_lock_helper.S)
    # box86 compiles each translator source once per pass.
    set(PASS_SOURCES helper emit_tests emit_math emit_logic emit_shift pass 00 0f 64 65 66 67 d8 d9 da db dc dd de df f0 660f 66f0 f20f f30f)
    list(TRANSFORM PASS_SOURCES PREPEND ${BOX86}/dynarec/dynarec_arm_)
    list(TRANSFORM PASS_SOURCES APPEND .c)
    foreach(step 0 1 2 3)
        add_library(xp_pass${step} OBJECT ${PASS_SOURCES})
        target_compile_definitions(xp_pass${step} PRIVATE STEP=${step})
        list(APPEND BOX86_OBJECTS xp_pass${step})
        target_sources(xp PRIVATE $<TARGET_OBJECTS:xp_pass${step}>)
    endforeach()
elseif(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "xp needs a 32-bit target: guest addresses are host addresses (use -DCMAKE_C_FLAGS=-m32)")
else()
    set(XP_SSE -msse2 -mfpmath=sse)  # the interpreter emulates SSE with host doubles, which x87 would round twice
endif()

add_library(xp_box86 OBJECT ${BOX86_SOURCES})
target_sources(xp PRIVATE $<TARGET_OBJECTS:xp_box86>)
foreach(target xp_box86 ${BOX86_OBJECTS})
    target_include_directories(${target} PRIVATE $<TARGET_PROPERTY:xp,INCLUDE_DIRECTORIES>)
    target_compile_definitions(${target} PRIVATE $<TARGET_PROPERTY:xp,COMPILE_DEFINITIONS>)
    target_compile_options(${target} PRIVATE -w ${XP_ARM} ${XP_SSE})  # upstream code, kept unmodified
    if(VITA)
        target_compile_options(${target} PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/src/vita/compat.h)
    endif()
endforeach()

target_link_libraries(xp PUBLIC m pthread)

option(XPK_E2E "Fetch pinned sources and build the standalone plugin integration test" OFF)
if(XPK_E2E)
    include(test/xpk_e2e.cmake)
endif()
set(XPK_ENGINE_SOURCE "" CACHE PATH "Kirikiri engine src/core directory (enables host-to-guest proxies)")
if(XPK_ENGINE_SOURCE)
    enable_language(CXX)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    if(NOT EXISTS "${XPK_ENGINE_SOURCE}/tjs2/tjsVariant.h")
        message(FATAL_ERROR "XPK_ENGINE_SOURCE must point at the engine src/core directory")
    endif()
    file(GLOB_RECURSE XPK_HEADERS CONFIGURE_DEPENDS "${XPK_ENGINE_SOURCE}/*.h" "${XPK_ENGINE_SOURCE}/*.hpp")
    set(XPK_STUBS "${XPK_ENGINE_SOURCE}/base/win32/FuncStubs.cpp")
    include(tools/xpk_sdk.cmake)
    set(XPK_TABLE "${CMAKE_CURRENT_BINARY_DIR}/xpk_tables.inc")
    set(XPK_INTERFACES "${CMAKE_CURRENT_BINARY_DIR}/xpk_interfaces.inc")
    add_custom_command(OUTPUT "${XPK_TABLE}" "${XPK_INTERFACES}" "${CMAKE_CURRENT_BINARY_DIR}/xpk_callbacks.inc"
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/xpk_generate.py"
            "${XPK_STUBS}" "${XPK_TABLE}" --include-dir "${XPK_ENGINE_SOURCE}"
            --sdk-header "${XPK_SDK_HEADER}" --sdk-core-header "${XPK_SDK_CORE_HEADER}"
            --interfaces-output "${XPK_INTERFACES}"
        DEPENDS tools/xpk_generate.py "${XPK_STUBS}" "${XPK_SDK_HEADER}" "${XPK_SDK_CORE_HEADER}" ${XPK_HEADERS}
        VERBATIM)
    add_custom_target(xpk_tables DEPENDS "${XPK_TABLE}" "${XPK_INTERFACES}")
    add_library(xpk STATIC src/xpk.cpp)
    target_link_libraries(xpk PUBLIC xp)
    foreach(target xpk)
        add_dependencies(${target} xpk_tables)
        target_compile_features(${target} PRIVATE cxx_std_17)
        target_compile_options(${target} PRIVATE ${XP_ARM})
        target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" include
            "${XPK_ENGINE_SOURCE}/tjs2" "${XPK_ENGINE_SOURCE}/base" "${XPK_ENGINE_SOURCE}/base/win32"
            "${XPK_ENGINE_SOURCE}/environ" "${XPK_ENGINE_SOURCE}/visual" "${XPK_ENGINE_SOURCE}/utils")
    endforeach()
    if(XPK_E2E)
        xpk_e2e_targets()
    endif()
endif()
if(VITA)
    target_sources(xp PRIVATE src/vita/exec.c)
    target_include_directories(xp PRIVATE src/vita)
    target_compile_options(xp PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/src/vita/compat.h)
    # box86 writes translated code from these three functions; src/vita/exec.c opens the VM domain around them.
    target_link_options(xp PUBLIC -Wl,--wrap=CreateEmptyBlock,--wrap=FillBlock,--wrap=FreeDynarecMap)
    target_link_libraries(xp PUBLIC SceSysmem_stub SceLibKernel_stub)
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()
    add_subdirectory(test)
endif()

set(XP_NLS_TABLES ${CMAKE_CURRENT_BINARY_DIR}/xp_nls_tables.h)
add_custom_command(OUTPUT ${XP_NLS_TABLES}
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/src/gen_nls.py ${XP_NLS_TABLES}
    DEPENDS src/gen_nls.py VERBATIM)
target_sources(xp PRIVATE ${XP_NLS_TABLES})
target_include_directories(xp PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
