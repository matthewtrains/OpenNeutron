// EXI devices: clock and settings memory (SRAM), and a memory card in slot A.
#include "runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <windows.h>

#define CARD_SIZE (512u * 1024)     // 4 Mbit, the "59 block" card
#define CARD_ID 0x00000004u
static u8* s_card; static char s_card_path[600]; static int s_dirty;
static u8 s_sram[64];
static u32 s_ipl_cmd; static int s_ipl_n; static u32 s_ipl_pos;
static u8 s_cmd[8]; static int s_cmd_n; static u32 s_addr; static u8 s_status = 0x41;
static u8 s_page[256]; static int s_page_n; static int s_irq_on; u32 clock_now(void);

static void sram_checksum(void) {
    u16 a = 0, b = 0;
    for (int i = 0x0C; i < 0x14; i += 2) { u16 v = read_be16(s_sram + i); a += v; b += (u16)~v; }
    write_be16(s_sram, a); write_be16(s_sram + 2, b);
}
static void checksum(const u8* p, u32 n, u8* out) {
    u16 a = 0, b = 0; for (u32 i = 0; i < n; i += 2) { u16 v = read_be16(p + i); a += v; b += (u16)~v; }
    write_be16(out, a == 0xFFFF ? 0 : a); write_be16(out + 2, b == 0xFFFF ? 0 : b);
}
// An empty card as the console's own formatting leaves it, so that games do not ask for it
static void card_format(u64 t) {
    memset(s_card, 0xFF, CARD_SIZE); u8* h = s_card; memset(h, 0, 0x26); u64 n = t;
    for (int i = 0; i < 12; i++) { n = (u64)((s64)(n * 1103515245 + 12345) >> 16); h[i] = (u8)n; n = (u64)((s64)(n * 1103515245 + 12345) >> 16) & 0x7FFF; }      // plus the console's card ID, which is zero
    write_be32(h + 12, (u32)(t >> 32)); write_be32(h + 16, (u32)t); write_be16(h + 0x22, CARD_SIZE / (128 * 1024)); checksum(h, 0x1FC, h + 0x1FC);
    for (int i = 0; i < 2; i++) {       // the list of files and the map of blocks, each kept twice
        u8* d = s_card + 0x2000 * (1 + i); write_be16(d + 0x1FFA, (u16)i); checksum(d, 0x1FFC, d + 0x1FFC);
        u8* m = s_card + 0x2000 * (3 + i); memset(m, 0, 0x2000); write_be16(m + 4, (u16)i); write_be16(m + 6, CARD_SIZE / 0x2000 - 5); write_be16(m + 8, 4); checksum(m + 4, 0x1FFC, m);
    }
}
static int card_blank(void) { for (u32 i = 0; i < 0xA000; i++) if (s_card[i] != 0xFF) return 0; return 1; }
static int card_read(const char* path) {
    u8* p = malloc(CARD_SIZE + 1); FILE* f = fopen(path, "rb"); size_t n = f ? fread(p, 1, CARD_SIZE + 1, f) : 0; if (f) fclose(f);
    if (n == CARD_SIZE) memcpy(s_card, p, CARD_SIZE); free(p); return n == CARD_SIZE;
}
// The new file is complete before it takes the place of the old one, so there is a whole one at any moment
static ULONGLONG s_changed;
static void card_save(void) {
    if (!s_dirty || !s_card) return;
    char tmp[640]; snprintf(tmp, sizeof tmp, "%s.tmp", s_card_path); static int told;
    HANDLE f = CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL); DWORD n = 0; int ok = f != INVALID_HANDLE_VALUE;
    if (ok) { ok = WriteFile(f, s_card, CARD_SIZE, &n, NULL) && n == CARD_SIZE && FlushFileBuffers(f); CloseHandle(f); }
    if (ok) ok = MoveFileExA(tmp, s_card_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (ok) { s_dirty = 0; told = 0; if (g_verbose) rt_log("memory card saved"); } else { s_changed = GetTickCount64(); if (!told++) rt_log("error: the memory card could not be saved to %s (error %lu), trying again", s_card_path, GetLastError()); }
}
// Every field: a save is many small writes, so the file is written once they have stopped for a moment
int exi_card_busy(void) { return s_dirty || (s_changed && GetTickCount64() - s_changed < 700); }
void exi_field(void) { if (s_dirty && GetTickCount64() - s_changed > 400) card_save(); }
int exi_init(const char* dir) {
    s_sram[0x13] = 0x2C;            // stereo, boot flags
    s_sram[0x3A] = s_sram[0x3B] = 0xFF; // checksum of the (all zero) card IDs
    sram_checksum();
    s_card = malloc(CARD_SIZE); memset(s_card, 0xFF, CARD_SIZE); s_dirty = 0;
    snprintf(s_card_path, sizeof s_card_path, "%s/memcard_a.raw", dir); char b[640];
    if (GetFileAttributesA(s_card_path) != INVALID_FILE_ATTRIBUTES) {
        if (!card_read(s_card_path)) {      // never write over something that may still hold somebody's games
            snprintf(b, sizeof b, "%s.damaged", s_card_path); rt_log("error: %s is not a whole memory card; it is kept as %s", s_card_path, b);
            if (!MoveFileExA(s_card_path, b, 0)) { rt_log("error: it could not be moved (error %lu)", GetLastError()); return 0; }
            snprintf(b, sizeof b, "%s.backup", s_card_path); if (card_read(b)) s_dirty = 1;
        }
        else if (!card_blank()) { snprintf(b, sizeof b, "%s.backup", s_card_path); CopyFileA(s_card_path, b, FALSE); }      // as it was before this run
    }
    if (card_blank()) { card_format((u64)clock_now() * 40500000); s_dirty = 1; rt_log("memory card: new, formatted"); }
    card_save(); atexit(card_save); return 1;
}
int exi_present(int ch) { return ch == 0; }

void exi_select(int ch, int cs) {
    if (ch != 0) return;
    if (!(cs & 1) && s_cmd_n) {     // card deselected: finish the pending command
        u8 c = s_cmd[0];
        if (c == 0xF2 && s_page_n) {
            for (int i = 0; i < s_page_n; i++) s_card[((s_addr & ~127u) | ((s_addr + i) & 127)) % CARD_SIZE] &= s_page[i];
            s_dirty = 1;
        } else if (c == 0xF1 && s_cmd_n >= 3) { memset(s_card + (s_addr & ~0x1FFFu) % CARD_SIZE, 0xFF, 0x2000); s_dirty = 1; }
        else if (c == 0xF4 && s_cmd_n >= 3) { memset(s_card, 0xFF, CARD_SIZE); s_dirty = 1; }
        else if (c == 0x89) s_status &= ~0x18;
        else if (c == 0x81 && s_cmd_n >= 2) s_irq_on = s_cmd[1] & 1;
        if (s_irq_on && ((c == 0xF2 && s_page_n) || c == 0xF1 || c == 0xF4)) exi_raise(0, c == 0xF2 ? 200000 : 900000);
        s_cmd_n = 0; s_page_n = 0;
        if (c == 0xF1 || c == 0xF2 || c == 0xF4) s_changed = GetTickCount64();
    }
    s_ipl_n = 0;
}

static u8 card_byte(u8 in, int write) {
    if (s_cmd_n == 0) { s_cmd[s_cmd_n++] = in; s_addr = 0; return 0xFF; }
    u8 c = s_cmd[0]; int i = s_cmd_n - 1; if (s_cmd_n < 8) s_cmd[s_cmd_n] = in; s_cmd_n++;
    switch (c) {
    case 0x00: return i >= 1 ? (u8)(CARD_ID >> (24 - ((i - 1) & 3) * 8)) : 0xFF;
    case 0x83: return s_status;
    case 0x85: return i == 0 ? 0 : (i & 1) ? 0xC2 : 0x21;
    case 0x52: case 0xF2: case 0xF1:
        if (i == 0) s_addr |= (u32)(in & 0x7F) << 17;
        else if (i == 1) s_addr |= (u32)in << 9;
        else if (i == 2 && c != 0xF1) s_addr |= (u32)(in & 3) << 7;
        else if (i == 3 && c != 0xF1) s_addr |= in & 0x7F;
        else if (c == 0x52 && !write) return s_card[s_addr++ % CARD_SIZE];
        else if (c == 0xF2 && write && s_page_n < 256) s_page[s_page_n++] = in;
        return 0xFF;
    }
    return 0xFF;
}
u32 clock_now(void) {                 // seconds since 2000 in local time, as the console counts
    time_t t = time(NULL); return (u32)(_mkgmtime(localtime(&t)) - 946684800);
}
static u8 ipl_byte(u8 in, int write) {
    if (s_ipl_n < 4) { s_ipl_cmd = s_ipl_cmd << 8 | in; if (++s_ipl_n == 4) s_ipl_pos = 0; return 0xFF; }
    u32 reg = s_ipl_cmd & 0x7FFFFFFF, p = s_ipl_pos++;
    if ((reg & 0xFFFFFF00) == 0x20000000) {
        static u8 rtc[4];
        if (p == 0) write_be32(rtc, clock_now());
        return rtc[p & 3];
    }
    if (reg >= 0x20000100 && reg < 0x20001100) {
        u32 o = ((reg - 0x20000100) >> 6) + p;
        if (o >= 64) return 0;
        if (write && (s_ipl_cmd >> 31)) s_sram[o] = in;
        return s_sram[o];
    }
    if (reg == 0x20010000 && write) { if (in == '\r') in = '\n'; if (g_verbose) fputc(in, stderr); return 0; }
    return 0;                       // boot ROM contents are not provided
}
static u8 dev_byte(int ch, int cs, u8 in, int write) {
    if (ch == 0 && (cs & 1)) return card_byte(in, write);
    if (ch == 0 && (cs & 2)) return ipl_byte(in, write);
    return (ch == 0 && (cs & 4)) || ch == 2 ? 0 : 0xFF;
}
u32 exi_imm(int ch, int cs, u32 data, int len, int rw) {
    u32 out = 0;
    for (int i = 0; i < len; i++) out |= (u32)dev_byte(ch, cs, rw == 0 ? 0 : (u8)(data >> (24 - i * 8)), rw != 0) << (24 - i * 8);
    return rw == 1 ? data : out;
}
void exi_dma(int ch, int cs, u8* mem, u32 len, int write) {
    for (u32 i = 0; i < len; i++) { u8 r = dev_byte(ch, cs, write ? mem[i] : 0, write); if (!write) mem[i] = r; }
}
