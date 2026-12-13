cmake_minimum_required(VERSION 3.25)
project(ScriptHookVCE VERSION 0.1.1 LANGUAGES CXX)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "ScriptHookV CE requires Windows x64 and the MSVC compiler.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)

option(SCRIPTHOOKV_CE_RESEARCH_INSTRUMENTATION
    "Enable startup signature audit, thread inventory, and per-key research tracing in the shared runtime" OFF)

option(SCRIPTHOOKV_CE_INDEPENDENT_SHCE "RC5 requires independent SHCE translation" ON)
if(NOT SCRIPTHOOKV_CE_INDEPENDENT_SHCE)
    message(FATAL_ERROR "RC5 production requires independent SHCE; no translation fallback exists")
endif()
if(SCRIPTHOOKV_CE_RESEARCH_INSTRUMENTATION)
    message(FATAL_ERROR "Use a separate diagnostic source artifact; RC5 production compiles research instrumentation out")
endif()
add_compile_definitions(SCRIPTHOOKV_CE_INDEPENDENT_SHCE SCRIPTHOOKV_CE_RC5)
add_library(ScriptHookV SHARED)
add_subdirectory(src)
target_include_directories(ScriptHookV PRIVATE include src)
target_compile_options(ScriptHookV PRIVATE "/FI${CMAKE_CURRENT_SOURCE_DIR}/src/ProductionBuild.h")
target_compile_definitions(ScriptHookV PRIVATE SCRIPTHOOKV_CE_BUILD SCRIPTHOOKV_CE_RUNTIME_DLL
    SCRIPTHOOKV_CE_PRODUCTION_GRAPHICS SCRIPTHOOKV_CE_GRAPHICS_DEVELOPMENT SCRIPTHOOKV_CE_GRAPHICS_ACTIVATION
    SCRIPTHOOKV_CE_PRODUCTION_ENTITY_POOLS
    $<$<BOOL:${SCRIPTHOOKV_CE_RESEARCH_INSTRUMENTATION}>:SCRIPTHOOKV_CE_RESEARCH_INSTRUMENTATION>)
target_link_libraries(ScriptHookV PRIVATE version psapi bcrypt d3d11 d3d12 dxgi windowscodecs ole32 d3dcompiler)

add_library(dinput8 SHARED src/Loader/DInput8Proxy.cpp src/Loader/dinput8.def)
target_include_directories(dinput8 PRIVATE include src)
target_link_libraries(dinput8 PRIVATE version psapi bcrypt)

foreach(target IN ITEMS ScriptHookV dinput8)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
    target_compile_options(${target} PRIVATE /W4 /WX /permissive- /sdl /guard:cf /Zc:__cplusplus
        "$<$<CONFIG:Release>:/O2>")
    target_link_options(${target} PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT /SUBSYSTEM:WINDOWS
        "$<$<CONFIG:Release>:/DEBUG:NONE>")
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib/$<CONFIG>")
endforeach()

add_subdirectory(sdk)

add_custom_target(package-sdk ALL
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DIMPORT_LIBRARY=$<TARGET_LINKER_FILE:ScriptHookV>"
        "-DOUTPUT_DIR=${CMAKE_BINARY_DIR}/sdk/$<CONFIG>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/PackageSDK.cmake"
    DEPENDS ScriptHookV
    VERBATIM
)

install(TARGETS ScriptHookV dinput8 RUNTIME DESTINATION bin ARCHIVE DESTINATION sdk/lib)
install(DIRECTORY sdk/include/ DESTINATION sdk/include)
install(FILES LICENSE THIRD_PARTY_NOTICES.md DESTINATION .)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
