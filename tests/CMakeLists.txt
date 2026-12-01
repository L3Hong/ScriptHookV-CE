add_executable(engine-tests EngineTests.cpp ../src/Engine/PatternScanner.cpp ../src/Engine/GameBuildResolver.cpp)
target_include_directories(engine-tests PRIVATE ../src ../include)
target_compile_definitions(engine-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(engine-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
add_test(NAME engine-regressions COMMAND engine-tests)

# Build-only consumer: never load the production runtime into the test runner.
add_library(sdk-link-check MODULE SdkLinkCheck.cpp)
target_link_libraries(sdk-link-check PRIVATE ScriptHookVCE::SDK)
target_compile_options(sdk-link-check PRIVATE /W4 /WX /permissive-)

get_filename_component(msvc_tools_dir "${CMAKE_LINKER}" DIRECTORY)
find_program(dumpbin_executable dumpbin HINTS "${msvc_tools_dir}" REQUIRED)
find_program(powershell_executable powershell REQUIRED)
foreach(target IN ITEMS ScriptHookV dinput8)
    add_test(NAME exports-${target}
        COMMAND "${powershell_executable}" -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/VerifyExports.ps1"
            -Dumpbin "${dumpbin_executable}"
            -Binary "$<TARGET_FILE:${target}>"
            -Manifest "${CMAKE_CURRENT_SOURCE_DIR}/${target}.exports"
            -Definition "${PROJECT_SOURCE_DIR}/src/$<IF:$<STREQUAL:${target},ScriptHookV>,Compatibility,Loader>/${target}.def")
endforeach()
