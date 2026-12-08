// SPDX-License-Identifier: GPL-2.0-or-later
// bbport: small read-only guest buffers (constants) copied by the GPU command thread (stage A of
// the draw pipeline, vk_draw_pipe.h) into this ring, so the draw recording thread only binds
// them. Positions are monotonic byte counts; a region is reused once the submission that
// recorded its last draw has completed on the GPU. Stage B stamps each packet it records with
// the submission tick (Stamp), stage A retires stamps whose tick the GPU has passed.

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <limits>
#include <chrono>
#include <cstdlib>
#include <cstdio>

#include "common/assert.h"
#include "common/types.h"
#include "video_core/buffer_cache/buffer.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

namespace Vulkan {

class ConstantRing {
public:
    static constexpr u64 Capacity = 32ull << 20;

    ConstantRing(const Instance& instance, Scheduler& scheduler_)
        : scheduler{scheduler_},
          buffer{instance, 0, Capacity, VideoCore::MemoryType::Stream, "bbport constant ring"} {
        ASSERT(!buffer.mapped_data.empty());
    }

    [[nodiscard]] vk::Buffer Handle() const noexcept {
        return buffer.Handle();
    }

    /// Stage A: `size` bytes at `alignment`; returns the ring offset, or nullopt when the ring is
    /// still in use by the GPU (the caller leaves the binding to stage B).
    std::optional<u64> Allocate(u64 size, u64 alignment) {
        u64 at = (position + alignment - 1) & ~(alignment - 1);
        if (at % Capacity + size > Capacity) {
            at += Capacity - at % Capacity; // wrap to the ring start
        }
        const auto in_use = [&] {
            return at + size > Capacity && at + size - Capacity > Limit();
        };
        if (in_use()) {
            Retire();
            if (in_use()) {
                ReportFull(at, size);
                return std::nullopt;
            }
        }
        last_allocation = at;
        position = at + size;
        return at % Capacity;
    }

    /// NHL 19 (stage A): where the last Allocate put its bytes, as a ring position (ReuseFloor).
    [[nodiscard]] u64 LastAllocation() const noexcept {
        return last_allocation;
    }
    /// Stage A: whether bytes written at ring position `at` are still there and will stay for a
    /// packet built now: no allocation has come near their next lap.
    [[nodiscard]] bool Holds(u64 at) const noexcept {
        return position - at < Capacity / 2;
    }
    /// Stage A: the packet being built binds the earlier copy at ring position `at` again. Until
    /// that packet is done on the GPU (EndPacket), nothing is allocated over it: regions retire in
    /// position order, and a later region's completion would otherwise free this one early.
    void NoteReuse(u64 at) noexcept {
        pending_floor = std::min(pending_floor, at);
    }
    /// Stage A, once the packet's allocations end at `end` (Position()): its reuse floor holds
    /// until the ring retires past `end`. Kept as a monotonic queue: the front is the lowest floor.
    void EndPacket(u64 end) {
        if (pending_floor == NoFloor) {
            return;
        }
        while (!floors.empty() && floors.back().floor >= pending_floor) {
            floors.pop_back();
        }
        floors.push_back({end, pending_floor});
        pending_floor = NoFloor;
    }

    [[nodiscard]] u8* Data(u64 offset) noexcept {
        return buffer.mapped_data.data() + offset;
    }

    /// Stage A, after writing: makes the bytes visible to the GPU.
    void Flush(u64 offset, u64 size) {
        buffer.Flush(offset, size);
    }

    /// Stage A: the position the next packet's allocations end at.
    [[nodiscard]] u64 Position() const noexcept {
        return position;
    }

    /// Stage B, after recording a packet whose allocations end at `end`. Stamps of one
    /// submission tick are merged: only the last end per tick is published.
    void Stamp(u64 end) {
        // NHL 19: the pending stamp goes out once its tick is over, also when this packet
        // allocated nothing (end unchanged). It used to wait for an end that differed, and when
        // the ring filled up no packet allocated any more: the last region was never retired and
        // the ring stayed full for the rest of the run (from a match's pre-game on, 2026-12-08:
        // every constant buffer left to the draw recording thread).
        const u64 tick = scheduler.CurrentTick();
        if (tick != pending_tick && pending_end != last_published) {
            Publish(pending_end, pending_tick);
        }
        if (end == pending_end) {
            return;
        }
        pending_end = end;
        pending_tick = tick;
    }

private:
    /// What may be overwritten: below the retired position and below every floor still in use.
    u64 Limit() {
        while (!floors.empty() && floors.front().end <= retired) {
            floors.pop_front();
        }
        u64 limit = std::min(retired, pending_floor);
        if (!floors.empty()) {
            limit = std::min(limit, floors.front().floor);
        }
        return limit;
    }

    /// NHL 19 (BB_SECTIONS): why the ring is full, once every 5 s while it is.
    void ReportFull(u64 at, u64 size) {
        static const bool on = [] {
            const char* env = std::getenv("BB_SECTIONS");
            return env && env[0] == '1';
        }();
        if (!on) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now - last_report < std::chrono::seconds(5)) {
            return;
        }
        last_report = now;
        const u64 tail = stamps_tail.load(std::memory_order_acquire);
        const u64 head = stamps_head.load(std::memory_order_acquire);
        const auto& oldest = stamps[tail % stamps.size()];
        auto* semaphore = scheduler.GetWorkSemaphore();
        std::printf("Constant ring full: allocation %llu KB at %llu MB (ring %llu MB), retired up to "
                    "%llu MB (%llu MB behind); stamps %llu queued (tail %llu, head %llu), oldest "
                    "end %llu MB tick %llu; GPU at tick %llu, recording tick %llu\n",
                    (unsigned long long)(size >> 10), (unsigned long long)(at >> 20),
                    (unsigned long long)(Capacity >> 20), (unsigned long long)(retired >> 20),
                    (unsigned long long)((at - retired) >> 20), (unsigned long long)(head - tail),
                    (unsigned long long)tail, (unsigned long long)head,
                    (unsigned long long)(head > tail ? oldest.end >> 20 : 0),
                    (unsigned long long)(head > tail ? oldest.tick : 0),
                    (unsigned long long)semaphore->KnownGpuTick(),
                    (unsigned long long)scheduler.CurrentTick());
        std::fflush(stdout);
    }

    void Publish(u64 end, u64 tick) {
        const u64 at = stamps_head.load(std::memory_order_relaxed);
        if (at - stamps_tail.load(std::memory_order_acquire) >= stamps.size()) {
            return; // full: this region retires with a later stamp
        }
        stamps[at % stamps.size()] = {end, tick};
        stamps_head.store(at + 1, std::memory_order_release);
        last_published = end;
    }

    void Retire() {
        auto* semaphore = scheduler.GetWorkSemaphore();
        semaphore->Refresh();
        u64 at = stamps_tail.load(std::memory_order_relaxed);
        const u64 head = stamps_head.load(std::memory_order_acquire);
        while (at < head && semaphore->IsFree(stamps[at % stamps.size()].tick)) {
            retired = stamps[at % stamps.size()].end;
            ++at;
        }
        stamps_tail.store(at, std::memory_order_release);
    }

    struct StampEntry {
        u64 end;
        u64 tick;
    };
    Scheduler& scheduler;
    VideoCore::Buffer buffer;
    u64 position = 0;     ///< stage A
    u64 retired = 0;      ///< stage A: the GPU is done with everything before this
    u64 pending_end = 0, pending_tick = 0, last_published = 0; ///< stage B
    std::array<StampEntry, 1024> stamps{};
    // NHL 19 (stage A): ring copies bound again by later packets (NoteReuse, EndPacket).
    struct Floor {
        u64 end;   ///< the reusing packet's allocations end here: done once retired passes it
        u64 floor; ///< the lowest ring position it binds
    };
    static constexpr u64 NoFloor = std::numeric_limits<u64>::max();
    std::deque<Floor> floors;
    u64 pending_floor = NoFloor;
    u64 last_allocation = 0;
    std::chrono::steady_clock::time_point last_report{};
    alignas(64) std::atomic<u64> stamps_head{0}; ///< stage B writes
    alignas(64) std::atomic<u64> stamps_tail{0}; ///< stage A reads
};

} // namespace Vulkan
