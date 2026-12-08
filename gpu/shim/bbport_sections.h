// SPDX-License-Identifier: GPL-2.0-or-later
// bbport BB_SECTIONS=1 (diagnostics): time the draw recording thread spends per part of a draw,
// inclusive (nested parts count in their parent too), printed with the draw pipe statistics.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <x86intrin.h>

namespace BbSections {
enum Id : std::uint32_t {
    Packet,          ///< a whole packet of the draw pipe
    Task,            ///< ordered tasks (fences, signals, DMA, flips)
    DrawRecord,
    PrepareRenderState,
    BindResources,
    BindBuffers,
    BindTextures,
    BeginRendering,
    ResolveVertexBuffers,
    ResolveIndexBuffer,
    EmitVertexBuffers,
    UpdateDynamicState,
    DispatchRecord,
    ShaderHle,
    ObtainBuffer,
    Flush,
    Motion,          ///< object motion (bone palettes, index ranges)
    PipelineBind,    ///< Pipeline::BindResources (descriptors, push constants)
    Kick,            ///< ResetBindings and the hand-over to the Vulkan recording threads
    Preupload,
    EnsureResident,
    ObtainStream,  ///< ObtainBuffer's copy of a small read-only buffer into the stream buffer
    ObtainVram,    ///< ObtainBuffer's VRAM path (SynchronizeMemory)
    Count,
};
inline constexpr const char* Names[Count] = {
    "packet",       "tasks",       "draw",          "render state", "bind",
    "buffers",      "textures",    "begin render",  "vertex",       "index",
    "emit vertex",  "dynamic",     "dispatch",      "HLE shader",   "ObtainBuffer",
    "flush",        "motion",      "descriptors",   "kick",         "preupload",
    "EnsureResident", "stream copy", "VRAM path",
};
inline std::array<std::atomic<std::uint64_t>, Count> cycles{};

inline bool Enabled() {
    static const bool on = [] {
        const char* env = std::getenv("BB_SECTIONS");
        return env && env[0] == '1';
    }();
    return on;
}
/// Set on the draw recording thread (DrawPipe::Run): only its time is counted.
inline thread_local bool recording_thread = false;

struct Scope {
    explicit Scope(Id id_) : id{id_}, start{Enabled() && recording_thread ? __rdtsc() : 0} {}
    ~Scope() {
        if (start) {
            cycles[id].fetch_add(__rdtsc() - start, std::memory_order_relaxed);
        }
    }
    Id id;
    std::uint64_t start;
};

/// NHL 19 (BB_SECTIONS=1): the same for the GPU command thread (stage A: decoding PM4, the
/// register file, pipeline selection, the hand-over to stage B), printed per draw.
enum AId : std::uint32_t {
    ARegisters,  ///< ApplyGraphicsRegisterPacket (every packet)
    ACommands,   ///< ProcessCommands at the top of every packet
    ADraw,       ///< Rasterizer::Draw on stage A (the next three are inside it)
    APipeline,   ///< pipeline selection (PipelineCache::GetGraphicsPipeline)
    APostDraw,   ///< the hand-over to stage B (PostDraw)
    ADrawPrep,   ///< the draw preparation workers' result (NextDraw)
    APostRing,   ///< hand-over: constants copied into the ring (CollectRingBindings)
    APostReads,  ///< hand-over: vertex V#s read, pending reads noted (vertex and index data)
    APostBegin,  ///< hand-over: space in the pipe (waits while stage B is a full pipe behind)
    ACmdDrain,   ///< commands: waiting for stage B to run dry before a command
    ACmdRun,     ///< commands: running them (readbacks for faulting guest threads, etc.)
    ACount,
};
inline constexpr const char* ANames[ACount] = {
    "registers", "commands", "draw", "pipeline select", "hand-over", "prepared draw",
    "(hand-over: constants", "vertex/index reads", "pipe space)", "(commands: drain", "run)",
};
inline std::array<std::atomic<std::uint64_t>, ACount> a_cycles{};
/// Set on the GPU command thread (Liverpool::ProcessGraphics).
inline thread_local bool decoding_thread = false;

struct AScope {
    explicit AScope(AId id_) : id{id_}, start{Enabled() && decoding_thread ? __rdtsc() : 0} {}
    ~AScope() {
        if (start) {
            a_cycles[id].fetch_add(__rdtsc() - start, std::memory_order_relaxed);
        }
    }
    AId id;
    std::uint64_t start;
};
} // namespace BbSections

#define BB_SECTION_JOIN2(a, b) a##b
#define BB_SECTION_JOIN(a, b) BB_SECTION_JOIN2(a, b)
#define BB_SECTION(id) BbSections::Scope BB_SECTION_JOIN(bb_section_scope_, __LINE__){BbSections::id}
#define BB_ASECTION(id) BbSections::AScope BB_SECTION_JOIN(bb_asection_scope_, __LINE__){BbSections::id}
