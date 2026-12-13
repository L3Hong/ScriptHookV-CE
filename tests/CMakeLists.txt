add_executable(engine-tests EngineTests.cpp ../src/Engine/PatternScanner.cpp ../src/Engine/GameBuildResolver.cpp)
target_include_directories(engine-tests PRIVATE ../src ../include)
target_compile_definitions(engine-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(engine-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
add_test(NAME engine-regressions COMMAND engine-tests)

add_executable(rc5-architecture-tests Rc5ArchitectureTests.cpp)
target_include_directories(rc5-architecture-tests PRIVATE ../src)
target_compile_options(rc5-architecture-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
add_test(NAME rc5-architecture-regressions COMMAND rc5-architecture-tests)

add_executable(legacy-startup-readiness-tests LegacyStartupReadinessTests.cpp)
target_include_directories(legacy-startup-readiness-tests PRIVATE ../src ../include)
target_compile_definitions(legacy-startup-readiness-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(legacy-startup-readiness-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
add_test(NAME legacy-startup-readiness-regressions COMMAND legacy-startup-readiness-tests)

add_executable(enhanced-native-tests EnhancedNativeTests.cpp EnhancedRuntimeTests.cpp
    ../src/Runtime/Enhanced1158NativeResolver.cpp ../src/Runtime/NativeTranslation.cpp
    ../src/Runtime/NativeRuntime.cpp ../src/Runtime/ShceRuntimeResolver.cpp)
target_link_libraries(enhanced-native-tests PRIVATE bcrypt)
target_include_directories(enhanced-native-tests PRIVATE ../src ../include)
target_compile_definitions(enhanced-native-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(enhanced-native-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
add_test(NAME enhanced-native-regressions COMMAND enhanced-native-tests)

add_executable(d3d12-graphics-tests D3D12GraphicsTests.cpp ../src/Graphics/D3D12Renderer.cpp
    ../src/Graphics/GraphicsRuntime.cpp ../src/Graphics/Compositor.cpp)
target_include_directories(d3d12-graphics-tests PRIVATE ../src ../include)
target_compile_definitions(d3d12-graphics-tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(d3d12-graphics-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
target_link_libraries(d3d12-graphics-tests PRIVATE d3d12 d3d11 dxgi windowscodecs ole32 d3dcompiler user32)
add_test(NAME d3d12-graphics-regressions COMMAND d3d12-graphics-tests)
set_tests_properties(d3d12-graphics-regressions PROPERTIES TIMEOUT 60)

add_executable(enhanced-pool-tests EnhancedPoolTests.cpp)
target_include_directories(enhanced-pool-tests PRIVATE ../src ../include)
target_compile_definitions(enhanced-pool-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(enhanced-pool-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
add_test(NAME enhanced-pool-regressions COMMAND enhanced-pool-tests)

add_executable(bounded-memory-tests BoundedMemoryTests.cpp)
target_include_directories(bounded-memory-tests PRIVATE ../src)
target_compile_definitions(bounded-memory-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(bounded-memory-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
target_link_libraries(bounded-memory-tests PRIVATE psapi)
add_test(NAME bounded-memory-regressions COMMAND bounded-memory-tests)
set_tests_properties(bounded-memory-regressions PROPERTIES TIMEOUT 120)

add_executable(enhanced-performance-tests EnhancedPerformanceTests.cpp)
target_include_directories(enhanced-performance-tests PRIVATE ../src ../include)
target_compile_definitions(enhanced-performance-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(enhanced-performance-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
target_link_libraries(enhanced-performance-tests PRIVATE psapi bcrypt)
add_test(NAME enhanced-performance-regressions COMMAND enhanced-performance-tests)
set_tests_properties(enhanced-performance-regressions PROPERTIES TIMEOUT 120)

add_executable(enhanced-native-performance-tests EnhancedNativePerformanceTests.cpp)
target_include_directories(enhanced-native-performance-tests PRIVATE ../src ../include)
target_compile_definitions(enhanced-native-performance-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(enhanced-native-performance-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
target_link_libraries(enhanced-native-performance-tests PRIVATE psapi)
add_test(NAME enhanced-native-performance-regressions COMMAND enhanced-native-performance-tests)

add_executable(image-data-slot-tests ImageDataSlotTests.cpp)
target_include_directories(image-data-slot-tests PRIVATE ../src)
target_compile_definitions(image-data-slot-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(image-data-slot-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
add_test(NAME image-data-slot-regressions COMMAND image-data-slot-tests)

add_executable(enhanced-graphics-qualification-tests EnhancedGraphicsQualificationTests.cpp)
target_include_directories(enhanced-graphics-qualification-tests PRIVATE ../src)
target_compile_definitions(enhanced-graphics-qualification-tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(enhanced-graphics-qualification-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
target_link_libraries(enhanced-graphics-qualification-tests PRIVATE psapi)
add_test(NAME enhanced-graphics-qualification-regressions COMMAND enhanced-graphics-qualification-tests)

add_executable(logger-tests LoggerTests.cpp)
target_include_directories(logger-tests PRIVATE ../src)
target_compile_definitions(logger-tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(logger-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
add_test(NAME logger-regressions COMMAND logger-tests)

add_executable(scheduler-tests SchedulerTests.cpp ../src/Runtime/ScriptScheduler.cpp ../src/Diagnostics/Logger.cpp)
target_include_directories(scheduler-tests PRIVATE ../src ../include)
target_compile_definitions(scheduler-tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(scheduler-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
add_test(NAME scheduler-regressions COMMAND scheduler-tests)

add_executable(memory-validation-tests MemoryValidationTests.cpp ../src/Runtime/NativeTranslation.cpp)
target_include_directories(memory-validation-tests PRIVATE ../src ../include)
target_compile_definitions(memory-validation-tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(memory-validation-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
target_link_libraries(memory-validation-tests PRIVATE psapi)
add_test(NAME memory-validation-regressions COMMAND memory-validation-tests)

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

add_executable(enhanced-interface-tests EnhancedInterfaceTests.cpp)
target_include_directories(enhanced-interface-tests PRIVATE ../src)
target_compile_options(enhanced-interface-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
add_test(NAME enhanced-interface-regressions COMMAND enhanced-interface-tests)


add_executable(graphics-dispatch-tests GraphicsDispatchTests.cpp ../src/Graphics/GraphicsRuntime.cpp
    ../src/Graphics/Compositor.cpp)
target_include_directories(graphics-dispatch-tests PRIVATE ../src ../include)
target_compile_definitions(graphics-dispatch-tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(graphics-dispatch-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
target_link_libraries(graphics-dispatch-tests PRIVATE d3d11 dxgi windowscodecs ole32 d3dcompiler)
add_test(NAME graphics-dispatch-regressions COMMAND graphics-dispatch-tests)


add_executable(shce-runtime-tests ShceRuntimeResolverTests.cpp
    ../src/Runtime/ShceRuntimeResolver.cpp ../src/Runtime/NativeTranslation.cpp)
target_include_directories(shce-runtime-tests PRIVATE ../src ../include)
target_compile_definitions(shce-runtime-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(shce-runtime-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
target_link_libraries(shce-runtime-tests PRIVATE bcrypt)
add_test(NAME shce-runtime-regressions COMMAND shce-runtime-tests)


add_executable(shce-full-invocation-tests ShceFullInvocationTests.cpp
    ../src/Runtime/NativeRuntime.cpp ../src/Runtime/ShceRuntimeResolver.cpp ../src/Runtime/NativeTranslation.cpp)
target_include_directories(shce-full-invocation-tests PRIVATE ../src ../include)
target_compile_definitions(shce-full-invocation-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX SCRIPTHOOKV_CE_INDEPENDENT_SHCE)
target_compile_options(shce-full-invocation-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus "$<$<CONFIG:Release>:/O2>")
target_link_libraries(shce-full-invocation-tests PRIVATE bcrypt)
add_test(NAME shce-full-invocation-regressions COMMAND shce-full-invocation-tests)


add_executable(shce-nativetrainer-demand-tests ShceNativeTrainerDemandTests.cpp
    ../src/Runtime/ShceRuntimeResolver.cpp)
target_include_directories(shce-nativetrainer-demand-tests PRIVATE ../src ../include)
target_compile_definitions(shce-nativetrainer-demand-tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(shce-nativetrainer-demand-tests PRIVATE /W4 /WX /permissive- /Zc:__cplusplus)
target_link_libraries(shce-nativetrainer-demand-tests PRIVATE bcrypt)
