// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version; see license.txt.
#pragma once

#include <array>
#include <bit>
#include <memory>
#include <vector>
#include <nihstro/shader_bytecode.h>
#include "video_core/pica/regs_rasterizer.h"
#include "video_core/pica/regs_shader.h"
#include "video_core/pica/shader_setup.h"

namespace Vulkan::ReadyVertexPolicy {

// CodexAstraUlt: Only physical W has the reproduced never-written initial-value
// disagreement: CPU output registers start at zero, generated GPU outputs at
// (0,0,0,1). Compose packed outputs and last-writer semantic mapping; unmapped
// semantics and padding slots are not reads of a physical output register.
// CodexAstraLocal: Audit the recovered guard against ShaderUnit::WriteOutput,
// OutputVertex and GetSemanticMaps. All use ascending packed outputs followed by
// component order, so only the final source of each consumed semantic matters.
inline u16 ConsumedOutputW(const Pica::ShaderRegs& shader,
                          const Pica::RasterizerRegs& rasterizer) {
    const u32 count = rasterizer.vs_output_total;
    // CodexAstraLocal: Value() extracts the 16 physical output bits; reserved
    // bits in the backing register must not name nonexistent output registers.
    u32 mask = shader.output_mask.Value();
    if (count > std::size(rasterizer.vs_output_attributes) ||
        std::popcount(mask) < static_cast<int>(count))
        return 0; // CodexAstraLocal: Incomplete transport remains outside this narrow guard.

    std::array<u8, 24> sources;
    sources.fill(64);
    for (u32 attribute = 0; attribute < count; ++attribute) {
        const u32 reg = std::countr_zero(mask);
        mask &= mask - 1;
        const auto mapping = rasterizer.vs_output_attributes[attribute];
        const std::array<u32, 4> semantics{
            mapping.map_x, mapping.map_y, mapping.map_z, mapping.map_w};
        for (u32 component = 0; component < 4; ++component) {
            if (semantics[component] < sources.size())
                sources[semantics[component]] = static_cast<u8>(reg * 4 + component);
        }
    }
    u16 consumed = 0;
    for (u32 semantic = 0; semantic < sources.size(); ++semantic) {
        if (semantic == 17 || semantic == 21)
            continue; // CodexAstraLocal: OutputVertex padding is not read by generated EmitVtx.
        const u32 source = sources[semantic];
        if (source < 64 && source % 4 == 3)
            consumed |= static_cast<u16>(1U << (source / 4));
    }
    return consumed;
}

// CodexAstraUlt: This is a conservative union of POSSIBLE writes across ALL
// words, including unreachable code and both sides of branches. Absence proves
// the lane stays zero on CPU. Presence does not prove per-invocation writes or
// general parity: conditional output/temp/address/condition carry remains open.
// CodexAstraLocal: Match nihstro's separate common/MAD destination layouts and
// reversed destination-mask order. CMP/MOVA have no output destination. Unknown
// words cancel this absence proof, including unknown words after END; no control
// flow, entry-point, uniform or per-vertex reachability claim is made here.
inline u16 PossibleOutputWWrites(const Pica::ProgramCode& program,
                                const Pica::SwizzleData& swizzles) {
    using nihstro::OpCode;
    u16 written = 0;
    for (const u32 word : program) {
        const nihstro::Instruction instruction{word};
        const auto opcode = instruction.opcode.Value();
        const auto info = opcode.GetInfo();
        u32 destination, descriptor;
        if (info.type == OpCode::Type::Arithmetic && (info.subtype & OpCode::Info::Dest)) {
            destination = instruction.common.dest.Value();
            descriptor = instruction.common.operand_desc_id;
        } else if (info.type == OpCode::Type::MultiplyAdd) {
            destination = instruction.mad.dest.Value();
            descriptor = instruction.mad.operand_desc_id;
        } else if (info.type == OpCode::Type::Unknown) {
            return 0xffff; // CodexAstraLocal: Unknown words cannot establish absence of writes.
        } else {
            continue; // CodexAstraLocal: Includes CMP/MOVA, which do not write output registers.
        }
        if (destination < 16 &&
            nihstro::SwizzlePattern{swizzles[descriptor]}.DestComponentEnabled(3))
            written |= static_cast<u16>(1U << destination);
    }
    return written;
}

// CodexAstraUlt: Bound immutable memoization to the optional program budget.
// FIFO replacement never changes admission; it only causes another bounded scan.
// FableAi: A hit is decided by the two 64-bit content hashes alone. The earlier version
// also stored each program and compared all 32 KiB of it on every hit, which is every
// draw that consumes W: on the Thor that compare was 4.4% of the emulation thread in
// Sonic & All-Stars Racing Transformed (Combo, 2x), a scene that thread limits.
// ShaderSetup recomputes both hashes whenever the guest writes program or swizzle
// words, and Azahar's own shader JIT and shader caches already identify a program by
// these hashes, so the memo now trusts exactly what the rest of the renderer trusts.
// An entry is 24 bytes and is stored in place, so a hit allocates and copies nothing.
template <std::size_t Capacity = 128>
class OutputWriteMemo {
    static_assert(Capacity > 0);
public:
    // FableAi: Emulation thread, once per GPU-vertex admission check. Returns the mask
    // of output registers whose W the program may write; scans the program only on a
    // miss. Touches nothing but this memo.
    u16 Get(const Pica::ProgramCode& program, const Pica::SwizzleData& swizzles,
            u64 program_hash, u64 swizzle_hash) {
        // FableAi: Consecutive draws nearly always share a shader; check that one first.
        if (last < entries.size() && entries[last].program_hash == program_hash &&
            entries[last].swizzle_hash == swizzle_hash) {
            ++hits;
            return entries[last].written;
        }
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].program_hash == program_hash &&
                entries[i].swizzle_hash == swizzle_hash) {
                ++hits;
                last = i;
                return entries[i].written;
            }
        }
        ++scans;
        const Entry entry{program_hash, swizzle_hash, PossibleOutputWWrites(program, swizzles)};
        if (entries.size() < Capacity) {
            last = entries.size();
            entries.push_back(entry);
        } else {
            entries[next] = entry;
            last = next;
            next = (next + 1) % Capacity;
        }
        return entry.written;
    }
    std::size_t Size() const { return entries.size(); }
    u64 Hits() const { return hits; }
    u64 Scans() const { return scans; }

private:
    struct Entry {
        u64 program_hash{}, swizzle_hash{};
        u16 written{};
    };
    std::vector<Entry> entries;
    std::size_t next{}, last{};
    u64 hits{}, scans{};
};

} // CodexAstraLocal: namespace Vulkan::ReadyVertexPolicy
