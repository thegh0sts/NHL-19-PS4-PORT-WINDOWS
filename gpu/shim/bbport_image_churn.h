// SPDX-License-Identifier: GPL-2.0-or-later
// Which images the texture cache keeps making and freeing, and where in texture_cache.cpp (its line
// numbers). For the frame-rate dips on 4 GB cards (NHL 21, issue 7): in bursts 400 to 1500 MB of images a
// second were made and freed. With BB_FRAME_STATS=1 or BB_IMAGE_CHURN=1; every 5 s with 64 MiB or more.

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <source_location>
#include <string>
#include <unordered_map>
#include <vector>
#include "bbport_toggles.h"
#include "video_core/texture_cache/image_info.h"

namespace BbImageChurn {

constexpr unsigned long long Smallest = 1ull << 20; // smaller images are left out

inline std::atomic<unsigned> reused{0}; // images made from a freed one of the same kind (image.cpp)

inline bool Enabled() {
    static const bool on = [] {
        const char* env = std::getenv("BB_IMAGE_CHURN");
        return env ? env[0] != '0' : BbStats::enabled;
    }();
    return on;
}

struct Place {
    using Clock = std::chrono::steady_clock;
    unsigned long long bytes = 0;
    unsigned made = 0, freed = 0;
    std::map<unsigned, unsigned> made_at, freed_at; // line -> how often
    std::map<std::string, unsigned> looks;          // size, format, layers -> how often made
    double life_ms = 0;                             // of the freed ones, together
};

struct State {
    std::mutex mutex;
    std::unordered_map<unsigned long long, Place> places;                       // by guest address
    std::unordered_map<unsigned long long, Place::Clock::time_point> born;      // the one there now
    unsigned long long made_bytes = 0;
    unsigned made = 0, freed = 0;
    Place::Clock::time_point window = Place::Clock::now();
};
inline State& Get() {
    static State state;
    return state;
}

template <typename Counts>
std::string Join(const Counts& counts, std::size_t most) {
    std::vector<std::pair<unsigned, std::string>> sorted;
    for (const auto& [what, n] : counts) {
        if constexpr (std::is_same_v<std::decay_t<decltype(what)>, std::string>) sorted.emplace_back(n, what);
        else sorted.emplace_back(n, "line " + std::to_string(what));
    }
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::string text;
    for (std::size_t i = 0; i < std::min(most, sorted.size()); ++i) {
        text += (i ? ", " : "") + sorted[i].second + " " + std::to_string(sorted[i].first) + "x";
    }
    return text.empty() ? "-" : text;
}

// Called with every image made or freed, so a quiet window is closed by the next one.
inline void Report(State& s, Place::Clock::time_point now) {
    const double seconds = std::chrono::duration<double>(now - s.window).count();
    if (seconds < 5.0) return;
    const unsigned again = reused.exchange(0, std::memory_order_relaxed);
    if (s.made_bytes >= 64ull << 20) {
        std::printf("Image churn (%.1f s): %u images of 1 MiB or more made (%llu MiB), %u freed, %u reused; graphics memory "
                    "%llu MiB, critical %llu MiB\n",
                    seconds, s.made, s.made_bytes >> 20, s.freed, again,
                    (unsigned long long)(BbStats::gc_used_bytes.load(std::memory_order_relaxed) >> 20),
                    (unsigned long long)(BbStats::gc_critical_bytes.load(std::memory_order_relaxed) >> 20));
        std::vector<std::pair<unsigned long long, const Place*>> top;
        for (const auto& [address, place] : s.places) top.emplace_back(address, &place);
        const auto count = std::min<std::size_t>(6, top.size());
        std::partial_sort(top.begin(), top.begin() + count, top.end(),
                          [](const auto& a, const auto& b) { return a.second->bytes > b.second->bytes; });
        for (std::size_t i = 0; i < count; ++i) {
            const auto& [address, p] = top[i];
            std::printf("  %#llx: %llu MiB, made %ux (%s), freed %ux (%s), lived %.0f ms; %s\n", address, p->bytes >> 20,
                        p->made, Join(p->made_at, 4).c_str(), p->freed, Join(p->freed_at, 4).c_str(),
                        p->freed ? p->life_ms / p->freed : 0.0, Join(p->looks, 7).c_str());
        }
    }
    s.places.clear();
    s.made_bytes = 0;
    s.made = s.freed = 0;
    s.window = now;
}

inline void Made(const VideoCore::ImageInfo& info, const std::source_location& from) {
    if (!Enabled() || info.guest_size < Smallest) return;
    auto& s = Get();
    std::scoped_lock lock{s.mutex};
    const auto now = Place::Clock::now();
    Report(s, now);
    auto& p = s.places[info.guest_address];
    ++p.made;
    ++s.made;
    p.bytes += info.guest_size;
    s.made_bytes += info.guest_size;
    ++p.made_at[from.line()];
    char look[128];
    std::snprintf(look, sizeof look, "%ux%u %s layers %u levels %u%s", info.size.width, info.size.height,
                  vk::to_string(info.pixel_format).c_str(), unsigned(info.resources.layers), unsigned(info.resources.levels),
                  info.props.is_depth ? " depth" : "");
    ++p.looks[look];
    s.born[info.guest_address] = now;
}

inline void Freed(const VideoCore::ImageInfo& info, const std::source_location& from) {
    if (!Enabled() || info.guest_size < Smallest) return;
    auto& s = Get();
    std::scoped_lock lock{s.mutex};
    const auto now = Place::Clock::now();
    Report(s, now);
    auto& p = s.places[info.guest_address];
    ++p.freed;
    ++s.freed;
    ++p.freed_at[from.line()];
    if (const auto it = s.born.find(info.guest_address); it != s.born.end()) {
        p.life_ms += std::chrono::duration<double, std::milli>(now - it->second).count();
    }
}

} // namespace BbImageChurn
