#pragma once
#include "EntityPoolBuildPolicy.h"
#if defined(SCRIPTHOOKV_CE_ENTITY_POOL_BACKEND)
#include "DevelopmentEntityPools3889.h"
#include "NativeFaultBoundary.h"
namespace scripthookv_ce::runtime::development_pools3889 {
// Transport only. Caller needs the synchronous validated owner turn, fresh
// slot/code/page checks and no yield. SEH cannot undo a GTA allocation/mutation.
inline bool AddressToEntitySeh(std::uintptr_t function, std::uintptr_t entity, int &result) {
    __try {
        result = reinterpret_cast<AddressToEntity>(function)(entity);
        return true;
    } __except (NativeFaultFilter(GetExceptionCode())) {
        result = 0;
        return false;
    }
}
inline bool GetEntityAddressSeh(std::uintptr_t function, int handle, std::uintptr_t &result) {
    __try {
        result = reinterpret_cast<GetEntityAddress>(function)(handle);
        return true;
    } __except (NativeFaultFilter(GetExceptionCode())) {
        result = 0;
        return false;
    }
}
// Keep C++ unwinding outside the SEH functions (MSVC C2712). /EHsc catch does
// not swallow SEH that NativeFaultFilter deliberately continues searching.
inline bool CallAddressToEntity(std::uintptr_t function, std::uintptr_t entity, int &result) noexcept {
    try {
        return AddressToEntitySeh(function, entity, result);
    } catch (...) {
        result = 0;
        return false;
    }
}
inline bool CallGetEntityAddress(std::uintptr_t function, int handle, std::uintptr_t &result) noexcept {
    try {
        return GetEntityAddressSeh(function, handle, result);
    } catch (...) {
        result = 0;
        return false;
    }
}
} // namespace scripthookv_ce::runtime::development_pools3889
#endif
