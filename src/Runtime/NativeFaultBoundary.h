#pragma once
#include <windows.h>
#include <exception>
namespace scripthookv_ce::runtime {
// Contain only known synchronous handler faults. Never swallow stack overflow,
// debugger exceptions, asynchronous failures or C++ EH through an SEH filter.
inline int NativeFaultFilter(unsigned code) noexcept {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_INT_OVERFLOW:
        return EXCEPTION_EXECUTE_HANDLER;
    default:
        return EXCEPTION_CONTINUE_SEARCH;
    }
}
inline unsigned InvokeNativeGuarded(void (*handler)(void *), void *context) {
    __try {
        handler(context);
        return 0;
    } __except (NativeFaultFilter(GetExceptionCode())) {
        return GetExceptionCode();
    }
}
inline unsigned InvokeNativeContained(void (*handler)(void *), void *context) {
    try {
        return InvokeNativeGuarded(handler, context);
    } catch (const std::exception &) {
        return 0xe06d7363;
    } // Diagnosed C++ standard exception, not SEH suppression.
}
} // namespace scripthookv_ce::runtime
