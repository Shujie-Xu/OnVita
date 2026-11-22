include(FetchContent)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(XPK_CLANG clang++ REQUIRED)
find_program(XPK_LLD lld-link REQUIRED)
find_program(XPK_PATCH patch REQUIRED)

FetchContent_Declare(xpk_engine
    URL https://codeload.github.com/YuriSizuku/Kirikiroid2Yuri/tar.gz/6e61ce3b81416ceb2be3427a5f0471edefab7151
    URL_HASH SHA256=350614775e045ee62d902a5207337c46bd62a3d6773b9b182bb85dd687379136
    PATCH_COMMAND ${XPK_PATCH} -p1 -i ${CMAKE_CURRENT_LIST_DIR}/xpk_tjs.patch)
FetchContent_GetProperties(xpk_engine)
if(NOT xpk_engine_POPULATED)
    FetchContent_Populate(xpk_engine)
endif()
set(XPK_ENGINE_SOURCE "${xpk_engine_SOURCE_DIR}/src/core" CACHE PATH "Pinned integration-test engine" FORCE)
set(XPK_SDK_ROOT "${CMAKE_CURRENT_BINARY_DIR}/_deps/xpk-sdk")
set(sdk_files plugins/win32/tp_stub.h plugins/win32/tp_stub.cpp core/tjs2/tjs.h)
set(sdk_hashes 65adf63a99b2c56bab6aee9ad6cc0021e223f77ba2e780256ed650fad5200f69
    06a1cbb91353f8d1e2910dee101a7204546a000cbd20333297370a1c426fd988
    3e32ba482f25c92b09c9cb8e75e2a7b45c43ecb95b8ff01c1fb6b3345292e00f)
foreach(index RANGE 0 2)
    list(GET sdk_files ${index} file)
    list(GET sdk_hashes ${index} expected)
    if(NOT EXISTS "${XPK_SDK_ROOT}/${file}")
        get_filename_component(parent "${XPK_SDK_ROOT}/${file}" DIRECTORY)
        file(MAKE_DIRECTORY "${parent}")
        file(DOWNLOAD "https://raw.githubusercontent.com/krkrz/krkr2/dec49af97e174d31059c3ccd7efc700ba3c6b788/kirikiri2/branches/2.32stable/kirikiri2/src/${file}"
            "${XPK_SDK_ROOT}/${file}" STATUS status TLS_VERIFY ON)
        list(GET status 0 error)
        if(error)
            file(REMOVE "${XPK_SDK_ROOT}/${file}")
            message(FATAL_ERROR "SDK download failed: ${status}")
        endif()
    endif()
    file(SHA256 "${XPK_SDK_ROOT}/${file}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Pinned SDK checksum mismatch: ${file}")
    endif()
endforeach()
set(XPK_SDK_HEADER "${XPK_SDK_ROOT}/plugins/win32/tp_stub.h" CACHE FILEPATH "Pinned integration-test SDK" FORCE)
set(XPK_SDK_CORE_HEADER "${XPK_SDK_ROOT}/core/tjs2/tjs.h" CACHE FILEPATH "Pinned integration-test SDK core" FORCE)

function(xpk_e2e_targets)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/Platform.h" "")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/TickCount.h" "#include <chrono>\ninline unsigned long TVPGetRoughTickCount32() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }\n")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xpk_tjs_compat.h" "#include <cmath>\n#include <climits>\nnamespace TJS { inline void TJSReleaseRegex() {} }\n")
    file(GLOB sources "${XPK_ENGINE_SOURCE}/tjs2/*.cpp")
    list(FILTER sources EXCLUDE REGEX "/tjs(RegExp|Interface)\\.cpp$")
    add_library(xpk_tjs STATIC ${sources})
    target_compile_features(xpk_tjs PUBLIC cxx_std_17)
    target_compile_definitions(xpk_tjs PUBLIC TJS_NO_REGEXP)
    target_compile_options(xpk_tjs PRIVATE -include "${CMAKE_CURRENT_BINARY_DIR}/xpk_tjs_compat.h")
    target_include_directories(xpk_tjs PUBLIC "${XPK_ENGINE_SOURCE}/tjs2" "${CMAKE_CURRENT_BINARY_DIR}")
    set(fixtures xpk_host_stubs.inc xpk_host_exports.inc xpk_guest_stream.inc)
    list(TRANSFORM fixtures PREPEND "${CMAKE_CURRENT_BINARY_DIR}/")
    add_custom_command(OUTPUT ${fixtures}
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test/xpk_e2e.py" fixtures
            "${XPK_STUBS}" "${XPK_SDK_CORE_HEADER}" "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS test/xpk_e2e.py tools/xpk_generate.py "${XPK_STUBS}" "${XPK_SDK_CORE_HEADER}" VERBATIM)
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/xpk_plugin.dll"
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test/xpk_e2e.py" plugin
            "${XPK_CLANG}" "${XPK_LLD}" "${XPK_SDK_ROOT}/plugins/win32" "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS test/xpk_plugin.cpp test/xpk_e2e.py ${fixtures} "${XPK_SDK_HEADER}" "${XPK_SDK_ROOT}/plugins/win32/tp_stub.cpp"
        VERBATIM)
    add_custom_target(xpk_plugin DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/xpk_plugin.dll")
    add_executable(xpk_e2e test/xpk_host.cpp ${fixtures})
    add_dependencies(xpk_e2e xpk_plugin)
    target_include_directories(xpk_e2e PRIVATE $<TARGET_PROPERTY:xpk,INCLUDE_DIRECTORIES>)
    target_link_libraries(xpk_e2e PRIVATE xpk xpk_tjs)
    add_executable(xpk_test test/xpk.cpp)
    add_dependencies(xpk_test xpk_tables)
    target_compile_features(xpk_test PRIVATE cxx_std_17)
    target_include_directories(xpk_test PRIVATE $<TARGET_PROPERTY:xpk,INCLUDE_DIRECTORIES>)
    target_link_libraries(xpk_test PRIVATE xpk xpk_tjs)
    enable_testing()
    add_test(NAME xpk_e2e COMMAND xpk_e2e "${CMAKE_CURRENT_BINARY_DIR}/xpk_plugin.dll")
endfunction()
