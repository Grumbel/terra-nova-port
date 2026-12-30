/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../input.h"
#include "../exe.h"
#undef NDEBUG
#include <assert.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

static void key(Input *in, SDL_Scancode code)
{
    SDL_Event e = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = code}};
    input_event(in, &e);
    menu_request(in);
    menu_finish(in);
    e.type = SDL_EVENT_KEY_UP;
    input_event(in, &e);
}

int main(void)
{
    static Guest g;
    char root[] = "/tmp/terranova-state-XXXXXX", path[STATE_PATH], data[128];
    assert(mkdtemp(root) && guest_init(&g));
    strcpy(g.dos.saves, root);
    snprintf(data, sizeof data, "%s/TEST.DAT", root);
    assert(dos_save(&g.dos, "TEST.DAT", (const uint8_t *)"abc", 3));
    DosFile *file = &g.dos.files[0];
    *file = (DosFile){.kind = FILE_HOST, .fd = open(data, O_RDONLY), .path = "TEST.DAT"};
    assert(lseek(file->fd, 1, SEEK_SET) == 1);

    dpmi_init(&g);
    g.pit.count = 65536;
    g.video.bank = 2;
    g.video.memory[2 * WINDOW_SIZE] = 42;
    g.mem[HEAP] = 55;
    assert(guest_cpu(&g, &g));
    cpu_set_segment(g.cpu, CS, CODE_SELECTOR);
    cpu_set_segment(g.cpu, SS, DATA_SELECTOR);
    g.cpu->r[EBX] = 0x12345678;
    cpu_set_flags(g.cpu, 0x8d7);
    CpuFpu fpu = {.control = 0x27f, .status = 7 << 11, .tags = 0x3fff};
    static const uint8_t half[10] = {[7] = 0x80, 0xfe, 0x3f};
    memcpy(fpu.registers[7], half, sizeof half);
    cpu_set_fpu(g.cpu, &fpu);

    Input in;
    input_init(&in, &g, NULL);
    Menu *m = &in.menu;
    key(&in, SDL_SCANCODE_F12);
    key(&in, SDL_SCANCODE_DOWN);
    key(&in, SDL_SCANCODE_RETURN);
    assert(m->page == SAVE && m->slot_count == 0);
    key(&in, SDL_SCANCODE_RETURN);
    assert(!m->open && !SDL_GetAtomicInt(&m->paused));
    state_path(path, root, 1);

    // Reopen the handle at its old position without rolling back disk changes.
    assert(dos_save(&g.dos, "TEST.DAT", (const uint8_t *)"xyz", 3));
    g.mem[HEAP] = 0;
    assert(!state_load(&g, path));
    uint8_t byte;
    assert(*g.cpu->window == 42);
    CpuFpu loaded = cpu_fpu(g.cpu);
    assert(g.cpu->r[EBX] == 0x12345678 && cpu_flags(g.cpu) == 0x8d7);
    assert(g.cpu->selector[CS] == CODE_SELECTOR && g.cpu->selector[SS] == DATA_SELECTOR);
    assert(loaded.control == fpu.control && loaded.status == fpu.status &&
           loaded.tags == fpu.tags && !memcmp(loaded.registers[7], half, sizeof half));
    assert(g.mem[HEAP] == 55 && read(file->fd, &byte, 1) == 1 && byte == 'y');

    // Bad states and unavailable resources leave the live CPU and files alone.
    Cpu *cpu = g.cpu;
    g.mem[HEAP] = 77;
    g.program_crc++;
    assert(state_load(&g, path));
    g.program_crc--;
    assert(!unlink(data) && state_load(&g, path));
    int fd = open(path, O_RDWR);
    assert(fd >= 0 && lseek(fd, -1, SEEK_END) > 0 && read(fd, &byte, 1) == 1);
    byte ^= 1;
    assert(lseek(fd, -1, SEEK_END) > 0 && write(fd, &byte, 1) == 1 && !close(fd));
    key(&in, SDL_SCANCODE_F12);
    key(&in, SDL_SCANCODE_DOWN);
    key(&in, SDL_SCANCODE_DOWN);
    key(&in, SDL_SCANCODE_RETURN);
    assert(m->page == LOAD && m->slot_count == 1);
    key(&in, SDL_SCANCODE_RETURN);
    assert(m->open && strstr(m->message, "Damaged"));
    assert(g.cpu == cpu && g.mem[HEAP] == 77 && read(file->fd, &byte, 1) == 1 && byte == 'z');
    key(&in, SDL_SCANCODE_DELETE);
    assert(m->confirm && !access(path, F_OK));
    key(&in, SDL_SCANCODE_DELETE);
    assert(!m->slot_count && access(path, F_OK));
    key(&in, SDL_SCANCODE_F12);

    snprintf(path, sizeof path, "%s/savestates", root);
    assert(!rmdir(path) && !rmdir(root));
    cpu_close(g.cpu);
    guest_destroy(&g);
    return 0;
}
