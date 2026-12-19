#pragma once
// Turns native stack exhaustion in recursive code into a catchable RecursionError.
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace lucy {

// Lowest address recursive code may reach on this thread (stacks grow downwards).
inline std::uintptr_t stack_floor() {
    constexpr std::size_t margin = 256 * 1024;
    std::uintptr_t low = 0;
#if defined(_WIN32)
    // VirtualQuery is available on every supported Windows version and avoids
    // SDK-version-dependent APIs and unsafe GetProcAddress function-pointer casts.
    char marker = 0;
    MEMORY_BASIC_INFORMATION region{};
    if (VirtualQuery(&marker, &region, sizeof(region)) != 0 && region.AllocationBase) {
        const void* allocation = region.AllocationBase;
        std::uintptr_t cursor = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        while (cursor > 0) {
            MEMORY_BASIC_INFORMATION previous{};
            if (VirtualQuery(reinterpret_cast<const void*>(cursor - 1),
                             &previous, sizeof(previous)) == 0 ||
                previous.AllocationBase != allocation) {
                break;
            }
            cursor = reinterpret_cast<std::uintptr_t>(previous.BaseAddress);
        }
        low = cursor;
    }
#elif defined(__APPLE__)
    const pthread_t self = pthread_self();
    low = reinterpret_cast<std::uintptr_t>(pthread_get_stackaddr_np(self)) - pthread_get_stacksize_np(self);
#elif defined(__linux__)
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) == 0) {
        void* address = nullptr;
        std::size_t size = 0;
        if (pthread_attr_getstack(&attr, &address, &size) == 0)
            low = reinterpret_cast<std::uintptr_t>(address);
        pthread_attr_destroy(&attr);
    }
#endif
    return low ? low + margin : 0;
}

inline void check_stack() {
    thread_local const std::uintptr_t floor = stack_floor();
    // A local's address is unreliable under AddressSanitizer (fake stacks).
#if defined(__GNUC__) || defined(__clang__)
    const void* position = __builtin_frame_address(0);
#else
    char marker = 0;
    const void* position = &marker;
#endif
    if (reinterpret_cast<std::uintptr_t>(position) < floor)
        throw std::runtime_error("RecursionError: nesting is too deep for the native stack");
}

} // namespace lucy
