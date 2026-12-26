/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#undef NDEBUG
#include <assert.h>
#include <unicorn/unicorn.h>

static void check_operands(void)
{
    static const uint8_t loop[] = {
        0x40,                   // 1000 inc eax
        0x49,                   // 1001 dec ecx
        0x7f, 0xfc,             // 1002 jg 1000
        0x66, 0x05, 2, 0,       // 1004 add ax, 2
        0x0f, 0x85, 1, 0, 0, 0, // 1008 jne 100f
        0x40,                   // 100e inc eax
    };
    static const uint8_t patch[] = {
        0xc6, 0x05, 3,    0x10, 0,    0, 0xfd,          // jg 1001
        0x66, 0xc7, 0x05, 6,    0x10, 0, 0,    4, 0,    // add ax, 4
        0xc7, 0x05, 10,   0x10, 0,    0, 0,    0, 0, 0, // jne 100e
    };
    uint8_t operands[sizeof loop] = {[3] = 1, [6] = 2, [10] = 4};
    uc_engine *cpu;
    assert(uc_open(UC_ARCH_X86, UC_MODE_32, &cpu) == UC_ERR_OK);
    assert(uc_mem_map(cpu, 0x1000, 4096, UC_PROT_ALL) == UC_ERR_OK);
    assert(uc_mem_write(cpu, 0x1000, loop, sizeof loop) == UC_ERR_OK);
    assert(uc_mem_write(cpu, 0x1100, patch, sizeof patch) == UC_ERR_OK);
    uc_x86_patched_operands(cpu, operands, 0x1000, sizeof operands);
    for (int i = 0; i < 2; i++) {
        if (i)
            assert(uc_emu_start(cpu, 0x1100, 0x1100 + sizeof patch, 0, 0) == UC_ERR_OK);
        uint32_t eax = 0, ecx = 3;
        assert(uc_reg_write(cpu, UC_X86_REG_EAX, &eax) == UC_ERR_OK);
        assert(uc_reg_write(cpu, UC_X86_REG_ECX, &ecx) == UC_ERR_OK);
        assert(uc_emu_start(cpu, 0x1000, 0x1000 + sizeof loop, 0, 0) == UC_ERR_OK);
        assert(uc_reg_read(cpu, UC_X86_REG_EAX, &eax) == UC_ERR_OK);
        assert(eax == (i ? 1 + 4 + 1 : 3 + 2));
    }
    assert(operands[3] == 0x81 && operands[6] == 0x82 && operands[10] == 0x84);
    uc_close(cpu);
}

static void tick(uc_engine *cpu, uint64_t pc, uint32_t size, void *user)
{
    uc_block_clock *clock = user;
    assert(pc == 0x1000 && size == 3);
    if (clock->scale == 512) {
        assert(clock->now == 12);
        clock->scale = 384;
        clock->due = 21;
    } else {
        // Three more iterations, each rounded down to four ticks.
        assert(clock->now == 24);
        uc_emu_stop(cpu);
    }
}

static void check_clock(void)
{
    // inc eax, jmp back to the increment
    static const uint8_t loop[] = {0x40, 0xeb, 0xfd};
    uc_block_clock clock = {.due = 12, .scale = 512};
    uc_engine *cpu;
    uc_hook hook;
    uint32_t eax = 0;
    assert(uc_open(UC_ARCH_X86, UC_MODE_32, &cpu) == UC_ERR_OK);
    assert(uc_mem_map(cpu, 0x1000, 4096, UC_PROT_ALL) == UC_ERR_OK);
    assert(uc_mem_write(cpu, 0x1000, loop, sizeof loop) == UC_ERR_OK);
    assert(uc_hook_add(cpu, &hook, UC_HOOK_BLOCK, tick, &clock, 1, 0) == UC_ERR_OK);
    uc_x86_block_clock(cpu, &clock);
    assert(uc_emu_start(cpu, 0x1000, 0xffffffff, 1000000, 0) == UC_ERR_OK);
    assert(clock.now == 24);
    assert(uc_reg_read(cpu, UC_X86_REG_EAX, &eax) == UC_ERR_OK);
    assert(eax == 4); // The hook stopped the fifth block before it ran.
    uc_close(cpu);
}

int main(void)
{
    check_operands();
    check_clock();
    return 0;
}
