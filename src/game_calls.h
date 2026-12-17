#pragma once

#include "guest_abi/guest_abi.h"

#include <cstdio>
#include <cstdlib>

// These symbols are compiled locally from the player's RSPE01 revision 1
// extract. Calls from overridden entries use the original symbol directly
// to avoid recursive dispatch.
extern "C" {
void func_800A3244(CpuContext*);
void func_801FB4A8(CpuContext*);
void func_80217B2C(CpuContext*);
void func_80218E84(CpuContext*);
void func_80219AFC(CpuContext*);
void func_80219DE8(CpuContext*);
void func_80219F0C(CpuContext*);
void func_8021A3BC(CpuContext*);
void func_8021A5C8(CpuContext*);
void func_8021A5E4(CpuContext*);
void func_8021BC9C(CpuContext*);
void func_8021BCA8(CpuContext*);
void func_8021BCB4(CpuContext*);
void func_8021BCC0(CpuContext*);
void func_8021C0DC(CpuContext*);
void func_8021C1D4(CpuContext*);
void func_8021C4BC(CpuContext*);
void func_8021C9D4(CpuContext*);
void func_8021CB60(CpuContext*);
void func_8021CBF4(CpuContext*);
void func_8021CC18(CpuContext*);
void func_8021D194(CpuContext*);
void func_8021D200(CpuContext*);
void func_8021D634(CpuContext*);
void func_8021D8AC(CpuContext*);
void func_8021DB78(CpuContext*);
void func_8021DB80(CpuContext*);
void func_80220A60(CpuContext*);
void func_80220AD4(CpuContext*);
void func_80220B38(CpuContext*);
void func_80220D34(CpuContext*);
void func_80220D88(CpuContext*);
void func_80220DF0(CpuContext*);
void func_80220E44(CpuContext*);
void func_80220E98(CpuContext*);
void func_80220EEC(CpuContext*);
void func_80220F88(CpuContext*);
void func_802210D0(CpuContext*);
void func_80221664(CpuContext*);
void func_802229B8(CpuContext*);
void func_80222A70(CpuContext*);
void func_8022ECE0(CpuContext*);
void func_8022EE0C(CpuContext*);
void func_8023198C(CpuContext*);
void func_80242EB0(CpuContext*);
void func_80243990(CpuContext*);
void func_802449D4(CpuContext*);
void func_802449E8(CpuContext*);
void func_80249B08(CpuContext*);
}

namespace six {
using Address = uint32_t;
using Entry = void (*)(CpuContext*);

inline uint32_t Read(Address addr) { return MemoryInline::FlatRead32(addr); }
inline float Real(Address addr) { return MemoryInline::FlatReadFloat32(addr); }
inline void Write(Address addr, uint32_t value) { MemoryInline::FlatWrite32(addr, value); }
inline void SetCoord(Address addr, float value) { MemoryInline::FlatWriteFloat32(addr, value); }

[[noreturn]] inline void Fail(const char* message) {
    std::fprintf(stderr, "[six] %s\n", message);
    std::_Exit(1);
}

// Use the current guest stack and runtime context. Preserve the original
// caller's outputs, including volatile registers, around the extra calls.
inline uint32_t Call(CpuContext* cpu, Entry fn, uint32_t r3, uint32_t r4 = 0,
                     uint32_t r5 = 0, uint32_t r6 = 0, float f1 = 0, float f2 = 0) {
    const auto saved = *cpu;
    cpu->gpr[3] = r3;
    cpu->gpr[4] = r4;
    cpu->gpr[5] = r5;
    cpu->gpr[6] = r6;
    cpu->fpr[1].d = f1;
    cpu->fpr[2].d = f2;
    fn(cpu);
    const auto result = cpu->gpr[3];
    *cpu = saved;
    return result;
}

inline Address Construct(CpuContext* cpu, uint32_t bytes, Entry constructor, uint32_t arg = 0) {
    const Address storage = Call(cpu, func_800A3244, bytes);
    if (!storage) Fail("Tennis scene heap exhausted while creating a player.");
    return Call(cpu, constructor, storage, arg);
}
} // namespace six
