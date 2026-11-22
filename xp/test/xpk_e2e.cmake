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
    set(fixtures xpk_host_stubs.inc xpk_host_exports.inc xpk_guest_stream.inc xpk_native_interfaces.inc)
    list(TRANSFORM fixtures PREPEND "${CMAKE_CURRENT_BINARY_DIR}/")
    add_custom_command(OUTPUT ${fixtures}
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test/xpk_e2e.py" fixtures
            "${XPK_STUBS}" "${XPK_SDK_CORE_HEADER}" "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS test/xpk_e2e.py test/xpk_native.h tools/xpk_generate.py "${XPK_STUBS}" "${XPK_SDK_CORE_HEADER}" VERBATIM)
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
    add_executable(xpk_test test/xpk.cpp src/xpk.cpp ${fixtures})
    add_dependencies(xpk_test xpk_tables)
    target_compile_features(xpk_test PRIVATE cxx_std_17)
    target_compile_options(xpk_test PRIVATE ${XP_ARM} -include "${CMAKE_CURRENT_SOURCE_DIR}/test/xpk_native.h")
    target_compile_definitions(xpk_test PRIVATE XPK_INTERFACE_TABLE="xpk_native_interfaces.inc")
    target_include_directories(xpk_test PRIVATE $<TARGET_PROPERTY:xpk,INCLUDE_DIRECTORIES>)
    target_link_libraries(xpk_test PRIVATE xp xpk_tjs)
    enable_testing()
    add_test(NAME xpk_e2e COMMAND xpk_e2e "${CMAKE_CURRENT_BINARY_DIR}/xpk_plugin.dll")
endfunction()
