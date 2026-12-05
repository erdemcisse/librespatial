// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// The re-blocking adapter: the engine's period is not 128 frames, the chain renders exactly
// 128. Whatever block sizes arrive, the rendered stream has to be the same one the chain would
// have produced from 128-frame blocks, delayed by one block - and the adapter must not allocate
// while it does it.
//
// usage: os_m2_adapter

#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

#include "m2_check.h"
#include "os/chain.h"
#include "os/procedural.h"
#include "reblock.h"

namespace {

// Counts allocations so the RT claim is a number, not a promise (the same idiom as m2_chain).
std::atomic<long long> g_allocs{0};
std::atomic<bool> g_count{false};

constexpr os::usize kTotalFrames = 4096 + 37;  // not a multiple of 128 on purpose
constexpr os::usize kCapacity = 2048;

std::vector<float> MakeSignal(os::usize frames) {
    std::vector<float> out(frames * 2);
    os::u32 state = 0x12345678u;
    for (os::usize i = 0; i < out.size(); ++i) {
        state = state * 1664525u + 1013904223u;
        const float unit = static_cast<float>((state >> 8) & 0xFFFFu) / 65535.0f;  // [0, 1]
        out[i] = (unit - 0.5f) * 0.5f;                                            // [-0.25, 0.25]
    }
    return out;
}

os::ChainConfig StereoConfig() {
    os::ChainConfig cfg;
    cfg.sample_rate = 48000;
    cfg.channels = 2;
    cfg.channel_mask = os::kMaskStereo;
    cfg.block = os::kBlockFrames;
    return cfg;
}

struct ChainContext {
    os::ProcessingChain* chain = nullptr;
};

void RunChainBlock(void* ctx, const float* const* in, float* const* out) noexcept {
    static_cast<ChainContext*>(ctx)->chain->process(in, out);
}

// Reference: the same signal handed to the chain in 128-frame blocks, zero-padded at the end.
std::vector<float> RenderDirect(const std::vector<float>& signal, os::usize frames,
                                const os::OshrSet& set) {
    os::ProcessingChain chain;
    std::string error;
    if (!chain.prepare(StereoConfig(), set, &error)) {
        std::printf("FAIL chain prepare: %s\n", error.c_str());
        return {};
    }
    const os::usize channels = 2;
    std::vector<float> planar_in(channels * os::kBlockFrames, 0.0f);
    std::vector<float> planar_out(channels * os::kBlockFrames, 0.0f);
    const float* in_ptrs[2] = {planar_in.data(), planar_in.data() + os::kBlockFrames};
    float* out_ptrs[2] = {planar_out.data(), planar_out.data() + os::kBlockFrames};
    std::vector<float> rendered(frames * channels, 0.0f);
    for (os::usize base = 0; base < frames; base += os::kBlockFrames) {
        for (os::usize n = 0; n < os::kBlockFrames; ++n) {
            const os::usize at = base + n;
            for (os::usize ch = 0; ch < channels; ++ch) {
                planar_in[ch * os::kBlockFrames + n] =
                    at < frames ? signal[at * channels + ch] : 0.0f;
            }
        }
        chain.process(in_ptrs, out_ptrs);
        for (os::usize n = 0; n < os::kBlockFrames; ++n) {
            const os::usize at = base + n;
            if (at >= frames) break;
            for (os::usize ch = 0; ch < channels; ++ch) {
                rendered[at * channels + ch] = planar_out[ch * os::kBlockFrames + n];
            }
        }
    }
    return rendered;
}

// Adapter: the same signal in blocks of the given size, through a fresh chain.
std::vector<float> RenderViaAdapter(const std::vector<float>& signal, os::usize frames,
                                    const os::OshrSet& set, const std::vector<os::usize>& sizes,
                                    bool* prepared) {
    os::ProcessingChain chain;
    std::string error;
    *prepared = chain.prepare(StereoConfig(), set, &error);
    if (!*prepared) return {};
    librespatial::Reblocker adapter;
    if (!adapter.prepare(2, kCapacity)) {
        *prepared = false;
        return {};
    }
    ChainContext ctx{&chain};
    std::vector<float> stream(signal.begin(), signal.end());
    std::vector<float> rendered(frames * 2, 0.0f);
    os::usize at = 0;
    os::usize turn = 0;
    while (at < frames) {
        os::usize chunk = sizes[turn % sizes.size()];
        if (chunk > frames - at) chunk = frames - at;
        adapter.process(stream.data() + at * 2, chunk, &RunChainBlock, &ctx);
        for (os::usize n = 0; n < chunk; ++n) {
            for (os::usize ch = 0; ch < 2; ++ch) {
                rendered[(at + n) * 2 + ch] = stream[(at + n) * 2 + ch];
            }
        }
        at += chunk;
        ++turn;
    }
    return rendered;
}

}  // namespace

void* operator new(std::size_t bytes) {
    if (g_count.load(std::memory_order_relaxed)) g_allocs.fetch_add(1);
    void* p = std::malloc(bytes == 0 ? 1 : bytes);
    if (p == nullptr) throw std::bad_alloc();
    return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

int main() {
    const os::OshrSet set = os::make_procedural_set(48000);
    const std::vector<float> signal = MakeSignal(kTotalFrames);
    const std::vector<float> reference = RenderDirect(signal, kTotalFrames, set);
    m2test::check_true(!reference.empty(), "the reference chain renders", "ok");
    if (reference.empty()) return m2test::finish("m2_adapter");

    m2test::check(librespatial::Reblocker::kLatencyFrames == 128,
                  "the adapter adds exactly one chain block", librespatial::Reblocker::kLatencyFrames,
                  128.0);

    const os::usize sizes[] = {1, 127, 128, 129, 480, 481, 2048};
    int wrong = 0;
    double worst = 0.0;
    for (os::usize size : sizes) {
        bool prepared = false;
        const std::vector<float> got =
            RenderViaAdapter(signal, kTotalFrames, set, std::vector<os::usize>{size}, &prepared);
        if (!prepared || got.size() != reference.size()) {
            ++wrong;
            continue;
        }
        for (os::usize n = 0; n < os::usize{128} * 2; ++n) {
            if (got[n] != 0.0f) ++wrong;  // the first block is the adapter's latency: silence
        }
        for (os::usize i = os::usize{128} * 2; i < reference.size(); ++i) {
            const float delta = got[i] > reference[i - 256] ? got[i] - reference[i - 256]
                                                            : reference[i - 256] - got[i];
            if (delta > worst) worst = static_cast<double>(delta);
            if (got[i] != reference[i - 256]) ++wrong;
        }
    }
    m2test::check(wrong == 0, "every block size matches the direct 128-frame render", wrong, 0.0);
    m2test::check(worst == 0.0, "the match is bit-exact, not approximate", worst, 0.0);

    // A mixed sequence - what a glitching engine actually looks like.
    bool mixed_prepared = false;
    const std::vector<os::usize> mixed = {480, 1, 127, 129, 481, 128, 2048, 3};
    const std::vector<float> mixed_out =
        RenderViaAdapter(signal, kTotalFrames, set, mixed, &mixed_prepared);
    int mixed_wrong = 0;
    if (!mixed_prepared) {
        mixed_wrong = 1;
    } else {
        for (os::usize i = 256; i < reference.size(); ++i) {
            if (mixed_out[i] != reference[i - 256]) ++mixed_wrong;
        }
    }
    m2test::check(mixed_wrong == 0, "a mixed block-size sequence matches as well", mixed_wrong, 0.0);

    // The RT claim: no allocation inside process().
    {
        os::ProcessingChain chain;
        std::string error;
        bool prepared = chain.prepare(StereoConfig(), set, &error);
        librespatial::Reblocker adapter;
        prepared = adapter.prepare(2, kCapacity) && prepared;
        ChainContext ctx{&chain};
        std::vector<float> stream(signal.begin(), signal.end());
        m2test::check_true(prepared, "adapter and chain prepare", prepared ? "ok" : error.c_str());
        if (prepared) {
            g_allocs.store(0, std::memory_order_relaxed);
            g_count.store(true, std::memory_order_relaxed);
            os::usize at = 0;
            while (at < kTotalFrames) {
                os::usize chunk = mixed[at % mixed.size()];
                if (chunk > kTotalFrames - at) chunk = kTotalFrames - at;
                adapter.process(stream.data() + at * 2, chunk, &RunChainBlock, &ctx);
                at += chunk;
            }
            g_count.store(false, std::memory_order_relaxed);
            const long long allocs = g_allocs.load(std::memory_order_relaxed);
            m2test::check(allocs == 0, "process() allocates nothing", static_cast<double>(allocs),
                          0.0);
        }
    }

    // A block larger than the capacity is refused by the contract (the APO sizes the capacity
    // from the largest descriptor it has seen); prepare() must at least report its capacity.
    {
        librespatial::Reblocker adapter;
        m2test::check(adapter.prepare(2, 480), "prepare accepts a 480-frame capacity", 480.0, 480.0);
        m2test::check(adapter.capacity_frames() == 480, "capacity is what was asked for",
                      static_cast<double>(adapter.capacity_frames()), 480.0);
        m2test::check(!adapter.prepare(0, 480), "prepare refuses zero channels", 0.0, 0.0);
    }

    return m2test::finish("m2_adapter");
}
