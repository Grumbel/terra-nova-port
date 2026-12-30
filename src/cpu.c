/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */

/* An interpreter for 32-bit protected-mode programs in ring 0. It has no
   paging, no privileges and no checks of segment limits, and calculates with
   64 instead of 80 bits in the FPU. It comes from Papyrus Legends, where
   random instructions gave the same results as in Unicorn. */
#include "cpu.h"
#include "guest.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define LIKELY(x) __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define INLINE static inline __attribute__((always_inline))
#define COLD static __attribute__((noinline, cold))

enum {
    FLAG_C = 1,
    FLAG_P = 4,
    FLAG_A = 0x10,
    FLAG_Z = 0x40,
    FLAG_S = 0x80,
    FLAG_D = 0x400,
    FLAG_O = 0x800,
    MEMORY = RAM_SIZE + VIDEO_MEMORY,
    BEHIND = WINDOW + WINDOW_SIZE,
};

/* Memory */

/* The program goes on until the end of the block, and then stops. */
COLD void invalid(Cpu *c, CpuAccess access, uint32_t address)
{
    if (!c->error)
        c->calls.invalid(c, access, address, c->calls.user);
    c->error = CPU_BAD_MEMORY;
    c->stop = true;
}

/* The host address of a range within one kind of memory, or a null pointer */
static uint8_t *host(const Cpu *c, uint32_t address, uint32_t size)
{
    if (address >= BEHIND && address < RAM_SIZE)
        return size <= RAM_SIZE - address ? c->memory + address : NULL;
    if (address >= FRAMEBUFFER && address - FRAMEBUFFER < VIDEO_MEMORY)
        return size <= VIDEO_MEMORY - (address - FRAMEBUFFER)
                   ? c->memory + RAM_SIZE + (address - FRAMEBUFFER)
                   : NULL;
    if (address >= WINDOW && address < BEHIND)
        return size <= BEHIND - address ? c->window + (address - WINDOW) : NULL;
    return address < WINDOW && size <= WINDOW - address ? c->memory + address : NULL;
}

/* Video memory and the first megabyte, also across the border of two kinds */
static __attribute__((noinline)) uint64_t read_other(Cpu *c, uint32_t address, uint32_t size)
{
    uint64_t value = 0;
    const uint8_t *p = host(c, address, size);
    if (p) {
        memcpy(&value, p, size);
        return value;
    }
    for (uint32_t i = 0; i < size; i++) {
        if (!(p = host(c, address + i, 1))) {
            invalid(c, CPU_READ, address + i);
            return 0;
        }
        value |= (uint64_t)*p << 8 * i;
    }
    return value;
}

static __attribute__((noinline)) void write_other(Cpu *c, uint32_t address, uint64_t value,
                                                  uint32_t size)
{
    uint8_t *p = host(c, address, size);
    if (p) {
        memcpy(p, &value, size);
        return;
    }
    for (uint32_t i = 0; i < size; i++) {
        if (!(p = host(c, address + i, 1))) {
            invalid(c, CPU_WRITE, address + i);
            return;
        }
        *p = value >> 8 * i;
    }
}

/* The program and its heap are behind the first megabyte. */
#define ACCESS(bits, type) \
    INLINE type read##bits(Cpu *c, uint32_t address) \
    { \
        type value; \
        if (UNLIKELY(address - BEHIND > RAM_SIZE - BEHIND - sizeof value)) \
            return (type)read_other(c, address, sizeof value); \
        memcpy(&value, c->memory + address, sizeof value); \
        return value; \
    } \
    INLINE void write##bits(Cpu *c, uint32_t address, type value) \
    { \
        if (UNLIKELY(address - BEHIND > RAM_SIZE - BEHIND - sizeof value)) \
            write_other(c, address, value, sizeof value); \
        else \
            memcpy(c->memory + address, &value, sizeof value); \
    }

ACCESS(8, uint8_t)
ACCESS(16, uint16_t)
ACCESS(32, uint32_t)
ACCESS(64, uint64_t)

INLINE uint32_t fetch32(const uint8_t *at)
{
    uint32_t value;
    memcpy(&value, at, 4);
    return value;
}

INLINE uint16_t fetch16(const uint8_t *at)
{
    uint16_t value;
    memcpy(&value, at, 2);
    return value;
}

/* Registers */

INLINE uint8_t get8(const Cpu *c, unsigned index)
{
    return (uint8_t)(c->r[index & 3] >> (index & 4) * 2);
}

INLINE void set8(Cpu *c, unsigned index, uint8_t value)
{
    unsigned shift = (index & 4) * 2;
    uint32_t *r = &c->r[index & 3];
    *r = (*r & ~(0xffu << shift)) | (uint32_t)value << shift;
}

INLINE uint16_t get16(const Cpu *c, unsigned index)
{
    return (uint16_t)c->r[index];
}

INLINE void set16(Cpu *c, unsigned index, uint16_t value)
{
    c->r[index] = (c->r[index] & 0xffff0000) | value;
}

INLINE uint32_t get32(const Cpu *c, unsigned index)
{
    return c->r[index];
}

INLINE void set32(Cpu *c, unsigned index, uint32_t value)
{
    c->r[index] = value;
}

/* Flags */

INLINE uint32_t flag_c(const Cpu *c) { return c->carries >> 31; }
INLINE uint32_t flag_o(const Cpu *c) { return (c->carries ^ c->carries << 1) >> 31; }
INLINE uint32_t flag_z(const Cpu *c) { return c->result == 0; }
INLINE uint32_t flag_s(const Cpu *c) { return c->result >> 31 ^ (c->carries & 1); }
INLINE uint32_t flag_a(const Cpu *c) { return c->carries >> 3 & 1; }
INLINE uint32_t flag_p(const Cpu *c)
{
    return !__builtin_parity((c->result ^ c->carries >> 8) & 0xff);
}

INLINE uint32_t make_carries(uint32_t carry, uint32_t overflow)
{
    return carry << 31 | (carry ^ overflow) << 30;
}

/* Changes CF and OF only. */
INLINE void set_co(Cpu *c, uint32_t carry, uint32_t overflow)
{
    c->carries = (c->carries & 0x3fffffff) | make_carries(carry, overflow);
}

uint32_t cpu_flags(const Cpu *c)
{
    return c->other_flags | 2 | flag_c(c) | flag_p(c) << 2 | flag_a(c) << 4 | flag_z(c) << 6 |
           flag_s(c) << 7 | flag_o(c) << 11;
}

static void set_status(Cpu *c, uint32_t flags)
{
    c->result = flags & FLAG_Z ? 0 : 0x100;
    c->carries = make_carries(flags & FLAG_C, flags >> 11 & 1) | (flags & FLAG_A ? 8 : 0) |
                 (flags >> 7 & 1) | (flags & FLAG_P ? 0 : 0x100);
}

void cpu_set_flags(Cpu *c, uint32_t flags)
{
    set_status(c, flags);
    c->other_flags = flags & 0x247700;
}

INLINE bool condition(const Cpu *c, unsigned code)
{
    bool value;
    switch (code >> 1 & 7) {
    case 0: value = flag_o(c); break;
    case 1: value = flag_c(c); break;
    case 2: value = flag_z(c); break;
    case 3: value = flag_c(c) | flag_z(c); break;
    case 4: value = flag_s(c); break;
    case 5: value = flag_p(c); break;
    case 6: value = flag_s(c) ^ flag_o(c); break;
    default: value = flag_z(c) | (flag_s(c) ^ flag_o(c)); break;
    }
    return value ^ (code & 1);
}

/* Arithmetic for each operand size */

#define ARITHMETIC(bits, type, signed_type) \
    INLINE void set_result##bits(Cpu *c, uint32_t value, uint32_t carries) \
    { \
        c->result = (uint32_t)(int32_t)(signed_type)value; \
        c->carries = (carries << (32 - bits) & 0xc0000000) | (carries & 8); \
    } \
    INLINE type add##bits(Cpu *c, type a, type b, uint32_t carry) \
    { \
        type r = (type)(a + b + carry); \
        set_result##bits(c, r, (uint32_t)((a & b) | ((a | b) & ~r))); \
        return r; \
    } \
    INLINE type sub##bits(Cpu *c, type a, type b, uint32_t borrow) \
    { \
        type r = (type)(a - b - borrow); \
        set_result##bits(c, r, (uint32_t)((~a & b) | (~(a ^ b) & r))); \
        return r; \
    } \
    INLINE type logic##bits(Cpu *c, type r) \
    { \
        c->result = (uint32_t)(int32_t)(signed_type)r; \
        c->carries = 0; \
        return r; \
    } \
    /* INC and DEC keep CF. */ \
    INLINE type inc##bits(Cpu *c, type a) \
    { \
        uint32_t carry = flag_c(c); \
        type r = add##bits(c, a, 1, 0); \
        c->carries = (c->carries & 8) | make_carries(carry, flag_o(c)); \
        return r; \
    } \
    INLINE type dec##bits(Cpu *c, type a) \
    { \
        uint32_t carry = flag_c(c); \
        type r = sub##bits(c, a, 1, 0); \
        c->carries = (c->carries & 8) | make_carries(carry, flag_o(c)); \
        return r; \
    } \
    INLINE type alu##bits(Cpu *c, unsigned operation, type a, type b) \
    { \
        switch (operation) { \
        case 0: return add##bits(c, a, b, 0); \
        case 1: return logic##bits(c, a | b); \
        case 2: return add##bits(c, a, b, flag_c(c)); \
        case 3: return sub##bits(c, a, b, flag_c(c)); \
        case 4: return logic##bits(c, a & b); \
        case 5: return sub##bits(c, a, b, 0); \
        case 6: return logic##bits(c, a ^ b); \
        default: sub##bits(c, a, b, 0); return a; /* CMP */ \
        } \
    } \
    static type shift##bits(Cpu *c, unsigned operation, type a, unsigned count) \
    { \
        const type top = (type)((type)1 << (bits - 1)); \
        count &= 31; \
        if (!count) \
            return a; \
        type r, last; \
        uint32_t carry; \
        switch (operation) { \
        case 0: /* ROL */ \
            count %= bits; \
            r = count ? (type)(a << count | a >> (bits - count)) : a; \
            carry = r & 1; \
            set_co(c, carry, carry ^ (r >> (bits - 1) & 1)); \
            return r; \
        case 1: /* ROR */ \
            count %= bits; \
            r = count ? (type)(a >> count | a << (bits - count)) : a; \
            set_co(c, r >> (bits - 1) & 1, (r ^ (type)(r << 1)) >> (bits - 1) & 1); \
            return r; \
        case 2: /* RCL */ \
        case 3: { /* RCR */ \
            count %= bits + 1; \
            if (!count) \
                return a; \
            uint64_t all = (uint64_t)flag_c(c) << bits | a, mask = ((uint64_t)2 << bits) - 1; \
            unsigned left = operation == 2 ? count : bits + 1 - count; \
            all = (all << left | all >> (bits + 1 - left)) & mask; \
            r = (type)all; \
            /* Like QEMU for counts above one. */ \
            set_co(c, (uint32_t)(all >> bits), (r ^ a) >> (bits - 1) & 1); \
            return r; \
        } \
        case 5: /* SHR */ \
            last = count > bits ? 0 : (type)(a >> (count - 1)); \
            r = (type)(last >> 1); \
            carry = last & 1; \
            break; \
        case 7: /* SAR */ \
            last = (type)((int32_t)(signed_type)a >> (count - 1)); \
            r = (type)((int32_t)(signed_type)a >> count); \
            carry = last & 1; \
            break; \
        default: /* SHL */ \
            last = count > bits ? 0 : (type)(a << (count - 1)); \
            r = (type)(last << 1); \
            carry = !!(last & top); \
            break; \
        } \
        c->result = (uint32_t)(int32_t)(signed_type)r; \
        c->carries = make_carries(carry, !!((last ^ r) & top)); \
        return r; \
    }

ARITHMETIC(8, uint8_t, int8_t)
ARITHMETIC(16, uint16_t, int16_t)
ARITHMETIC(32, uint32_t, int32_t)

static uint32_t double_shift(Cpu *c, bool left, int bits, uint32_t a, uint32_t b, unsigned count)
{
    count &= 31;
    if (!count)
        return a;
    uint32_t last, r;
    if (bits == 32) {
        uint64_t all = left ? (uint64_t)a << 32 | b : (uint64_t)b << 32 | a;
        last = (uint32_t)(left ? all << (count - 1) >> 32 : all >> (count - 1));
        r = (uint32_t)(left ? all << count >> 32 : all >> count);
        c->result = r;
    } else {
        /* More than 16 bits come from the first operand again. */
        uint64_t all = left ? (uint64_t)a << 32 | b << 16 | a : (uint64_t)a << 32 | b << 16 | a;
        last = (uint32_t)(left ? all << (count - 1) >> 32 : all >> (count - 1)) & 0xffff;
        r = (uint32_t)(left ? all << count >> 32 : all >> count) & 0xffff;
        c->result = (uint32_t)(int32_t)(int16_t)r;
    }
    uint32_t top = 1u << (bits - 1);
    c->carries = make_carries(left ? !!(last & top) : last & 1, !!((last ^ r) & top));
    return r;
}

INLINE void multiply_flags(Cpu *c, uint32_t low, bool overflow)
{
    c->result = low;
    c->carries = overflow ? 0x80000000 : 0; /* CF and OF. */
}

/* Segments */

void cpu_set_segment(Cpu *c, unsigned index, uint16_t selector)
{
    c->selector[index] = selector;
    if (index == CS)
        c->small = false;
    if (!(selector & ~3)) {
        c->base[index] = 0;
        return;
    }
    uint32_t at = c->gdt + (selector & ~7u);
    if (at > RAM_SIZE - 8)
        return;
    const uint8_t *entry = c->memory + at;
    c->base[index] = (uint32_t)entry[2] | (uint32_t)entry[3] << 8 | (uint32_t)entry[4] << 16 |
                     (uint32_t)entry[7] << 24;
    if (index == CS)
        c->small = !(entry[6] & 0x40);
}

/* LAR, LSL, VERR and VERW. Returns whether the selector is valid. */
static bool describe(Cpu *c, uint16_t selector, uint32_t *rights, uint32_t *limit)
{
    uint32_t at = c->gdt + (selector & ~7u);
    if (!(selector & ~3) || (selector & 4) || at > RAM_SIZE - 8)
        return false;
    const uint8_t *entry = c->memory + at;
    if (!(entry[5] & 0x10))
        return false;
    *rights = fetch32(entry + 4) & 0xffff00;
    *limit = (uint32_t)fetch16(entry) | (uint32_t)(entry[6] & 15) << 16;
    if (entry[6] & 0x80)
        *limit = *limit << 12 | 0xfff;
    return true;
}

/* FPU */

enum { FPU_C0 = 0x100, FPU_C1 = 0x200, FPU_C2 = 0x400, FPU_C3 = 0x4000 };

INLINE CpuReal *st(Cpu *c, unsigned i)
{
    return &c->st[(c->top + i) & 7];
}

INLINE void set_real(CpuReal *r, double value)
{
    r->value = value;
    r->exact = false;
}

static void push_real(Cpu *c, double value)
{
    c->top = (c->top - 1) & 7;
    c->empty &= (uint8_t)~(1u << c->top);
    set_real(st(c, 0), value);
}

static void pop_real(Cpu *c)
{
    c->empty |= (uint8_t)(1u << c->top);
    c->top = (c->top + 1) & 7;
}

/* The control word may ask for the precision of a float. */
INLINE double narrow(const Cpu *c, double value)
{
    return c->control & 0x300 ? value : (float)value;
}

static double round_real(const Cpu *c, double value)
{
    switch (c->control >> 10 & 3) {
    case 0: return nearbyint(value);
    case 1: return floor(value);
    case 2: return ceil(value);
    default: return trunc(value);
    }
}

static double calculate(const Cpu *c, unsigned operation, double a, double b)
{
    switch (operation) {
    case 0: return narrow(c, a + b);
    case 1: return narrow(c, a * b);
    case 4: return narrow(c, a - b);
    case 5: return narrow(c, b - a);
    case 6: return narrow(c, a / b);
    default: return narrow(c, b / a);
    }
}

static unsigned compare(double a, double b)
{
    return isnan(a) || isnan(b) ? FPU_C0 | FPU_C2 | FPU_C3 : a < b ? FPU_C0 : a == b ? FPU_C3 : 0;
}

static void compare_real(Cpu *c, double value)
{
    c->status = (uint16_t)((c->status & ~(FPU_C0 | FPU_C1 | FPU_C2 | FPU_C3)) |
                           compare(st(c, 0)->value, value));
}

/* FCOMI */
static void compare_flags(Cpu *c, double value)
{
    unsigned r = compare(st(c, 0)->value, value);
    set_status(c, (r & FPU_C0 ? FLAG_C : 0u) | (r & FPU_C2 ? FLAG_P : 0u) | (r & FPU_C3 ? FLAG_Z : 0u));
}

static uint16_t fpu_status(const Cpu *c)
{
    return (uint16_t)((c->status & ~0x3800) | c->top << 11);
}

static uint16_t fpu_tags(const Cpu *c)
{
    unsigned tags = 0;
    for (unsigned i = 0; i < 8; ++i)
        tags |= (c->empty >> i & 1 ? 3u : c->st[i].value == 0 ? 1u : isfinite(c->st[i].value) ? 0u : 2u)
                << (2 * i);
    return (uint16_t)tags;
}

static void set_fpu_tags(Cpu *c, unsigned tags)
{
    c->empty = 0;
    for (unsigned i = 0; i < 8; ++i)
        c->empty |= (uint8_t)((tags >> (2 * i) & 3) == 3) << i;
}

static void set_fpu_status(Cpu *c, uint16_t status)
{
    c->status = status;
    c->top = status >> 11 & 7;
}

/* The format with 80 bits, in 10 bytes. */
static void store_extended(const CpuReal *r, uint8_t out[10])
{
    uint64_t mantissa = 0;
    unsigned exponent = 0;
    double value = r->value;
    bool negative = signbit(value);
    if (r->exact && r->integer) {
        negative = r->integer < 0;
        mantissa = negative ? -(uint64_t)r->integer : (uint64_t)r->integer;
        int shift = __builtin_clzll(mantissa);
        mantissa <<= shift;
        exponent = (unsigned)(16383 + 63 - shift);
    } else if (isnan(value)) {
        mantissa = 0xc000000000000000;
        exponent = 0x7fff;
    } else if (isinf(value)) {
        mantissa = 0x8000000000000000;
        exponent = 0x7fff;
    } else if (value != 0) {
        int power;
        double fraction = frexp(fabs(value), &power);
        mantissa = (uint64_t)ldexp(fraction, 64);
        exponent = (unsigned)(power + 16382);
    }
    exponent |= negative ? 0x8000 : 0;
    memcpy(out, &mantissa, 8);
    out[8] = (uint8_t)exponent;
    out[9] = (uint8_t)(exponent >> 8);
}

static void load_extended(CpuReal *r, const uint8_t in[10])
{
    uint64_t mantissa;
    memcpy(&mantissa, in, 8);
    unsigned exponent = in[8] | (in[9] & 0x7fu) << 8;
    double value;
    if (exponent == 0x7fff)
        value = mantissa << 1 ? NAN : INFINITY;
    else
        value = ldexp((double)mantissa, (int)exponent - 16383 - 63);
    bool negative = in[9] & 0x80;
    set_real(r, negative ? -value : value);
    /* Integers from FILD that lost bits above. */
    int shift = 16383 + 63 - (int)exponent;
    if (mantissa && shift > 0 && shift < 11 && !(mantissa & ((1ull << shift) - 1))) {
        r->integer = (int64_t)(mantissa >> shift);
        if (negative)
            r->integer = -r->integer;
        r->exact = true;
    }
}

static void store_environment(Cpu *c, uint32_t at)
{
    write32(c, at, 0xffff0000 | c->control);
    write32(c, at + 4, 0xffff0000 | fpu_status(c));
    write32(c, at + 8, 0xffff0000 | fpu_tags(c));
    for (uint32_t i = 12; i < 28; i += 4)
        write32(c, at + i, 0);
}

static void load_environment(Cpu *c, uint32_t at)
{
    c->control = read16(c, at);
    set_fpu_status(c, read16(c, at + 4));
    set_fpu_tags(c, read16(c, at + 8));
}

static void fpu_reset(Cpu *c)
{
    c->control = 0x37f;
    c->status = 0;
    c->top = 0;
    c->empty = 0xff;
}

static void store_integer(Cpu *c, uint32_t at, int size, bool truncate)
{
    const CpuReal *r = st(c, 0);
    if (size == 8 && r->exact) {
        write64(c, at, (uint64_t)r->integer);
        return;
    }
    double value = truncate ? trunc(r->value) : round_real(c, r->value);
    double limit = size == 2 ? 32768.0 : size == 4 ? 2147483648.0 : 9223372036854775808.0;
    bool fits = value >= -limit && value < limit;
    int64_t integer = fits ? (int64_t)value : INT64_MIN >> (64 - 8 * size);
    if (size == 2)
        write16(c, at, (uint16_t)integer);
    else if (size == 4)
        write32(c, at, (uint32_t)integer);
    else
        write64(c, at, (uint64_t)integer);
}

static void push_integer(Cpu *c, int64_t value)
{
    push_real(c, (double)value);
    st(c, 0)->integer = value;
    st(c, 0)->exact = true;
}

static float read_float(Cpu *c, uint32_t at)
{
    uint32_t bits = read32(c, at);
    float value;
    memcpy(&value, &bits, 4);
    return value;
}

static double read_double(Cpu *c, uint32_t at)
{
    uint64_t bits = read64(c, at);
    double value;
    memcpy(&value, &bits, 8);
    return value;
}

static void write_float(Cpu *c, uint32_t at, double number)
{
    float value = (float)number;
    uint32_t bits;
    memcpy(&bits, &value, 4);
    write32(c, at, bits);
}

static void write_double(Cpu *c, uint32_t at, double value)
{
    uint64_t bits;
    memcpy(&bits, &value, 8);
    write64(c, at, bits);
}

static void load_packed(Cpu *c, uint32_t at)
{
    int64_t value = 0;
    for (uint32_t i = 9; i-- > 0;) {
        uint8_t byte = read8(c, at + i);
        value = value * 100 + (byte >> 4) * 10 + (byte & 15);
    }
    push_integer(c, read8(c, at + 9) & 0x80 ? -value : value);
}

static void store_packed(Cpu *c, uint32_t at)
{
    double value = round_real(c, st(c, 0)->value);
    uint64_t rest = (uint64_t)fmin(fabs(value), 999999999999999999.0);
    for (uint32_t i = 0; i < 9; ++i) {
        write8(c, at + i, (uint8_t)(rest % 10 | rest / 10 % 10 << 4));
        rest /= 100;
    }
    write8(c, at + 9, signbit(value) ? 0x80 : 0);
}

static void fpu_memory(Cpu *c, unsigned opcode, unsigned operation, uint32_t at)
{
    double value;
    switch ((opcode & 7) << 3 | operation) {
    default: /* D8, DA, DC, DE: arithmetic. */
        if (opcode & 1)
            return;
        value = opcode == 0xd8 ? read_float(c, at) : opcode == 0xda ? (int32_t)read32(c, at)
                : opcode == 0xdc ? read_double(c, at) : (int16_t)read16(c, at);
        if (operation == 2 || operation == 3)
            compare_real(c, value);
        else
            set_real(st(c, 0), calculate(c, operation, st(c, 0)->value, value));
        if (operation == 3)
            pop_real(c);
        return;
    case 010: push_real(c, read_float(c, at)); return;
    case 013: write_float(c, at, st(c, 0)->value); pop_real(c); return;
    case 012: write_float(c, at, st(c, 0)->value); return;
    case 014: load_environment(c, at); return;
    case 015: c->control = read16(c, at); return;
    case 016: store_environment(c, at); return;
    case 017: write16(c, at, c->control); return;
    case 030: push_integer(c, (int32_t)read32(c, at)); return;
    case 031: store_integer(c, at, 4, true); pop_real(c); return;
    case 032: store_integer(c, at, 4, false); return;
    case 033: store_integer(c, at, 4, false); pop_real(c); return;
    case 035: {
        uint8_t bytes[10];
        for (uint32_t i = 0; i < 10; ++i)
            bytes[i] = read8(c, at + i);
        push_real(c, 0);
        load_extended(st(c, 0), bytes);
        return;
    }
    case 037: {
        uint8_t bytes[10];
        store_extended(st(c, 0), bytes);
        for (uint32_t i = 0; i < 10; ++i)
            write8(c, at + i, bytes[i]);
        pop_real(c);
        return;
    }
    case 050: push_real(c, read_double(c, at)); return;
    case 051: store_integer(c, at, 8, true); pop_real(c); return;
    case 052: write_double(c, at, st(c, 0)->value); return;
    case 053: write_double(c, at, st(c, 0)->value); pop_real(c); return;
    case 054: /* FRSTOR */
    case 056: /* FNSAVE */
        if (operation == 4)
            load_environment(c, at);
        else
            store_environment(c, at);
        for (unsigned i = 0; i < 8; ++i) {
            uint8_t bytes[10];
            if (operation == 6)
                store_extended(st(c, i), bytes);
            for (uint32_t k = 0; k < 10; ++k) {
                if (operation == 6)
                    write8(c, at + 28 + 10 * i + k, bytes[k]);
                else
                    bytes[k] = read8(c, at + 28 + 10 * i + k);
            }
            if (operation == 4)
                load_extended(st(c, i), bytes);
        }
        if (operation == 6)
            fpu_reset(c);
        return;
    case 057: write16(c, at, fpu_status(c)); return;
    case 070: push_integer(c, (int16_t)read16(c, at)); return;
    case 071: store_integer(c, at, 2, true); pop_real(c); return;
    case 072: store_integer(c, at, 2, false); return;
    case 073: store_integer(c, at, 2, false); pop_real(c); return;
    case 074: load_packed(c, at); return;
    case 075: push_integer(c, (int64_t)read64(c, at)); return;
    case 076: store_packed(c, at); pop_real(c); return;
    case 077: store_integer(c, at, 8, false); pop_real(c); return;
    }
}

/* D9 E0 to D9 FF. */
static bool fpu_function(Cpu *c, unsigned number)
{
    static const double constants[] = { 1, 3.32192809488736234787, 1.44269504088896340736,
                                        3.14159265358979323846, 0.30102999566398119521,
                                        0.69314718055994530942, 0 };
    CpuReal *a = st(c, 0), *b = st(c, 1);
    double x = a->value, y = b->value;
    switch (number) {
    case 0x00: set_real(a, -x); return true;
    case 0x01: set_real(a, fabs(x)); return true;
    case 0x04: compare_real(c, 0); return true;
    case 0x05: { /* FXAM */
        unsigned kind = c->empty >> c->top & 1 ? FPU_C3 | FPU_C0 : isnan(x) ? FPU_C0
                        : isinf(x) ? FPU_C2 | FPU_C0 : x == 0 ? FPU_C3 : FPU_C2;
        c->status = (uint16_t)((c->status & ~(FPU_C0 | FPU_C1 | FPU_C2 | FPU_C3)) | kind |
                               (signbit(x) ? FPU_C1 : 0));
        return true;
    }
    case 0x08: case 0x09: case 0x0a: case 0x0b: case 0x0c: case 0x0d: case 0x0e:
        push_real(c, constants[number - 8]);
        return true;
    case 0x10: set_real(a, exp2(x) - 1); return true;
    case 0x11: set_real(b, y * log2(x)); pop_real(c); return true;
    case 0x12: set_real(a, tan(x)); push_real(c, 1); break;
    case 0x13: set_real(b, atan2(y, x)); pop_real(c); return true;
    case 0x14: /* FXTRACT */
        set_real(a, logb(x));
        push_real(c, scalbn(x, -ilogb(x)));
        return true;
    case 0x15: case 0x18: { /* FPREM1, FPREM: always complete. */
        double quotient = number == 0x15 ? nearbyint(x / y) : trunc(x / y);
        unsigned bits = (unsigned)(uint64_t)fabs(fmod(quotient, 8));
        set_real(a, number == 0x15 ? remainder(x, y) : fmod(x, y));
        c->status = (uint16_t)((c->status & ~(FPU_C0 | FPU_C1 | FPU_C2 | FPU_C3)) |
                               (bits & 4 ? FPU_C0 : 0) | (bits & 2 ? FPU_C3 : 0) | (bits & 1 ? FPU_C1 : 0));
        return true;
    }
    case 0x16: c->top = (c->top - 1) & 7; return true;
    case 0x17: c->top = (c->top + 1) & 7; return true;
    case 0x19: set_real(b, y * log1p(x) * constants[2]); pop_real(c); return true;
    case 0x1a: set_real(a, narrow(c, sqrt(x))); return true;
    case 0x1b: set_real(a, sin(x)); push_real(c, cos(x)); break;
    case 0x1c:
        if (!a->exact)
            set_real(a, round_real(c, x));
        return true;
    case 0x1d: set_real(a, scalbn(x, (int)trunc(fmax(fmin(y, 40000), -40000)))); return true;
    case 0x1e: set_real(a, sin(x)); break;
    case 0x1f: set_real(a, cos(x)); break;
    default: return false;
    }
    c->status &= (uint16_t)~FPU_C2; /* The argument was in range. */
    return true;
}

/* Returns false for invalid instructions. */
static bool fpu_registers(Cpu *c, unsigned opcode, unsigned modrm)
{
    unsigned operation = modrm >> 3 & 7, i = modrm & 7;
    CpuReal *a = st(c, 0), *b = st(c, i);
    switch (opcode) {
    case 0xd8:
        if (operation == 2 || operation == 3)
            compare_real(c, b->value);
        else
            set_real(a, calculate(c, operation, a->value, b->value));
        if (operation == 3)
            pop_real(c);
        return true;
    case 0xdc:
    case 0xde:
        if (operation == 2 || operation == 3) {
            compare_real(c, b->value);
            if (operation == 3)
                pop_real(c);
        } else {
            /* The encodings of the subtractions and divisions are swapped. */
            set_real(b, calculate(c, operation >= 4 ? operation ^ 1 : operation, b->value, a->value));
        }
        if (opcode == 0xde)
            pop_real(c);
        return true;
    case 0xd9:
        if (operation == 0) {
            CpuReal copy = *b;
            push_real(c, 0);
            *st(c, 0) = copy;
        } else if (operation == 1) {
            CpuReal copy = *a;
            *a = *b;
            *b = copy;
        } else if (operation >= 4) {
            return fpu_function(c, modrm - 0xe0);
        } else {
            return modrm == 0xd0; /* FNOP */
        }
        return true;
    case 0xda:
    case 0xdb:
        if (operation < 4) { /* FCMOV */
            static const uint8_t codes[] = { 2, 4, 6, 10 };
            if (condition(c, codes[operation] | (opcode == 0xdb)))
                *a = *b;
            return true;
        }
        if (modrm == 0xe9 && opcode == 0xda) { /* FUCOMPP */
            compare_real(c, st(c, 1)->value);
            pop_real(c);
            pop_real(c);
            return true;
        }
        if (opcode == 0xda)
            return false;
        if (operation == 5 || operation == 6)
            compare_flags(c, b->value);
        else if (modrm == 0xe2)
            c->status &= 0x7f00;
        else if (modrm == 0xe3)
            fpu_reset(c);
        else /* FENI, FDISI and FSETPM do nothing. */
            return modrm < 0xe5;
        return true;
    case 0xdd:
        switch (operation) {
        case 0: c->empty |= (uint8_t)(1u << ((c->top + i) & 7)); return true;
        case 2: *b = *a; c->empty &= (uint8_t)~(1u << ((c->top + i) & 7)); return true;
        case 3: *b = *a; c->empty &= (uint8_t)~(1u << ((c->top + i) & 7)); pop_real(c); return true;
        case 4: compare_real(c, b->value); return true;
        case 5: compare_real(c, b->value); pop_real(c); return true;
        }
        return false;
    default: /* DF */
        if (modrm == 0xe0) {
            set16(c, EAX, fpu_status(c));
        } else if (operation == 5 || operation == 6) {
            compare_flags(c, b->value);
            pop_real(c);
        } else {
            return false;
        }
        return true;
    }
}

/* Rare instructions */

static void adjust_decimal(Cpu *c, unsigned opcode, unsigned base)
{
    uint8_t al = (uint8_t)c->r[EAX], ah = (uint8_t)(c->r[EAX] >> 8);
    uint32_t carry = flag_c(c), adjust = (al & 15) > 9 || flag_a(c);
    switch (opcode) {
    case 0x27: /* DAA */
    case 0x2f: { /* DAS */
        uint8_t change = adjust ? 6 : 0;
        if (al > 0x99 || carry) {
            change |= 0x60;
            carry = 1;
        } else if (opcode == 0x2f && al < change) {
            carry = 1;
        }
        al = (uint8_t)(opcode == 0x27 ? al + change : al - change);
        set8(c, EAX, al);
        c->result = (uint32_t)(int8_t)al;
        c->carries = make_carries(carry, 0) | adjust << 3;
        break;
    }
    case 0x37: /* AAA */
    case 0x3f: { /* AAS */
        uint32_t ax = c->r[EAX] & 0xffff, flags = cpu_flags(c) & ~(uint32_t)(FLAG_C | FLAG_A);
        if (adjust)
            ax = opcode == 0x37 ? ax + 0x106 : ax - 0x106;
        set16(c, EAX, (uint16_t)(ax & 0xff0f));
        set_status(c, flags | (adjust ? FLAG_C | FLAG_A : 0));
        break;
    }
    case 0xd4: /* AAM, base is not 0. */
        set16(c, EAX, (uint16_t)(al / base << 8 | al % base));
        logic8(c, (uint8_t)(al % base));
        break;
    case 0xd5: /* AAD */
        al = (uint8_t)(al + ah * base);
        set16(c, EAX, al);
        logic8(c, al);
        break;
    }
}

/* A Pentium */
static void identify(Cpu *c)
{
    uint32_t leaf = c->r[EAX];
    c->r[EAX] = c->r[EBX] = c->r[ECX] = c->r[EDX] = 0;
    if (leaf == 0) {
        c->r[EAX] = 1;
        memcpy(&c->r[EBX], "Genu", 4);
        memcpy(&c->r[EDX], "ineI", 4);
        memcpy(&c->r[ECX], "ntel", 4);
    } else {
        c->r[EAX] = 0x543; // With FPU and time stamp counter
        c->r[EDX] = 0x11;
    }
}

COLD void run_probes(Cpu *c, uint32_t address)
{
    c->eip = address - c->base[CS];
    for (int i = 0; i < c->probe_count; i++)
        if (c->probe_list[i] == address) {
            c->calls.probe(c, address, c->calls.user);
            return;
        }
}

/* The loop */

#define EIP() ((uint32_t)(pc - code))
#define R(i) (c->r[i])

/* An effective address without its segment, whose number goes to where. */
INLINE uint32_t effective(Cpu *c, const uint8_t **at, unsigned modrm, bool small, unsigned *where)
{
    const uint8_t *pc = *at;
    unsigned mod = modrm >> 6, rm = modrm & 7;
    uint32_t address;
    *where = DS;
    if (UNLIKELY(small)) {
        static const uint8_t first[] = { EBX, EBX, EBP, EBP, ESI, EDI, EBP, EBX };
        if (!mod && rm == 6) {
            address = fetch16(pc);
            pc += 2;
        } else {
            address = c->r[first[rm]];
            if (rm < 4)
                address += c->r[rm & 1 ? EDI : ESI];
            if (rm == 2 || rm == 3 || rm == 6)
                *where = SS;
            if (mod == 1)
                address += (uint32_t)(int8_t)*pc++;
            else if (mod == 2) {
                address += fetch16(pc);
                pc += 2;
            }
        }
        *at = pc;
        return address & 0xffff;
    }
    if (rm == 4) {
        unsigned sib = *pc++, base = sib & 7, index = sib >> 3 & 7;
        if (base == 5 && !mod) {
            address = fetch32(pc);
            pc += 4;
        } else {
            address = c->r[base];
            if (base == ESP || base == EBP)
                *where = SS;
        }
        if (index != 4)
            address += c->r[index] << (sib >> 6);
    } else if (rm == 5 && !mod) {
        address = fetch32(pc);
        pc += 4;
    } else {
        address = c->r[rm];
        if (rm == EBP)
            *where = SS;
    }
    if (mod == 1) {
        address += (uint32_t)(int8_t)*pc++;
    } else if (mod == 2) {
        address += fetch32(pc);
        pc += 4;
    }
    *at = pc;
    return address;
}

INLINE void push32(Cpu *c, uint32_t value)
{
    write32(c, c->base[SS] + c->r[ESP] - 4, value);
    c->r[ESP] -= 4;
}

INLINE uint32_t pop32(Cpu *c)
{
    uint32_t value = read32(c, c->base[SS] + c->r[ESP]);
    c->r[ESP] += 4;
    return value;
}

INLINE void push16(Cpu *c, uint16_t value)
{
    write16(c, c->base[SS] + c->r[ESP] - 2, value);
    c->r[ESP] -= 2;
}

INLINE uint16_t pop16(Cpu *c)
{
    uint16_t value = read16(c, c->base[SS] + c->r[ESP]);
    c->r[ESP] += 2;
    return value;
}

/* A whole REP MOVS or STOS. Returns false if it needs single steps. */
static bool copy(Cpu *c, bool fill, uint32_t size, uint32_t count, uint32_t from, uint32_t to)
{
    if (count > RAM_SIZE / size)
        return false;
    uint32_t bytes = count * size;
    uint8_t *target = host(c, to, bytes);
    if (!target)
        return false;
    if (!fill) {
        const uint8_t *source = host(c, from, bytes);
        // A copy to just behind the source repeats it.
        if (!source || (target > source && target < source + bytes))
            return false;
        memmove(target, source, bytes);
    } else if (size == 1)
        memset(target, (uint8_t)c->r[EAX], count);
    else
        for (uint32_t i = 0; i < bytes; i += size)
            memcpy(target + i, &c->r[EAX], size);
    return true;
}

/* String instructions. The size is in bytes. Returns how often it ran, which
   takes time: the game measures the speed of the machine. */
static uint32_t string(Cpu *c, unsigned opcode, uint32_t size, int repeat, int segment, bool small)
{
    uint32_t step = c->other_flags & FLAG_D ? -size : size;
    uint32_t mask = small ? 0xffff : 0xffffffff;
    uint32_t count = repeat ? R(ECX) & mask : 1;
    uint32_t from = c->base[segment < 0 ? DS : segment], to = c->base[ES];
    unsigned kind = opcode & 0xfe;
    if (!count)
        return 1;
    if (repeat && !small && step == size && (kind == 0xa4 || kind == 0xaa) &&
        copy(c, kind == 0xaa, size, count, from + R(ESI), to + R(EDI))) {
        R(EDI) += count * size;
        if (kind == 0xa4)
            R(ESI) += count * size;
        R(ECX) = 0;
        return count;
    }
    uint32_t runs = 0;

#define READ(at) (size == 1 ? read8(c, at) : size == 2 ? read16(c, at) : read32(c, at))
#define WRITE(at, value) \
    (size == 1 ? write8(c, at, (uint8_t)(value)) : size == 2 ? write16(c, at, (uint16_t)(value)) \
                                                             : write32(c, at, value))
#define ADVANCE(index) (R(index) = (R(index) & ~mask) | ((R(index) + step) & mask))
    bool done = false;
    while (!done && !c->error) {
        uint32_t source = from + (R(ESI) & mask), target = to + (R(EDI) & mask), value;
        switch (kind) {
        case 0xa4: /* MOVS */
            value = READ(source);
            WRITE(target, value);
            ADVANCE(ESI);
            ADVANCE(EDI);
            break;
        case 0xa6: /* CMPS */
        case 0xae: { /* SCAS */
            uint32_t a = kind == 0xa6 ? READ(source) : R(EAX), b = READ(target);
            if (size == 1)
                sub8(c, (uint8_t)a, (uint8_t)b, 0);
            else if (size == 2)
                sub16(c, (uint16_t)a, (uint16_t)b, 0);
            else
                sub32(c, a, b, 0);
            if (kind == 0xa6)
                ADVANCE(ESI);
            ADVANCE(EDI);
            done = repeat && flag_z(c) != (repeat == 0xf3);
            break;
        }
        case 0xaa: /* STOS */
            WRITE(target, R(EAX));
            ADVANCE(EDI);
            break;
        case 0xac: /* LODS */
            value = READ(source);
            if (size == 1)
                set8(c, EAX, (uint8_t)value);
            else if (size == 2)
                set16(c, EAX, (uint16_t)value);
            else
                R(EAX) = value;
            ADVANCE(ESI);
            break;
        case 0x6c: /* INS */
            value = c->calls.in(c, R(EDX) & 0xffff, (int)size, c->calls.user);
            WRITE(target, value);
            ADVANCE(EDI);
            break;
        default: /* OUTS */
            value = READ(source);
            c->calls.out(c, R(EDX) & 0xffff, (int)size, value, c->calls.user);
            ADVANCE(ESI);
            break;
        }
        runs++;
        if (!repeat)
            return 1;
        --count;
        R(ECX) = (R(ECX) & ~mask) | count;
        done = done || !count;
    }
#undef READ
#undef WRITE
#undef ADVANCE
    return runs;
}

CpuError cpu_run(Cpu *c, uint32_t eip)
{
    CpuClock *clock = c->clock;
    c->eip = eip;
    c->stop = false;
    c->error = CPU_OK;
    const uint8_t *code = c->memory + c->base[CS];
    const uint8_t *pc = code + c->eip;
    const uint8_t *begin = pc, *next = pc;
    const uint8_t *charged = pc; // The clock has advanced for the code up to here,
    uint64_t extra = 0;          // but not for this many repeated bytes.
    unsigned opcode, modrm = 0, where, wide;
    int segment, repeat;
    bool small;
    uint32_t address = 0, value;

#define SEGMENT() c->base[segment < 0 ? where : (unsigned)segment]
#define DECODE() \
    do { \
        modrm = *pc++; \
        if (modrm < 0xc0) { \
            address = effective(c, &pc, modrm, small, &where); \
            address += SEGMENT(); \
        } \
    } while (0)
#define REG (modrm >> 3 & 7)
#define RM (modrm & 7)
#define GET(bits) (modrm >= 0xc0 ? get##bits(c, RM) : read##bits(c, address))
#define PUT(bits, value) (modrm >= 0xc0 ? set##bits(c, RM, value) : write##bits(c, address, value))
/* Cases for 32 and 16 bits. The body uses BITS, TYPE and so on. */
#define W(n) (0x100 | (n)) /* With 16-bit operands. */
#define X(n) (0x200 | (n)) /* After 0F. */
#define IMMEDIATE8() ((uint32_t)(int8_t)*pc++)
#define IMMEDIATE16() (pc += 2, fetch16(pc - 2))
#define IMMEDIATE32() (pc += 4, fetch32(pc - 4))
#define IMMEDIATE_ADDRESS() (small ? IMMEDIATE16() : IMMEDIATE32())
/* Leaves the block for another address. */
#define JUMP(target) \
    do { \
        next = code + (uint32_t)(target); \
        goto block; \
    } while (0)
#define CHARGE() \
    do { \
        clock->now += ((uint64_t)(pc - charged) + extra) * clock->scale >> 8; \
        charged = pc; \
        extra = 0; \
    } while (0)
#define RAISE(number) \
    do { \
        vector = (number); \
        goto interrupt; \
    } while (0)

    uint32_t vector;
    goto block;

    for (;;) {
        begin = pc;
        if (UNLIKELY(c->probes[(uintptr_t)pc % CPU_FILTER])) { // The memory is aligned.
            CHARGE();
            run_probes(c, (uint32_t)(pc - c->memory));
            if (c->stop)
                return c->error;
        }
        segment = -1;
        repeat = 0;
        small = c->small;
        wide = small ? 0x100 : 0;
        opcode = *pc++;
again:
        switch (opcode | wide) {
        /* Prefixes */
#define BOTH(n) case n: case W(n)
        BOTH(0x26): segment = ES; opcode = *pc++; goto again;
        BOTH(0x2e): segment = CS; opcode = *pc++; goto again;
        BOTH(0x36): segment = SS; opcode = *pc++; goto again;
        BOTH(0x3e): segment = DS; opcode = *pc++; goto again;
        BOTH(0x64): segment = FS; opcode = *pc++; goto again;
        BOTH(0x65): segment = GS; opcode = *pc++; goto again;
        BOTH(0x66): wide = c->small ? 0 : 0x100; opcode = *pc++; goto again;
        BOTH(0x67): small = !c->small; opcode = *pc++; goto again;
        BOTH(0xf0): opcode = *pc++; goto again;
        BOTH(0xf2):
        BOTH(0xf3): repeat = (int)opcode; opcode = *pc++; goto again;
        BOTH(0x0f): opcode = X(*pc++); goto again;

        /* The eight operations in their six forms */
#define ALU(n, operation) \
        BOTH(n + 0): { \
            DECODE(); \
            uint8_t r = alu8(c, operation, GET(8), get8(c, REG)); \
            if (operation != 7) \
                PUT(8, r); \
            break; \
        } \
        case n + 1: { \
            DECODE(); \
            uint32_t r = alu32(c, operation, GET(32), get32(c, REG)); \
            if (operation != 7) \
                PUT(32, r); \
            break; \
        } \
        case W(n + 1): { \
            DECODE(); \
            uint16_t r = alu16(c, operation, GET(16), get16(c, REG)); \
            if (operation != 7) \
                PUT(16, r); \
            break; \
        } \
        BOTH(n + 2): DECODE(); set8(c, REG, alu8(c, operation, get8(c, REG), GET(8))); break; \
        case n + 3: DECODE(); set32(c, REG, alu32(c, operation, get32(c, REG), GET(32))); break; \
        case W(n + 3): DECODE(); set16(c, REG, alu16(c, operation, get16(c, REG), GET(16))); break; \
        BOTH(n + 4): set8(c, EAX, alu8(c, operation, get8(c, EAX), *pc)); ++pc; break; \
        case n + 5: value = IMMEDIATE32(); R(EAX) = alu32(c, operation, R(EAX), value); break; \
        case W(n + 5): value = IMMEDIATE16(); \
            set16(c, EAX, alu16(c, operation, get16(c, EAX), (uint16_t)value)); break;
        ALU(0x00, 0)
        ALU(0x08, 1)
        ALU(0x10, 2)
        ALU(0x18, 3)
        ALU(0x20, 4)
        ALU(0x28, 5)
        ALU(0x30, 6)
        ALU(0x38, 7)

        BOTH(0x27): BOTH(0x2f): BOTH(0x37): BOTH(0x3f): adjust_decimal(c, opcode, 10); break;

#define EACH(n) case n: case n + 1: case n + 2: case n + 3: case n + 4: case n + 5: case n + 6: case n + 7
        EACH(0x40): R(opcode & 7) = inc32(c, R(opcode & 7)); break;
        EACH(W(0x40)): set16(c, opcode & 7, inc16(c, get16(c, opcode & 7))); break;
        EACH(0x48): R(opcode & 7) = dec32(c, R(opcode & 7)); break;
        EACH(W(0x48)): set16(c, opcode & 7, dec16(c, get16(c, opcode & 7))); break;
        EACH(0x50): push32(c, R(opcode & 7)); break;
        EACH(W(0x50)): push16(c, get16(c, opcode & 7)); break;
        EACH(0x58): value = pop32(c); R(opcode & 7) = value; break;
        EACH(W(0x58)): value = pop16(c); set16(c, opcode & 7, (uint16_t)value); break;

        /* Segment registers */
        case 0x06: push32(c, c->selector[ES]); break;
        case 0x0e: push32(c, c->selector[CS]); break;
        case 0x16: push32(c, c->selector[SS]); break;
        case 0x1e: push32(c, c->selector[DS]); break;
        case X(0xa0): push32(c, c->selector[FS]); break;
        case X(0xa8): push32(c, c->selector[GS]); break;
        case W(0x06): push16(c, c->selector[ES]); break;
        case W(0x0e): push16(c, c->selector[CS]); break;
        case W(0x16): push16(c, c->selector[SS]); break;
        case W(0x1e): push16(c, c->selector[DS]); break;
        case W(X(0xa0)): push16(c, c->selector[FS]); break;
        case W(X(0xa8)): push16(c, c->selector[GS]); break;
#define POP_SEGMENT(n, index) \
        case n: value = pop32(c); cpu_set_segment(c, index, (uint16_t)value); break; \
        case W(n): value = pop16(c); cpu_set_segment(c, index, (uint16_t)value); break;
        POP_SEGMENT(0x07, ES)
        POP_SEGMENT(0x17, SS)
        POP_SEGMENT(0x1f, DS)
        POP_SEGMENT(X(0xa1), FS)
        POP_SEGMENT(X(0xa9), GS)
        BOTH(0x8c):
            DECODE();
            if (REG > 5)
                RAISE(6);
            if (modrm >= 0xc0 && !wide)
                R(RM) = c->selector[REG];
            else
                PUT(16, c->selector[REG]);
            break;
        BOTH(0x8e):
            DECODE();
            if (REG > 5 || REG == CS)
                RAISE(6);
            cpu_set_segment(c, REG, GET(16));
            break;
#define LOAD_FAR(n, index) \
        BOTH(n): \
            DECODE(); \
            if (modrm >= 0xc0) \
                RAISE(6); \
            value = read16(c, address + (wide ? 2 : 4)); \
            if (wide) \
                set16(c, REG, read16(c, address)); \
            else \
                R(REG) = read32(c, address); \
            cpu_set_segment(c, index, (uint16_t)value); \
            break;
        LOAD_FAR(0xc4, ES)
        LOAD_FAR(0xc5, DS)
        LOAD_FAR(X(0xb2), SS)
        LOAD_FAR(X(0xb4), FS)
        LOAD_FAR(X(0xb5), GS)

        /* Stack */
        case 0x60: {
            uint32_t old = R(ESP);
            for (unsigned i = 0; i < 8; ++i)
                push32(c, i == ESP ? old : R(i));
            break;
        }
        case W(0x60): {
            uint16_t old = get16(c, ESP);
            for (unsigned i = 0; i < 8; ++i)
                push16(c, i == ESP ? old : get16(c, i));
            break;
        }
        case 0x61:
            for (unsigned i = 8; i-- > 0;) {
                value = pop32(c);
                if (i != ESP)
                    R(i) = value;
            }
            break;
        case W(0x61):
            for (unsigned i = 8; i-- > 0;) {
                value = pop16(c);
                if (i != ESP)
                    set16(c, i, (uint16_t)value);
            }
            break;
        case 0x68: value = IMMEDIATE32(); push32(c, value); break;
        case W(0x68): value = IMMEDIATE16(); push16(c, (uint16_t)value); break;
        case 0x6a: value = IMMEDIATE8(); push32(c, value); break;
        case W(0x6a): value = IMMEDIATE8(); push16(c, (uint16_t)value); break;
        case 0x8f: /* The address is calculated after ESP changed. */
            value = pop32(c);
            DECODE();
            PUT(32, value);
            break;
        case W(0x8f):
            value = pop16(c);
            DECODE();
            PUT(16, (uint16_t)value);
            break;
        case 0x9c: push32(c, cpu_flags(c)); break;
        case W(0x9c): push16(c, (uint16_t)cpu_flags(c)); break;
        case 0x9d: cpu_set_flags(c, pop32(c)); break;
        case W(0x9d): value = pop16(c); cpu_set_flags(c, (c->other_flags & 0xffff0000) | value); break;
        BOTH(0xc8): {
            uint32_t size = fetch16(pc);
            unsigned level = pc[2] & 31;
            pc += 3;
            if (wide)
                RAISE(6);
            push32(c, R(EBP));
            uint32_t frame = R(ESP);
            for (unsigned i = 1; i < level; ++i) {
                R(EBP) -= 4;
                push32(c, read32(c, c->base[SS] + R(EBP)));
            }
            if (level)
                push32(c, frame);
            R(EBP) = frame;
            R(ESP) -= size;
            break;
        }
        case 0xc9: R(ESP) = R(EBP); value = pop32(c); R(EBP) = value; break;
        case W(0xc9): R(ESP) = R(EBP); value = pop16(c); set16(c, EBP, (uint16_t)value); break;

        BOTH(0x62): { /* BOUND */
            DECODE();
            if (modrm >= 0xc0)
                RAISE(6);
            int32_t index = wide ? (int16_t)R(REG) : (int32_t)R(REG);
            int32_t low = wide ? (int16_t)read16(c, address) : (int32_t)read32(c, address);
            int32_t high = wide ? (int16_t)read16(c, address + 2) : (int32_t)read32(c, address + 4);
            if (index < low || index > high)
                RAISE(5);
            break;
        }
        BOTH(0x63): { /* ARPL */
            DECODE();
            uint16_t target = GET(16), source = get16(c, REG);
            uint32_t flags = cpu_flags(c) & ~(uint32_t)FLAG_Z;
            if ((target & 3) < (source & 3)) {
                PUT(16, (uint16_t)((target & ~3) | (source & 3)));
                flags |= FLAG_Z;
            }
            set_status(c, flags);
            break;
        }

        /* Multiplication and division */
        case 0x69: {
            DECODE();
            uint32_t a = GET(32);
            int64_t r = (int64_t)(int32_t)a * (int32_t)IMMEDIATE32();
            R(REG) = (uint32_t)r;
            multiply_flags(c, (uint32_t)r, r != (int32_t)r);
            break;
        }
        case 0x6b: {
            DECODE();
            uint32_t a = GET(32);
            int64_t r = (int64_t)(int32_t)a * (int32_t)IMMEDIATE8();
            R(REG) = (uint32_t)r;
            multiply_flags(c, (uint32_t)r, r != (int32_t)r);
            break;
        }
        case X(0xaf): {
            DECODE();
            int64_t r = (int64_t)(int32_t)R(REG) * (int32_t)GET(32);
            R(REG) = (uint32_t)r;
            multiply_flags(c, (uint32_t)r, r != (int32_t)r);
            break;
        }
        case W(0x69):
        case W(0x6b):
        case W(X(0xaf)): {
            DECODE();
            int32_t r = (int16_t)GET(16);
            r *= opcode == 0x69 ? (int16_t)IMMEDIATE16() : opcode == 0x6b ? (int32_t)IMMEDIATE8()
                                                                          : (int16_t)get16(c, REG);
            set16(c, REG, (uint16_t)r);
            multiply_flags(c, (uint32_t)(int32_t)(int16_t)r, r != (int16_t)r);
            break;
        }
        BOTH(0xf6): {
            DECODE();
            uint8_t a = GET(8);
            uint32_t ax = R(EAX) & 0xffff;
            switch (REG) {
            case 0: case 1: logic8(c, a & *pc); ++pc; break;
            case 2: PUT(8, (uint8_t)~a); break;
            case 3: PUT(8, sub8(c, 0, a, 0)); break;
            case 4: {
                uint32_t r = (ax & 0xff) * a;
                set16(c, EAX, (uint16_t)r);
                multiply_flags(c, (uint32_t)(int8_t)r, r > 0xff);
                break;
            }
            case 5: {
                int32_t r = (int8_t)ax * (int8_t)a;
                set16(c, EAX, (uint16_t)r);
                multiply_flags(c, (uint32_t)(int8_t)r, r != (int8_t)r);
                break;
            }
            case 6:
                if (!a || ax / a > 0xff)
                    RAISE(0);
                set16(c, EAX, (uint16_t)(ax % a << 8 | ax / a));
                break;
            case 7: {
                int32_t n = (int16_t)ax, d = (int8_t)a;
                if (!d || n / d != (int8_t)(n / d))
                    RAISE(0);
                set16(c, EAX, (uint16_t)((uint32_t)(n % d) << 8 | (uint8_t)(n / d)));
                break;
            }
            }
            break;
        }
        case 0xf7: {
            DECODE();
            uint32_t a = GET(32);
            switch (REG) {
            case 0: case 1: value = IMMEDIATE32(); logic32(c, a & value); break;
            case 2: PUT(32, ~a); break;
            case 3: PUT(32, sub32(c, 0, a, 0)); break;
            case 4: {
                uint64_t r = (uint64_t)R(EAX) * a;
                R(EAX) = (uint32_t)r;
                R(EDX) = (uint32_t)(r >> 32);
                multiply_flags(c, (uint32_t)r, r >> 32);
                break;
            }
            case 5: {
                int64_t r = (int64_t)(int32_t)R(EAX) * (int32_t)a;
                R(EAX) = (uint32_t)r;
                R(EDX) = (uint32_t)((uint64_t)r >> 32);
                multiply_flags(c, (uint32_t)r, r != (int32_t)r);
                break;
            }
            case 6: {
                uint64_t n = (uint64_t)R(EDX) << 32 | R(EAX);
                if (R(EDX) >= a) /* Also if a is 0. */
                    RAISE(0);
                R(EAX) = (uint32_t)(n / a);
                R(EDX) = (uint32_t)(n % a);
                break;
            }
            case 7: {
                int64_t n = (int64_t)((uint64_t)R(EDX) << 32 | R(EAX));
                int32_t d = (int32_t)a;
                if (!d || (n == INT64_MIN && d == -1) || n / d != (int32_t)(n / d))
                    RAISE(0);
                R(EAX) = (uint32_t)(n / d);
                R(EDX) = (uint32_t)(n % d);
                break;
            }
            }
            break;
        }
        case W(0xf7): {
            DECODE();
            uint16_t a = GET(16);
            switch (REG) {
            case 0: case 1: value = IMMEDIATE16(); logic16(c, a & (uint16_t)value); break;
            case 2: PUT(16, (uint16_t)~a); break;
            case 3: PUT(16, sub16(c, 0, a, 0)); break;
            case 4: {
                uint32_t r = (R(EAX) & 0xffff) * a;
                set16(c, EAX, (uint16_t)r);
                set16(c, EDX, (uint16_t)(r >> 16));
                multiply_flags(c, (uint32_t)(int16_t)r, r >> 16);
                break;
            }
            case 5: {
                int32_t r = (int16_t)R(EAX) * (int16_t)a;
                set16(c, EAX, (uint16_t)r);
                set16(c, EDX, (uint16_t)((uint32_t)r >> 16));
                multiply_flags(c, (uint32_t)(int16_t)r, r != (int16_t)r);
                break;
            }
            case 6: {
                uint32_t n = R(EDX) << 16 | (R(EAX) & 0xffff);
                if (!a || n / a > 0xffff)
                    RAISE(0);
                set16(c, EAX, (uint16_t)(n / a));
                set16(c, EDX, (uint16_t)(n % a));
                break;
            }
            case 7: {
                int64_t n = (int32_t)(R(EDX) << 16 | (R(EAX) & 0xffff)), d = (int16_t)a;
                if (!d || n / d != (int16_t)(n / d))
                    RAISE(0);
                set16(c, EAX, (uint16_t)(n / d));
                set16(c, EDX, (uint16_t)(n % d));
                break;
            }
            }
            break;
        }

        /* Ports */
#define IN(number, size) \
        do { CHARGE(); value = c->calls.in(c, number, size, c->calls.user); } while (0)
#define OUT(number, size, what) \
        do { CHARGE(); c->calls.out(c, number, size, what, c->calls.user); } while (0)
        BOTH(0xe4): IN(*pc, 1); ++pc; set8(c, EAX, (uint8_t)value); break;
        case 0xe5: IN(*pc, 4); ++pc; R(EAX) = value; break;
        case W(0xe5): IN(*pc, 2); ++pc; set16(c, EAX, (uint16_t)value); break;
        BOTH(0xe6): OUT(*pc, 1, get8(c, EAX)); ++pc; break;
        case 0xe7: OUT(*pc, 4, R(EAX)); ++pc; break;
        case W(0xe7): OUT(*pc, 2, get16(c, EAX)); ++pc; break;
        BOTH(0xec): IN(get16(c, EDX), 1); set8(c, EAX, (uint8_t)value); break;
        case 0xed: IN(get16(c, EDX), 4); R(EAX) = value; break;
        case W(0xed): IN(get16(c, EDX), 2); set16(c, EAX, (uint16_t)value); break;
        BOTH(0xee): OUT(get16(c, EDX), 1, get8(c, EAX)); break;
        case 0xef: OUT(get16(c, EDX), 4, R(EAX)); break;
        case W(0xef): OUT(get16(c, EDX), 2, get16(c, EAX)); break;

        /* Strings */
        BOTH(0x6c): BOTH(0x6e): BOTH(0xa4): BOTH(0xa6): BOTH(0xaa): BOTH(0xac): BOTH(0xae):
            c->eip = (uint32_t)(begin - code);
            if (opcode < 0x70)
                CHARGE();
            value = string(c, opcode, 1, repeat, segment, small);
            extra += (uint64_t)(value - 1) * (uint32_t)(pc - begin);
            break;
        case 0x6d: case 0x6f: case 0xa5: case 0xa7: case 0xab: case 0xad: case 0xaf:
        case W(0x6d): case W(0x6f): case W(0xa5): case W(0xa7): case W(0xab): case W(0xad): case W(0xaf):
            c->eip = (uint32_t)(begin - code);
            if (opcode < 0x70)
                CHARGE();
            value = string(c, opcode, wide ? 2 : 4, repeat, segment, small);
            extra += (uint64_t)(value - 1) * (uint32_t)(pc - begin);
            break;

        /* Jumps. Not taken, they also end a block. */
#define JCC(n) \
        case n: \
            value = IMMEDIATE8(); \
            next = condition(c, n & 15) ? pc + (int32_t)value : pc; \
            if (UNLIKELY(next == pc - 8)) \
                goto wait; \
            goto block; \
        case X(n + 0x10): \
            value = IMMEDIATE32(); \
            next = condition(c, n & 15) ? pc + (int32_t)value : pc; \
            goto block;
        JCC(0x70) JCC(0x71) JCC(0x72) JCC(0x73) JCC(0x74) JCC(0x75) JCC(0x76) JCC(0x77)
        JCC(0x78) JCC(0x79) JCC(0x7a) JCC(0x7b) JCC(0x7c) JCC(0x7d) JCC(0x7e) JCC(0x7f)
        EACH(W(0x70)):
        EACH(W(0x78)):
            value = IMMEDIATE8();
            if (condition(c, opcode & 15))
                JUMP((EIP() + value) & 0xffff);
            next = pc;
            goto block;
        EACH(W(X(0x80))):
        EACH(W(X(0x88))):
            value = IMMEDIATE16();
            if (condition(c, opcode & 15))
                JUMP((EIP() + value) & 0xffff);
            next = pc;
            goto block;
        BOTH(0xe0):
        BOTH(0xe1):
        BOTH(0xe2):
        BOTH(0xe3): {
            value = IMMEDIATE8();
            uint32_t count = small ? get16(c, ECX) : R(ECX);
            bool taken = !count;
            if (opcode != 0xe3) {
                --count;
                if (small)
                    set16(c, ECX, (uint16_t)count);
                else
                    R(ECX) = count;
                taken = small ? count & 0xffff : count;
                if (opcode != 0xe2)
                    taken = taken && flag_z(c) == (opcode & 1);
            }
            if (taken && wide)
                JUMP((EIP() + value) & 0xffff);
            next = taken ? pc + (int32_t)value : pc;
            goto block;
        }
        case 0xeb: value = IMMEDIATE8(); next = pc + (int32_t)value; goto block;
        case 0xe9: value = IMMEDIATE32(); next = pc + (int32_t)value; goto block;
        case W(0xeb): value = IMMEDIATE8(); JUMP((EIP() + value) & 0xffff);
        case W(0xe9): value = IMMEDIATE16(); JUMP((EIP() + value) & 0xffff);
        case 0xe8: value = IMMEDIATE32(); push32(c, EIP()); next = pc + (int32_t)value; goto block;
        case W(0xe8): value = IMMEDIATE16(); push16(c, (uint16_t)EIP()); JUMP((EIP() + value) & 0xffff);
        case 0xc2: value = IMMEDIATE16(); address = pop32(c); R(ESP) += value; JUMP(address);
        case 0xc3: address = pop32(c); JUMP(address);
        case W(0xc2): value = IMMEDIATE16(); address = pop16(c); R(ESP) += value; JUMP(address);
        case W(0xc3): address = pop16(c); JUMP(address);
        BOTH(0x9a):
        BOTH(0xea):
            address = wide ? IMMEDIATE16() : IMMEDIATE32();
            value = IMMEDIATE16();
far_jump:
            if (opcode == 0x9a || (opcode == 0xff && REG == 3)) {
                if (wide) {
                    push16(c, c->selector[CS]);
                    push16(c, (uint16_t)EIP());
                } else {
                    push32(c, c->selector[CS]);
                    push32(c, EIP());
                }
            }
            cpu_set_segment(c, CS, (uint16_t)value);
            code = c->memory + c->base[CS];
            JUMP(address);
        BOTH(0xca):
        BOTH(0xcb): {
            uint32_t extra = opcode == 0xca ? fetch16(pc) : 0;
            address = wide ? pop16(c) : pop32(c);
            value = wide ? pop16(c) : pop32(c);
            R(ESP) += extra;
            cpu_set_segment(c, CS, (uint16_t)value);
            code = c->memory + c->base[CS];
            JUMP(address);
        }
        BOTH(0xcf): {
            address = wide ? pop16(c) : pop32(c);
            value = wide ? pop16(c) : pop32(c);
            uint32_t flags = wide ? (c->other_flags & 0xffff0000) | pop16(c) : pop32(c);
            cpu_set_flags(c, flags);
            if ((uint16_t)value != c->selector[CS]) {
                cpu_set_segment(c, CS, (uint16_t)value);
                code = c->memory + c->base[CS];
            }
            JUMP(address);
        }
        BOTH(0xcc): RAISE(3);
        BOTH(0xcd): value = *pc++; RAISE(value);
        BOTH(0xce): if (flag_o(c)) RAISE(4); break;
        BOTH(0xf1): RAISE(1);

        BOTH(0xfe): {
            DECODE();
            uint8_t a = GET(8);
            if (REG == 0)
                PUT(8, inc8(c, a));
            else if (REG == 1)
                PUT(8, dec8(c, a));
            else
                RAISE(6);
            break;
        }
        case 0xff:
            DECODE();
            if (REG == 3 || REG == 5) {
                if (modrm >= 0xc0)
                    RAISE(6);
                value = read16(c, address + 4);
                address = read32(c, address);
                goto far_jump;
            }
            value = GET(32);
            switch (REG) {
            case 0: PUT(32, inc32(c, value)); break;
            case 1: PUT(32, dec32(c, value)); break;
            case 2: push32(c, EIP()); JUMP(value);
            case 4: JUMP(value);
            case 6: push32(c, value); break;
            default: RAISE(6);
            }
            break;
        case W(0xff):
            DECODE();
            if (REG == 3 || REG == 5) {
                if (modrm >= 0xc0)
                    RAISE(6);
                value = read16(c, address + 2);
                address = read16(c, address);
                goto far_jump;
            }
            value = GET(16);
            switch (REG) {
            case 0: PUT(16, inc16(c, (uint16_t)value)); break;
            case 1: PUT(16, dec16(c, (uint16_t)value)); break;
            case 2: push16(c, (uint16_t)EIP()); JUMP(value);
            case 4: JUMP(value);
            case 6: push16(c, (uint16_t)value); break;
            default: RAISE(6);
            }
            break;

        /* Moves */
        BOTH(0x80):
        BOTH(0x82): {
            DECODE();
            uint8_t r = alu8(c, REG, GET(8), *pc);
            ++pc;
            if (REG != 7)
                PUT(8, r);
            break;
        }
        case 0x81:
        case 0x83: {
            DECODE();
            value = opcode == 0x81 ? IMMEDIATE32() : IMMEDIATE8();
            uint32_t r = alu32(c, REG, GET(32), value);
            if (REG != 7)
                PUT(32, r);
            break;
        }
        case W(0x81):
        case W(0x83): {
            DECODE();
            value = opcode == 0x81 ? IMMEDIATE16() : IMMEDIATE8();
            uint16_t r = alu16(c, REG, GET(16), (uint16_t)value);
            if (REG != 7)
                PUT(16, r);
            break;
        }
        BOTH(0x84): DECODE(); logic8(c, GET(8) & get8(c, REG)); break;
        case 0x85: DECODE(); logic32(c, GET(32) & R(REG)); break;
        case W(0x85): DECODE(); logic16(c, GET(16) & get16(c, REG)); break;
        BOTH(0x86): DECODE(); value = GET(8); PUT(8, get8(c, REG)); set8(c, REG, (uint8_t)value); break;
        case 0x87: DECODE(); value = GET(32); PUT(32, R(REG)); R(REG) = value; break;
        case W(0x87): DECODE(); value = GET(16); PUT(16, get16(c, REG)); set16(c, REG, (uint16_t)value); break;
        BOTH(0x88): DECODE(); PUT(8, get8(c, REG)); break;
        case 0x89: DECODE(); PUT(32, R(REG)); break;
        case W(0x89): DECODE(); PUT(16, get16(c, REG)); break;
        BOTH(0x8a): DECODE(); set8(c, REG, GET(8)); break;
        case 0x8b: DECODE(); R(REG) = GET(32); break;
        case W(0x8b): DECODE(); set16(c, REG, GET(16)); break;
        case 0x8d:
        case W(0x8d):
            modrm = *pc++;
            if (modrm >= 0xc0)
                RAISE(6);
            address = effective(c, &pc, modrm, small, &where);
            if (wide)
                set16(c, REG, (uint16_t)address);
            else
                R(REG) = address;
            break;
        EACH(0x90): value = R(opcode & 7); R(opcode & 7) = R(EAX); R(EAX) = value; break;
        EACH(W(0x90)):
            value = R(opcode & 7);
            set16(c, opcode & 7, get16(c, EAX));
            set16(c, EAX, (uint16_t)value);
            break;
        case 0x98: R(EAX) = (uint32_t)(int16_t)R(EAX); break;
        case W(0x98): set16(c, EAX, (uint16_t)(int8_t)R(EAX)); break;
        case 0x99: R(EDX) = (uint32_t)((int32_t)R(EAX) >> 31); break;
        case W(0x99): set16(c, EDX, (uint16_t)((int16_t)R(EAX) >> 15)); break;
        BOTH(0x9b): break;
        BOTH(0x9e): set_status(c, (cpu_flags(c) & FLAG_O) | (R(EAX) >> 8 & 0xd5)); break;
        BOTH(0x9f): set8(c, 4, (uint8_t)cpu_flags(c)); break;
        BOTH(0xa0): address = IMMEDIATE_ADDRESS(); where = DS; set8(c, EAX, read8(c, address + SEGMENT())); break;
        case 0xa1: address = IMMEDIATE_ADDRESS(); where = DS; R(EAX) = read32(c, address + SEGMENT()); break;
        case W(0xa1): address = IMMEDIATE_ADDRESS(); where = DS; set16(c, EAX, read16(c, address + SEGMENT())); break;
        BOTH(0xa2): address = IMMEDIATE_ADDRESS(); where = DS; write8(c, address + SEGMENT(), get8(c, EAX)); break;
        case 0xa3: address = IMMEDIATE_ADDRESS(); where = DS; write32(c, address + SEGMENT(), R(EAX)); break;
        case W(0xa3): address = IMMEDIATE_ADDRESS(); where = DS; write16(c, address + SEGMENT(), get16(c, EAX)); break;
        BOTH(0xa8): logic8(c, get8(c, EAX) & *pc); ++pc; break;
        case 0xa9: value = IMMEDIATE32(); logic32(c, R(EAX) & value); break;
        case W(0xa9): value = IMMEDIATE16(); logic16(c, (uint16_t)(R(EAX) & value)); break;
        EACH(0xb0): EACH(W(0xb0)): set8(c, opcode & 7, *pc); ++pc; break;
        EACH(0xb8): R(opcode & 7) = IMMEDIATE32(); break;
        EACH(W(0xb8)): value = IMMEDIATE16(); set16(c, opcode & 7, (uint16_t)value); break;
        BOTH(0xc6): DECODE(); value = *pc++; PUT(8, (uint8_t)value); break;
        case 0xc7: DECODE(); value = IMMEDIATE32(); PUT(32, value); break;
        case W(0xc7): DECODE(); value = IMMEDIATE16(); PUT(16, (uint16_t)value); break;
        BOTH(0xd6): set8(c, EAX, flag_c(c) ? 0xff : 0); break;
        BOTH(0xd7):
            where = DS;
            address = R(EBX) + (R(EAX) & 0xff);
            set8(c, EAX, read8(c, (small ? address & 0xffff : address) + SEGMENT()));
            break;

        /* Shifts */
#define SHIFT(n, bits, count) \
        do { \
            DECODE(); \
            value = (count); \
            PUT(bits, shift##bits(c, REG, GET(bits), value)); \
        } while (0)
        BOTH(0xc0): SHIFT(0xc0, 8, *pc++); break;
        case 0xc1: SHIFT(0xc1, 32, *pc++); break;
        case W(0xc1): SHIFT(0xc1, 16, *pc++); break;
        BOTH(0xd0): SHIFT(0xd0, 8, 1); break;
        case 0xd1: SHIFT(0xd1, 32, 1); break;
        case W(0xd1): SHIFT(0xd1, 16, 1); break;
        BOTH(0xd2): SHIFT(0xd2, 8, get8(c, ECX)); break;
        case 0xd3: SHIFT(0xd3, 32, get8(c, ECX)); break;
        case W(0xd3): SHIFT(0xd3, 16, get8(c, ECX)); break;
        case X(0xa4): case X(0xa5): case X(0xac): case X(0xad):
        case W(X(0xa4)): case W(X(0xa5)): case W(X(0xac)): case W(X(0xad)):
            DECODE();
            value = opcode & 1 ? get8(c, ECX) : *pc++;
            if (wide)
                PUT(16, (uint16_t)double_shift(c, opcode < X(0xa8), 16, GET(16), get16(c, REG), value));
            else
                PUT(32, double_shift(c, opcode < X(0xa8), 32, GET(32), R(REG), value));
            break;

        /* FPU */
        EACH(0xd8):
        EACH(W(0xd8)):
            DECODE();
            if (modrm < 0xc0)
                fpu_memory(c, opcode, REG, address);
            else if (!fpu_registers(c, opcode, modrm))
                RAISE(6);
            break;

        BOTH(0xd4):
            value = *pc++;
            if (!value)
                RAISE(0);
            adjust_decimal(c, opcode, value);
            break;
        BOTH(0xd5): adjust_decimal(c, opcode, *pc); ++pc; break;
        BOTH(0xf4): /* Waits for an interrupt. */
            CHARGE();
            if (clock->now < clock->due)
                clock->now = clock->due;
            next = pc;
            goto block;
        BOTH(0xf5): set_co(c, !flag_c(c), flag_o(c)); break;
        BOTH(0xf8): set_co(c, 0, flag_o(c)); break;
        BOTH(0xf9): set_co(c, 1, flag_o(c)); break;
        BOTH(0xfa): c->other_flags &= ~0x200u; break;
        BOTH(0xfb): c->other_flags |= 0x200; break;
        BOTH(0xfc): c->other_flags &= ~(uint32_t)FLAG_D; break;
        BOTH(0xfd): c->other_flags |= FLAG_D; break;

        /* After 0F */
        BOTH(X(0x00)): { /* VERR and VERW */
            DECODE();
            uint32_t rights, limit, flags = cpu_flags(c) & ~(uint32_t)FLAG_Z;
            if ((REG & 6) != 4)
                RAISE(6);
            if (describe(c, GET(16), &rights, &limit) &&
                (REG == 4 ? (rights & 0xa00) != 0x800 : (rights & 0xa00) == 0x200))
                flags |= FLAG_Z;
            set_status(c, flags);
            break;
        }
        BOTH(X(0x02)): /* LAR */
        BOTH(X(0x03)): { /* LSL */
            DECODE();
            uint32_t rights, limit, flags = cpu_flags(c) & ~(uint32_t)FLAG_Z;
            if (describe(c, GET(16), &rights, &limit)) {
                value = opcode == X(0x02) ? rights : limit;
                if (wide)
                    set16(c, REG, (uint16_t)value);
                else
                    R(REG) = value;
                flags |= FLAG_Z;
            }
            set_status(c, flags);
            break;
        }
        BOTH(X(0x06)): break; /* CLTS */
        BOTH(X(0x08)): BOTH(X(0x09)): break; /* The caches. */
        BOTH(X(0x20)): /* MOV from CR0: protected mode with an FPU. */
            modrm = *pc++;
            R(RM) = REG ? 0 : 0x11;
            break;
        BOTH(X(0x22)): ++pc; break;
        BOTH(X(0x31)): {
            CHARGE();
            R(EAX) = (uint32_t)clock->now;
            R(EDX) = (uint32_t)(clock->now >> 32);
            break;
        }
        EACH(X(0x40)):
        EACH(X(0x48)): DECODE(); value = GET(32); if (condition(c, opcode & 15)) R(REG) = value; break;
        EACH(W(X(0x40))):
        EACH(W(X(0x48))):
            DECODE();
            value = GET(16);
            if (condition(c, opcode & 15))
                set16(c, REG, (uint16_t)value);
            break;
        EACH(X(0x90)): EACH(X(0x98)): EACH(W(X(0x90))): EACH(W(X(0x98))):
            DECODE();
            PUT(8, condition(c, opcode & 15));
            break;
        BOTH(X(0xa2)): identify(c); break;
        case X(0xa3): case X(0xab): case X(0xb3): case X(0xbb): case X(0xba):
        case W(X(0xa3)): case W(X(0xab)): case W(X(0xb3)): case W(X(0xbb)): case W(X(0xba)): {
            DECODE();
            unsigned bits = wide ? 16 : 32, operation = opcode >> 3 & 3;
            if (opcode == X(0xba)) {
                if (REG < 4)
                    RAISE(6);
                operation = REG & 3;
                value = *pc++;
            } else {
                value = wide ? (uint32_t)(int16_t)R(REG) : R(REG);
                /* The bit may be outside of the operand. */
                if (modrm < 0xc0)
                    address += (uint32_t)((int32_t)value >> (wide ? 4 : 5)) * (bits / 8);
            }
            value &= bits - 1;
            uint32_t a = wide ? GET(16) : GET(32), bit = 1u << value;
            set_co(c, !!(a & bit), flag_o(c));
            if (!operation)
                break;
            a = operation == 1 ? a | bit : operation == 2 ? a & ~bit : a ^ bit;
            if (wide)
                PUT(16, (uint16_t)a);
            else
                PUT(32, a);
            break;
        }
        BOTH(X(0xb0)): {
            DECODE();
            uint8_t a = GET(8);
            sub8(c, get8(c, EAX), a, 0);
            if (flag_z(c))
                PUT(8, get8(c, REG));
            else
                set8(c, EAX, a);
            break;
        }
        case X(0xb1): {
            DECODE();
            uint32_t a = GET(32);
            sub32(c, R(EAX), a, 0);
            if (flag_z(c))
                PUT(32, R(REG));
            else
                R(EAX) = a;
            break;
        }
        case W(X(0xb1)): {
            DECODE();
            uint16_t a = GET(16);
            sub16(c, get16(c, EAX), a, 0);
            if (flag_z(c))
                PUT(16, get16(c, REG));
            else
                set16(c, EAX, a);
            break;
        }
        case X(0xb6): DECODE(); R(REG) = GET(8); break;
        case X(0xb7): DECODE(); R(REG) = GET(16); break;
        case X(0xbe): DECODE(); R(REG) = (uint32_t)(int8_t)GET(8); break;
        case X(0xbf): DECODE(); R(REG) = (uint32_t)(int16_t)GET(16); break;
        case W(X(0xb6)): DECODE(); set16(c, REG, GET(8)); break;
        case W(X(0xbe)): DECODE(); set16(c, REG, (uint16_t)(int8_t)GET(8)); break;
        case W(X(0xb7)): case W(X(0xbf)): DECODE(); set16(c, REG, GET(16)); break;
        BOTH(X(0xbc)): /* BSF */
        BOTH(X(0xbd)): /* BSR */
            DECODE();
            value = wide ? GET(16) : GET(32);
            logic32(c, value);
            if (!value)
                break;
            value = (uint32_t)(opcode == X(0xbc) ? __builtin_ctz(value) : 31 - __builtin_clz(value));
            if (wide)
                set16(c, REG, (uint16_t)value);
            else
                R(REG) = value;
            break;
        BOTH(X(0xc0)): {
            DECODE();
            uint8_t a = GET(8), r = add8(c, a, get8(c, REG), 0);
            set8(c, REG, a);
            PUT(8, r);
            break;
        }
        case X(0xc1): {
            DECODE();
            uint32_t a = GET(32), r = add32(c, a, R(REG), 0);
            R(REG) = a;
            PUT(32, r);
            break;
        }
        case W(X(0xc1)): {
            DECODE();
            uint16_t a = GET(16), r = add16(c, a, get16(c, REG), 0);
            set16(c, REG, a);
            PUT(16, r);
            break;
        }
        EACH(X(0xc8)): EACH(W(X(0xc8))): R(opcode & 7) = __builtin_bswap32(R(opcode & 7)); break;

        default:
            RAISE(6);
        }
        continue;

wait:
        /* The game waits for its timer with CMP register, [address] and a jump
           back to that (aaacd). Only an interrupt can end this, so let the time
           pass that all rounds until then would take. */
        CHARGE();
        if (next == begin - 6 && next[0] == 0x3b && (next[1] & 0xc7) == 5 && !c->small &&
            clock->now < clock->due) {
            uint64_t round = (uint64_t)8 * clock->scale >> 8;
            if (round)
                clock->now += (clock->due - clock->now + round - 1) / round * round;
        }

block:
        /* Every instruction that may jump comes here. */
        CHARGE();
        pc = charged = next;
        if (UNLIKELY((size_t)(pc - c->memory) >= RAM_SIZE - 16)) {
            c->eip = (uint32_t)(begin - code);
            invalid(c, CPU_FETCH, (uint32_t)(pc - c->memory));
            return c->error;
        }
        c->eip = EIP(); /* Also for messages about what follows. */
        if (UNLIKELY(clock->now >= clock->due) && !c->stop)
            c->calls.due(c, c->calls.user);
        if (UNLIKELY(c->stop))
            return c->error;
        continue;

interrupt:
        /* Software interrupts return to the next instruction, but errors to
           the one that failed. */
        CHARGE();
        if (opcode < 0xcc || opcode > 0xce)
            pc = begin;
        c->eip = EIP();
        c->calls.interrupt(c, vector, c->calls.user);
        if (c->stop)
            return c->error;
        if (vector == 6 && c->eip == EIP())
            return c->error = CPU_BAD_INSTRUCTION;
        code = c->memory + c->base[CS];
        charged = pc;
        next = code + c->eip;
        goto block;
    }
}

/* The interface */

Cpu *cpu_open(uint8_t *memory, uint8_t *window, uint32_t gdt, CpuClock *clock,
              const CpuCalls *calls)
{
    Cpu *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->memory = memory;
    c->window = window;
    c->gdt = gdt;
    c->clock = clock;
    c->calls = *calls;
    fpu_reset(c);
    cpu_set_flags(c, 0);
    return c;
}

void cpu_close(Cpu *c)
{
    if (c)
        free(c->probe_list);
    free(c);
}

bool cpu_probe(Cpu *c, uint32_t address)
{
    uint32_t *list = realloc(c->probe_list, (c->probe_count + 1) * sizeof *list);
    if (!list)
        return false;
    c->probe_list = list;
    list[c->probe_count++] = address;
    c->probes[address % CPU_FILTER] = 1;
    return true;
}

const char *cpu_error(CpuError error)
{
    static const char *const names[] = {"No error", "Invalid memory access",
                                        "Invalid instruction"};
    return names[error];
}

CpuFpu cpu_fpu(const Cpu *c)
{
    CpuFpu fpu = {.control = c->control, .status = fpu_status(c), .tags = fpu_tags(c)};
    for (int i = 0; i < 8; i++)
        store_extended(&c->st[i], fpu.registers[i]);
    return fpu;
}

void cpu_set_fpu(Cpu *c, const CpuFpu *fpu)
{
    c->control = fpu->control;
    set_fpu_status(c, fpu->status);
    set_fpu_tags(c, fpu->tags);
    for (int i = 0; i < 8; i++)
        load_extended(&c->st[i], fpu->registers[i]);
}
