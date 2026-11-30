add_library(ScriptHookVCESDK INTERFACE)
add_library(ScriptHookVCE::SDK ALIAS ScriptHookVCESDK)
target_include_directories(ScriptHookVCESDK INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(ScriptHookVCESDK INTERFACE ScriptHookV)
