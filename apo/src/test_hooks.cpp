// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Test-only instruments, compiled into osapo_test and never into the shipped DLL (the build
// lists this file only under the test target, and every export is also gated on the same
// TEST_HOOKS define that enables the log-directory override).
//
// What it measures: every allocation this module makes goes through the global operator new
// below, so OsTestResetAllocs()/OsTestAllocCount() around a run of APOProcess calls count heap
// traffic exactly - the RT rule is "zero allocations inside APOProcess", and a count is the
// only honest proof of it.
#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <new>

#include "chain_apo.h"

namespace {

std::atomic<long long> g_allocs{0};
std::atomic<bool> g_count{false};

void CountOne() noexcept {
    if (g_count.load(std::memory_order_relaxed)) {
        g_allocs.fetch_add(1, std::memory_order_relaxed);
    }
}

}  // namespace

// The DLL's own allocations only: the test executable has its own instantiations, and the
// counting is off until a test turns it on.
void* operator new(std::size_t size) {
    CountOne();
    void* p = std::malloc(size == 0 ? 1 : size);
    if (p == nullptr) throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t size) { return operator new(size); }

void* operator new(std::size_t size, std::align_val_t align) {
    CountOne();
    void* p = _aligned_malloc(size == 0 ? 1 : size, static_cast<std::size_t>(align));
    if (p == nullptr) throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t size, std::align_val_t align) {
    return operator new(size, align);
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { _aligned_free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { _aligned_free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { _aligned_free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { _aligned_free(p); }

extern "C" __declspec(dllexport) void __cdecl OsTestResetAllocs() {
    g_allocs.store(0, std::memory_order_relaxed);
    g_count.store(true, std::memory_order_relaxed);
}

extern "C" __declspec(dllexport) long long __cdecl OsTestAllocCount() {
    g_count.store(false, std::memory_order_relaxed);
    return g_allocs.load(std::memory_order_relaxed);
}

extern "C" __declspec(dllexport) int __cdecl OsTestSetBypass(void* apo, int on) {
    if (apo == nullptr) return 0;
    static_cast<librespatial::ChainApo*>(apo)->TestSetBypass(on != 0);
    return 1;
}
