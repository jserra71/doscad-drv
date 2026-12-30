// SPDX-FileCopyrightText: 2026 Joaquim Serra
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Developed by Claude Opus 5.5 in high effort mode.
// DOSCADWHEEL check (1.8.4): Claude Opus 5.6, 2026-12-30.
//
// DRVINST.COM: installs DOSCAD.DRV in an OrCAD 386+ set-up and checks it.
//
//   DRVINST          checks the set-up, shows what it will change and asks; on Y it
//                    copies the DOSCAD.DRV that sits next to DRVINST.COM into
//                    %ORCADESP%\DRV and sets PDRV and DD in every .CFG and .BCF that
//                    names a display driver, after saving each file it changes in
//                    DRVBAK.nnn (a new directory in the current one).
//   DRVINST /CHECK   only checks: nothing is changed.
//   DRVINST /UNDO    puts back the files of the last DRVBAK.nnn, after asking.
//
// What it shows also goes to DRVINST.TXT in the current directory.
//
// Check flow:
//  1. Environment: ORCADESP, ORCADEXE, ORCADPROJ, ORCADDD and the DOSCAD*
//     variables; directories that do not exist, values with trailing spaces,
//     DOSCADVRES / DOSCADESPRES values the driver ignores.
//  2. ESP: %ORCADPROJ%\TEMPLATE\ESP.CFG (DESIGN, DD, PDRV, EDITOR); the current
//     design's directory and the EDITOR program must exist.
//  3. Designs: every directory under %ORCADPROJ%; the DD and PDRV of each *.CFG
//     and *.BCF file in it (a .BCF is read before the .CFG of the same name).
//  4. Drivers: every file named in step 3, ORCADDD and the DOSCAD.DRV copies in %ORCADESP%\DRV,
//     told apart by size and CRC-32: this package's DOSCAD.DRV, another build of
//     DOSCAD.DRV, OrCAD's VGA640.DRV or another driver.
//  5. Font: the VGA640.DRV the driver will read its 8x8 font from (the same
//     search as load_font in doscad.c).
//  6. VESA: the 8bpp modes of the BIOS and the mode and scale the driver will
//     pick for ESP and for PCB386 / DRAFT (as choose_mode and pick_mode do).
//  7. Summary: the problems and notes found, numbered, each with what to do.

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef short i16;
typedef int i32;

// The build passes this package's DOSCAD.DRV identity and version.
#ifndef DRV_SIZE
#define DRV_SIZE 0u
#endif
#ifndef DRV_CRC
#define DRV_CRC 0u
#endif
#ifndef DRV_VERSION
#define DRV_VERSION "?"
#endif

#define PATH_LENGTH 128
#define MAX_SCALE 4

struct regs {
    u32 eax, ebx, ecx, edx, esi, edi;
    u16 es;
    u8 intno;
    u8 pad;
    u16 flags;
};

void int86(struct regs *r);
int main(void);

// gcc may call these for structure copies and initialisers.
void *memset(void *d, int c, u32 n)
{
    u8 *p = d;
    while (n--) {
        *p++ = (u8)c;
    }
    return d;
}

void *memcpy(void *d, const void *s, u32 n)
{
    u8 *p = d;
    const u8 *q = s;
    while (n--) {
        *p++ = *q++;
    }
    return d;
}

/// The offset of a near pointer in our one segment (CS = DS = ES = SS).
#define OFF(p) ((u32)(u16)(u32)(p))

static u16 data_segment(void)
{
    u16 s;
    __asm__ volatile("movw %%ds, %0" : "=r"(s));
    return s;
}

static u8 peek8(u16 seg, u16 off)
{
    u8 v;
    __asm__ volatile("movw %w1, %%fs\n\tmovb %%fs:(%k2), %0" : "=q"(v) : "r"(seg), "r"((u32)off));
    return v;
}

// ---- Strings ---------------------------------------------------------------------

static u32 str_len(const char *s)
{
    u32 n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static char upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

/// 1 when a and b are equal, case ignored.
static int same_text(const char *a, const char *b)
{
    while (*a && upper(*a) == upper(*b)) {
        a++;
        b++;
    }
    return upper(*a) == upper(*b);
}

/// Copies s into d (size bytes, always ended), returns d.
static char *copy_text(char *d, const char *s, u32 size)
{
    u32 i = 0;
    for (; s[i] && i + 1 < size; i++) {
        d[i] = s[i];
    }
    d[i] = 0;
    return d;
}

/// Appends s to d (size bytes, always ended).
static void add_text(char *d, const char *s, u32 size)
{
    u32 n = str_len(d);
    copy_text(d + n, s, size - n);
}

/// Appends a '\' unless d is empty or already ends in '\' or ':'.
static void add_slash(char *d, u32 size)
{
    u32 n = str_len(d);
    if (n > 0 && d[n - 1] != '\\' && d[n - 1] != ':') {
        add_text(d, "\\", size);
    }
}

/// The file name part of a path: after the last '\' or ':'.
static const char *file_part(const char *path)
{
    const char *name = path;
    for (; *path; path++) {
        if (*path == '\\' || *path == ':') {
            name = path + 1;
        }
    }
    return name;
}

static int has_directory(const char *path)
{
    return file_part(path) != path;
}

// ---- DOS -------------------------------------------------------------------------

/// int 21h with AX, BX, CX, DX (DS = ES = our segment); 1 when the carry is clear.
static int dos(u16 ax, u16 bx, u16 cx, u32 dx, struct regs *r)
{
    memset(r, 0, sizeof(*r));
    r->intno = 0x21;
    r->eax = ax;
    r->ebx = bx;
    r->ecx = cx;
    r->edx = dx;
    r->es = data_segment();
    int86(r);
    return (r->flags & 1) == 0;
}

static int file_open(const char *path)
{
    struct regs r;
    if (!dos(0x3d00, 0, 0, OFF(path), &r)) {
        return -1;
    }
    return (u16)r.eax;
}

static u16 file_read(int h, void *buffer, u16 n)
{
    struct regs r;
    if (!dos(0x3f00, (u16)h, n, OFF(buffer), &r)) {
        return 0;
    }
    return (u16)r.eax;
}

static void file_write(int h, const void *buffer, u16 n)
{
    struct regs r;
    if (h >= 0 && n > 0) {
        dos(0x4000, (u16)h, n, OFF(buffer), &r);
    }
}

static void file_close(int h)
{
    struct regs r;
    if (h >= 0) {
        dos(0x3e00, (u16)h, 0, 0, &r);
    }
}

static void file_seek(int h, u32 position)
{
    struct regs r;
    dos(0x4200, (u16)h, (u16)(position >> 16), (u16)position, &r);
}

static u32 file_size(int h)
{
    struct regs r;
    if (!dos(0x4202, (u16)h, 0, 0, &r)) {
        return 0;
    }
    u32 size = ((r.edx & 0xffff) << 16) | (r.eax & 0xffff);
    file_seek(h, 0);
    return size;
}

/// Opens a file for reading and writing, or -1.
static int file_open_rw(const char *path)
{
    struct regs r;
    if (!dos(0x3d02, 0, 0, OFF(path), &r)) {
        return -1;
    }
    return (u16)r.eax;
}

/// Creates (or empties) a file, or -1.
static int file_create(const char *path)
{
    struct regs r;
    if (!dos(0x3c00, 0, 0, OFF(path), &r)) {
        return -1;
    }
    return (u16)r.eax;
}

/// Writes n bytes; 1 when all of them were written (a full disk writes fewer).
static int file_put(int h, const void *buffer, u16 n)
{
    struct regs r;
    if (n == 0) {
        return 1;
    }
    return dos(0x4000, (u16)h, n, OFF(buffer), &r) && (u16)r.eax == n;
}

static int file_delete(const char *path)
{
    struct regs r;
    return dos(0x4100, 0, 0, OFF(path), &r);
}

static int make_directory(const char *path)
{
    struct regs r;
    return dos(0x3900, 0, 0, OFF(path), &r);
}

/// Renames old to new (int 21h AH=56h: DS:DX old, ES:DI new).
static int file_rename(const char *old_path, const char *new_path)
{
    struct regs r;
    memset(&r, 0, sizeof(r));
    r.intno = 0x21;
    r.eax = 0x5600;
    r.edx = OFF(old_path);
    r.edi = OFF(new_path);
    r.es = data_segment();
    int86(&r);
    return (r.flags & 1) == 0;
}

/// Waits for a key (no echo) and returns it in capitals.
static char read_key(void)
{
    struct regs r;
    dos(0x0800, 0, 0, 0, &r);
    char c = (char)r.eax;
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/// The attributes of a file or directory, or -1 when it does not exist.
/// A drive's root ("C:\") has none: it counts as a directory.
static int path_attributes(const char *path)
{
    char p[PATH_LENGTH];
    copy_text(p, path, sizeof(p));
    u32 n = str_len(p);
    if (n == 3 && p[1] == ':' && p[2] == '\\') {
        return 0x10;
    }
    if (n == 2 && p[1] == ':') {
        return 0x10;
    }
    if (n > 1 && p[n - 1] == '\\') {
        p[n - 1] = 0;
    }
    struct regs r;
    if (!dos(0x4300, 0, 0, OFF(p), &r)) {
        return -1;
    }
    return (u16)r.ecx;
}

static int is_directory(const char *path)
{
    int a = path_attributes(path);
    return a >= 0 && (a & 0x10);
}

static int is_file(const char *path)
{
    int a = path_attributes(path);
    return a >= 0 && !(a & 0x10);
}

/// The full canonical path of path (int 21h AH=60h), in capitals; a copy in
/// capitals when DOS does not give it.
static void true_name(const char *path, char *out)
{
    struct regs r;
    memset(&r, 0, sizeof(r));
    r.intno = 0x21;
    r.eax = 0x6000;
    r.esi = OFF(path);
    r.edi = OFF(out);
    r.es = data_segment();
    int86(&r);
    if (r.flags & 1) {
        copy_text(out, path, PATH_LENGTH);
    }
    for (char *p = out; *p; p++) {
        *p = upper(*p);
    }
}

// A directory search: DOS keeps its state in the DTA, so each search has its own.
struct find {
    u8 dta[43];
};

static void set_dta(struct find *f)
{
    struct regs r;
    dos(0x1a00, 0, 0, OFF(f->dta), &r);
}

/// Starts a search for pattern with the given attributes; 1 when a match is in f.
static int find_first(struct find *f, const char *pattern, u16 attributes)
{
    struct regs r;
    set_dta(f);
    return dos(0x4e00, 0, attributes, OFF(pattern), &r);
}

static int find_next(struct find *f)
{
    struct regs r;
    set_dta(f);
    return dos(0x4f00, 0, 0, 0, &r);
}

static const char *found_name(struct find *f)
{
    return (const char *)&f->dta[0x1e];
}

static int found_is_directory(struct find *f)
{
    return (f->dta[0x15] & 0x10) != 0;
}

// ---- Output ----------------------------------------------------------------------

// What is shown goes to the screen (handle 1) and to DRVINST.TXT.
static int report_file = -1;
static char report_buffer[512];
static u16 report_used;

static void report_flush(void)
{
    file_write(report_file, report_buffer, report_used);
    report_used = 0;
}

static void emit(const char *s, u16 n)
{
    file_write(1, s, n);
    for (u16 i = 0; i < n; i++) {
        if (report_used == sizeof(report_buffer)) {
            report_flush();
        }
        report_buffer[report_used++] = s[i];
    }
}

// The line being built, shown by say().
static char line[200];
static u16 line_used;

static void put_c(char c)
{
    if ((u32)line_used + 1 < sizeof(line)) {
        line[line_used++] = c;
        line[line_used] = 0;
    }
}

static void put_s(const char *s)
{
    while (*s) {
        put_c(*s++);
    }
}

static void put_u(u32 v)
{
    char digits[10];
    int n = 0;
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n) {
        put_c(digits[--n]);
    }
}

static void put_x(u32 v, int width)
{
    for (int i = width - 1; i >= 0; i--) {
        put_c("0123456789ABCDEF"[(v >> (4 * i)) & 15]);
    }
}

/// Pads the line with spaces up to column col.
static void put_tab(u16 col)
{
    while (line_used < col) {
        put_c(' ');
    }
}

/// Shows the line built so far and starts a new one.
static void say(void)
{
    emit(line, line_used);
    emit("\r\n", 2);
    line_used = 0;
    line[0] = 0;
}

static void say_s(const char *s)
{
    put_s(s);
    say();
}

static void heading(const char *s)
{
    say();
    say_s(s);
}

// The summary: records of a kind byte ('P' problem, 'N' note, ' ' a further line of
// the record before) and the text, each ended by a 0.
static char findings[4096];
static u16 findings_used;
static u16 problems;
static u16 notes;
static u16 dropped;
static int last_dropped;

/// Moves the line built so far into the summary as a problem ('P'), a note ('N') or
/// a further line of the last one (' ').
static void finding(char kind)
{
    if (kind == ' ' && last_dropped) {
        line_used = 0;
        line[0] = 0;
        return;
    }
    if (kind != ' ') {
        if (kind == 'P') {
            problems++;
        } else {
            notes++;
        }
    }
    if ((u32)findings_used + line_used + 2 + 200 > sizeof(findings)) {
        if (kind != ' ') {
            dropped++;
            last_dropped = 1;
        }
        line_used = 0;
        line[0] = 0;
        return;
    }
    last_dropped = 0;
    findings[findings_used++] = kind;
    for (u16 i = 0; i <= line_used; i++) {
        findings[findings_used++] = line[i];
    }
    line_used = 0;
    line[0] = 0;
}

// A line being built (a design row) is put aside while a finding uses the line.
static char held[sizeof(line)];
static u16 held_used;

static void hold(void)
{
    copy_text(held, line, sizeof(held));
    held_used = line_used;
    line_used = 0;
    line[0] = 0;
}

static void unhold(void)
{
    copy_text(line, held, sizeof(line));
    line_used = held_used;
}

static void problem_s(const char *s)
{
    put_s(s);
    finding('P');
}

static void note_s(const char *s)
{
    put_s(s);
    finding('N');
}

static void more_s(const char *s)
{
    put_s(s);
    finding(' ');
}

/// Ends a finding about a named driver that is not DOSCAD.DRV ("PCB.CFG names ...").
/// A file called DOSCAD.DRV that holds another driver is named by its path; for any
/// other name, fix (if not null) is the further line that says how to fix it.
static void put_not_doscad(const char *path, const char *tail, const char *fix)
{
    if (same_text(file_part(path), "DOSCAD.DRV")) {
        put_s(path);
        put_s(", but that file is another driver, not DOSCAD.DRV");
        put_s(tail);
        put_c('.');
        finding('P');
        more_s("Fix: run DRVINST, which copies DOSCAD.DRV there.");
        return;
    }
    put_s(file_part(path));
    put_s(", not DOSCAD.DRV");
    put_s(tail);
    put_c('.');
    finding('P');
    if (fix) {
        more_s(fix);
    }
}

// ---- Environment -----------------------------------------------------------------

static char env[4096];
static u16 env_used;

// The directory DRVINST.COM was started from, ending in '\' ("" when DOS did not say).
static char program_dir[PATH_LENGTH];

/// Copies the environment block (PSP:2Ch) so it can be read with C pointers, and
/// takes program_dir from the program path that follows it (DOS 3+).
static void read_environment(void)
{
    u16 seg = (u16)(peek8(data_segment(), 0x2c) | (peek8(data_segment(), 0x2d) << 8));
    u16 p = 0;
    while ((u32)p + 2 < sizeof(env)) {
        u8 c = peek8(seg, p);
        env[p++] = (char)c;
        if (c == 0 && peek8(seg, p) == 0) {
            break;
        }
    }
    env[p] = 0;
    env[p + 1] = 0;
    env_used = p;
    // After the double 0: a word count (1), then the program's full path.
    program_dir[0] = 0;
    if (peek8(seg, (u16)(p + 1)) == 1 && peek8(seg, (u16)(p + 2)) == 0) {
        u16 k = 0;
        u16 cut = 0;
        for (u8 c; k + 1 < PATH_LENGTH && (c = peek8(seg, (u16)(p + 3 + k))) != 0; k++) {
            program_dir[k] = (char)c;
            if (c == '\\' || c == ':') {
                cut = (u16)(k + 1);
            }
        }
        program_dir[cut] = 0;
    }
}

/// The value of the variable name (capitals, as SET stores it), or 0. As in the
/// driver (find_variable), the name must match exactly.
static const char *get_env(const char *name)
{
    u16 n = (u16)str_len(name);
    for (u16 p = 0; p < env_used && env[p];) {
        u16 i = 0;
        while (i < n && env[p + i] == name[i]) {
            i++;
        }
        if (i == n && env[p + n] == '=') {
            return &env[p + n + 1];
        }
        p += (u16)str_len(&env[p]) + 1;
    }
    return 0;
}

/// Reads "WxH" as the driver does: digits, 'x' or 'X', digits; 0 when the value is
/// ignored (no 'x' right after the width).
static int parse_resolution(const char *v, i32 *w, i32 *h)
{
    i32 a = 0;
    i32 b = 0;
    while (*v >= '0' && *v <= '9') {
        a = a * 10 + (*v++ - '0');
    }
    if (*v != 'x' && *v != 'X') {
        return 0;
    }
    v++;
    while (*v >= '0' && *v <= '9') {
        b = b * 10 + (*v++ - '0');
    }
    *w = a;
    *h = b;
    return 1;
}

static i32 parse_number(const char *v)
{
    i32 a = 0;
    while (*v >= '0' && *v <= '9') {
        a = a * 10 + (*v++ - '0');
    }
    return a;
}

static const char *const VARIABLES[] = {
    "ORCADESP", "ORCADEXE", "ORCADPROJ", "ORCADDD", "DOSCADVRES", "DOSCADESPRES",
    "DOSCADVSCALE", "DOSCADVFPS", "DOSCADIDLE", "DOSCADFONT",
    "DOSCADWHEEL", 0,
};

static const char *orcad_esp;
static const char *orcad_proj;
static const char *orcad_dd;
static const char *orcad_exe;

/// Lists the variables and checks their values (step 1).
static void check_environment(void)
{
    heading("1. Environment");
    for (int i = 0; VARIABLES[i]; i++) {
        const char *v = get_env(VARIABLES[i]);
        put_s("  ");
        put_s(VARIABLES[i]);
        put_tab(16);
        if (!v) {
            say_s("(not set)");
            continue;
        }
        put_s("= ");
        put_s(v);
        say();
        u32 n = str_len(v);
        if (n > 0 && v[n - 1] == ' ') {
            put_s(VARIABLES[i]);
            put_s(" ends in a space: OrCAD and the driver keep it as part of the value.");
            finding('P');
            more_s("Fix: write the SET line again without the trailing space.");
        }
    }
    // Names in lower case: SET stores them in capitals, a program's own
    // environment may not.
    for (u16 p = 0; p < env_used && env[p]; p += (u16)str_len(&env[p]) + 1) {
        const char *e = &env[p];
        int lower = 0;
        int i = 0;
        for (; e[i] && e[i] != '='; i++) {
            lower |= (e[i] >= 'a' && e[i] <= 'z');
        }
        if (!lower || e[i] != '=') {
            continue;
        }
        for (int k = 0; VARIABLES[k]; k++) {
            char name[16];
            copy_text(name, e, (u32)i + 1 > sizeof(name) ? sizeof(name) : (u32)i + 1);
            if (same_text(name, VARIABLES[k])) {
                put_s("The variable ");
                put_s(name);
                put_s(" is in lower case: OrCAD and the driver only see ");
                put_s(VARIABLES[k]);
                put_s(".");
                finding('P');
            }
        }
    }

    orcad_esp = get_env("ORCADESP");
    orcad_proj = get_env("ORCADPROJ");
    orcad_dd = get_env("ORCADDD");
    orcad_exe = get_env("ORCADEXE");
    const char *dirs[3] = {orcad_esp, orcad_exe, orcad_proj};
    const char *names[3] = {"ORCADESP", "ORCADEXE", "ORCADPROJ"};
    for (int i = 0; i < 3; i++) {
        if (!dirs[i] || !dirs[i][0]) {
            put_s(names[i]);
            put_s(" is not set: OrCAD 386+ needs it.");
            finding('P');
            more_s("Fix: SET it in AUTOEXEC.BAT or the DOSBox-X [autoexec] (see OrCAD's install).");
        } else if (!is_directory(dirs[i])) {
            put_s(names[i]);
            put_s(" names ");
            put_s(dirs[i]);
            put_s(", which is not a directory.");
            finding('P');
        }
    }
    if (orcad_dd && orcad_dd[0]) {
        if (!has_directory(orcad_dd)) {
            put_s("ORCADDD has no directory (");
            put_s(orcad_dd);
            put_s("): give the full path, e.g. C:\\ORCADESP\\DRV\\DOSCAD.DRV.");
            finding('P');
        }
        note_s("ORCADDD sets the driver of PCB386 and of the configuration programs; ESP and");
        more_s("DRAFT still take the driver named in ESP.CFG and SDT.CFG.");
    }

    const char *res[2] = {"DOSCADVRES", "DOSCADESPRES"};
    for (int i = 0; i < 2; i++) {
        const char *v = get_env(res[i]);
        i32 w;
        i32 h;
        if (v && !parse_resolution(v, &w, &h)) {
            put_s(res[i]);
            put_s("=");
            put_s(v);
            put_s(" is not understood by the driver, which then takes the largest mode.");
            finding('P');
            more_s("Fix: WIDTHxHEIGHT, e.g. 1920x1080, with no spaces.");
        }
    }
    const char *s = get_env("DOSCADVSCALE");
    if (s) {
        i32 n = parse_number(s);
        if (n <= 0) {
            note_s("DOSCADVSCALE is not a number from 1 to 4: the driver picks the scale itself.");
        } else if (n > MAX_SCALE) {
            note_s("DOSCADVSCALE above 4: the driver uses 4.");
        }
    }
    s = get_env("DOSCADIDLE");
    if (s && parse_number(s) == 0) {
        note_s("DOSCADIDLE=0 turns the idle halt off: DOSBox-X keeps a host core busy.");
    }
    s = get_env("DOSCADWHEEL");
    if (s && parse_number(s) == 1) {
        note_s("DOSCADWHEEL=1: the wheel zooms only with mouse_wheel_key=0 in [sdl] of dosbox-x.conf.");
    }
}

// ---- Configuration files ---------------------------------------------------------

static char cfg[8192];
static u16 cfg_used;

/// Reads a whole file into cfg (at most its size less one byte); 0 when it cannot.
static int read_cfg(const char *path)
{
    int h = file_open(path);
    cfg_used = 0;
    if (h < 0) {
        return 0;
    }
    cfg_used = file_read(h, cfg, sizeof(cfg) - 1);
    file_close(h);
    cfg[cfg_used] = 0;
    return 1;
}

/// Where the value of KEY is in the .CFG text in cfg, from a line "KEY = 'value'" or
/// "KEY = value": cfg[*start..*stop) (inside the quotes when quoted). 1 when the key is there.
static int cfg_span(const char *key, u16 *start, u16 *stop)
{
    u32 n = str_len(key);
    for (u16 p = 0; p < cfg_used;) {
        u16 end = p;
        while (end < cfg_used && cfg[end] != '\n' && cfg[end] != '\r') {
            end++;
        }
        u32 i = 0;
        while (i < n && p + i < end && upper(cfg[p + i]) == key[i]) {
            i++;
        }
        u16 q = (u16)(p + i);
        if (i == n && q < end && (cfg[q] == ' ' || cfg[q] == '=' || cfg[q] == '\t')) {
            while (q < end && (cfg[q] == ' ' || cfg[q] == '\t')) {
                q++;
            }
            if (q < end && cfg[q] == '=') {
                q++;
                while (q < end && (cfg[q] == ' ' || cfg[q] == '\t')) {
                    q++;
                }
                u16 s = end;
                if (q < end && cfg[q] == '\'') {
                    q++;
                    s = q;
                    while (s < end && cfg[s] != '\'') {
                        s++;
                    }
                } else {
                    while (s > q && (cfg[s - 1] == ' ' || cfg[s - 1] == '\t')) {
                        s--;
                    }
                }
                *start = q;
                *stop = s;
                return 1;
            }
        }
        p = end;
        while (p < cfg_used && (cfg[p] == '\n' || cfg[p] == '\r')) {
            p++;
        }
    }
    return 0;
}

/// The value of KEY in the .CFG text in cfg (see cfg_span); 1 when the key is there.
static int cfg_value(const char *key, char *out, u32 size)
{
    u16 q;
    u16 stop;
    out[0] = 0;
    if (!cfg_span(key, &q, &stop)) {
        return 0;
    }
    u32 k = 0;
    for (; q < stop && k + 1 < size; q++) {
        out[k++] = cfg[q];
    }
    out[k] = 0;
    return 1;
}

/// Where PDRV (64 bytes) and DD (13 bytes) are in a binary .BCF file in cfg: after
/// the header "PCB386" or "SDT". 0 for another layout.
static int bcf_layout(u16 *at_pdrv, u16 *at_dd)
{
    if (cfg_used >= 6 && cfg[0] == 'P' && cfg[1] == 'C' && cfg[2] == 'B' && cfg[3] == '3' &&
        cfg[4] == '8' && cfg[5] == '6') {
        *at_pdrv = 64;
        *at_dd = 128;
    } else if (cfg_used >= 3 && cfg[0] == 'S' && cfg[1] == 'D' && cfg[2] == 'T') {
        *at_pdrv = 67;
        *at_dd = 131;
    } else {
        return 0;
    }
    return cfg_used >= *at_dd + 13;
}

/// The PDRV and DD of a binary .BCF file in cfg: the fields are 0-terminated text at
/// fixed places (bcf_layout). 0 for another layout.
static int bcf_values(char *pdrv, char *dd)
{
    u16 at_pdrv;
    u16 at_dd;
    if (!bcf_layout(&at_pdrv, &at_dd)) {
        return 0;
    }
    copy_text(pdrv, &cfg[at_pdrv], 64);
    copy_text(dd, &cfg[at_dd], 64);
    for (char *p = pdrv; *p; p++) {
        if ((u8)*p < ' ' || (u8)*p > '~') {
            return 0;
        }
    }
    for (char *p = dd; *p; p++) {
        if ((u8)*p < ' ' || (u8)*p > '~') {
            return 0;
        }
    }
    return 1;
}

// ---- Drivers ---------------------------------------------------------------------

enum kind { MISSING, THIS_DOSCAD, OTHER_DOSCAD, VGA640, OTHER };

struct driver {
    char path[PATH_LENGTH];
    u8 kind;
    u8 used;     // named by a configuration file or ORCADDD
    u8 current;  // named for the current design, TEMPLATE or ORCADDD
    u32 size;
    u32 crc;
    char version[12];  // of an OTHER_DOSCAD that says it (1.8.3 on); "" if not
};

#define MAX_DRIVERS 32
static struct driver drivers[MAX_DRIVERS];
static int driver_count;
static int drivers_dropped;
static int drivers_unlisted;  // other files of %ORCADESP%\DRV, not named anywhere

static u8 io[2048];

static u32 crc32_update(u32 crc, const u8 *p, u16 n)
{
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
        }
    }
    return crc;
}

static const char VGA640_NAME[] = "IBM VGA or Compatible 640x480 16 color";
#define VGA640_SIZE 29712u
#define VGA640_NAME_AT 0x67e8u
static const char DOSCAD_BANNER[] = "DOSCAD display driver";
static const char DOSCAD_VERSION_TEXT[] = "DOSCAD.DRV version ";
#define DOSCAD_VERSION_SEARCH 512u  // stub bytes searched for it, from the banner on

/// 1 when the bytes at position in the open file h are the text t.
static int file_has_text(int h, u32 position, const char *t)
{
    u16 n = (u16)str_len(t);
    file_seek(h, position);
    if (file_read(h, io, n) != n) {
        return 0;
    }
    for (u16 i = 0; i < n; i++) {
        if (io[i] != (u8)t[i]) {
            return 0;
        }
    }
    return 1;
}

/// Copies the version text of a DOSCAD.DRV (1.8.3 on: "DOSCAD.DRV version x.y.z" and a
/// 0 in the stub's messages) into d->version; leaves it "" in older builds.
static void find_version(int h, struct driver *d)
{
    d->version[0] = 0;
    file_seek(h, 46);
    u16 n = file_read(h, io, DOSCAD_VERSION_SEARCH);
    u16 t = (u16)str_len(DOSCAD_VERSION_TEXT);
    for (u16 i = 0; i + t < n; i++) {
        u16 k = 0;
        while (k < t && io[i + k] == (u8)DOSCAD_VERSION_TEXT[k]) {
            k++;
        }
        if (k < t) {
            continue;
        }
        u16 v = 0;
        for (u16 j = i + t; j < n && io[j] && v < (u16)(sizeof(d->version) - 1); j++) {
            d->version[v++] = (char)io[j];
        }
        d->version[v] = 0;
        return;
    }
}

/// Reads the driver file and tells what it is.
static void identify(struct driver *d)
{
    int h = file_open(d->path);
    if (h < 0) {
        d->kind = MISSING;
        return;
    }
    d->size = file_size(h);
    u32 crc = 0xffffffffu;
    for (;;) {
        u16 n = file_read(h, io, sizeof(io));
        if (n == 0) {
            break;
        }
        crc = crc32_update(crc, io, n);
    }
    d->crc = ~crc;
    if (d->size == DRV_SIZE && d->crc == DRV_CRC) {
        d->kind = THIS_DOSCAD;
    } else if (d->size > 46 + sizeof(DOSCAD_BANNER) && file_has_text(h, 46, DOSCAD_BANNER)) {
        d->kind = OTHER_DOSCAD;
        find_version(h, d);
    } else if (d->size == VGA640_SIZE && file_has_text(h, VGA640_NAME_AT, VGA640_NAME)) {
        d->kind = VGA640;
    } else {
        d->kind = OTHER;
    }
    file_close(h);
}

/// The driver table entry of a canonical path; -1 when it is not there.
static int driver_lookup(const char *canonical)
{
    for (int i = 0; i < driver_count; i++) {
        if (same_text(drivers[i].path, canonical)) {
            return i;
        }
    }
    return -1;
}

/// The driver table entry of path (added when new); -1 when the table is full.
static int driver_index(const char *path)
{
    char canonical[PATH_LENGTH];
    true_name(path, canonical);
    int i = driver_lookup(canonical);
    if (i >= 0) {
        return i;
    }
    if (driver_count == MAX_DRIVERS) {
        drivers_dropped++;
        return -1;
    }
    struct driver *d = &drivers[driver_count];
    copy_text(d->path, canonical, sizeof(d->path));
    identify(d);
    return driver_count++;
}

static void put_driver_label(int i)
{
    if (i < 0) {
        put_s("D?");
    } else {
        put_c('D');
        put_u((u32)i + 1);
    }
}

static const char *kind_text(u8 kind)
{
    switch (kind) {
    case MISSING:
        return "NOT FOUND";
    case THIS_DOSCAD:
        return "DOSCAD.DRV " DRV_VERSION " (this package)";
    case OTHER_DOSCAD:
        return "DOSCAD.DRV, another build or version";
    case VGA640:
        return "OrCAD's VGA640.DRV (640x480, 16 colours)";
    }
    return "another driver";
}

// ---- ESP and the designs ---------------------------------------------------------

static char current_design[16];
static char template_dir[PATH_LENGTH];

/// 1 when the program file exists: as given when it has a directory, else in the
/// current directory or on the PATH, with .COM, .EXE or .BAT when it has no extension.
static int program_exists(const char *name)
{
    static const char *const EXTENSIONS[] = {"", ".COM", ".EXE", ".BAT", 0};
    int has_extension = 0;
    for (const char *p = file_part(name); *p; p++) {
        has_extension |= (*p == '.');
    }
    const char *path = has_directory(name) ? "" : get_env("PATH");
    char dir[PATH_LENGTH] = "";
    for (;;) {
        for (int e = has_extension ? 0 : 1; EXTENSIONS[e]; e++) {
            char full[PATH_LENGTH];
            copy_text(full, dir, sizeof(full));
            add_slash(full, sizeof(full));
            add_text(full, name, sizeof(full));
            add_text(full, EXTENSIONS[e], sizeof(full));
            if (is_file(full)) {
                return 1;
            }
            if (has_extension) {
                break;
            }
        }
        if (!path || !*path) {
            return 0;
        }
        u32 k = 0;
        while (*path && *path != ';') {
            if (k + 1 < sizeof(dir)) {
                dir[k++] = *path;
            }
            path++;
        }
        dir[k] = 0;
        if (*path == ';') {
            path++;
        }
    }
}

/// Checks TEMPLATE\ESP.CFG (step 2).
static void check_esp(void)
{
    heading("2. ESP");
    if (!orcad_proj || !orcad_proj[0]) {
        say_s("  ORCADPROJ is not set: skipped.");
        return;
    }
    copy_text(template_dir, orcad_proj, sizeof(template_dir));
    add_slash(template_dir, sizeof(template_dir));
    add_text(template_dir, "TEMPLATE", sizeof(template_dir));
    char path[PATH_LENGTH];
    copy_text(path, template_dir, sizeof(path));
    add_text(path, "\\ESP.CFG", sizeof(path));
    put_s("  ");
    put_s(path);
    if (!read_cfg(path)) {
        put_s(": not found");
        say();
        put_s(path);
        put_s(" not found: ESP keeps its settings there.");
        finding('P');
        more_s("Fix: check ORCADPROJ, or run ESP once to make it.");
        return;
    }
    say();
    char value[PATH_LENGTH];
    static const char *const KEYS[] = {"DESIGN", "DD", "PDRV", "EDITOR", 0};
    for (int i = 0; KEYS[i]; i++) {
        put_s("    ");
        put_s(KEYS[i]);
        put_tab(12);
        if (cfg_value(KEYS[i], value, sizeof(value))) {
            put_s("= '");
            put_s(value);
            put_s("'");
        } else {
            put_s("(missing)");
        }
        say();
    }
    if (cfg_value("DESIGN", value, sizeof(value)) && value[0]) {
        copy_text(current_design, value, sizeof(current_design));
        char dir[PATH_LENGTH];
        copy_text(dir, orcad_proj, sizeof(dir));
        add_slash(dir, sizeof(dir));
        add_text(dir, value, sizeof(dir));
        if (!is_directory(dir)) {
            put_s("The current design ");
            put_s(value);
            put_s(" (DESIGN in ESP.CFG) has no directory ");
            put_s(dir);
            put_s(".");
            finding('P');
        }
    }
    if (cfg_value("EDITOR", value, sizeof(value)) && value[0]) {
        // The program is the first word; the rest are its arguments.
        for (char *p = value; *p; p++) {
            if (*p == ' ') {
                *p = 0;
                break;
            }
        }
        if (!program_exists(value)) {
            put_s("EDITOR in ESP.CFG names ");
            put_s(value);
            put_s(", which is not found.");
            finding('P');
            more_s("ESP then waits for a program that never started: the keyboard seems dead.");
            more_s("Fix: give the editor's full path, or an empty EDITOR = ''.");
        }
    }
}

// The designs, listed first: searches inside a design need the DTA too.
#define MAX_DESIGNS 160
static char design_names[MAX_DESIGNS][13];
static int design_count;
static int designs_dropped;

/// The driver named by a configuration file's PDRV and DD, as a full path.
static void driver_path(const char *pdrv, const char *dd, char *out)
{
    if (has_directory(dd)) {
        copy_text(out, dd, PATH_LENGTH);
        return;
    }
    if (pdrv[0]) {
        copy_text(out, pdrv, PATH_LENGTH);
    } else {
        copy_text(out, orcad_esp ? orcad_esp : "", PATH_LENGTH);
        add_slash(out, PATH_LENGTH);
        add_text(out, "DRV", PATH_LENGTH);
    }
    add_slash(out, PATH_LENGTH);
    add_text(out, dd, PATH_LENGTH);
}

// What one design's files name, kept until its line is shown.
struct named {
    char file[13];
    int driver;   // index in drivers[], -1 none
};

static int designs_other_driver;
static int designs_missing_driver;
static char first_other[3][13];

/// Reads the configuration files of one design directory and shows them on one line.
static void check_design(const char *name, int is_template)
{
    char dir[PATH_LENGTH];
    if (is_template) {
        copy_text(dir, template_dir, sizeof(dir));
    } else {
        copy_text(dir, orcad_proj, sizeof(dir));
        add_slash(dir, sizeof(dir));
        add_text(dir, name, sizeof(dir));
    }
    int current = is_template || (current_design[0] && same_text(name, current_design));
    struct named files[12];
    int nfiles = 0;
    static const char *const PATTERNS[] = {"\\*.BCF", "\\*.CFG", 0};
    for (int k = 0; PATTERNS[k]; k++) {
        char pattern[PATH_LENGTH];
        copy_text(pattern, dir, sizeof(pattern));
        add_text(pattern, PATTERNS[k], sizeof(pattern));
        struct find f;
        for (int ok = find_first(&f, pattern, 0); ok && nfiles < 12; ok = find_next(&f)) {
            copy_text(files[nfiles].file, found_name(&f), 13);
            files[nfiles].driver = -2;  // not read yet
            nfiles++;
        }
    }
    put_s(current ? " *" : "  ");
    put_s(name);
    put_tab(12);
    if (nfiles == 0) {
        say_s(" no .CFG or .BCF");
        return;
    }
    int other = 0;
    int missing = 0;
    for (int i = 0; i < nfiles; i++) {
        char path[PATH_LENGTH];
        copy_text(path, dir, sizeof(path));
        add_slash(path, sizeof(path));
        add_text(path, files[i].file, sizeof(path));
        char pdrv[PATH_LENGTH];
        char dd[PATH_LENGTH];
        int found = 0;
        const char *ext = file_part(files[i].file);
        while (*ext && *ext != '.') {
            ext++;
        }
        int bcf = same_text(ext, ".BCF");
        if (read_cfg(path)) {
            if (bcf) {
                found = bcf_values(pdrv, dd);
            } else {
                found = cfg_value("DD", dd, sizeof(dd));
                if (!cfg_value("PDRV", pdrv, sizeof(pdrv))) {
                    pdrv[0] = 0;
                }
            }
        }
        files[i].driver = -1;
        if (found && dd[0]) {
            char full[PATH_LENGTH];
            driver_path(pdrv, dd, full);
            int d = driver_index(full);
            files[i].driver = d;
            if (d >= 0) {
                drivers[d].used = 1;
                drivers[d].current |= (u8)current;
                other |= drivers[d].kind != THIS_DOSCAD && drivers[d].kind != OTHER_DOSCAD;
                missing |= drivers[d].kind == MISSING;
                hold();
                if (current && drivers[d].kind == MISSING) {
                    put_s(name);
                    put_s("\\");
                    put_s(files[i].file);
                    put_s(" names ");
                    put_s(drivers[d].path);
                    put_s(", which is not found.");
                    finding('P');
                    more_s("Fix: run DRVINST, which sets PDRV and DD there.");
                } else if (current && drivers[d].kind != THIS_DOSCAD &&
                           drivers[d].kind != OTHER_DOSCAD) {
                    put_s(name);
                    put_s("\\");
                    put_s(files[i].file);
                    put_s(" names ");
                    put_not_doscad(drivers[d].path, "",
                                   "Fix: run DRVINST, which sets PDRV and DD there.");
                }
                if (current && bcf && drivers[d].kind != MISSING) {
                    put_s(name);
                    put_s("\\");
                    put_s(files[i].file);
                    put_s(" is read before the .CFG: a change to the .CFG does nothing");
                    finding('N');
                    more_s("while it is there. OrCAD writes it again when you save the settings.");
                }
                unhold();
            }
        }
        // The line: "PCB.CFG D1", wrapped before column 78.
        if (line_used + 1 + str_len(files[i].file) + 4 > 78) {
            say();
            put_tab(12);
        }
        put_c(' ');
        put_s(files[i].file);
        put_c(' ');
        if (files[i].driver >= 0) {
            put_driver_label(files[i].driver);
        } else if (found && !dd[0]) {
            put_s("-");
        } else if (bcf && !found) {
            put_s("?");
        } else {
            put_s("-");
        }
    }
    say();
    if (!current && other) {
        if (designs_other_driver < 3) {
            copy_text(first_other[designs_other_driver], name, 13);
        }
        designs_other_driver++;
    }
    if (!current && missing) {
        designs_missing_driver++;
    }
}

/// Lists every design directory under ORCADPROJ and checks each (step 3).
static void check_designs(void)
{
    heading("3. Designs (* = current design and TEMPLATE; Dn = driver in step 4)");
    if (!orcad_proj || !orcad_proj[0] || !is_directory(orcad_proj)) {
        say_s("  ORCADPROJ is not a directory: skipped.");
        return;
    }
    char pattern[PATH_LENGTH];
    copy_text(pattern, orcad_proj, sizeof(pattern));
    add_slash(pattern, sizeof(pattern));
    add_text(pattern, "*.*", sizeof(pattern));
    struct find f;
    for (int ok = find_first(&f, pattern, 0x10); ok; ok = find_next(&f)) {
        const char *n = found_name(&f);
        if (!found_is_directory(&f) || n[0] == '.' || same_text(n, "TEMPLATE")) {
            continue;
        }
        if (design_count == MAX_DESIGNS) {
            designs_dropped++;
            continue;
        }
        copy_text(design_names[design_count++], n, 13);
    }
    if (is_directory(template_dir)) {
        check_design("TEMPLATE", 1);
    }
    for (int i = 0; i < design_count; i++) {
        check_design(design_names[i], 0);
    }
    if (designs_dropped) {
        put_s("  ... and ");
        put_u((u32)designs_dropped);
        say_s(" more designs, not checked.");
    }
    if (designs_other_driver) {
        put_u((u32)designs_other_driver);
        put_s(" other design(s) name a driver that is not DOSCAD.DRV (");
        for (int i = 0; i < designs_other_driver && i < 3; i++) {
            put_s(i ? ", " : "");
            put_s(first_other[i]);
        }
        put_s(designs_other_driver > 3 ? ", ...)." : ").");
        finding('N');
        more_s("ESP and DRAFT use it once one of them becomes the current design.");
    }
    if (designs_missing_driver) {
        put_u((u32)designs_missing_driver);
        put_s(" other design(s) name a driver file that is not found (see step 4).");
        finding('N');
    }
}

/// Adds ORCADDD and the DOSCAD.DRV copies in %ORCADESP%\DRV to the table, then lists it (step 4).
static void check_drivers(void)
{
    int dd_index = -1;
    if (orcad_dd && orcad_dd[0]) {
        dd_index = driver_index(orcad_dd);
        if (dd_index >= 0) {
            drivers[dd_index].used = 1;
            drivers[dd_index].current = 1;
            if (drivers[dd_index].kind == MISSING) {
                put_s("ORCADDD names ");
                put_s(orcad_dd);
                put_s(", which is not found.");
                finding('P');
            } else if (drivers[dd_index].kind != THIS_DOSCAD &&
                       drivers[dd_index].kind != OTHER_DOSCAD) {
                put_s("ORCADDD names ");
                put_not_doscad(drivers[dd_index].path, ": PCB386 uses it",
                               "Fix: SET ORCADDD to the DOSCAD.DRV in %ORCADESP%\\DRV.");
            }
        }
    }
    if (orcad_esp && orcad_esp[0]) {
        char pattern[PATH_LENGTH];
        copy_text(pattern, orcad_esp, sizeof(pattern));
        add_slash(pattern, sizeof(pattern));
        add_text(pattern, "DRV\\*.DRV", sizeof(pattern));
        char dir[PATH_LENGTH];
        copy_text(dir, orcad_esp, sizeof(dir));
        add_slash(dir, sizeof(dir));
        add_text(dir, "DRV\\", sizeof(dir));
        // Only the DOSCAD.DRV copies join the table: the folder also holds OrCAD's
        // other display, printer and plotter drivers, which are only counted.
        // identify() reads files while a search is open: only find calls use the DTA.
        struct find f;
        for (int ok = find_first(&f, pattern, 0); ok; ok = find_next(&f)) {
            char full[PATH_LENGTH];
            copy_text(full, dir, sizeof(full));
            add_text(full, found_name(&f), sizeof(full));
            struct driver probe;
            true_name(full, probe.path);
            if (driver_lookup(probe.path) >= 0) {
                continue;
            }
            identify(&probe);
            if (probe.kind != THIS_DOSCAD && probe.kind != OTHER_DOSCAD) {
                drivers_unlisted++;
            } else if (driver_count == MAX_DRIVERS) {
                drivers_dropped++;
            } else {
                probe.used = 0;
                probe.current = 0;
                drivers[driver_count++] = probe;
            }
        }
    }

    heading("4. Drivers named in the set-up, and DOSCAD.DRV copies in ORCADESP\\DRV");
    say_s("   (> = named by the current design, TEMPLATE or ORCADDD)");
    for (int i = 0; i < driver_count; i++) {
        struct driver *d = &drivers[i];
        put_s(d->current ? " >" : "  ");
        put_driver_label(i);
        put_tab(6);
        put_s(d->path);
        say();
        put_tab(6);
        if (d->kind == OTHER_DOSCAD && d->version[0]) {
            put_s("DOSCAD.DRV ");
            put_s(d->version);
            put_s(", another build or version");
        } else {
            put_s(kind_text(d->kind));
        }
        if (d->kind != MISSING) {
            put_s(", ");
            put_u(d->size);
            put_s(" bytes, CRC ");
            put_x(d->crc, 8);
        }
        if (!d->used) {
            put_s(", not named anywhere");
        }
        if (i == dd_index) {
            put_s(", ORCADDD");
        }
        say();
    }
    if (drivers_dropped) {
        put_s("  ... and ");
        put_u((u32)drivers_dropped);
        say_s(" more, not listed.");
    }
    if (drivers_unlisted) {
        put_s("  ");
        put_u((u32)drivers_unlisted);
        say_s(" other .DRV files in %ORCADESP%\\DRV (OrCAD's own drivers), not named anywhere.");
    }

    // Two different DOSCAD.DRV files in use, or one that is not this package's.
    int doscad_used = 0;
    int first = -1;
    for (int i = 0; i < driver_count; i++) {
        struct driver *d = &drivers[i];
        if (!d->used || (d->kind != THIS_DOSCAD && d->kind != OTHER_DOSCAD)) {
            continue;
        }
        if (first < 0 || d->size != drivers[first].size || d->crc != drivers[first].crc) {
            doscad_used++;
        }
        if (first < 0) {
            first = i;
        }
        if (d->kind == OTHER_DOSCAD) {
            put_driver_label(i);
            put_s(" ");
            put_s(d->path);
            put_s(" is not the DOSCAD.DRV of this package (" DRV_VERSION ").");
            finding(d->current ? 'P' : 'N');
            more_s("Fix: run DRVINST, which installs this one and names it everywhere.");
        }
    }
    if (doscad_used > 1) {
        problem_s("Configuration files name different DOSCAD.DRV files (see step 4). ESP and");
        more_s("the program it starts must use the same file: drivers before 1.7.1 hang there,");
        more_s("and different builds draw differently. Fix: run DRVINST (one DOSCAD.DRV).");
    }
    int has_doscad = 0;
    for (int i = 0; i < driver_count; i++) {
        has_doscad |= drivers[i].kind == THIS_DOSCAD || drivers[i].kind == OTHER_DOSCAD;
    }
    if (!has_doscad) {
        problem_s("No DOSCAD.DRV found in the places OrCAD looks. Fix: run DRVINST.");
    }
}

// ---- Font ------------------------------------------------------------------------

/// Shows which VGA640.DRV the driver reads its 8x8 font from (step 5).
static void check_font(void)
{
    heading("5. 8x8 font (OrCAD's VGA640.DRV, read by the driver)");
    char path[PATH_LENGTH];
    const char *font = get_env("DOSCADFONT");
    const char *how;
    if (font) {
        copy_text(path, font, sizeof(path));
        how = "DOSCADFONT";
    } else if (orcad_dd && orcad_dd[0]) {
        copy_text(path, orcad_dd, sizeof(path));
        *(char *)file_part(path) = 0;
        add_slash(path, sizeof(path));
        add_text(path, "VGA640.DRV", sizeof(path));
        how = "next to the ORCADDD driver";
    } else {
        copy_text(path, orcad_esp ? orcad_esp : "", sizeof(path));
        add_slash(path, sizeof(path));
        add_text(path, "DRV\\VGA640.DRV", sizeof(path));
        how = "%ORCADESP%\\DRV";
    }
    put_s("  ");
    put_s(path);
    put_s(" (");
    put_s(how);
    put_s(")");
    say();
    int h = file_open(path);
    int good = 0;
    if (h >= 0) {
        good = file_size(h) == VGA640_SIZE && file_has_text(h, VGA640_NAME_AT, VGA640_NAME);
        file_close(h);
    }
    put_s("  ");
    say_s(h < 0 ? "not found" : good ? "OrCAD's VGA640.DRV: good" : "not OrCAD's VGA640.DRV");
    if (!good) {
        put_s("The driver cannot read its 8x8 font from ");
        put_s(path);
        put_s(": PCB386 stops at start.");
        finding('P');
        more_s("Fix: copy OrCAD's VGA640.DRV there, or SET DOSCADFONT to its full path.");
    }
}

// ---- VESA ------------------------------------------------------------------------

static u8 vbe_info[512];
static u8 mode_info[256];

static int get_mode_info(u16 mode)
{
    struct regs r;
    memset(&r, 0, sizeof(r));
    r.intno = 0x10;
    r.eax = 0x4f01;
    r.ecx = mode;
    r.edi = OFF(mode_info);
    r.es = data_segment();
    int86(&r);
    return (r.eax & 0xffff) == 0x004f;
}

static u16 info16(int off)
{
    return (u16)(mode_info[off] | (mode_info[off + 1] << 8));
}

static u16 list_seg;
static u16 list_off;
static u32 vram_bytes;

static u16 list_mode(u16 i)
{
    return (u16)(peek8(list_seg, (u16)(list_off + 2 * i)) |
                 (peek8(list_seg, (u16)(list_off + 2 * i + 1)) << 8));
}

/// 1 when the mode is one the driver can use: supported, graphics, packed 8bpp.
static int usable(u16 mode)
{
    return get_mode_info(mode) && (info16(0) & 0x11) == 0x11 && mode_info[0x1b] == 4 &&
           mode_info[0x19] == 8;
}

/// The mode choose_mode in doscad.c picks for the request; 0 when none.
static u16 choose_mode(i32 want_w, i32 want_h, int *exact)
{
    u16 best = 0;
    u32 best_area = 0;
    u16 best_fit = 0;
    u32 best_fit_area = 0;
    *exact = 0;
    for (u16 i = 0; i < 256; i++) {
        u16 mode = list_mode(i);
        if (mode == 0xffff) {
            break;
        }
        if (!usable(mode)) {
            continue;
        }
        u32 w = info16(0x12);
        u32 h = info16(0x14);
        if ((i32)w == want_w && (i32)h == want_h) {
            *exact = 1;
            return mode;
        }
        if (w * h > best_area) {
            best_area = w * h;
            best = mode;
        }
        if ((i32)w <= want_w && (i32)h <= want_h && w * h > best_fit_area) {
            best_fit_area = w * h;
            best_fit = mode;
        }
    }
    return best_fit ? best_fit : best;
}

static i32 imin(i32 a, i32 b)
{
    return a < b ? a : b;
}

/// Shows the mode and scale the driver will use for ESP or for the others.
static void simulate(int esp)
{
    i32 want_w = 0;
    i32 want_h = 0;
    const char *from = 0;
    const char *v = esp ? get_env("DOSCADESPRES") : 0;
    if (v) {
        from = "DOSCADESPRES";
    } else {
        v = get_env("DOSCADVRES");
        from = "DOSCADVRES";
    }
    int asked = v && parse_resolution(v, &want_w, &want_h);
    int exact;
    u16 mode = choose_mode(want_w, want_h, &exact);
    put_s(esp ? "  ESP and *_C.EXE:" : "  PCB386, DRAFT:");
    put_tab(20);
    if (mode == 0 || !get_mode_info(mode)) {
        say_s("no 8bpp mode: the driver cannot start.");
        return;
    }
    i32 w = info16(0x12);
    i32 h = info16(0x14);
    i32 pitch = info16(0x10);
    i32 s = 0;
    if (esp) {
        s = imin(w / 640, h / 480);
    } else {
        const char *t = get_env("DOSCADVSCALE");
        if (t && parse_number(t) > 0) {
            s = parse_number(t);
        } else {
            s = (h >= 1080) ? 2 : 1;
        }
    }
    s = s < 1 ? 1 : s > MAX_SCALE ? MAX_SCALE : s;
    put_s("mode ");
    put_x(mode, 3);
    put_s("h ");
    put_u((u32)w);
    put_c('x');
    put_u((u32)h);
    put_s(", scale ");
    put_u((u32)s);
    put_s(", ");
    put_u((u32)(w / s));
    put_c('x');
    put_u((u32)(h / s));
    put_s(" for the program");
    say();
    if (asked && !exact) {
        put_tab(20);
        put_s("(");
        put_s(from);
        put_s(" asks ");
        put_u((u32)want_w);
        put_c('x');
        put_u((u32)want_h);
        put_s(": no such mode)");
        say();
        put_s(from);
        put_s("=");
        put_s(v);
        put_s(": the BIOS has no such 8bpp mode, so the driver takes ");
        put_u((u32)w);
        put_c('x');
        put_u((u32)h);
        put_s(".");
        finding('P');
        if (want_w == 2560 && want_h == 1440) {
            more_s("Fix: in [autoexec] of DOSBox-X, before OrCAD, add the line");
            more_s("  z:\\debug\\vesamoed -mode 0x371 -w 2560 -h 1440");
        } else {
            more_s("Fix: pick a size of the list in step 6, or make one with DOSBox-X's");
            more_s("z:\\debug\\vesamoed (README, section 3, \"16:9 sizes the card lacks\").");
        }
        more_s("Check also, in [video]: vmemsize=16 and the four vesa modelist and");
        more_s("allow ... vesa modes lines (README, section 2).");
    }
    // The driver keeps the area under menus in the VRAM after the screen.
    u32 saved = (((u32)h * (u32)pitch) + 0xffff) & ~0xffffu;
    if (saved >= vram_bytes) {
        put_s("Video memory (");
        put_u(vram_bytes >> 10);
        put_s(" KB) has no room after the ");
        put_u((u32)w);
        put_c('x');
        put_u((u32)h);
        put_s(" screen: what is under menus");
        finding('P');
        more_s("is not restored. Fix: vmemsize=16 in the [video] section of DOSBox-X.");
    }
}

/// Lists the 8bpp modes and simulates the driver's choice (step 6).
static void check_vesa(void)
{
    heading("6. VESA");
    struct regs r;
    memset(&r, 0, sizeof(r));
    vbe_info[0] = 'V';
    vbe_info[1] = 'B';
    vbe_info[2] = 'E';
    vbe_info[3] = '2';
    r.intno = 0x10;
    r.eax = 0x4f00;
    r.edi = OFF(vbe_info);
    r.es = data_segment();
    int86(&r);
    if ((r.eax & 0xffff) != 0x004f) {
        say_s("  No VESA BIOS.");
        problem_s("No VESA BIOS: DOSCAD.DRV needs one (DOSBox-X: machine=svga_s3).");
        return;
    }
    vram_bytes = (u32)(vbe_info[0x12] | (vbe_info[0x13] << 8)) << 16;
    list_off = (u16)(vbe_info[0x0e] | (vbe_info[0x0f] << 8));
    list_seg = (u16)(vbe_info[0x10] | (vbe_info[0x11] << 8));
    put_s("  VBE ");
    put_u(vbe_info[5]);
    put_c('.');
    put_u(vbe_info[4]);
    put_s(", ");
    put_u(vram_bytes >> 10);
    put_s(" KB of video memory");
    say();
    say_s("  8bpp modes:");
    int n = 0;
    for (u16 i = 0; i < 256; i++) {
        u16 mode = list_mode(i);
        if (mode == 0xffff) {
            break;
        }
        if (!usable(mode)) {
            continue;
        }
        if (n % 4 == 0) {
            if (n) {
                say();
            }
            put_s("   ");
        }
        put_tab((u16)(3 + (n % 4) * 18));
        put_x(mode, 3);
        put_s("h ");
        put_u(info16(0x12));
        put_c('x');
        put_u(info16(0x14));
        n++;
    }
    if (n) {
        say();
    } else {
        say_s("    none");
        problem_s("The BIOS has no 8bpp mode: DOSCAD.DRV cannot start.");
        return;
    }
    if (vram_bytes < 16u * 1024 * 1024) {
        note_s("Less than 16 MB of video memory: vmemsize=16 gives the large modes room.");
    }
    simulate(1);
    simulate(0);
}

// ---- Summary ---------------------------------------------------------------------

// Summary texts start at this column; longer ones wrap before column 79.
#define TEXT_COLUMN 14

/// Adds text to the line word by word; a word that would pass column 79 starts a new
/// line at TEXT_COLUMN.
static void put_wrapped(const char *text)
{
    for (;;) {
        while (*text == ' ') {
            text++;
        }
        u16 n = 0;
        while (text[n] && text[n] != ' ') {
            n++;
        }
        if (n == 0) {
            return;
        }
        int space = line_used > TEXT_COLUMN && line[line_used - 1] != ' ';
        if (line_used > TEXT_COLUMN && line_used + space + n > 79) {
            say();
            put_tab(TEXT_COLUMN);
            space = 0;
        }
        if (space) {
            put_c(' ');
        }
        for (u16 i = 0; i < n; i++) {
            put_c(text[i]);
        }
        text += n;
    }
}

static void summary(void)
{
    heading("7. Summary");
    if (problems == 0 && notes == 0) {
        say_s("  No problems found.");
        return;
    }
    put_s("  ");
    put_u(problems);
    put_s(" problem(s), ");
    put_u(notes);
    put_s(" note(s).");
    say();
    int number = 0;
    int own_line = 0;  // the last text was a command line, kept as it is
    for (u16 p = 0; p < findings_used;) {
        char kind = findings[p++];
        const char *text = &findings[p];
        p += (u16)str_len(text) + 1;
        if (kind == ' ') {
            // A continuation joins the text before it, except a "Fix:", a command
            // (it starts with spaces) and what follows a command: they start a line.
            int is_fix = text[0] == 'F' && text[1] == 'i' && text[2] == 'x' && text[3] == ':';
            if (is_fix || text[0] == ' ' || own_line) {
                say();
                put_tab(TEXT_COLUMN);
            }
            own_line = 0;
            if (text[0] == ' ') {
                put_s(text);
                own_line = 1;
                continue;
            }
        } else {
            if (number > 0) {
                say();
            }
            say();
            number++;
            put_tab((u16)(number < 10 ? 2 : 1));
            put_u((u32)number);
            put_s(kind == 'P' ? ". PROBLEM: " : ". note:    ");
            own_line = 0;
        }
        put_wrapped(text);
    }
    say();
    if (dropped) {
        put_s("  ... and ");
        put_u(dropped);
        say_s(" more, not shown.");
    }
}

// ---- Installing ------------------------------------------------------------------

static char source_path[PATH_LENGTH];  // DOSCAD.DRV next to DRVINST.COM
static char target_dir[PATH_LENGTH];   // %ORCADESP%\DRV, as written in the files
static char target_path[PATH_LENGTH];  // %ORCADESP%\DRV\DOSCAD.DRV
static char target_true[PATH_LENGTH];  // its canonical name, for comparisons
static char new_pdrv[PATH_LENGTH];     // %ORCADESP%\DRV\ (the PDRV value written)
static const char NEW_DD[] = "DOSCAD.DRV";

// The backup of this run: DRVBAK.nnn in the current directory, made on first use.
static char backup_dir[PATH_LENGTH];
static int backup_list = -1;  // its DRVBAK.LST
static u16 backup_count;
static u16 failures;

/// Writes the text t to the open file h; 1 when all of it was written.
static int put_text(int h, const char *t)
{
    return file_put(h, t, (u16)str_len(t));
}

/// Copies the file from to the file to (created or emptied); 1 when all went well.
static int copy_file(const char *from, const char *to)
{
    int in = file_open(from);
    if (in < 0) {
        return 0;
    }
    int out = file_create(to);
    if (out < 0) {
        file_close(in);
        return 0;
    }
    int ok = 1;
    for (;;) {
        u16 n = file_read(in, io, sizeof(io));
        if (n == 0) {
            break;
        }
        if (!file_put(out, io, n)) {
            ok = 0;
            break;
        }
    }
    file_close(in);
    file_close(out);
    return ok;
}

/// Puts n (0..999) into name as three digits, after the text before.
static void three_digits(char *name, u32 size, const char *before, u16 n)
{
    char digits[4];
    digits[0] = (char)('0' + n / 100);
    digits[1] = (char)('0' + n / 10 % 10);
    digits[2] = (char)('0' + n % 10);
    digits[3] = 0;
    copy_text(name, before, size);
    add_text(name, digits, size);
}

/// Makes the first free DRVBAK.nnn and opens its DRVBAK.LST; 1 when ready.
static int open_backup(void)
{
    if (backup_list >= 0) {
        return 1;
    }
    for (u16 n = 0; n < 1000; n++) {
        char name[16];
        three_digits(name, sizeof(name), "DRVBAK.", n);
        if (path_attributes(name) >= 0) {
            continue;
        }
        if (!make_directory(name)) {
            return 0;
        }
        true_name(name, backup_dir);
        char list[PATH_LENGTH];
        copy_text(list, backup_dir, sizeof(list));
        add_text(list, "\\DRVBAK.LST", sizeof(list));
        backup_list = file_create(list);
        return backup_list >= 0;
    }
    return 0;
}

/// Records path in the backup before it changes: a copy Bnnn.BAK, or "NEW" when the
/// file does not exist yet (/UNDO then deletes it). 1 when done.
static int back_up(const char *path)
{
    if (!open_backup()) {
        return 0;
    }
    char name[16];
    if (is_file(path)) {
        three_digits(name, sizeof(name), "B", backup_count);
        add_text(name, ".BAK", sizeof(name));
        char copy[PATH_LENGTH];
        copy_text(copy, backup_dir, sizeof(copy));
        add_slash(copy, sizeof(copy));
        add_text(copy, name, sizeof(copy));
        if (!copy_file(path, copy)) {
            return 0;
        }
        backup_count++;
    } else {
        copy_text(name, "NEW", sizeof(name));
    }
    return put_text(backup_list, name) && put_text(backup_list, " ") &&
           put_text(backup_list, path) && put_text(backup_list, "\r\n");
}

/// Writes cfg (a .CFG text) to the file h with the values of PDRV and DD replaced;
/// a missing PDRV stays missing (DD alone then means %ORCADESP%\DRV\DD).
static int write_cfg(int h)
{
    u16 start[2];
    u16 stop[2];
    const char *value[2] = {new_pdrv, NEW_DD};
    int n = 0;
    if (cfg_span("PDRV", &start[n], &stop[n])) {
        n++;
    } else {
        value[0] = NEW_DD;
    }
    cfg_span("DD", &start[n], &stop[n]);
    n++;
    if (n == 2 && start[1] < start[0]) {
        u16 t = start[0];
        start[0] = start[1];
        start[1] = t;
        t = stop[0];
        stop[0] = stop[1];
        stop[1] = t;
        const char *v = value[0];
        value[0] = value[1];
        value[1] = v;
    }
    u16 at = 0;
    for (int k = 0; k < n; k++) {
        if (!file_put(h, &cfg[at], (u16)(start[k] - at)) || !put_text(h, value[k])) {
            return 0;
        }
        at = stop[k];
    }
    return file_put(h, &cfg[at], (u16)(cfg_used - at));
}

/// Writes PDRV and DD into the fields of the .BCF file at path (layout in cfg).
static int write_bcf(const char *path)
{
    u16 at_pdrv;
    u16 at_dd;
    if (!bcf_layout(&at_pdrv, &at_dd)) {
        return 0;
    }
    int h = file_open_rw(path);
    if (h < 0) {
        return 0;
    }
    char field[64];
    memset(field, 0, sizeof(field));
    copy_text(field, new_pdrv, sizeof(field));
    file_seek(h, at_pdrv);
    int ok = file_put(h, field, 64);
    memset(field, 0, sizeof(field));
    copy_text(field, NEW_DD, 13);
    file_seek(h, at_dd);
    ok = ok && file_put(h, field, 13);
    file_close(h);
    return ok;
}

// What fix_state found.
enum fix { FIX_NONE, FIX_RIGHT, FIX_NEEDED, FIX_CANNOT };

/// Reads the configuration file at path into cfg and tells whether its PDRV and DD
/// must change to name target_path; named gets the driver it names now.
static int fix_state(const char *path, int bcf, char *named)
{
    char pdrv[PATH_LENGTH];
    char dd[PATH_LENGTH];
    named[0] = 0;
    if (!read_cfg(path)) {
        return FIX_CANNOT;
    }
    int found;
    if (bcf) {
        found = bcf_values(pdrv, dd);
    } else {
        found = cfg_value("DD", dd, sizeof(dd));
        if (!cfg_value("PDRV", pdrv, sizeof(pdrv))) {
            pdrv[0] = 0;
        }
    }
    if (!found || !dd[0]) {
        return FIX_NONE;
    }
    char full[PATH_LENGTH];
    driver_path(pdrv, dd, full);
    copy_text(named, full, PATH_LENGTH);
    true_name(full, pdrv);
    if (same_text(pdrv, target_true)) {
        return FIX_RIGHT;
    }
    if (!bcf && cfg_used == sizeof(cfg) - 1) {
        return FIX_CANNOT;  // larger than cfg: it could not be written back whole
    }
    return FIX_NEEDED;
}

/// Backs up and fixes one configuration file; 1 when done.
static int fix_file(const char *path, int bcf)
{
    if (!back_up(path)) {
        return 0;
    }
    if (bcf) {
        return write_bcf(path);
    }
    int h = file_create(path);
    if (h < 0) {
        return 0;
    }
    int ok = write_cfg(h);
    file_close(h);
    return ok;
}

/// The configuration files of one directory that name another driver than
/// target_path: listed (apply 0) or fixed (apply 1). Returns how many need a fix.
static u16 fix_directory(const char *dir, int apply)
{
    char names[24][13];
    int count = 0;
    static const char *const PATTERNS[] = {"\\*.BCF", "\\*.CFG", 0};
    for (int k = 0; PATTERNS[k]; k++) {
        char pattern[PATH_LENGTH];
        copy_text(pattern, dir, sizeof(pattern));
        add_text(pattern, PATTERNS[k], sizeof(pattern));
        struct find f;
        for (int ok = find_first(&f, pattern, 0); ok && count < 24; ok = find_next(&f)) {
            copy_text(names[count++], found_name(&f), 13);
        }
    }
    u16 needed = 0;
    for (int i = 0; i < count; i++) {
        char path[PATH_LENGTH];
        copy_text(path, dir, sizeof(path));
        add_slash(path, sizeof(path));
        add_text(path, names[i], sizeof(path));
        const char *ext = names[i];
        while (*ext && *ext != '.') {
            ext++;
        }
        int bcf = same_text(ext, ".BCF");
        char named[PATH_LENGTH];
        int state = fix_state(path, bcf, named);
        if (state == FIX_NONE || state == FIX_RIGHT) {
            continue;
        }
        needed++;
        if (state == FIX_CANNOT) {
            put_s("  CANNOT fix ");
            put_s(path);
            say_s(bcf ? " (unknown .BCF layout)" : " (cannot read it, or too large)");
            failures++;
        } else if (!apply) {
            put_s("  Fix ");
            put_s(path);
            say();
            put_s("      it names ");
            put_s(named);
            say();
        } else if (!fix_file(path, bcf)) {
            put_s("  FAILED to fix ");
            put_s(path);
            say_s(" (read-only? disk full?)");
            failures++;
        }
    }
    return needed;
}

/// Every configuration file DRVINST fixes: TEMPLATE, each design and %ORCADEXE%.
static u16 fix_all(int apply)
{
    u16 needed = 0;
    if (template_dir[0] && is_directory(template_dir)) {
        needed += fix_directory(template_dir, apply);
    }
    for (int i = 0; i < design_count; i++) {
        char dir[PATH_LENGTH];
        copy_text(dir, orcad_proj, sizeof(dir));
        add_slash(dir, sizeof(dir));
        add_text(dir, design_names[i], sizeof(dir));
        needed += fix_directory(dir, apply);
    }
    if (orcad_exe && orcad_exe[0] && is_directory(orcad_exe)) {
        needed += fix_directory(orcad_exe, apply);
    }
    return needed;
}

/// Shows text and waits for Y or N; 1 for Y.
static int ask_yes(const char *text)
{
    put_s(text);
    put_s(" (Y/N) ");
    emit(line, line_used);
    line_used = 0;
    char c;
    do {
        c = read_key();
    } while (c != 'Y' && c != 'N' && c != 27);
    put_c(c == 'Y' ? 'Y' : 'N');
    say();
    return c == 'Y';
}

/// The install: shows the plan, asks, copies the driver and fixes the files.
static int install(void)
{
    heading("8. What DRVINST will do");
    if (!orcad_esp || !orcad_esp[0] || !is_directory(orcad_esp)) {
        say_s("  ORCADESP is not set to a directory (step 1): nothing done.");
        say_s("  Set ORCADESP, ORCADEXE and ORCADPROJ as OrCAD's install says, then run DRVINST again.");
        return 1;
    }
    struct driver source;
    copy_text(source_path, program_dir, sizeof(source_path));
    add_text(source_path, "DOSCAD.DRV", sizeof(source_path));
    copy_text(source.path, source_path, sizeof(source.path));
    identify(&source);
    if (source.kind != THIS_DOSCAD) {
        put_s("  ");
        put_s(source_path);
        say_s(source.kind == MISSING ? " is not found: nothing done."
                                     : " is not the DOSCAD.DRV of this package: nothing done.");
        say_s("  Keep DRVINST.COM and DOSCAD.DRV of the same package together.");
        return 1;
    }
    copy_text(target_dir, orcad_esp, sizeof(target_dir));
    for (char *p = target_dir; *p; p++) {
        *p = upper(*p);
    }
    add_slash(target_dir, sizeof(target_dir));
    add_text(target_dir, "DRV", sizeof(target_dir));
    copy_text(new_pdrv, target_dir, sizeof(new_pdrv));
    add_slash(new_pdrv, sizeof(new_pdrv));
    copy_text(target_path, new_pdrv, sizeof(target_path));
    add_text(target_path, NEW_DD, sizeof(target_path));
    true_name(target_path, target_true);
    if (str_len(new_pdrv) > 63) {
        put_s("  ");
        put_s(new_pdrv);
        say_s(" is longer than 63 characters, too long for OrCAD: nothing done.");
        return 1;
    }

    struct driver target;
    copy_text(target.path, target_path, sizeof(target.path));
    identify(&target);
    int copy = target.kind != THIS_DOSCAD;
    int make_dir = !is_directory(target_dir);
    if (!copy) {
        put_s("  ");
        put_s(target_path);
        say_s(" is already DOSCAD.DRV " DRV_VERSION ": kept.");
    } else {
        if (make_dir) {
            put_s("  Make the directory ");
            put_s(target_dir);
            say();
        }
        put_s("  Copy ");
        put_s(source_path);
        say();
        put_s("    to ");
        put_s(target_path);
        say_s(target.kind == MISSING ? "" : " (over the one there)");
    }
    u16 cannot = failures;
    u16 files = fix_all(0);
    cannot = (u16)(failures - cannot);
    if (files > cannot) {
        put_s("  In each file above: PDRV = '");
        put_s(new_pdrv);
        put_s("', DD = '");
        put_s(NEW_DD);
        say_s("'.");
    }
    if (!copy && files == cannot) {
        say();
        say_s(files ? "Nothing DRVINST can change: see the lines above."
                    : "Nothing to change: the driver is installed and every file names it.");
        return files || problems ? 1 : 0;
    }
    say();
    say_s("Each file changed is first copied to a new DRVBAK.nnn directory here;");
    say_s("DRVINST /UNDO puts the last one back. DRVINST does not change AUTOEXEC.BAT,");
    say_s("the DOSBox-X configuration, ORCADDD or EDITOR: see the summary above for those.");
    say();
    if (!ask_yes("Proceed?")) {
        say_s("Nothing changed.");
        return 1;
    }

    failures = 0;
    if (!open_backup()) {
        say_s("The backup directory DRVBAK.nnn could not be made here: nothing changed.");
        say_s("Run DRVINST from a directory you can write to.");
        return 1;
    }
    if (copy) {
        if (make_dir && !make_directory(target_dir)) {
            put_s("FAILED to make ");
            put_s(target_dir);
            say_s(": nothing else done.");
            failures++;
        } else if (!back_up(target_path) || !copy_file(source_path, target_path)) {
            put_s("FAILED to copy the driver to ");
            put_s(target_path);
            say_s(": nothing else done.");
            failures++;
        }
    }
    if (failures == 0) {
        fix_all(1);
    }
    file_close(backup_list);
    backup_list = -1;

    // Check the result again.
    identify(&target);
    u16 left_failures = failures;
    u16 left = fix_all(0);
    say();
    if (target.kind == THIS_DOSCAD && left == 0 && left_failures == 0) {
        say_s("Done: DOSCAD.DRV " DRV_VERSION " is installed and every file names it.");
    } else {
        say_s("NOT all done: see the lines above. DRVINST /UNDO puts the old files back.");
    }
    put_s("Backup: ");
    put_s(backup_dir);
    say();
    say_s("Run DRVINST /CHECK to check the whole set-up again.");
    return target.kind == THIS_DOSCAD && left == 0 && left_failures == 0 ? 0 : 1;
}

// ---- Undo ------------------------------------------------------------------------

/// Reads one line of the open file h into out (no CR or LF); 0 at the end.
static int read_line(int h, char *out, u32 size)
{
    u32 k = 0;
    char c;
    int any = 0;
    while (file_read(h, &c, 1) == 1) {
        any = 1;
        if (c == '\n') {
            break;
        }
        if (c != '\r' && k + 1 < size) {
            out[k++] = c;
        }
    }
    out[k] = 0;
    return any;
}

/// Goes through the DRVBAK.LST at list: shows (apply 0) or restores (apply 1) each
/// file. Returns how many entries it has.
static u16 undo_list(const char *list, int apply)
{
    int h = file_open(list);
    if (h < 0) {
        return 0;
    }
    u16 count = 0;
    char entry[PATH_LENGTH + 16];
    while (read_line(h, entry, sizeof(entry))) {
        char *path = entry;
        while (*path && *path != ' ') {
            path++;
        }
        if (!*path) {
            continue;
        }
        *path++ = 0;
        count++;
        int is_new = same_text(entry, "NEW");
        if (!apply) {
            put_s(is_new ? "  Delete  " : "  Restore ");
            put_s(path);
            say();
            continue;
        }
        int ok;
        if (is_new) {
            ok = file_delete(path) || !is_file(path);
        } else {
            char copy[PATH_LENGTH];
            copy_text(copy, backup_dir, sizeof(copy));
            add_slash(copy, sizeof(copy));
            add_text(copy, entry, sizeof(copy));
            ok = copy_file(copy, path);
        }
        if (!ok) {
            put_s("  FAILED: ");
            put_s(path);
            say();
            failures++;
        }
    }
    file_close(h);
    return count;
}

/// DRVINST /UNDO: puts back the files of the last DRVBAK.nnn that was not undone.
static int undo(void)
{
    int best = -1;
    struct find f;
    for (int ok = find_first(&f, "DRVBAK.*", 0x10); ok; ok = find_next(&f)) {
        const char *n = found_name(&f);
        if (!found_is_directory(&f) || str_len(n) != 10) {
            continue;
        }
        int v = 0;
        int digits = 1;
        for (int k = 7; k < 10; k++) {
            digits &= n[k] >= '0' && n[k] <= '9';
            v = v * 10 + (n[k] - '0');
        }
        char list[PATH_LENGTH];
        copy_text(list, n, sizeof(list));
        add_text(list, "\\DRVBAK.LST", sizeof(list));
        if (digits && v > best && is_file(list)) {
            best = v;
        }
    }
    if (best < 0) {
        say_s("No DRVBAK.nnn backup to undo in this directory: run DRVINST /UNDO where");
        say_s("DRVINST was run.");
        return 1;
    }
    char name[16];
    three_digits(name, sizeof(name), "DRVBAK.", (u16)best);
    true_name(name, backup_dir);
    char list[PATH_LENGTH];
    copy_text(list, backup_dir, sizeof(list));
    add_text(list, "\\DRVBAK.LST", sizeof(list));
    put_s("Backup ");
    put_s(backup_dir);
    say_s(":");
    if (undo_list(list, 0) == 0) {
        say_s("  (empty: nothing to undo)");
        return 1;
    }
    say();
    if (!ask_yes("Put these files back as they were?")) {
        say_s("Nothing changed.");
        return 1;
    }
    failures = 0;
    undo_list(list, 1);
    char done[PATH_LENGTH];
    copy_text(done, backup_dir, sizeof(done));
    add_text(done, "\\UNDONE.LST", sizeof(done));
    file_rename(list, done);
    say();
    say_s(failures ? "NOT all files were put back: see the lines above."
                   : "Done: the files are as they were before that DRVINST.");
    return failures ? 1 : 0;
}

// ---- Command line ----------------------------------------------------------------

enum mode { INSTALL, CHECK, UNDO, HELP };

/// The option in the command tail (PSP:80h): /CHECK, /UNDO, /? or none.
static int read_mode(void)
{
    char tail[128];
    u16 seg = data_segment();
    u16 n = peek8(seg, 0x80);
    u16 k = 0;
    for (u16 i = 0; i < n && i < 127; i++) {
        char c = upper((char)peek8(seg, (u16)(0x81 + i)));
        if (c != ' ' && c != '\t' && c != '\r') {
            tail[k++] = c;
        }
    }
    tail[k] = 0;
    if (k == 0) {
        return INSTALL;
    }
    if (same_text(tail, "/CHECK") || same_text(tail, "-CHECK")) {
        return CHECK;
    }
    if (same_text(tail, "/UNDO") || same_text(tail, "-UNDO")) {
        return UNDO;
    }
    return HELP;
}

static void help(void)
{
    say_s("DRVINST " DRV_VERSION ": installs DOSCAD.DRV for OrCAD 386+ and checks the set-up.");
    say();
    say_s("  DRVINST          shows what it will do, asks, then copies DOSCAD.DRV (from");
    say_s("                   the directory of DRVINST.COM) to %ORCADESP%\\DRV and sets");
    say_s("                   PDRV and DD in the .CFG and .BCF files of TEMPLATE, of each");
    say_s("                   design in %ORCADPROJ% and of %ORCADEXE%. Files it changes");
    say_s("                   are first copied to a new DRVBAK.nnn directory here.");
    say_s("  DRVINST /CHECK   only checks the set-up; changes nothing.");
    say_s("  DRVINST /UNDO    puts back the files of the last DRVBAK.nnn here.");
    say();
    say_s("The report is also written to DRVINST.TXT in the current directory.");
}

int main(void)
{
    int mode = read_mode();
    if (mode == HELP) {
        help();
        return 0;
    }
    report_file = file_create("DRVINST.TXT");
    read_environment();
    int result;
    if (mode == UNDO) {
        say_s("DRVINST " DRV_VERSION " /UNDO: puts back the files of the last DRVINST.");
        say();
        result = undo();
    } else {
        if (mode == CHECK) {
            say_s("DRVINST " DRV_VERSION " /CHECK: checks an OrCAD 386+ set-up for DOSCAD.DRV. It changes nothing.");
        } else {
            say_s("DRVINST " DRV_VERSION ": installs DOSCAD.DRV. First it checks the set-up; it asks before any change.");
        }
        check_environment();
        check_esp();
        check_designs();
        check_drivers();
        check_font();
        check_vesa();
        summary();
        result = problems ? 1 : 0;
        if (mode == INSTALL) {
            say();
            result = install();
        }
    }
    say();
    if (report_file >= 0) {
        say_s("This report is also in DRVINST.TXT.");
    } else {
        say_s("DRVINST.TXT could not be written here (read-only directory?).");
    }
    report_flush();
    file_close(report_file);
    return result;
}
