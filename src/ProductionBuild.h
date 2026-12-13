#pragma once

#if defined(SCRIPTHOOKV_CE_RESEARCH_INSTRUMENTATION)
#error RC5 production excludes research instrumentation.
#endif

#if !defined(_WIN64)
#error ScriptHookV CE requires Windows x64.
#endif

#if defined(SCRIPTHOOKV_CE_DEVELOPMENT_DISPATCH) || defined(SCRIPTHOOKV_CE_MANUAL_POOL_TIMING) ||                      \
    defined(SCRIPTHOOKV_CE_POOL_PHASE_TIMING) || defined(SCRIPTHOOKV_CE_GRAPHICS_ONLY_DIAGNOSTIC) ||                   \
    defined(SCRIPTHOOKV_CE_PRESENT_FORWARD_ONLY) || defined(SCRIPTHOOKV_CE_MINIMAL_CALLBACK_DIAGNOSTIC) ||             \
    defined(SCRIPTHOOKV_CE_RECTANGLE_CALLBACK_DIAGNOSTIC) || defined(SCRIPTHOOKV_CE_OFFLINE_TESTS) ||                  \
    defined(SCRIPTHOOKV_CE_PRODUCTION_POLICY_TEST) || defined(SCRIPTHOOKV_CE_GRAPHICS_EXPORT_FIXTURE) ||               \
    defined(SCRIPTHOOKV_CE_GRAPHICS_WIC_ONLY_TEST)
#error Production builds cannot enable alternate test or development policy.
#endif
