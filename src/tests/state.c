/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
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
    assert(!guest_cpu(&g, &g));
    uint16_t cs = CODE_SELECTOR, ss = DATA_SELECTOR;
    assert(!uc_reg_write(g.cpu, UC_X86_REG_CS, &cs));
    assert(!uc_reg_write(g.cpu, UC_X86_REG_SS, &ss));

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
    assert(!uc_mem_read(g.cpu, WINDOW, &byte, 1) && byte == 42);
    assert(g.mem[HEAP] == 55 && read(file->fd, &byte, 1) == 1 && byte == 'y');

    // Bad states and unavailable resources leave the live CPU and files alone.
    uc_engine *cpu = g.cpu;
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
    uc_close(g.cpu);
    guest_destroy(&g);
    return 0;
}
