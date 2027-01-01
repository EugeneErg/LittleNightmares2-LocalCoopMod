/*
 * ln2couch.dll — the LN2Couch native library (everything in one file).
 *
 *   ln2_who    "who is the player": GetHeliosPlayerPawn answers whichever hero is nearer to the asking thing,
 *              + a log of who asks (GetHeliosPlayerPawn / GetHeliosPlaypalPawn) and what they got
 *   ln2_bind   input for the second controller (was ln2couch_input4.dll)
 *   ln2_lock   reading the input lock on a hero's chalkboard (was ln2couch_input4.dll)
 *   ln2_split  screen halves: left/right and top/bottom (was ln2couch_split2.dll)
 *   ln2_peek   read game memory (was ln2couch_peek.dll)
 *   ln2_poke   write 4-byte values into game memory (was ln2couch_poke.dll)
 *   ln2_ext    camera external mode, Wwise listeners (was ln2couch_ext*.dll)
 *   ln2_aud    audio volumes for two heroes: occlusion union + hero-2 listener does not pick the active volume
 *              (was ln2couch_aud*.dll)
 *
 * Called from Lua: package.loadlib("…/native/ln2couch.dll", "<function>")() — no Lua API is used:
 * the request is in native/<x>_req.txt, the response in native/<x>_out.txt.
 *
 * Build (mingw-w64):
 *   x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch.dll ln2couch.c -Wl,--kill-at
 * While the game is running the dll is locked — build under a new name and change it in main.lua (NATIVE_DLL).
 */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

/* growing text buffer: answers of the direct channel (ln2_direct) */
typedef struct { char *p; size_t n, cap; } Buf;
static int bufRoom(Buf *b, size_t more)
{
    if (b->n + more + 1 <= b->cap) return 1;
    size_t c = b->cap ? b->cap : 4096; while (c < b->n + more + 1) c *= 2;
    char *q = (char *)realloc(b->p, c); if (!q) return 0;
    b->p = q; b->cap = c; return 1;
}
static void bufPrintf(Buf *b, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); int k = vsnprintf(NULL, 0, fmt, ap); va_end(ap);
    if (k <= 0 || !bufRoom(b, (size_t)k)) return;
    va_start(ap, fmt); vsnprintf(b->p + b->n, (size_t)k + 1, fmt, ap); va_end(ap);
    b->n += (size_t)k;
}

/*
 * v0.9.350: request/answer "files" in memory. Every ln2_* function reads <x>_req.txt and writes <x>_out.txt. When it is
 * called through ln2_direct, these two kinds of files are memory buffers; any other path, and any call outside
 * ln2_direct, is a real file as before. So the functions themselves stay unchanged (FILE/fopen/... are redefined below).
 */
typedef struct { FILE *f; int mem; const char *in; Buf b; char name[40]; } IOF;
typedef struct IoCtx { const char *reqName, *req; Buf *out; DWORD tid; struct IoCtx *prev; } IoCtx;
static IoCtx *g_io;
static const char *ioBase(const char *p) { const char *q = p; for (; *p; p++) if (*p == '/' || *p == '\\') q = p + 1; return q; }
static int ioEnds(const char *s, const char *e) { size_t a = strlen(s), b = strlen(e); return a >= b && !strcmp(s + a - b, e); }
static IOF *io_open(const char *path, const char *mode)
{
    const char *n = ioBase(path);
    IoCtx *c = g_io && g_io->tid == GetCurrentThreadId() ? g_io : NULL;
    IOF *h = (IOF *)calloc(1, sizeof *h); if (!h) return NULL;
    if (c && mode[0] == 'w' && ioEnds(n, "_out.txt") && strlen(n) < sizeof h->name) { h->mem = 2; strcpy(h->name, n); return h; }
    if (c && mode[0] == 'r' && c->reqName && !strcmp(c->reqName, n)) { h->mem = 1; h->in = c->req; return h; }
    h->f = fopen(path, mode);
    if (!h->f) { free(h); return NULL; }
    return h;
}
static int io_close(IOF *h)
{
    if (!h) return 0;
    if (h->mem == 2 && g_io) { Buf *o = g_io->out; bufPrintf(o, "%s %llu\n", h->name, (unsigned long long)h->b.n);
        if (h->b.n && bufRoom(o, h->b.n)) { memcpy(o->p + o->n, h->b.p, h->b.n); o->n += h->b.n; o->p[o->n] = 0; } }
    free(h->b.p);
    if (h->f) fclose(h->f);
    free(h); return 0;
}
static int io_flush(IOF *h) { return h && h->f ? fflush(h->f) : 0; }
static int io_printf(IOF *h, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
static int io_printf(IOF *h, const char *fmt, ...)
{
    va_list ap; int k;
    if (h->f) { va_start(ap, fmt); k = vfprintf(h->f, fmt, ap); va_end(ap); return k; }
    va_start(ap, fmt); k = vsnprintf(NULL, 0, fmt, ap); va_end(ap);
    if (k <= 0 || !bufRoom(&h->b, (size_t)k)) return k;
    va_start(ap, fmt); vsnprintf(h->b.p + h->b.n, (size_t)k + 1, fmt, ap); va_end(ap);
    h->b.n += (size_t)k; return k;
}
static size_t io_write(const void *p, size_t sz, size_t n, IOF *h)
{
    if (h->f) return fwrite(p, sz, n, h->f);
    if (!bufRoom(&h->b, sz * n)) return 0;
    memcpy(h->b.p + h->b.n, p, sz * n); h->b.n += sz * n; h->b.p[h->b.n] = 0; return n;
}
static char *io_gets(char *d, int n, IOF *h)
{
    if (h->f) return fgets(d, n, h->f);
    if (!h->in || !*h->in || n < 2) return NULL;
    int i = 0; while (i < n - 1 && h->in[0]) { char c = *h->in++; d[i++] = c; if (c == '\n') break; }
    d[i] = 0; return d;
}
/* the formats used here: blanks, %<n>s %llx %d %ld %f */
static int io_scanf(IOF *h, const char *fmt, ...)
{
    va_list ap; int got = 0; va_start(ap, fmt);
    if (h->f) { got = vfscanf(h->f, fmt, ap); va_end(ap); return got; }
    const char *q = h->in ? h->in : "";
    while (*fmt) {
        if (*fmt == ' ') { fmt++; continue; }
        if (*fmt != '%') break;
        fmt++; int w = 0, l = 0; while (*fmt >= '0' && *fmt <= '9') w = w * 10 + *fmt++ - '0';
        while (*fmt == 'l') { l++; fmt++; }
        char t = *fmt++; char *e = NULL;
        q += strspn(q, " \t\r\n");
        if (!*q) { if (!got) got = -1; break; }
        if (t == 's') { char *d = va_arg(ap, char *); int k = 0; while (*q && !strchr(" \t\r\n", *q) && k < w) d[k++] = *q++; d[k] = 0; got++; continue; }
        if (t == 'x') { unsigned long long v = strtoull(q, &e, 16); if (e == q) break; if (l == 2) *va_arg(ap, unsigned long long *) = v; else *va_arg(ap, unsigned *) = (unsigned)v; }
        else if (t == 'd') { long v = strtol(q, &e, 10); if (e == q) break; if (l) *va_arg(ap, long *) = v; else *va_arg(ap, int *) = (int)v; }
        else if (t == 'f') { float v = strtof(q, &e); if (e == q) break; *va_arg(ap, float *) = v; }
        else break;
        q = e; got++;
    }
    h->in = q; va_end(ap); return got;
}
#define FILE    IOF
#define fopen   io_open
#define fclose  io_close
#define fflush  io_flush
#define fprintf io_printf
#define fwrite  io_write
#define fgets   io_gets
#define fscanf  io_scanf


/* v0.9.0: УНИВЕРСАЛЬНЫЕ АДРЕСА (любая сборка Enhanced, не только Steam). Вместо жёстких адресов exe — образцы байтов
 * («??» — любой байт: цели переходов и ссылки на данные, которые у сборок разные), найденные один раз в разделе кода
 * игры. Образцы сделаны по сборке Steam Enhanced (exe 90 082 816 байт) инструментом mksig.py; у каждого там ровно одно
 * совпадение, и начинается он на границе команды. kind: 0 — начало функции; 1 — место в коде (адрес = совпадение +
 * off); 2 — функция по вызову (адрес = цель call, стоящего в совпадение + off); 3 — глобальная по ссылке (адрес =
 * совпадение + off + nx + rel32 из совпадение + off). Чего нет — та возможность выключается, а в compat_report.txt
 * пишется, что не нашлось, и похожие места (по ним мы добавим сборку игрока). */
enum {
    R_GETMODULE,
    R_ACTIVATE,
    R_WEAKSET,
    R_SETUPIC,
    R_CBGETINT,
    R_EXT_START,
    R_EXT_STOP,
    R_AK_ADDLISTENER,
    R_AK_DEVICE,
    R_AK_SPATIALREG,
    R_AK_SETTRACK,
    R_AK_SETVOLUME,
    R_ORDER_GIVE,
    R_GUOBJ_NUM,
    R_WEAKGET,
    R_AUD_SITE1,
    R_AUD_SITE2,
    R_AUD_MUTE,
    R_AUD_REFRESH,
    R_LVL_SETVIS,
    R_LVL_SITE_HIDE,
    R_LVL_SITE_UNLOAD,
    R_LVL_SITE_SHOW,
    R_LVL_SITE_LOAD,
    R_TA_DROP,
    R_TA_CHOOSE,
    R_TA_CANDCHECK,
    R_TA_IDENTIFIED,
    R_TA_TARGETABLE,
    R_PR_VISIBLE,
    R_GETPLAYERPAWN,
    R_AUTOHIT_SITE,
    R_CH_RDBOOL,
    R_CH_RDOBJ,
    R_CH_RDFLOAT,
    R_OV_PAWN,
    R_OV_PAWN2,
    R_PP_1,
    R_PP_2,
    R_PP_3,
    R_PP_4,
    R_PP_5,
    R_PP_6,
    R_PP_7,
    R_PP_8,
    R_PP_9,
    R_PP_10,
    R_PP_11,
    R_PP_12,
    R_PP_13,
    R_PP_14,
    R_PP_15,
    R_PP_16,
    R_PP_17,
    R_GP_1,
    R_GP_2,
    R_GP_3,
    R_PP2_1,
    R_FA_SHOOT,
    R_FA_SHOOTAH,
    R_FA_AIMAT,
    R_ABI_REMOVE,
    R_ABI_APPLY,
    R_ABI_CTOR,
    R_PZ_ROLECHECK,
    R_PZ_STARTACTION,
    R_DS_KILL,
    R_SIGS,                                    /* дальше — не по образцам */
    R_GUOBJ_CHUNKS = R_SIGS,                   /* FUObjectArray.Objects = NumElements - 0x14 (движок 4.26) */
    R_KEY_HASTARGET, R_KEY_ACTORTARGET, R_KEY_TARGETDIST, R_KEY_LOCKED,   /* ключи доски — по именам */
    RES_COUNT
};
typedef struct { const char *name; int kind; int off; int nx; unsigned rva; const char *pat; } SigDef;
static const SigDef SIGS[R_SIGS] = {
    { "GETMODULE", 0, 0, 0, 0x12577b0, "40 53 48 83 ec 20 41 b8 01 00 00 00 48 8d 15 ?? ?? ?? ?? 48 8d 4c 24 30 e8 ?? ?? ?? ?? 48 8b 18 e8 ?? ?? ?? ?? 48 8b d3 48 8b c8 e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 83 c4 20 5b c3 cc cc" },
    { "ACTIVATE", 0, 0, 0, 0x1252940, "4c 8b dc 56 48 81 ec 90 00 00 00 4c 63 c2 48 8b" },
    { "WEAKSET", 0, 0, 0, 0x1697520, "40 53 48 83 ec 20 48 8b d9 48 85 d2 74 1a 8b 52" },
    { "SETUPIC", 0, 0, 0, 0x1225e20, "40 55 57 48 8b ec 48 83 ec 58 48 8b f9 e8 ?? ??" },
    { "CBGETINT", 2, 11, 0, 0x10e30f0, "48 83 ec 20 48 8b 49 28 48 8b da e8 ?? ?? ?? ?? 48 8b c3 48 83 c4 20 5b c3 cc cc cc cc cc 48 8b c4 48 89 58 18 48 89 68 20 56 48" },
    { "EXT_START", 0, 0, 0, 0xa309a0, "48 89 5c 24 20 55 56 57 48 8d 6c 24 90 48 81 ec 70 01 00 00 44 0f 29 a4" },
    { "EXT_STOP", 0, 0, 0, 0xa30cc0, "48 89 5c 24 18 57 48 81 ec 40 01 00 00 44 0f 29" },
    { "AK_ADDLISTENER", 0, 0, 0, 0x102c360, "40 55 53 41 55 41 56 48 8d 6c 24 c1 48 81 ec b8 00 00 00 4c 8b f2 4c 8b" },
    { "AK_DEVICE", 0, 0, 0, 0x1034ab0, "48 83 ec 28 80 3d ?? ?? ?? ?? 00 75 7b 65 48 8b" },
    { "AK_SPATIALREG", 0, 0, 0, 0x363e1b0, "40 53 48 83 ec 20 48 8b d9 e8 ?? ?? ?? ?? 48 8b 0d ?? ?? ?? ?? ba 37 00 00 00 44 0f b7 c0 41 83 c0 08 e8 ?? ?? ?? ?? c7 40 04 00 00 00 00 48 89" },
    { "AK_SETTRACK", 0, 0, 0, 0x1040760, "48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 20 48 8b f9 48 8b da 48 81 c1 d8 03 00 00 e8 ?? ?? ??" },
    { "AK_SETVOLUME", 0, 0, 0, 0x104a240, "48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 20 48 8b f2 48 8b f9 45 84 c0" },
    { "ORDER_GIVE", 0, 0, 0, 0x1143800, "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 48 83 ec 30 48 8b e9 48 8b f2 b9 30 00 00 00 e8" },
    { "GUOBJ_NUM", 3, 13, 4, 0x527003c, "e8 ?? ?? ?? ?? 48 8b f8 8b 40 0c 3b 05 ?? ?? ?? ?? 7d 2b 99 0f b7 d2 03 c2 8b c8" },
    { "WEAKGET", 0, 0, 0, 0x169fac0, "44 8b 41 04 45 85 c0 74 4e 8b 01 85 c0 78 48 3b" },
    { "AUD_SITE1", 1, 10, 0, 0x104ac20, "45 0f 57 c0 44 0f 29 4c 24 50 e8 ?? ?? ?? ?? 4c 8b f8 48 85 c0 74 2b 49 8d 8e" },
    { "AUD_SITE2", 1, 10, 0, 0x104a2bf, "48 8b ec 48 83 ec 70 48 8b d9 e8 ?? ?? ?? ?? 4c 8b e8 48 85 c0 0f 84 ?? ?? ??" },
    { "AUD_MUTE", 0, 0, 0, 0x104ab90, "88 54 24 10 55 41 56 48 8d 6c 24 b1 48 81 ec a8" },
    { "AUD_REFRESH", 0, 0, 0, 0x104c3f0, "48 89 5c 24 10 48 89 74 24 18 55 57 41 55 41 56 41 57 48 8d 6c 24 c9 48 81 ec 90 00 00 00 45 33" },
    { "LVL_SETVIS", 0, 0, 0, 0x2bade50, "40 53 48 83 ec 20 48 8b d9 0f b6 89 ba 00 00 00 0f b6 c1 c0 e8 04 24 01" },
    { "LVL_SITE_HIDE", 1, 11, 0, 0x1291884, "e8 ?? ?? ?? ?? 48 8b 4f 30 33 d2 e8 ?? ?? ?? ?? 48 8b 5c 24 38 c6 47 28 01 48 83" },
    { "LVL_SITE_UNLOAD", 1, 9, 0, 0x1291952, "48 8b 4f 30 33 d2 48 8b 01 ff 90 78 02 00 00 48 8b 5c 24 30 c6 47 28 01 48" },
    { "LVL_SITE_SHOW", 1, 6, 0, 0x129180f, "48 8b 4f 30 b2 01 e8 ?? ?? ?? ?? 48 8b 5c 24 30 c6 47 28 01 48 83 c4 20 5f c3" },
    { "LVL_SITE_LOAD", 1, 9, 0, 0x12918d2, "48 8b 4f 30 b2 01 48 8b 01 ff 90 78 02 00 00 48 8b 5c 24 30 c6 47 28 01 48" },
    { "TA_DROP", 0, 0, 0, 0x110b8c0, "48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 57 48 83 ec 40 48 8b 05 ?? ?? ?? ?? 48 33 c4 48 89 44 24 38 48 8d b9 98 00" },
    { "TA_CHOOSE", 0, 0, 0, 0x11137a0, "4c 8b dc 41 56 48 83 ec 70 83 b9 d0 00 00 00 00" },
    { "TA_CANDCHECK", 0, 0, 0, 0x10fb2c0, "48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 20 48 8b f1 48 8b fa 48 8b 0a 48 83 e9 80 e8 ?? ?? ?? ?? 84 c0 0f 84 ?? ?? ?? ?? 48 8b 0f 48 81 c1 88 00 00 00 e8 ?? ?? ?? ?? 84 c0 0f 84 ?? ?? ?? ??" },
    { "TA_IDENTIFIED", 0, 0, 0, 0x110ebf0, "40 53 56 41 56 41 57 48 83 ec 48 48 8b 5a 08 48" },
    { "TA_TARGETABLE", 0, 0, 0, 0x110ac70, "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 48 89 7c 24 20 41 56 48 83 ec 20 48 8b f1 4d 8b f0 48 8b ca 48 8b fa e8 ??" },
    { "PR_VISIBLE", 0, 0, 0, 0x110a580, "40 53 48 83 ec 20 80 79 28 00 48 8b d9 74 25 48" },
    { "GETPLAYERPAWN", 0, 0, 0, 0x1259750, "40 53 48 83 ec 20 41 b8 01 00 00 00 48 8d 15 ?? ?? ?? ?? 48 8d 4c 24 30 e8 ?? ?? ?? ?? 48 8b 18 e8 ?? ?? ?? ?? 48 8b d3 48 8b c8 e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 8d 88 e0 00 00 00 e8" },
    { "AUTOHIT_SITE", 1, 8, 0, 0x1171056, "40 38 6c 24 31 0f 45 d8 e8 ?? ?? ?? ?? 48 8b d0 48 8d 4c 24 38 e8 ?? ??" },
    { "CH_RDBOOL", 2, 9, 0, 0x10e3650, "4d 8b f0 4c 8b fa 48 8b e9 e8 ?? ?? ?? ?? 41 0f b6 47 01 84 c0 0f 84 ?? ??" },
    { "CH_RDOBJ", 2, 8, 0, 0x10e39a0, "48 8d 54 24 20 4c 8b e1 e8 ?? ?? ?? ?? 80 7c 24 40 00 0f 84 ?? ?? ?? ??" },
    { "CH_RDFLOAT", 0, 0, 0, 0x10e32c0, "48 8b c4 48 89 58 18 48 89 68 20 56 48 81 ec e0" },
    { "OV_PAWN", 0, 0, 0, 0x125a930, "48 81 c1 e0 00 00 00 e9 ?? ?? ?? ?? cc cc cc cc 4c 89 44 24 18 56 57 48" },
    { "OV_PAWN2", 0, 0, 0, 0x125aac0, "48 81 c1 e8 00 00 00 e9 ?? ?? ?? ?? cc cc cc cc 4c 8b dc 49 89 53 10 55" },
    { "PP_1", 1, 8, 0, 0x117b3c6, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 89 87 c8 03 00 00 48 8b cf 48" },
    { "PP_2", 1, 8, 0, 0x117b592, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 89 83 c8 03 00 00 48 85 c0 0f" },
    { "PP_3", 1, 8, 0, 0x117c6c3, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 8b bb 98 02 00 00 48 8b f0 48" },
    { "PP_4", 1, 8, 0, 0x117cb16, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 8b c8 48 8b f8 e8 ?? ?? ?? ?? 84 c0 0f 84 ?? ?? ?? ??" },
    { "PP_5", 1, 8, 0, 0x10f5446, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 8b c8 48 8b f8 e8 ?? ?? ?? ?? 84 c0 74 5b 48 8b cf e8" },
    { "PP_6", 1, 8, 0, 0x10f779c, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 89 87 70 05 00 00 48 85 c0 0f" },
    { "PP_7", 1, 11, 0, 0x10f7bf5, "e8 ?? ?? ?? ?? 48 8b c8 4c 8b f8 e8 ?? ?? ?? ?? 48 8b d0 48 8d 8e dc 00 00 00 e8" },
    { "PP_8", 1, 8, 0, 0x110f211, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 89 83 70 05 00 00 48 83 c4 20" },
    { "PP_9", 1, 8, 0, 0x11171ea, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 8d 8f 18 04 00 00 48 8b d0 e8" },
    { "PP_10", 1, 8, 0, 0x113cbdc, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 8b d0 48 8d 4c 24 40 e8 ?? ??" },
    { "PP_11", 1, 8, 0, 0x1148c3e, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 4c 8b f0 48 85 c0 0f 84 ?? ?? ?? ?? 45 33 c0 48 c7 44 24" },
    { "PP_12", 1, 8, 0, 0x11515c0, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 8b 8b f0 03 00 00 48 8b d0 48" },
    { "PP_13", 1, 8, 0, 0x11704f8, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 39 47 20 75 2f 80 bb ec 03 00" },
    { "PP_14", 1, 8, 0, 0x1183f4e, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 8b 8f b0 02 00 00 4c 8d 05 ??" },
    { "PP_15", 1, 8, 0, 0x1199ef4, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 85 c0 75 e1 48 83 c4 20 5b c3" },
    { "PP_16", 1, 9, 0, 0x11bdfd8, "74 07 e8 ?? ?? ?? ?? eb 05 e8 ?? ?? ?? ?? 41 80 7e 14 00 48 8b d8 74 1f 48" },
    { "PP_17", 1, 9, 0, 0x11cb7c6, "74 07 e8 ?? ?? ?? ?? eb 05 e8 ?? ?? ?? ?? 48 8b 8f 28 01 00 00 4c 8b f8 c6" },
    { "GP_1", 1, 9, 0, 0x111d299, "40 53 48 83 ec 20 48 8b d9 e8 ?? ?? ?? ?? 48 85 c0 74 13 e8 ?? ?? ?? ?? 48" },
    { "GP_2", 1, 10, 0, 0x111d2a3, "e8 ?? ?? ?? ?? 48 85 c0 74 13 e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? b2 07 84" },
    { "GP_3", 1, 13, 0, 0x1149c5e, "c7 45 9f 00 00 00 00 66 c7 45 a7 00 00 e8 ?? ?? ?? ?? f2 0f 10 05 ?? ?? ?? ?? 4c 8b f0" },
    { "PP2_1", 1, 8, 0, 0x112c251, "e8 ?? ?? ?? ?? 48 8b c8 e8 ?? ?? ?? ?? 48 8b d0 48 8d 4c 24 50 e8 ?? ?? ?? ?? 48 8d 4c 24 50 e8 ?? ?? ?? ?? 84 c0 0f 84" },
    { "FA_SHOOT", 0, 0, 0, 0x1205230, "48 8b c4 48 89 58 10 48 89 70 18 55 57 41 56 48 8d a8 48 ff ff ff 48 81" },
    { "FA_SHOOTAH", 0, 0, 0, 0x1205630, "4c 8b dc 55 53 49 8d ab 98 fe ff ff 48 81 ec 58 02 00 00 48 8b 05 ?? ?? ?? ?? 48 33 c4 48 89 85 00 01 00 00 49 89 73 18" },
    { "FA_AIMAT", 0, 0, 0, 0x11e1d00, "f2 0f 10 02 8b 42 08 c7 81 20 02 00 00 ff ff ff" },
    { "ABI_REMOVE", 0, 0, 0, 0x11a7090, "48 89 5c 24 08 57 48 83 ec 20 48 8b fa 48 8b d9 48 8b cf 49 8b d0 e8 ?? ?? ?? ?? 41 b1 01 48 8d 8b 28 01 00 00 45 0f b6 c1 48 8b d7" },
    { "ABI_APPLY", 0, 0, 0, 0x118cb10, "48 89 5c 24 08 57 48 83 ec 20 48 8b fa 48 8b d9 48 8b cf 49 8b d0 e8 ?? ?? ?? ?? 48 8d 8b 28 01" },
    { "ABI_CTOR", 0, 0, 0, 0x1158470, "48 89 5c 24 08 57 48 83 ec 30 33 c0 c6 01 00 48" },
    { "PZ_ROLECHECK", 0, 0, 0, 0x12b93d0, "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 48 83 ec 20 49 8b f8 48 8b d9 4d 85 c0 74 39 e8" },
    { "PZ_STARTACTION", 0, 0, 0, 0x12c0980, "48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 20 41 0f b6 f8 0f b6 f2 48 8b d9 e8 ?? ?? ?? ?? 84 c0" },
    { "DS_KILL", 0, 0, 0, 0x128e170, "44 88 4c 24 20 57 41 56 41 57 48 81 ec 90 00 00 00 4d 8b f8 48 8b fa 4c 8b f1 e8 ?? ?? ?? ?? 84 c0 75 1e" },
};

/* Ключи доски. Каждый файл игры держит свою копию ключа «/<раздел>/<имя>» (статическая переменная, собирается из
 * строк при запуске), поэтому берём ту копию, что передаёт читателю доски сам код игры: lea r8,[rip+ключ] в месте
 * вызова (образец, off — начало lea). Нет образца — запасной путь по строкам: инициализатор делает lea rdx,[L"/<раздел>"],
 * через 0x17 байт lea rdx,[L"<имя>"] и ещё через 0x18 — mov [rip+ключ], rcx (48 89 0D); копии равноценны (из тех же строк). */
typedef struct { const char *sec, *name; int id; int off; const char *pat; } KeyDef;
static const KeyDef KEYS[] = {
    { "/AI", "Has Target", R_KEY_HASTARGET, 10, "4c 89 44 24 28 e8 ?? ?? ?? ?? 4c 8d 05 ?? ?? ?? ?? 48 8b e8 48 8d 54 24 20 48" },
    { "/AI", "Actor Target", R_KEY_ACTORTARGET, 10, "e8 ?? ?? ?? ?? 0f b6 4c 24 20 4c 8d 05 ?? ?? ?? ?? c6 07 01 48 8d 54 24 48 33" },
    { "/AI", "Target Distance", R_KEY_TARGETDIST, 9, "48 39 1e 74 78 48 8b 4d 28 4c 8d 05 ?? ?? ?? ?? 48 8d 54 24 38 e8 ?? ?? ??" },
    { "/Controller", "InputLockedCounter", R_KEY_LOCKED, 12, "48 8d 8b 44 06 00 00 e8 ?? ?? ?? ?? 4c 8d 05 ?? ?? ?? ?? 48 8d 54 24 24 48 8b 48 28" },
};
typedef struct { unsigned char b[160]; unsigned char m[160]; int n; } Pat;
static unsigned char *g_res[RES_COUNT];
static int g_resCount[RES_COUNT];
static volatile LONG g_resState;               /* 0 — не начато, 1 — идёт, 2 — готово */
static unsigned char *g_text, *g_textEnd, *g_img;
static size_t g_imgSize;

static int patParse(const char *s, Pat *p) {
    p->n = 0;
    while (*s && p->n < 160) {
        while (*s == ' ') s++;
        if (!*s) break;
        if (s[0] == '?') { p->b[p->n] = 0; p->m[p->n] = 0; p->n++; s += 2; continue; }
        unsigned v = 0; sscanf(s, "%2x", &v); p->b[p->n] = (unsigned char)v; p->m[p->n] = 1; p->n++; s += 2;
    }
    return p->n;
}
static int patAt(const unsigned char *q, const Pat *p) {
    for (int i = 0; i < p->n; i++) if (p->m[i] && q[i] != p->b[i]) return 0;
    return 1;
}
static int patScore(const unsigned char *q, const Pat *p, int *fixed) {
    int s = 0, f = 0;
    for (int i = 0; i < p->n; i++) if (p->m[i]) { f++; if (q[i] == p->b[i]) s++; }
    if (fixed) *fixed = f;
    return s;
}
static void resolveText(void) {
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    g_img = base; g_imgSize = nt->OptionalHeader.SizeOfImage;
    for (int s = 0; s < nt->FileHeader.NumberOfSections; s++)
        if (!memcmp(sec[s].Name, ".text", 5)) { g_text = base + sec[s].VirtualAddress; g_textEnd = g_text + sec[s].Misc.VirtualSize; }
}
static void resolveAll(void) {
    resolveText();
    if (!g_text) return;
    static Pat pats[R_SIGS];
    for (int i = 0; i < R_SIGS; i++) patParse(SIGS[i].pat, &pats[i]);
    /* один проход: каждое место кода сверяется с образцами, у которых совпадает первый байт */
    static int bucket[256][R_SIGS], nb[256];
    for (int i = 0; i < R_SIGS; i++) if (pats[i].m[0]) { int c = pats[i].b[0]; bucket[c][nb[c]++] = i; }
    for (unsigned char *q = g_text; q + 160 < g_textEnd; q++) {
        unsigned char c = *q;
        for (int j = 0; j < nb[c]; j++) {
            int i = bucket[c][j];
            if (!patAt(q, &pats[i])) continue;
            if (++g_resCount[i] == 1) {
                const SigDef *d = &SIGS[i];
                unsigned char *a = q;
                if (d->kind == 1) a = q + d->off;
                else if (d->kind == 2) { unsigned char *c5 = q + d->off; a = c5[0] == 0xE8 ? c5 + 5 + *(int32_t *)(c5 + 1) : NULL; }
                else if (d->kind == 3) a = q + d->off + d->nx + *(int32_t *)(q + d->off);
                g_res[i] = a;
            }
        }
    }
    for (int i = 0; i < R_SIGS; i++) if (g_resCount[i] != 1) g_res[i] = NULL;   /* два совпадения — не угадываем */
    if (g_res[R_GUOBJ_NUM]) g_res[R_GUOBJ_CHUNKS] = g_res[R_GUOBJ_NUM] - 0x14;
    /* ключи: сначала по месту вызова (образец, ровно одно совпадение) */
    for (unsigned k = 0; k < sizeof KEYS / sizeof KEYS[0]; k++) {
        Pat p; patParse(KEYS[k].pat, &p);
        unsigned char *hit = NULL; int cnt = 0;
        for (unsigned char *q = g_text; q + p.n < g_textEnd && cnt < 2; q++)
            if (*q == p.b[0] && patAt(q, &p)) { hit = q; cnt++; }
        if (cnt == 1) { unsigned char *l = hit + KEYS[k].off; if (l[0] == 0x4C && l[1] == 0x8D && l[2] == 0x05) g_res[KEYS[k].id] = l + 7 + *(int32_t *)(l + 3); }
    }
    /* ключи: строки (UTF-16, с нулём на конце) и lea rdx,[rip+строка] в коде */
    for (unsigned k = 0; k < sizeof KEYS / sizeof KEYS[0]; k++) {
        wchar_t ws[64], wsec[64];
        MultiByteToWideChar(CP_UTF8, 0, KEYS[k].name, -1, ws, 64);
        MultiByteToWideChar(CP_UTF8, 0, KEYS[k].sec, -1, wsec, 64);
        size_t ln = (wcslen(ws) + 1) * 2, ls = (wcslen(wsec) + 1) * 2;
        for (unsigned char *q = g_text; q + 0x40 < g_textEnd && !g_res[KEYS[k].id]; q++) {
            if (q[0] != 0x48 || q[1] != 0x8D || q[2] != 0x15) continue;
            unsigned char *str = q + 7 + *(int32_t *)(q + 3);
            if (str < g_img || str + ln > g_img + g_imgSize || memcmp(str, ws, ln)) continue;
            unsigned char *pre = q - 0x17;
            if (pre[0] != 0x48 || pre[1] != 0x8D || pre[2] != 0x15) continue;
            unsigned char *s2 = pre + 7 + *(int32_t *)(pre + 3);
            if (s2 < g_img || s2 + ls > g_img + g_imgSize || memcmp(s2, wsec, ls)) continue;
            unsigned char *st = q + 0x18;
            if (st[0] != 0x48 || st[1] != 0x89 || st[2] != 0x0D) continue;
            g_res[KEYS[k].id] = st + 7 + *(int32_t *)(st + 3);
        }
    }
}
/* отчёт для игроков с другой сборкой: что нашлось, что нет, и места кода, похожие на образец (по ним добавим сборку) */
static void resolveReport(void) {
    FILE *f = fopen("ue4ss/Mods/LN2Couch/compat_report.txt", "w"); if (!f) return;
    unsigned char *base = g_img;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(NULL, exe, MAX_PATH);
    WIN32_FILE_ATTRIBUTE_DATA fa; LARGE_INTEGER sz = {0};
    if (GetFileAttributesExW(exe, GetFileExInfoStandard, &fa)) { sz.HighPart = fa.nFileSizeHigh; sz.LowPart = fa.nFileSizeLow; }
    int ok = 0, miss = 0;
    for (int i = 0; i < RES_COUNT; i++) if (g_res[i]) ok++; else miss++;
    fprintf(f, "LN2Couch compat report\nexe size %lld, timestamp %08lX, image %08lX\nfound %d of %d\n",
            sz.QuadPart, (unsigned long)nt->FileHeader.TimeDateStamp, (unsigned long)nt->OptionalHeader.SizeOfImage, ok, RES_COUNT);
    for (int i = 0; i < R_SIGS; i++) {
        if (g_res[i]) { fprintf(f, "ok   %-16s %X\n", SIGS[i].name, (unsigned)(g_res[i] - base)); continue; }
        fprintf(f, "MISS %-16s matches %d\n", SIGS[i].name, g_resCount[i]);
        Pat p; patParse(SIGS[i].pat, &p);
        int best[3] = {0}; unsigned char *bq[3] = {0}; int fixed = 0;
        for (unsigned char *q = g_text; q + 160 < g_textEnd; q++) {
            if (q[0] != p.b[0]) continue;
            int s = patScore(q, &p, &fixed);
            for (int j = 0; j < 3; j++) if (s > best[j]) { for (int k = 2; k > j; k--) { best[k] = best[k - 1]; bq[k] = bq[k - 1]; } best[j] = s; bq[j] = q; break; }
        }
        for (int j = 0; j < 3; j++) {
            if (!bq[j] || best[j] * 4 < fixed * 3) continue;   /* только похожие: от 3/4 байтов образца */
            fprintf(f, "     near %X score %d/%d:", (unsigned)(bq[j] - base), best[j], fixed);
            for (int k = 0; k < p.n + 16; k++) fprintf(f, " %02x", bq[j][k]);
            fprintf(f, "\n");
        }
    }
    static const char *kn[] = { "KEY_HASTARGET", "KEY_ACTORTARGET", "KEY_TARGETDIST", "KEY_LOCKED" };
    fprintf(f, "%s GUOBJ_CHUNKS\n", g_res[R_GUOBJ_CHUNKS] ? "ok  " : "MISS");
    for (int k = 0; k < 4; k++) fprintf(f, "%s %s\n", g_res[R_KEY_HASTARGET + k] ? "ok  " : "MISS", kn[k]);
    fclose(f);
}
/* адрес по имени; первое обращение ищет всё (≈0,1–0,5 с), остальные ждут готовности */
static unsigned char *RA(int id) {
    if (g_resState != 2) {
        if (InterlockedCompareExchange(&g_resState, 1, 0) == 0) {
            resolveAll();
            int miss = 0; for (int i = 0; i < RES_COUNT; i++) if (!g_res[i]) miss++;
            if (miss) resolveReport();
            InterlockedExchange(&g_resState, 2);
        } else while (g_resState != 2) Sleep(1);
    }
    return g_res[id];
}
/* «совместимость»: native/compat_out.txt — «N/M имена_ненайденного»; при пропусках рядом лежит compat_report.txt */
__declspec(dllexport) int ln2_compat(void *L) {
    (void)L;
    RA(0);
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/compat_out.txt", "w");
    if (!out) return 0;
    int ok = 0; for (int i = 0; i < RES_COUNT; i++) if (g_res[i]) ok++;
    fprintf(out, "%d/%d", ok, RES_COUNT);
    static const char *kn[] = { "GUOBJ_CHUNKS", "KEY_HASTARGET", "KEY_ACTORTARGET", "KEY_TARGETDIST", "KEY_LOCKED" };
    for (int i = 0; i < RES_COUNT; i++) if (!g_res[i]) fprintf(out, " %s", i < R_SIGS ? SIGS[i].name : kn[i - R_SIGS]);
    fprintf(out, "\n");
    fclose(out);
    return 0;
}
static int rmemcmp(const void *a, const void *b, size_t n) { return !a || memcmp(a, b, n); }


/* ======================================================================= common */

/* memory is committed, without PAGE_NOACCESS / PAGE_GUARD, and [p, p+n) lies inside the region */
/* Cache of readable regions: VirtualQuery is a system call, and the "who is the player" check reads memory
   hundreds of times per call. The cache is reset every 8192 checks (memory can be freed). */
#define RCACHE 32
static struct { uintptr_t lo, hi; } g_rc[RCACHE]; static int g_nrc = 0, g_rcNext = 0; static unsigned g_rcUses = 0;
static int readable(const void *p, size_t n)
{
    MEMORY_BASIC_INFORMATION mi;
    uintptr_t a = (uintptr_t)p;
    if (!p || a < 0x10000 || a + n < a) return 0;
    if (++g_rcUses >= 1024) { g_rcUses = 0; g_nrc = 0; }
    for (int i = 0; i < g_nrc; i++) if (a >= g_rc[i].lo && a + n <= g_rc[i].hi) return 1;
    if (!VirtualQuery(p, &mi, sizeof mi)) return 0;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    uintptr_t lo = (uintptr_t)mi.BaseAddress, hi = lo + mi.RegionSize;
    int k = g_nrc < RCACHE ? g_nrc++ : (g_rcNext++ % RCACHE);
    g_rc[k].lo = lo; g_rc[k].hi = hi;
    return hi >= a + n;
}
static void *rdp(const void *base, int off)
{
    const char *a = (const char *)base + off;
    return readable(a, 8) ? *(void *const *)a : NULL;
}

/* ======================================================================= ln2_who */
/*
 * Replaces UFunction::Func of OverseerBlueprintLibrary.GetHeliosPlayerPawn with its own shim. It is installed
 * when the mod loads, before the UE4SS hooks — UE4SS then wraps it as the "original", so the answers of
 * the Lua hooks (the hatch for two etc.) take priority. The shim calls the real function, looks at whose
 * script is asking (FFrame::Object), and if it is a thing in the world near the heroes — answers with
 * whichever hero (Mono or the clone) is nearer to it. Components/parts of the heroes themselves get their
 * own hero. Everything else (managers, the level script) — as in the game (Mono).
 * GetHeliosPlaypalPawn gets the same shim but only for the log (the answer is not changed).
 * Settings — native/who_req.txt (key=value lines).
 */
typedef void (*NativeFn)(void *ctx, unsigned char *stack, void *result);

#define OFF_CLASS 0x10
#define OFF_NAME  0x18
#define OFF_OUTER 0x20
#define OFF_SUPER 0x40
#define OFF_FUNC  0xD8
#define FRAME_NODE   0x10
#define FRAME_OBJECT 0x18
#define FRAME_PREV   0x70   /* FFrame::PreviousFrame (UE4.26: after FlowStack TArray<uint32, TInlineAllocator<8>>) */

static NativeFn g_prev = 0, g_prevPP = 0;
static void **g_slot = 0, **g_slotPP = 0;
static volatile int g_on = 0, g_block = 0, g_ownerRule = 1;
static void *g_six = 0;
/* "pins" from the mod: a specific thing (hatch, drawer, item in the clone's hands) gets a fixed answer —
   flags: 1 player = clone, 2 partner = clone, 4 player = Mono, 8 partner = nobody (v0.9.85: a level scene made for the AI Six
   asks for the partner while the player-2 Six is far away — the scene sees no partner and skips her part). Only it, not the whole game */
#define PIN_MAX 32
static struct { void *a; int f; } g_pin[PIN_MAX]; static int g_npin = 0;
static int pinFlags(void *actor) { if (!actor) return 0; for (int i = 0; i < g_npin; i++) if (g_pin[i].a == actor) return g_pin[i].f; return 0; }
static void *g_mono = 0, *g_clone = 0, *g_monoCls = 0, *g_cloneCls = 0;
/* v0.9.306: герой, который сейчас берётся за часть пазла (на время Puzzle_RoleCheck, см. ln2_pzact) */
static void *volatile g_actPiece = 0, *volatile g_actPawn = 0;
/* v8.30: things for two (the hatch PP_DoublePushHatch etc.) ask both "player" and "partner". When the game itself
   answers "partner" with the hero of player 2 (Six-player mode: the real Six), such a thing must get "player" = Mono —
   otherwise both roles are Six and Mono's push is not read. Only pointers are compared (never dereferenced) */
#define DUO_MAX 32
static void *g_duo[DUO_MAX]; static int g_nduo = 0, g_duoPos = 0;
static void *g_duoCls = 0;
/* v8.38: a level script (excluded: "as in the game" — Mono) while an enemy hunts near the heroes (chase scripted by the
   level, e.g. the hunter's shooting in HuntingGrounds: CheckPlayerCloseKillDistance, aim offset — all GetHeliosPlayerPawn)
   gets the hero nearer to that enemy (hysteresis 150 cm). The enemy is chosen by Lua; alive is checked by GUObjectArray */
/* v0.9.307: враг — «игрок» тот герой, на кого нацелен его собственный анализатор целей (TargetAnalyzer +0x98 → запись,
   +0x80 — индекс объекта цели). Доктор ставил хвату (GrabActorComponent.mTarget) ближнего на миг вопроса героя, а гнался
   за другим: руки проходили сквозь Моно */
#define ET_MAX 32
static struct { void *pawn, *ta, *grab; int taIdx, grabIdx; } g_et[ET_MAX]; static int g_net = 0;
/* v0.9.308: и прежде анализатора — цель хвата (GrabActorComponent.mTarget +0x158): анимационный BP Доктора наводит руки
   (IK) на GetHeliosPlayerPawn, а хват срабатывает только на mTarget. Руки шли к Шестой, хват ждал Моно */
static void *g_lvlEnemy = 0, *g_lsaCls = 0; static int g_lvlEnemyIdx = -1; static void *g_lvlLast = 0;   /* v8.32: only parts of puzzles (APuzzlePieceActor) — enemies ask "partner" too */
static int duoHas(void *a) { if (!a) return 0; for (int i = 0; i < g_nduo; i++) if (g_duo[i] == a) return 1; return 0; }
static void duoAdd(void *a) { if (!a || duoHas(a)) return; g_duo[g_duoPos] = a; g_duoPos = (g_duoPos + 1) % DUO_MAX; if (g_nduo < DUO_MAX) g_nduo++; }
static int g_monoIdx = -1, g_cloneIdx = -1;
static unsigned char *g_uoa = 0; static int g_uoaOk = 0;   /* GUObjectArray (moved up: heroOk uses it) */   /* index in GUObjectArray, taken while the hero is alive */
static void *cActor = 0, *cComp = 0, *cScene = 0;
static void *cExcl[16]; static int nExcl = 0;
/* v0.9.236: an AI controller asks "who is the player" (SpawnAction of the hospital hand: GetHeliosPlayerPawn, distance to it
   ≤ radius ends the spawn loop) — its place is its pawn's place. Player controllers stay excluded (as in the game: Mono) */
static void *g_ctlCls = 0, *g_pcCls = 0; static int g_ctlPawnOff = -1; static long long st_ctl = 0;
static int offRoot = -1, offRel = -1, offOwner = -1, offAttach = -1;
static double g_radius = 3000.0;
static long long st_calls = 0, st_mono = 0, st_clone = 0, st_keep = 0, st_noloc = 0, st_excl = 0, st_far = 0, st_own = 0, st_noactor = 0;
static void *st_lastCaller = 0, *st_lastCloneCaller = 0;
static long long st_viaFrame = 0;
static void *cFuncCls = 0;   /* UFunction class — to check frames */

/* FName::ToString(this, FString&) — its address is taken by Lua from UE4SS.log ("Found FName::ToString") */
typedef void (*FNameToStringFn)(const void *name, void *outFString);
static FNameToStringFn g_toStr = 0;

/* ---- log of who asks ---- */
enum { R_OFF, R_KEEP, R_NOCALLER, R_NOACTOR, R_OWNCLONE, R_OWNMONO, R_EXCL, R_NOLOC_ACT, R_NOLOC_HERO, R_FAR,
       R_NEARMONO, R_NEARCLONE, R_PLAYPAL, R_SIX, R_PIN, R_DUO, R_LVLENEMY, R_ENEMYTGT, R_ENEMYGRAB, R_COUNT };
static const char *R_NAMES[R_COUNT] = { "выкл", "уже решено", "нет вызывающего", "не вещь в мире", "часть клона",
    "часть Моно", "исключение", "нет места вещи", "нет места героев", "далеко", "ближе Моно", "ближе клон", "напарник?", "сама Шестая", "привязан моду", "вещь на двоих", "сценарий уровня: ближе к врагу", "цель врага", "цель хвата врага" };
typedef struct {
    int fn;                   /* 0 player, 1 playpal */
    int reason;
    char res;                 /* M mono, C clone, O other, 0 none */
    void *callerCls, *actorCls;
    uint64_t callerName, actorName; /* FName of the last caller/actor (8 bytes) */
    long long count, dumped;
    double dm, dc;            /* distances at the last time */
    int depth;                /* how many frames up the caller was found (0 — right away) */
    uint64_t nodeName;        /* function of the asking frame */
    uint64_t prevName, prevClsName; /* object of the previous frame (when the caller was not found) */
    uint64_t callerClsName, actorClsName; /* class names — read AT RECORD TIME: a class can be unloaded together with a part of the level */
} SpyE;
#define SPY_MAX 512
static SpyE g_spy[SPY_MAX]; static int g_nSpy = 0; static long long g_spyLost = 0;
static volatile int g_spyOn = 1;

static uint64_t nameOf(const void *obj) { const char *a = (const char *)obj + OFF_NAME; return readable(a, 8) ? *(const uint64_t *)a : 0; }

static unsigned char *g_curStack = 0; static int g_curDepth = 0;
static void spy(int fn, int reason, void *res, void *caller, void *actor, double dm, double dc)
{
    if (!g_spyOn) return;
    char r = !res ? '0' : res == g_mono ? 'M' : res == g_clone ? 'C' : 'O';
    void *cc = caller ? rdp(caller, OFF_CLASS) : 0;
    void *ac = actor ? rdp(actor, OFF_CLASS) : 0;
    SpyE *e = 0;
    for (int i = 0; i < g_nSpy; i++) {
        SpyE *x = &g_spy[i];
        if (x->fn == fn && x->reason == reason && x->res == r && x->callerCls == cc && x->actorCls == ac) { e = x; break; }
    }
    if (!e) {
        if (g_nSpy >= SPY_MAX) { g_spyLost++; return; }
        e = &g_spy[g_nSpy++]; memset(e, 0, sizeof *e);
        e->fn = fn; e->reason = reason; e->res = r; e->callerCls = cc; e->actorCls = ac;
    }
    e->count++;
    e->callerName = caller ? nameOf(caller) : 0;
    e->actorName = actor ? nameOf(actor) : 0;
    e->callerClsName = cc ? nameOf(cc) : 0;
    e->actorClsName = ac ? nameOf(ac) : 0;
    e->dm = dm; e->dc = dc;
    e->depth = g_curDepth;
    e->nodeName = 0; e->prevName = 0; e->prevClsName = 0;
    if (g_curStack) {
        void *node = rdp(g_curStack, FRAME_NODE); if (node) e->nodeName = nameOf(node);
        if (reason == R_NOACTOR || reason == R_NOCALLER) {
            void *pf = rdp(g_curStack, FRAME_PREV);
            void *po = pf ? rdp(pf, FRAME_OBJECT) : 0;
            if (po) { e->prevName = nameOf(po); void *pc = rdp(po, OFF_CLASS); if (pc) e->prevClsName = nameOf(pc); }
        }
    }
}

/* name → UTF-8 (cache by ComparisonIndex) */
#define NCACHE 4096
static struct { uint32_t idx; char s[96]; } g_nc[NCACHE]; static int g_nnc = 0;
static const char *nameStr(uint64_t fname, char *buf, size_t bufn)
{
    uint32_t idx = (uint32_t)fname, num = (uint32_t)(fname >> 32);
    if (!fname) { snprintf(buf, bufn, "-"); return buf; }
    const char *base = 0;
    for (int i = 0; i < g_nnc; i++) if (g_nc[i].idx == idx) { base = g_nc[i].s; break; }
    if (!base) {
        static char tmp[96];
        if (!g_toStr || (idx >> 16) >= 8192) { snprintf(tmp, sizeof tmp, "#%u", idx); base = tmp; }
        else {
            uint64_t only = idx;                      /* without the number — the base name */
            struct { wchar_t *data; int num, max; } fs = { 0, 0, 0 };
            g_toStr(&only, &fs);
            if (fs.data && fs.num > 0 && readable(fs.data, (size_t)fs.num * 2)) {
                int n = WideCharToMultiByte(CP_UTF8, 0, fs.data, -1, tmp, sizeof tmp - 1, 0, 0);
                if (n <= 0) snprintf(tmp, sizeof tmp, "#%u", idx); else tmp[sizeof tmp - 1] = 0;
            } else snprintf(tmp, sizeof tmp, "#%u", idx);
            /* the FString memory belongs to the game's allocator — leave it (once per name) */
            if (g_nnc < NCACHE) { g_nc[g_nnc].idx = idx; strncpy(g_nc[g_nnc].s, tmp, 95); g_nc[g_nnc].s[95] = 0; base = g_nc[g_nnc++].s; }
            else base = tmp;
        }
    }
    if (num) snprintf(buf, bufn, "%s_%u", base, num - 1); else snprintf(buf, bufn, "%s", base);
    return buf;
}

static int isA(void *obj, void *cls)
{
    if (!obj || !cls) return 0;
    void *c = rdp(obj, OFF_CLASS);
    for (int i = 0; c && i < 40; i++) { if (c == cls) return 1; c = rdp(c, OFF_SUPER); }
    return 0;
}
/* v6.80: a hero pointer from Lua may outlive the hero (death, level restart) — its memory can be freed while the
   page-region cache of readable() still says "committed" (fatal 01:54:14, decide+0xF6 reading hero+0x10).
   When the object list is known, the hero is checked there first (the list itself is always valid memory) */
static int uoAlive(void *obj, int idx);
static int heroOk(void *p, void *cls)
{
    if (!p) return 0;
    if (g_uoaOk) {
        int idx = p == g_mono ? g_monoIdx : (p == g_clone ? g_cloneIdx : -1);
        if (idx < 0 || !uoAlive(p, idx)) return 0;
    }
    return readable(p, 0x40) && rdp(p, OFF_CLASS) == cls;
}
/* the actor's world location: root → (up the attachments) → RelativeLocation */
static int actorLoc(void *actor, float out[3])
{
    if (offRoot < 0 || offRel < 0) return 0;
    void *sc = rdp(actor, offRoot);
    for (int i = 0; sc && offAttach >= 0 && i < 8; i++) { void *par = rdp(sc, offAttach); if (!par) break; sc = par; }
    if (!sc) return 0;
    const unsigned char *a = (const unsigned char *)sc + offRel;
    if (!readable(a, 12)) return 0;
    memcpy(out, a, 12);
    if (out[0] != out[0] || fabsf(out[0]) > 1e7f) return 0;
    return 1;
}
static double dist3(const float a[3], const float b[3]) { double x = a[0]-b[0], y = a[1]-b[1], z = (a[2]-b[2]) * 2.0; return sqrt(x*x + y*y + z*z); }

/* up to the actor: the actor itself / the component's owner / outer objects (animation → mesh → actor) */
static void *callerActor(void *caller)
{
    void *o = caller;
    for (int i = 0; o && i < 8; i++) {
        if (isA(o, cActor)) return o;
        if (offOwner >= 0 && isA(o, cComp)) { void *own = rdp(o, offOwner); if (own && isA(own, cActor)) return own; }
        o = rdp(o, OFF_OUTER);
    }
    return 0;
}

/* is this a frame of the virtual machine: Node is a UFunction, Object is readable */
static int frameOk(const void *f)
{
    if (!f || !readable(f, FRAME_PREV + 8)) return 0;
    void *node = rdp(f, FRAME_NODE);
    if (!node || (cFuncCls && !isA(node, cFuncCls))) return 0;
    return rdp(f, FRAME_OBJECT) != 0;
}
/* the asker: the frame's object, and if it is not a thing in the world (the library itself, a manager) —
   go up the previous frames to the first one whose object is a thing in the world */
static void *findCaller(unsigned char *stack, void **actorOut)
{
    void *first = rdp(stack, FRAME_OBJECT);
    *actorOut = first ? callerActor(first) : 0;
    g_curDepth = 0;
    if (*actorOut) return first;
    const unsigned char *f = stack;
    for (int d = 1; d <= 6; d++) {
        f = (const unsigned char *)rdp(f, FRAME_PREV);
        if (!frameOk(f)) break;
        void *o = rdp(f, FRAME_OBJECT);
        void *a = callerActor(o);
        if (a) { *actorOut = a; g_curDepth = d; st_viaFrame++; return o; }
    }
    return first;
}

/* cameras, cutscenes and the like always follow Mono: the class (or its parent) has Camera / Sequence / Director /
   Cinematic in its name. The result is cached by class pointer */
static struct { void *cls; int ex; } g_cx[256]; static int g_ncx = 0;
static int nameHas(uint64_t fname, const char *const *subs)
{
    char b[128]; nameStr(fname, b, sizeof b);
    for (int i = 0; subs[i]; i++) if (strstr(b, subs[i])) return 1;
    return 0;
}
static int classExcluded(void *actor)
{
    static const char *const subs[] = { "Camera", "Sequence", "Director", "Cinematic", 0 };
    void *cls = rdp(actor, OFF_CLASS);
    if (!cls) return 0;
    for (int i = 0; i < g_ncx; i++) if (g_cx[i].cls == cls) return g_cx[i].ex;
    if (!g_toStr) return 0;                         /* without names we cannot tell — do not exclude */
    int ex = 0; void *c = cls;
    for (int i = 0; c && i < 20 && !ex; i++) { ex = nameHas(nameOf(c), subs); c = rdp(c, OFF_SUPER); }
    if (g_ncx < 256) { g_cx[g_ncx].cls = cls; g_cx[g_ncx].ex = ex; g_ncx++; }
    return ex;
}

/* the "who is the player" decision for all hooked functions: fn 0 GetHeliosPlayerPawn, 2 GameplayStatics.GetPlayerPawn,
   3 GameplayStatics.GetPlayerCharacter. The answer changes only if the game answered Mono */
/* v0.9.384: BP_DeathVolume kills the hero who touched it, then broadcasts OnPlayerDeath WITHOUT saying who; the level script asks
   "the player" and acts on him (LVL_2_190: attaches him to the teacher's mouth). The script told "the player is dead" gets the
   hero who died — from that event until the heroes are respawned (timelines and latent steps keep asking).
   g_victim — the hero of the current DeathSystem.Kill (Lua pre-hook, before the broadcast); "victim=0" on RespawnPlayer */
static void *g_victim = 0; static long long st_victim = 0;
#define VM_MAX 8
static struct { void *lsa, *who; } g_vm[VM_MAX]; static int g_nvm = 0;
static void *victimFor(void *actor, const unsigned char *stack)
{
    if (!g_lsaCls || (!g_victim && !g_nvm) || !isA(actor, g_lsaCls)) return 0;
    int k = -1;
    for (int i = 0; i < g_nvm; i++) if (g_vm[i].lsa == actor) { k = i; break; }
    if (g_victim && g_toStr) {
        static const char *const ev[] = { "OnPlayerDeath", 0 };
        const unsigned char *f = stack;
        for (int d = 0; d < 5 && frameOk(f); d++) {
            if (nameHas(nameOf(rdp(f, FRAME_NODE)), ev)) {
                if (k < 0 && g_nvm < VM_MAX) { k = g_nvm++; g_vm[k].lsa = actor; }
                if (k >= 0) g_vm[k].who = g_victim;
                break;
            }
            f = (const unsigned char *)rdp(f, FRAME_PREV);
        }
    }
    if (k < 0) return 0;
    void *w = g_vm[k].who;
    return (w == g_mono || w == g_clone) ? w : 0;
}
static void decide(int fn, unsigned char *stack, void *result)
{
    st_calls++;
    if (!result) return;
    g_curStack = stack; g_curDepth = 0;
    void *cur = *(void **)result;
    void *actor = 0, *caller = 0;
    if (!g_on) return;   /* cooperative is off (menu, level load) — touch nothing */
    if (!heroOk(g_mono, g_monoCls) || !heroOk(g_clone, g_cloneCls)) {
        caller = rdp(stack, FRAME_OBJECT); spy(fn, R_OFF, cur, caller, 0, -1, -1); return;
    }
    caller = findCaller(stack, &actor);
    if (actor && g_ctlCls && g_ctlPawnOff > 0 && isA(actor, g_ctlCls) && !(g_pcCls && isA(actor, g_pcCls))) {
        void *pw = rdp(actor, g_ctlPawnOff);
        if (pw && readable(pw, 0x30)) { actor = pw; st_ctl++; }
    }
    if (actor) {
        void *dead = victimFor(actor, stack);
        if (dead) { *(void **)result = dead; st_victim++; spy(fn, R_PIN, dead, caller, actor, -1, -1); return; }
    }
    /* v0.9.306: предмет спрашивает «кто игрок», пока герой берётся за него (игра решает роль в Puzzle_RoleCheck и тут же
       сообщает предмету начало действия) — игрок тот, кто взялся. Иначе блок предохранителей отдавал анимацию вставки
       «дальнему» герою (Шестой), а лампа оставалась у Моно */
    if (actor && g_actPiece && actor == g_actPiece) {
        void *who = (g_actPawn == g_mono || g_actPawn == g_clone) ? g_actPawn : 0;
        if (!who) {   /* герой не передан (вставка в гнездо и др.) — тот, кто у предмета: ближний */
            float la[3], lm[3], lc[3];
            if (actorLoc(actor, la) && actorLoc(g_mono, lm) && actorLoc(g_clone, lc)) who = dist3(la, lc) + 1.0 < dist3(la, lm) ? g_clone : g_mono;
        }
        if (who) { *(void **)result = who; spy(fn, R_PIN, who, caller, actor, -1, -1); return; }
    }
    if (g_npin && actor) {
        int pf = pinFlags(actor);
        if (pf & 16) { *(void **)result = 0; spy(fn, R_PIN, 0, caller, actor, -1, -1); return; }   /* v0.9.183: player = nobody (a scene thing waits) */
        if (pf & 1) { *(void **)result = g_clone; spy(fn, R_PIN, g_clone, caller, actor, -1, -1); return; }
        if (pf & 4) { *(void **)result = g_mono; spy(fn, R_PIN, g_mono, caller, actor, -1, -1); return; }
    }
    if (g_block) { spy(fn, R_OFF, cur, caller, actor, -1, -1); return; }
    if (cur != g_mono) { st_keep++; spy(fn, R_KEEP, cur, caller, actor, -1, -1); return; }   /* someone already decided otherwise — leave it */
    if (!caller) { spy(fn, R_NOCALLER, cur, 0, 0, -1, -1); return; }
    st_lastCaller = caller;
    if (!actor) { st_noactor++; spy(fn, R_NOACTOR, cur, caller, 0, -1, -1); return; }
    if (actor == g_clone) {
        if (g_ownerRule) { *(void **)result = g_clone; st_own++; st_clone++; st_lastCloneCaller = caller; }
        spy(fn, R_OWNCLONE, *(void **)result, caller, actor, -1, -1); return;
    }
    if (actor == g_mono) { st_own++; st_mono++; spy(fn, R_OWNMONO, cur, caller, actor, -1, -1); return; }
    if (g_six && actor == g_six) { spy(fn, R_SIX, cur, caller, actor, -1, -1); return; }   /* the real Six (offstage) — as in the game */
    if (duoHas(actor)) { spy(fn, R_DUO, cur, caller, actor, -1, -1); return; }   /* v8.30: a thing for two — "player" stays Mono */
    for (int i = 0; i < g_net; i++) {
        if (g_et[i].pawn != actor) continue;
        if (!g_uoaOk) break;
        if (g_et[i].grab && uoAlive(g_et[i].grab, g_et[i].grabIdx)) {
            void *gt = rdp(g_et[i].grab, 0x158);
            if (gt && (gt == g_mono || gt == g_clone)) {
                *(void **)result = gt;
                if (gt == g_clone) { st_clone++; st_lastCloneCaller = caller; } else st_mono++;
                spy(fn, R_ENEMYGRAB, gt, caller, actor, -1, -1); return;
            }
        }
        if (!uoAlive(g_et[i].ta, g_et[i].taIdx)) break;
        void *rec = rdp(g_et[i].ta, 0x98);
        if (!rec || !readable((char *)rec + 0x80, 4)) break;
        int ti = *(int *)((char *)rec + 0x80);
        void *who = ti == g_cloneIdx ? g_clone : (ti == g_monoIdx ? g_mono : 0);
        if (!who) break;   /* цель не герой или нет цели — общее правило ниже */
        *(void **)result = who;
        if (who == g_clone) { st_clone++; st_lastCloneCaller = caller; } else st_mono++;
        spy(fn, R_ENEMYTGT, who, caller, actor, -1, -1); return;
    }
    if (g_lvlEnemy && g_lsaCls && isA(actor, g_lsaCls) && g_uoaOk && uoAlive(g_lvlEnemy, g_lvlEnemyIdx)) {
        float le[3], lm2[3], lc2[3];
        if (actorLoc(g_lvlEnemy, le) && actorLoc(g_mono, lm2) && actorLoc(g_clone, lc2)) {
            double em = dist3(le, lm2), ec = dist3(le, lc2);
            void *pick = g_lvlLast == g_clone ? (em + 150.0 < ec ? g_mono : g_clone) : (ec + 150.0 < em ? g_clone : g_mono);
            g_lvlLast = pick; *(void **)result = pick;
            if (pick == g_clone) { st_clone++; st_lastCloneCaller = caller; } else st_mono++;
            spy(fn, R_LVLENEMY, pick, caller, actor, em, ec); return;
        }
    }
    for (int i = 0; i < nExcl; i++) if (isA(actor, cExcl[i])) { st_excl++; spy(fn, R_EXCL, cur, caller, actor, -1, -1); return; }
    if (classExcluded(actor)) { st_excl++; spy(fn, R_EXCL, cur, caller, actor, -1, -1); return; }
    float la[3], lm[3], lc[3];
    if (!actorLoc(actor, la)) { st_noloc++; spy(fn, R_NOLOC_ACT, cur, caller, actor, -1, -1); return; }
    if (!actorLoc(g_mono, lm) || !actorLoc(g_clone, lc)) { st_noloc++; spy(fn, R_NOLOC_HERO, cur, caller, actor, -1, -1); return; }
    double dm = dist3(la, lm), dc = dist3(la, lc);
    if (dm > g_radius && dc > g_radius) { st_far++; spy(fn, R_FAR, cur, caller, actor, dm, dc); return; }
    if (dc + 1.0 < dm) { *(void **)result = g_clone; st_clone++; st_lastCloneCaller = caller; spy(fn, R_NEARCLONE, g_clone, caller, actor, dm, dc); }
    else { st_mono++; spy(fn, R_NEARMONO, cur, caller, actor, dm, dc); }
}

static void thunk(void *ctx, unsigned char *stack, void *result) { g_prev(ctx, stack, result); decide(0, stack, result); }
static NativeFn g_prevGP = 0, g_prevGC = 0;
static void **g_slotGP = 0, **g_slotGC = 0;
static void thunkGP(void *ctx, unsigned char *stack, void *result) { g_prevGP(ctx, stack, result); decide(2, stack, result); }
static void thunkGC(void *ctx, unsigned char *stack, void *result) { g_prevGC(ctx, stack, result); decide(3, stack, result); }

/* GetHeliosPlaypalPawn — log only */
static void thunkPP(void *ctx, unsigned char *stack, void *result)
{
    g_prevPP(ctx, stack, result);
    if (!result || !g_on) return;
    g_curStack = stack; g_curDepth = 0;
    void *actor = 0;
    void *caller = findCaller(stack, &actor);
    if (g_npin && actor && (pinFlags(actor) & 8)) { *(void **)result = 0; spy(1, R_PIN, 0, caller, actor, -1, -1); return; }
    if (g_npin && actor && (pinFlags(actor) & 2) && heroOk(g_clone, g_cloneCls)) { *(void **)result = g_clone; spy(1, R_PIN, g_clone, caller, actor, -1, -1); return; }
    if (actor && g_duoCls && *(void **)result == g_clone && g_clone && actor != g_clone && actor != g_mono && isA(actor, g_duoCls)) duoAdd(actor);   /* v8.30/8.32 */
    spy(1, R_PLAYPAL, *(void **)result, caller, actor, -1, -1);
}


/* v0.9.171: GetPawnType for kill traps. Traps that kill by pawn type (bucket, swinging lamp, falling shelf, deep water/mud,
   room loop, hypnotize TV — list from the pak: GetPawnType + Kill/Damage in the same blueprint) skip the partner type.
   While Six is player 2 (g_clone, set by Lua), such a trap asking her type gets the boy type (Mono's) — the trap's own
   rule then kills her like Mono. Everything else (doors, things for two, hatches) keeps her real type. Substrings of the
   trap class names come from Lua (ptkill=...), cached by class pointer */
static NativeFn g_prevPT = 0; static void **g_slotPT = 0;
static volatile int g_ptOn = 0; static int g_ptBoy = 1;
static char g_ptSub[12][48]; static int g_nPtSub = 0;
static struct { void *cls; int k; } g_ptc[128]; static int g_nptc = 0;
static long long st_pt = 0, st_ptKill = 0;
static int ptKillCls(void *actor)
{
    void *cls = rdp(actor, OFF_CLASS);
    if (!cls || !g_toStr || !g_nPtSub) return 0;
    for (int i = 0; i < g_nptc; i++) if (g_ptc[i].cls == cls) return g_ptc[i].k;
    int k = 0; void *c = cls; char b[128];
    for (int d = 0; c && d < 12 && !k; d++) {
        nameStr(nameOf(c), b, sizeof b);
        for (int i = 0; i < g_nPtSub && !k; i++) if (strstr(b, g_ptSub[i])) k = 1;
        c = rdp(c, OFF_SUPER);
    }
    if (g_nptc < 128) { g_ptc[g_nptc].cls = cls; g_ptc[g_nptc].k = k; g_nptc++; }
    return k;
}
static void thunkPT(void *ctx, unsigned char *stack, void *result)
{
    g_prevPT(ctx, stack, result);
    if (!result || !g_ptOn || !g_clone || ctx != g_clone) return;
    st_pt++;
    void *actor = 0;
    findCaller(stack, &actor);
    if (actor && actor != g_clone && ptKillCls(actor)) { *(unsigned char *)result = (unsigned char)g_ptBoy; st_ptKill++; }
}

/* v0.9.207: ControlledPawn.MatchesPawnTypeMask (exe impl 0x116DE30) reads the type byte straight from pawn+0x508 → +0xC0,
   bypassing GetPawnType — the bully's MeleeAttackComponent "Check For Pawn In Trigger" uses it, so its swing passed through
   Six. For the same caller list (ptkill) the type byte is swapped to g_ptBoy only for the duration of the call */
static NativeFn g_prevMT = 0; static void **g_slotMT = 0;
static long long st_mt = 0, st_mtKill = 0;
static void thunkMT(void *ctx, unsigned char *stack, void *result)
{
    unsigned char *pp = 0; unsigned char old = 0; int sw = 0;
    if (g_ptOn && g_clone && ctx == g_clone) {
        st_mt++;
        void *actor = 0;
        void *obj = findCaller(stack, &actor);   /* obj — the asking object itself (a component: MeleeAttackComponent_C) */
        if (actor != g_clone && ((obj && ptKillCls(obj)) || (actor && ptKillCls(actor)))) {
            pp = (unsigned char *)rdp(ctx, 0x508);
            if (pp && readable(pp + 0xC0, 1)) { old = pp[0xC0]; pp[0xC0] = (unsigned char)g_ptBoy; sw = 1; st_mtKill++; }
        }
    }
    g_prevMT(ctx, stack, result);
    if (sw) pp[0xC0] = old;
}

/* v0.9.216: Actor.K2_DestroyActor — the vent scene (LVL_2_205 "Six Despawn") deletes Six after SixEnterVent; the user
   wants player 2 to keep her. While Lua sets keepsix=1 (only around that transition), a destroy of Six-player-2
   (g_clone) is skipped: the exec function has no parameters, so skipping it = P_FINISH only (Stack.Code += !!Code,
   FFrame::Code at +0x20) */
static NativeFn g_prevDA = 0; static void **g_slotDA = 0;
static int g_keepSix = 0; static long long st_da = 0, st_daSkip = 0;
static void thunkDA(void *ctx, unsigned char *stack, void *result)
{
    if (g_keepSix && g_clone && ctx == g_clone) {
        st_daSkip++;
        if (stack && readable(stack + 0x20, 8)) { unsigned char **code = (unsigned char **)(stack + 0x20); if (*code) (*code)++; }
        return;
    }
    if (g_clone && ctx == g_clone) st_da++;
    g_prevDA(ctx, stack, result);
}

/* v0.9.381: ACameraManager.AddCameraZoom / AddCameraZoomAfterDelay — a script zone adds a zoom when a hero comes in, keeps the
   returned number in ONE variable and clears it by that number when the hero leaves (LVL_2_130 PawnTriggerVolume12_2). Written
   for one player: the second hero comes in while the first is inside — the same place in the script adds again, the number is
   overwritten, and the first zoom can never be cleared (01.01.2027: 9 zooms of 0.2 in the channel, nobody in the zone, camera at
   the 0.5 limit). The caller's frame says exactly which place asks: FFrame::Object + Code. The same place asks again while its
   previous zoom still stands — that number is lost: it is queued, Lua clears it with the same time and easing as the new one
   (sum of the two stays constant, the picture does not move).
   Manager: 3 zoom channels (+0x2970, stride 0xB0: next id; +8 entries TArray). Entry 0x24: weak instigator 8, target @8,
   current @C, from @10, start time @14, duration @18, easing @1C, id @20 */
static NativeFn g_prevAZ = 0, g_prevAD = 0; static void **g_slotAZ = 0, **g_slotAD = 0;
#define ZS_MAX 64
static struct { void *mgr, *obj, *code; int id; } g_zs[ZS_MAX]; static int g_nzs = 0, g_zsPos = 0;
#define ZL_MAX 32
static struct { void *mgr; int id, ease; float dur; } g_zl[ZL_MAX]; static int g_nzl = 0;
static long long st_az = 0, st_azLost = 0;
static unsigned char *zoomEntry(void *mgr, int id)
{
    for (int c = 0; c < 3; c++) {
        unsigned char *ch = (unsigned char *)mgr + 0x2970 + c * 0xB0;
        if (!readable(ch, 0x18)) return 0;
        unsigned char *a = *(unsigned char **)(ch + 8); int n = *(int *)(ch + 0x10);
        if (!a || n <= 0 || n > 256 || !readable(a, (size_t)n * 0x24)) continue;
        for (int i = 0; i < n; i++) if (*(int *)(a + i * 0x24 + 0x20) == id) return a + i * 0x24;
    }
    return 0;
}
static void zoomAdded(void *mgr, void *obj, void *code, void *result)
{
    if (!mgr || !obj || !code || !result) return;
    int id = *(int *)result, k = -1;
    st_az++;
    for (int i = 0; i < g_nzs; i++) if (g_zs[i].mgr == mgr && g_zs[i].obj == obj && g_zs[i].code == code) { k = i; break; }
    if (k >= 0 && g_zs[k].id != id && g_on) {
        unsigned char *o = zoomEntry(mgr, g_zs[k].id), *w = zoomEntry(mgr, id);
        if (o && w && *(float *)(o + 8) != 0.0f && g_nzl < ZL_MAX) {
            g_zl[g_nzl].mgr = mgr; g_zl[g_nzl].id = g_zs[k].id; g_zl[g_nzl].dur = *(float *)(w + 0x18); g_zl[g_nzl].ease = *(int *)(w + 0x1C) & 0xFF;
            g_nzl++; st_azLost++;
        }
    }
    if (k < 0) { k = g_zsPos; g_zsPos = (g_zsPos + 1) % ZS_MAX; if (g_nzs < ZS_MAX) g_nzs++; }
    g_zs[k].mgr = mgr; g_zs[k].obj = obj; g_zs[k].code = code; g_zs[k].id = id;
}
static void thunkAZ(void *ctx, unsigned char *stack, void *result) { void *o = rdp(stack, FRAME_OBJECT), *c = rdp(stack, 0x20); g_prevAZ(ctx, stack, result); zoomAdded(ctx, o, c, result); }
static void thunkAD(void *ctx, unsigned char *stack, void *result) { void *o = rdp(stack, FRAME_OBJECT), *c = rdp(stack, 0x20); g_prevAD(ctx, stack, result); zoomAdded(ctx, o, c, result); }
/* "z" of ln2_direct: lost zooms since the last call, "<manager hex> <id> <seconds> <easing>" per line */
static void zoomDrain(Buf *f)
{
    for (int i = 0; i < g_nzl; i++) bufPrintf(f, "%llx %d %.4f %d\n", (unsigned long long)(uintptr_t)g_zl[i].mgr, g_zl[i].id, g_zl[i].dur, g_zl[i].ease);
    g_nzl = 0;
}

static void *hexp(const char *s) { return (void *)(uintptr_t)_strtoui64(s, 0, 16); }

/* ---- is the object alive: by the engine's own list of objects (GUObjectArray), not by memory —
   memory of a deleted object can no longer be touched (the game crashes).
   UE4.26: FUObjectArray { int32 x3; bool; FChunkedFixedUObjectArray ObjObjects @0x10 { FUObjectItem** Objects;
   FUObjectItem* Prealloc; int32 Max, Num, MaxChunks, NumChunks } }, FUObjectItem { UObject* Object; int32 Flags;
   int32 ClusterRoot; int32 Serial } = 0x18, a chunk holds 65536 items. Flags: Unreachable 1<<28, PendingKill 1<<29 */
static int uoAlive(void *obj, int idx)
{
    if (!g_uoa || !obj || idx < 0) return 0;
    void **chunks = (void **)rdp(g_uoa, 0x10);
    int num = 0; if (!readable(g_uoa + 0x24, 4)) return 0; num = *(int *)(g_uoa + 0x24);
    if (!chunks || idx >= num) return 0;
    unsigned char *chunk = (unsigned char *)rdp(chunks, (idx >> 16) * 8);
    if (!chunk) return 0;
    unsigned char *item = chunk + (size_t)(idx & 0xFFFF) * 0x18;
    if (!readable(item, 0x18)) return 0;
    if (*(void **)item != obj) return 0;
    int flags = *(int *)(item + 8);
    return (flags & ((1 << 28) | (1 << 29))) == 0;
}
#define TRACK_MAX 64
static struct { void *obj; int idx; } g_track[TRACK_MAX]; static int g_ntrack = 0;
static void trackAdd(void *obj)
{
    if (!obj || !readable((char *)obj + 0xC, 4)) return;
    int idx = *(int *)((char *)obj + 0xC);
    for (int i = 0; i < g_ntrack; i++) if (g_track[i].obj == obj) { g_track[i].idx = idx; return; }
    if (g_ntrack >= TRACK_MAX) { memmove(g_track, g_track + 1, sizeof g_track[0] * (TRACK_MAX - 1)); g_ntrack--; }
    g_track[g_ntrack].obj = obj; g_track[g_ntrack].idx = idx; g_ntrack++;
}

static int hookFunc(const char *v, void ***slot, NativeFn *prev, void *fn, char *msg, size_t msgn)
{
    void *f = hexp(v);
    if (*slot) { snprintf(msg, msgn, "уже стоит"); return 0; }
    if (!f || !readable((char *)f + OFF_FUNC, 8)) { snprintf(msg, msgn, "плохой адрес функции"); return 0; }
    void **s = (void **)((char *)f + OFF_FUNC);
    NativeFn p = (NativeFn)*s;
    if (!p || (void *)p == fn) { snprintf(msg, msgn, "Func пустой"); return 0; }
    *slot = s; *prev = p; *s = fn;
    if (!cFuncCls) cFuncCls = rdp(f, OFF_CLASS);
    snprintf(msg, msgn, "поставлено");
    return 1;
}

static void whoAnswer(Buf *f, const char *msg)
{
    bufPrintf(f, "%s\ninstalled=%d gp=%d gc=%d playpal=%d names=%d on=%d block=%d owner=%d slot=%p prev=%p mono=%p clone=%p offs=%d,%d,%d,%d excl=%d radius=%.0f\n",
        msg, g_slot != 0, g_slotGP != 0, g_slotGC != 0, g_slotPP != 0, g_toStr != 0, g_on, g_block, g_ownerRule, (void *)g_slot, (void *)g_prev, g_mono, g_clone,
        offRoot, offRel, offOwner, offAttach, nExcl, g_radius);
    bufPrintf(f, "calls=%lld mono=%lld clone=%lld keep=%lld own=%lld excl=%lld far=%lld noactor=%lld noloc=%lld viaframe=%lld last=%p lastClone=%p\n",
        st_calls, st_mono, st_clone, st_keep, st_own, st_excl, st_far, st_noactor, st_noloc, st_viaFrame, st_lastCaller, st_lastCloneCaller);
    bufPrintf(f, "pawntype: hook=%d on=%d boy=%d traps=%d asked=%lld asBoy=%lld\n", g_slotPT != 0, g_ptOn, g_ptBoy, g_nPtSub, st_pt, st_ptKill);
    bufPrintf(f, "pawnmask: hook=%d asked=%lld asBoy=%lld\n", g_slotMT != 0, st_mt, st_mtKill);
    bufPrintf(f, "keepsix: hook=%d on=%d destroy=%lld skipped=%lld\n", g_slotDA != 0, g_keepSix, st_da, st_daSkip);
    bufPrintf(f, "victim: set=%d scripts=%d answered=%lld\n", g_victim != 0, g_nvm, st_victim);
    bufPrintf(f, "zoom: hook=%d delay=%d added=%lld lost=%lld\n", g_slotAZ != 0, g_slotAD != 0, st_az, st_azLost);
    bufPrintf(f, "aictl: cls=%p pc=%p pawnoff=%d mapped=%lld\n", g_ctlCls, g_pcCls, g_ctlPawnOff, st_ctl);
}
static void writeWhoOut(const char *msg)
{
    Buf b = {0}; whoAnswer(&b, msg);
    FILE *f = fopen("ue4ss/Mods/LN2Couch/native/who_out.txt", "w");
    if (f) { if (b.n) fwrite(b.p, 1, b.n, f); fclose(f); }
    free(b.p);
}

/* who_spy.txt: entries that are new or changed since the last dump.
   fn \t reason \t answer \t count(total) \t +since last \t caller class \t caller \t actor class \t actor \t to Mono \t to clone */
static void dumpSpy(int all)
{
    FILE *f = fopen("ue4ss/Mods/LN2Couch/native/who_spy.txt", "w");
    if (!f) return;
    char b1[128], b2[128], b3[128], b4[128], b5[128], b6[128], b7[128];
    for (int i = 0; i < g_nSpy; i++) {
        SpyE *e = &g_spy[i];
        if (!all && e->count == e->dumped) continue;
        fprintf(f, "%s\t%s\t%s\t%lld\t%lld\t%s\t%s\t%s\t%s\t%.0f\t%.0f\t%d\t%s\t%s\t%s\n",
            e->fn == 1 ? "напарник" : e->fn == 2 ? "игрок(GetPlayerPawn)" : e->fn == 3 ? "игрок(GetPlayerCharacter)" : "игрок", R_NAMES[e->reason],
            e->res == 'M' ? "Моно" : e->res == 'C' ? "клон" : e->res == 'O' ? "другой" : "никто",
            e->count, e->count - e->dumped,
            nameStr(e->callerClsName, b1, sizeof b1), nameStr(e->callerName, b2, sizeof b2),
            nameStr(e->actorClsName, b3, sizeof b3), nameStr(e->actorName, b4, sizeof b4),
            e->dm, e->dc, e->depth, nameStr(e->nodeName, b5, sizeof b5), nameStr(e->prevClsName, b6, sizeof b6), nameStr(e->prevName, b7, sizeof b7));
        e->dumped = e->count;
    }
    if (g_spyLost) fprintf(f, "#lost\t%lld\n", g_spyLost);
    fclose(f);
}

/* one request line "key=value" */
static void whoLine(char *line, char *msg, size_t msgn)
{
    do {
        char *eq = strchr(line, '='); if (!eq) continue;
        *eq = 0; char *k = line; char *v = eq + 1;
        v[strcspn(v, "\r\n")] = 0;
        if (!strcmp(k, "install")) hookFunc(v, &g_slot, &g_prev, (void *)thunk, msg, msgn);
        else if (!strcmp(k, "installgp")) { char m2[64]; hookFunc(v, &g_slotGP, &g_prevGP, (void *)thunkGP, m2, sizeof m2); }
        else if (!strcmp(k, "installgc")) { char m2[64]; hookFunc(v, &g_slotGC, &g_prevGC, (void *)thunkGC, m2, sizeof m2); }
        else if (!strcmp(k, "installpp")) { char m2[64]; hookFunc(v, &g_slotPP, &g_prevPP, (void *)thunkPP, m2, sizeof m2); }
        else if (!strcmp(k, "installpt")) { char m2[64]; hookFunc(v, &g_slotPT, &g_prevPT, (void *)thunkPT, m2, sizeof m2); }
        else if (!strcmp(k, "installmt")) { char m2[64]; hookFunc(v, &g_slotMT, &g_prevMT, (void *)thunkMT, m2, sizeof m2); }
        else if (!strcmp(k, "installda")) { char m2[64]; hookFunc(v, &g_slotDA, &g_prevDA, (void *)thunkDA, m2, sizeof m2); }
        else if (!strcmp(k, "installaz")) { char m2[64]; hookFunc(v, &g_slotAZ, &g_prevAZ, (void *)thunkAZ, m2, sizeof m2); }
        else if (!strcmp(k, "installad")) { char m2[64]; hookFunc(v, &g_slotAD, &g_prevAD, (void *)thunkAD, m2, sizeof m2); }
        else if (!strcmp(k, "keepsix")) g_keepSix = atoi(v);
        else if (!strcmp(k, "pton")) g_ptOn = atoi(v);
        else if (!strcmp(k, "ptboy")) g_ptBoy = atoi(v);
        else if (!strcmp(k, "ptclear")) { g_nPtSub = 0; g_nptc = 0; }
        else if (!strcmp(k, "ptkill")) { if (g_nPtSub < 12) { strncpy(g_ptSub[g_nPtSub], v, 47); g_ptSub[g_nPtSub][47] = 0; g_nPtSub++; g_nptc = 0; } }
        else if (!strcmp(k, "tostr")) g_toStr = (FNameToStringFn)hexp(v);
        else if (!strcmp(k, "on")) g_on = atoi(v);
        else if (!strcmp(k, "block")) g_block = atoi(v);
        else if (!strcmp(k, "owner")) g_ownerRule = atoi(v);
        else if (!strcmp(k, "radius")) g_radius = atof(v);
        else if (!strcmp(k, "mono")) { g_mono = hexp(v); g_monoCls = g_mono && readable(g_mono, 0x20) ? rdp(g_mono, OFF_CLASS) : 0; g_monoIdx = g_mono && readable((char *)g_mono + 0xC, 4) ? *(int *)((char *)g_mono + 0xC) : -1; }
        else if (!strcmp(k, "clone")) { if (hexp(v) != g_clone) { g_nduo = 0; g_duoPos = 0; } g_clone = hexp(v); g_cloneCls = g_clone && readable(g_clone, 0x20) ? rdp(g_clone, OFF_CLASS) : 0; g_cloneIdx = g_clone && readable((char *)g_clone + 0xC, 4) ? *(int *)((char *)g_clone + 0xC) : -1; }
        else if (!strcmp(k, "six")) g_six = hexp(v);
        else if (!strcmp(k, "unpinall")) g_npin = 0;
        else if (!strcmp(k, "etclear")) g_net = 0;
        else if (!strcmp(k, "et")) {   /* et=<пешка врага hex>,<его TargetAnalyzer hex>[,<его GrabActorComponent hex>] */
            char *c = strchr(v, ','); if (c) { *c = 0; char *c2 = strchr(c + 1, ','); if (c2) *c2 = 0;
                void *p = hexp(v), *t = hexp(c + 1), *g = c2 ? hexp(c2 + 1) : 0;
                if (p && t && g_net < ET_MAX && readable((char *)t + 0xC, 4)) {
                    g_et[g_net].pawn = p; g_et[g_net].ta = t; g_et[g_net].taIdx = *(int *)((char *)t + 0xC);
                    g_et[g_net].grab = (g && readable((char *)g + 0xC, 4)) ? g : 0; g_et[g_net].grabIdx = g_et[g_net].grab ? *(int *)((char *)g + 0xC) : -1;
                    g_net++; } }
        }
        else if (!strcmp(k, "victim")) { g_victim = hexp(v); if (!g_victim) g_nvm = 0; }
        else if (!strcmp(k, "pin")) {   /* pin=<address hex>,<flags> */
            char *c = strchr(v, ','); int f = c ? atoi(c + 1) : 1; if (c) *c = 0;
            void *a = hexp(v);
            if (a && g_npin < PIN_MAX) { g_pin[g_npin].a = a; g_pin[g_npin].f = f; g_npin++; }
        }
        else if (!strcmp(k, "actor")) cActor = hexp(v);
        else if (!strcmp(k, "comp")) cComp = hexp(v);
        else if (!strcmp(k, "scene")) cScene = hexp(v);
        else if (!strcmp(k, "exclclear")) nExcl = 0;
        else if (!strcmp(k, "ctlcls")) g_ctlCls = hexp(v);
        else if (!strcmp(k, "pccls")) g_pcCls = hexp(v);
        else if (!strcmp(k, "ctlpawn")) g_ctlPawnOff = atoi(v);
        else if (!strcmp(k, "duoclear")) { g_nduo = 0; g_duoPos = 0; }
        else if (!strcmp(k, "lsacls")) g_lsaCls = hexp(v);
        else if (!strcmp(k, "lvlenemy")) { void *e = hexp(v); if (e != g_lvlEnemy) g_lvlLast = 0; g_lvlEnemy = e; g_lvlEnemyIdx = e && readable((char *)e + 0xC, 4) ? *(int *)((char *)e + 0xC) : -1; }
        else if (!strcmp(k, "duocls")) { g_duoCls = hexp(v); g_nduo = 0; g_duoPos = 0; }
        else if (!strcmp(k, "excl")) { if (nExcl < 16) cExcl[nExcl++] = hexp(v); }
        else if (!strcmp(k, "offroot")) offRoot = atoi(v);
        else if (!strcmp(k, "offrel")) offRel = atoi(v);
        else if (!strcmp(k, "offowner")) offOwner = atoi(v);
        else if (!strcmp(k, "offattach")) offAttach = atoi(v);
        else if (!strcmp(k, "spyon")) g_spyOn = atoi(v);
        else if (!strcmp(k, "uobjarr")) {
            /* check: the known function object (GetHeliosPlayerPawn) must be found alive in the list */
            g_uoa = (unsigned char *)hexp(v); g_uoaOk = 0;
            if (g_slot) { void *fobj = (char *)g_slot - OFF_FUNC; if (readable((char *)fobj + 0xC, 4)) g_uoaOk = uoAlive(fobj, *(int *)((char *)fobj + 0xC)); }
            if (!g_uoaOk) g_uoa = 0;
            snprintf(msg, msgn, "список объектов: %s", g_uoaOk ? "проверен" : "НЕ сходится");
        }
        else if (!strcmp(k, "track")) trackAdd(hexp(v));
        else if (!strcmp(k, "untrackall")) g_ntrack = 0;
        else if (!strcmp(k, "check")) {
            FILE *fa = fopen("ue4ss/Mods/LN2Couch/native/alive_out.txt", "w");
            if (fa) {
                fprintf(fa, "uoa %d\n", g_uoaOk);
                for (int i = 0; i < g_ntrack; i++) fprintf(fa, "%llx %d\n", (unsigned long long)(uintptr_t)g_track[i].obj, g_uoaOk ? uoAlive(g_track[i].obj, g_track[i].idx) : 0);
                fclose(fa);
            }
        }
        else if (!strcmp(k, "zero32")) {
            /* clear a 32-bit value (Num of the delegate list on a copy of the menu button) — only if the memory is writable */
            void *pz = hexp(v); MEMORY_BASIC_INFORMATION mi;
            if (readable(pz, 4) && VirtualQuery(pz, &mi, sizeof mi) && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY)))
                *(volatile int *)pz = 0;
            else snprintf(msg, msgn, "zero32: память не пишется");
        }
        else if (!strcmp(k, "spy")) dumpSpy(atoi(v) == 2);
        else if (!strcmp(k, "stats")) { }
    } while (0);
}
__declspec(dllexport) int ln2_who(void *L)
{
    (void)L;
    FILE *f = fopen("ue4ss/Mods/LN2Couch/native/who_req.txt", "r");
    if (!f) { writeWhoOut("нет who_req.txt"); return 0; }
    char line[512]; char msg[256] = "ok";
    while (fgets(line, sizeof line, f)) whoLine(line, msg, sizeof msg);
    fclose(f);
    writeWhoOut(msg);
    return 0;
}

/* ======================================================================= ln2_bind / ln2_lock */
/*
 * The game is built for a single player: only controller 1's input component gets bindings
 * (controller 1 has 11 axes and 37 actions, the second has 0). ln2_bind calls the same game function
 * that enables a pair's bindings — for the second controller's pair, without touching the first.
 * ln2_lock reads "InputLockedCounter" on a hero's chalkboard with the same game call the controller makes.
 *   ln2_bind: native/in_req.txt   "<PlayerController address hex>"     -> native/in_out.txt
 *   ln2_lock: native/lock_req.txt  lines "<name> <pawn address hex>"   -> native/lock_out.txt
 * Game function addresses are offsets from the start of the exe (the current Steam build); before
 * each call the first bytes are checked (SIG_*), on another version it writes "ERR версия игры другая".
 */
#define IN_OUT   "ue4ss/Mods/LN2Couch/native/in_out.txt"
#define IN_REQ   "ue4ss/Mods/LN2Couch/native/in_req.txt"
#define LOCK_OUT "ue4ss/Mods/LN2Couch/native/lock_out.txt"
#define LOCK_REQ "ue4ss/Mods/LN2Couch/native/lock_req.txt"

/* ---- game function offsets in the exe ---- */
#define OFF_GETMODULE  0x12577b0   /* returns the object holding the game's input stack (+0x38)          */
#define OFF_ACTIVATE   0x1252940   /* (stack, index): enable the bindings of a stack pair                */
#define OFF_WEAKSET    0x1697520   /* FWeakObjectPtr::operator=(UObject*)                                */
#define OFF_SETUPIC    0x1225e20   /* APlayerController::SetupInputComponent (vtable slot +0x340)        */
#define OFF_CBGETINT   0x10e30f0   /* read an int chalkboard value: (board, &result, &key)               */
#define OFF_KEY_LOCKED 0x515cdc0   /* the global key "/Controller/InputLockedCounter"                    */

/* first bytes of the functions — the version check (as in the original binary) */
static const unsigned char SIG_ACTIVATE[16]  = {0x4c,0x8b,0xdc,0x56,0x48,0x81,0xec,0x90, 0x00,0x00,0x00,0x4c,0x63,0xc2,0x48,0x8b};
static const unsigned char SIG_CBGETINT[16]  = {0x48,0x8b,0xc4,0x48,0x89,0x58,0x08,0x48, 0x89,0x68,0x18,0x48,0x89,0x70,0x20,0x57};
static const unsigned char SIG_SETUPIC[13]   = {0x40,0x55,0x57,0x48,0x8b,0xec,0x48,0x83, 0xec,0x58,0x48,0x8b,0xf9};
static const unsigned char SIG_WEAKSET[16]   = {0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b, 0xd9,0x48,0x85,0xd2,0x74,0x1a,0x8b,0x52};
static const unsigned char SIG_GETMODULE[15] = {0x40,0x53,0x48,0x83,0xec,0x20,0x41,0xb8, 0x01,0x00,0x00,0x00,0x48,0x8d,0x15};

typedef void *(*GetModuleFn)(void);
typedef void  (*ActivateFn)(void *stack, int index);
typedef void  (*WeakSetFn)(void *weak, void *obj);
typedef void  (*SetupICFn)(void *pc);
typedef void  (*CbGetIntFn)(void *board, void *result, void *key);

/* FWeakObjectPtr */
typedef struct { int index, serial; } Weak;
/* stack pair: bindings (TArray pointer) + whose (weak pointer to the controller) */
typedef struct { void *binds; Weak owner; } Pair;
/* TArray<Pair> */
typedef struct { void *data; int num, max; } Arr;

static void rd32(const void *p, int *v) { if (readable(p, 4)) *v = *(const int *)p; }
static void *rdptr(const void *p) { return readable(p, 8) ? *(void *const *)p : NULL; }

/* input component of the controller (AActor::InputComponent, +0x100): number of axis and action bindings */
static void icCounts(char *pc, int *axis, int *actions)
{
    *axis = -1; *actions = -1;
    char *ic = (char *)rdptr(pc + 0x100);
    if (ic) { rd32(ic + 0xd8, axis); rd32(ic + 0x118, actions); }
}

__declspec(dllexport) int ln2_bind(void *L)
{
    (void)L;
    FILE *out = fopen(IN_OUT, "w");
    if (!out) return 0;

    char *base = (char *)GetModuleHandleW(NULL);
    if (rmemcmp(RA(R_GETMODULE), SIG_GETMODULE, sizeof SIG_GETMODULE) ||
        rmemcmp(RA(R_ACTIVATE),  SIG_ACTIVATE,  sizeof SIG_ACTIVATE)  ||
        rmemcmp(RA(R_WEAKSET),   SIG_WEAKSET,   sizeof SIG_WEAKSET)   ||
        rmemcmp(RA(R_SETUPIC),   SIG_SETUPIC,   sizeof SIG_SETUPIC)) {
        fprintf(out, "ERR версия игры другая — функции на месте не найдены\n");
        fclose(out); return 0;
    }
    GetModuleFn getModule = (GetModuleFn)(RA(R_GETMODULE));
    ActivateFn  activate  = (ActivateFn)(RA(R_ACTIVATE));
    WeakSetFn   weakSet   = (WeakSetFn)(RA(R_WEAKSET));
    SetupICFn   setupIC   = (SetupICFn)(RA(R_SETUPIC));

    /* second controller address */
    unsigned long long a = 0;
    FILE *rq = fopen(IN_REQ, "r");
    if (rq) { if (fscanf(rq, "%llx", &a) != 1) a = 0; fclose(rq); }
    char *pc = (char *)(uintptr_t)a;
    if (!pc || !readable(pc + 0xc, 4)) {
        fprintf(out, "ERR нет адреса второго контроллера\n"); fclose(out); return 0;
    }
    int pcIndex = *(int *)(pc + 0xc);              /* UObject::InternalIndex */

    /* the game's input stack */
    char *mod = (char *)getModule();
    Arr *stack = mod ? (Arr *)rdptr(mod + 0x38) : NULL;
    if (!stack || !readable(stack, 0xc) || (unsigned)stack->num > 0x40) {
        fprintf(out, "ERR стек ввода игры не найден\n"); fclose(out); return 0;
    }
    int count = stack->num;
    fprintf(out, "STACK %d\n", count);

    /* pairs in the stack; look for the second controller's one */
    int found = -1;
    Pair *e = (Pair *)stack->data;
    for (int i = 0; i < count; i++, e++) {
        int idx = -1, binds = -1;
        if (e && readable(e, 8)) {
            void *b = e->binds;
            rd32(&e->owner.index, &idx);
            if (b) rd32((char *)b + 8, &binds);
        } else {
            rd32(&e->owner.index, &idx);
        }
        if (idx == pcIndex) {
            fprintf(out, "ENTRY %d idx=%d binds=%d%s\n", i, pcIndex, binds, " PC2");
            found = i;
        } else {
            fprintf(out, "ENTRY %d idx=%d binds=%d%s\n", i, idx, binds, "");
        }
    }

    int axis, actions, own = -1;
    icCounts(pc, &axis, &actions);
    rd32(pc + 0x580, &own);                        /* the controller's own bindings (TArray at +0x578) */
    fprintf(out, "PC2 IC axis=%d actions=%d, своих привязок %d\n", axis, actions, own);
    if (axis > 0) { fprintf(out, "OK уже включено\n"); fclose(out); return 0; }

    if (found >= 0) {
        /* the pair is in the stack — enable it */
        activate(stack, found);
        fprintf(out, "сделано: включил пару %d из стека\n", found);
    } else if (own > 0) {
        /* no pair in the stack — build one from its own bindings and enable it via a one-element temporary array */
        Pair p; p.binds = pc + 0x578; p.owner.index = -1; p.owner.serial = 0;
        weakSet(&p.owner, pc);
        Arr tmp; tmp.data = &p; tmp.num = 1; tmp.max = 1;
        activate(&tmp, 0);
        fprintf(out, "сделано: включил свои привязки второго (пара вне стека, idx=%d)\n", p.owner.index);
    } else {
        /* no bindings at all — set up the second's input again (virtual SetupInputComponent) */
        void **vt = (void **)rdptr(pc);
        if (!vt || !readable(vt + 0x340 / 8, 8) || vt[0x340 / 8] != (void *)setupIC) {
            fprintf(out, "ERR у второго контроллера другая функция настройки ввода\n");
            fclose(out); return 0;
        }
        int last = count - 1;
        setupIC(pc);
        int now = 0;
        rd32(&stack->num, &now);
        fprintf(out, "сделано: настройка ввода второго заново, в стеке теперь %d\n", now);
        /* the setup pushed a new pair on top — give the top back to controller 1's pair */
        if (now > count && last != -1) {
            activate(stack, last);
            fprintf(out, "сделано: вернул привязки паре %d (контроллер 1)\n", last);
        }
    }

    icCounts(pc, &axis, &actions);
    fprintf(out, "OK у второго теперь axis=%d actions=%d\n", axis, actions);
    fclose(out);
    return 0;
}

__declspec(dllexport) int ln2_lock(void *L)
{
    (void)L;
    FILE *out = fopen(LOCK_OUT, "w");
    if (!out) return 0;

    char *base = (char *)GetModuleHandleW(NULL);
    if (rmemcmp(RA(R_CBGETINT), SIG_CBGETINT, sizeof SIG_CBGETINT)) {
        fprintf(out, "ERR версия игры другая\n"); fclose(out); return 0;
    }
    CbGetIntFn cbGetInt = (CbGetIntFn)(RA(R_CBGETINT));

    FILE *rq = fopen(LOCK_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }

    char name[32]; unsigned long long a;
    while (fscanf(rq, "%31s %llx", name, &a) == 2) {
        char *pawn = (char *)(uintptr_t)a;
        char *comp = pawn ? (char *)rdptr(pawn + 0x500) : NULL;   /* chalkboard component */
        void *board = comp ? rdptr(comp + 0x28) : NULL;            /* the chalkboard itself */
        if (!board) { fprintf(out, "%s доски нет\n", name); continue; }
        struct { int value; unsigned char has; char pad[11]; } res;
        memset(&res, 0, sizeof res);
        cbGetInt(board, &res, RA(R_KEY_LOCKED));
        fprintf(out, "%s блокировка=%d есть=%d\n", name, res.value, (int)res.has);
    }
    fclose(rq);
    fclose(out);
    return 0;
}


/* ======================================================================= ln2_split */
/*
 * ln2couch_split2.dll — LN2Couch: swap the halves of the split screen (left/right and, since v2, top/bottom)
 * (restored from the binary, matches ln2couch_split.dll by behaviour).
 *
 * Swaps the halves in the engine's screen layout table itself
 * (GameViewportClient::SplitscreenInfo), not by reordering players:
 * player 1 stays first for the game.
 *
 * Called from Lua: package.loadlib(SPLIT_DLL, "ln2_split")() — no Lua API is used.
 *   request  ue4ss/Mods/LN2Couch/native/split_req.txt : "<GameViewportClient address hex> <p2Left 0|1>"
 *   response ue4ss/Mods/LN2Couch/native/split_out.txt : "OK ..." or "ERR ..."
 *
 * Build:
 *   x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch_split.dll ln2couch_split.c -Wl,--kill-at
 */
#define SPLIT_OUT "ue4ss/Mods/LN2Couch/native/split_out.txt"
#define SPLIT_REQ "ue4ss/Mods/LN2Couch/native/split_req.txt"

/* memory is committed, without PAGE_NOACCESS / PAGE_GUARD, and [p, p+n) lies inside the region */
static int split_rvOK(const void *p, size_t n, int needWrite)
{
    MEMORY_BASIC_INFORMATION mi;
    if (!p) return 0;
    if (!VirtualQuery(p, &mi, sizeof mi)) return 0;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    if (needWrite && !(mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE))) return 0;
    return (const char *)mi.BaseAddress + mi.RegionSize >= (const char *)p + n;
}

static int eq(float a, float b) { return fabsf(a - b) < 0.001f; }

/* FPerPlayerSplitscreenData: SizeX, SizeY, OriginX, OriginY */
typedef struct { float sx, sy, ox, oy; } Half;
/* TArray<FPerPlayerSplitscreenData> */
typedef struct { Half *data; int num, max; } HalfArr;

__declspec(dllexport) int ln2_split(void *L)
{
    (void)L;
    FILE *out = fopen(SPLIT_OUT, "w");
    if (!out) return 0;

    FILE *rq = fopen(SPLIT_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned long long vpAddr = 0; int p2Left = 0;
    if (fscanf(rq, "%llx %d", &vpAddr, &p2Left) != 2) {
        fclose(rq); fprintf(out, "ERR запрос не прочитан\n"); fclose(out); return 0;
    }
    fclose(rq);

    char *vp = (char *)(uintptr_t)vpAddr;
    if (!vp || !split_rvOK(vp, 0x800, 0)) { fprintf(out, "ERR экран не читается\n"); fclose(out); return 0; }

    /* Look for TArray<TArray<FPerPlayerSplitscreenData>> SplitscreenInfo in the object:
       element 1 (TwoPlayer_Horizontal) and element 2 (TwoPlayer_Vertical) each have 2 halves */
    for (int off = 0x28; off != 0x7f0; off += 8) {
        HalfArr *outer = (HalfArr *)(vp + off);
        int n = outer->num;
        if (n < 5 || n > 16 || n > outer->max) continue;
        if (!outer->data || !split_rvOK(outer->data, (size_t)n * 16, 0)) continue;
        HalfArr *types = (HalfArr *)outer->data;
        if (types[1].num != 2 || types[2].num != 2) continue;
        Half *h = types[1].data;
        if (!h || !split_rvOK(h, 0x20, 0)) continue;
        Half *v = types[2].data;
        if (!v || !split_rvOK(v, 0x20, 1)) continue;

        /* horizontal (top/bottom): {1, .5, 0, oy0} {1, .5, 0, oy1}; standard oy0=0, oy1=.5 (v2: may be swapped) */
        if (!(eq(h[0].sx, 1) && eq(h[0].sy, .5f) && eq(h[0].ox, 0) &&
              eq(h[1].sx, 1) && eq(h[1].sy, .5f) && eq(h[1].ox, 0) &&
              ((eq(h[0].oy, 0) && eq(h[1].oy, .5f)) || (eq(h[0].oy, .5f) && eq(h[1].oy, 0)))))
            continue;
        if (!split_rvOK(h, 0x20, 1)) continue;

        /* vertical (left/right): {.5, 1, ox0, 0} {.5, 1, ox1, 0} */
        const char *was = NULL;
        if (eq(v[0].sx, .5f) && eq(v[0].sy, 1) && eq(v[0].oy, 0) &&
            eq(v[1].sx, .5f) && eq(v[1].sy, 1) && eq(v[1].oy, 0)) {
            if (eq(v[0].ox, 0) && eq(v[1].ox, .5f)) was = "обычно";
            else if (eq(v[0].ox, .5f) && eq(v[1].ox, 0)) was = "переставлено";
        }
        if (!was) {
            fprintf(out, "ERR таблица найдена (+0x%x), но половины необычные: %.2f/%.2f\n",
                    off, (double)v[0].ox, (double)v[1].ox);
            fclose(out);
            return 0;
        }
        const char *now;
        /* v2: p2Left = «игрок 2 первым»: слева при делении слева/справа И сверху при делении сверху/снизу */
        if (p2Left) { v[0].ox = .5f; v[1].ox = 0;   h[0].oy = .5f; h[1].oy = 0;   now = "справа/снизу"; }
        else        { v[0].ox = 0;   v[1].ox = .5f; h[0].oy = 0;   h[1].oy = .5f; now = "слева/сверху"; }
        fprintf(out, "OK таблица +0x%x, было %s, теперь игрок 1 %s\n", off, was, now);
        fclose(out);
        return 1;
    }
    fprintf(out, "ERR таблица половин экрана не найдена\n");
    fclose(out);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID p) { (void)h; (void)r; (void)p; return TRUE; }

/* ======================================================================= ln2_peek */
/*
 * ln2couch_peek.dll — LN2Couch: safe read of game memory for diagnostics.
 * Lua: package.loadlib(PEEK_DLL, "ln2_peek")() — no Lua API is used.
 *   request  ue4ss/Mods/LN2Couch/native/peek_req.txt : lines "<addr hex> <bytes dec>" (up to 64 lines, bytes <= 512)
 *   response ue4ss/Mods/LN2Couch/native/peek_out.txt : one line per request: hex bytes, or "ERR"
 * Build: x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch_peek.dll ln2couch_peek.c -Wl,--kill-at
 */
#define PEEK_OUT "ue4ss/Mods/LN2Couch/native/peek_out.txt"
#define PEEK_REQ "ue4ss/Mods/LN2Couch/native/peek_req.txt"
static int peek_rvOK(const void *p, size_t n)
{
    MEMORY_BASIC_INFORMATION mi;
    if (!p) return 0;
    if (!VirtualQuery(p, &mi, sizeof mi)) return 0;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    return (const char *)mi.BaseAddress + mi.RegionSize >= (const char *)p + n;
}
__declspec(dllexport) int ln2_peek(void *L)
{
    (void)L;
    FILE *rq = fopen(PEEK_REQ, "r");
    FILE *out = fopen(PEEK_OUT, "w");
    if (!out) { if (rq) fclose(rq); return 0; }
    if (!rq) { fprintf(out, "ERR\n"); fclose(out); return 0; }
    unsigned long long a; int n, lines = 0;
    while (lines < 64 && fscanf(rq, "%llx %d", &a, &n) == 2) {
        lines++;
        if (n <= 0 || n > 512 || !peek_rvOK((void *)(uintptr_t)a, (size_t)n)) { fprintf(out, "ERR\n"); continue; }
        const unsigned char *p = (const unsigned char *)(uintptr_t)a;
        for (int i = 0; i < n; i++) fprintf(out, "%02x", p[i]);
        fprintf(out, "\n");
    }
    fclose(rq); fclose(out);
    return 0;
}

/* ======================================================================= ln2_direct */
/*
 * v0.9.349: requests without files. Every peekRun/whoCall used to write a request file, call the library and read an
 * answer file; measured 23.12: about 2 ms per call, dozens of calls per mod tick. Here the request is the Lua string
 * argument and the answer is the returned string. UE4SS exports the methods of its own Lua wrapper class
 * (RC::LuaMadeSimple::Lua), so nothing is assumed about the layout of lua_State. If an export is missing, returns
 * nothing (nil in Lua) and the mod keeps using the files.
 *   ln2_direct("p<addr hex> <size>\n...")  -> one line per request, hex bytes or ERR (as ln2_peek, any number of lines)
 *   ln2_direct("w<key>=<value>\n...")      -> the same text as who_out.txt
 *   ln2_direct("c<function>\n<x_req.txt>\n<request text>") -> runs any ln2_* function; for each answer file
 *                                             "<x_out.txt> <length>\n<text>"
 *   ln2_direct("m")                        -> state of the pads from pad_reader.ps1 (shared memory), "" if none
 *   ln2_direct("z")                        -> camera zooms whose number the script has lost (zoomDrain)
 *   ln2_direct("t")                        -> "ok2" (self test)
 */
typedef struct { const char *p; size_t n; } SView;
typedef void  (*LuaCtorFn)(void *self, void *L);
typedef void *(*LuaGetStrFn)(void *self, SView *ret, int idx);
typedef void  (*LuaSetStrFn)(void *self, const char *p, size_t n);
typedef int   (*LuaSizeFn)(void *self);
typedef unsigned char (*LuaIsFn)(void *self, int idx);
static LuaCtorFn fnLuaCtor; static LuaGetStrFn fnLuaGet; static LuaSetStrFn fnLuaSet; static LuaSizeFn fnLuaSize; static LuaIsFn fnLuaIs;
static int g_luaApi = 0;   /* 0 not looked up, 1 found, -1 missing */
static int luaApi(void)
{
    if (g_luaApi) return g_luaApi > 0;
    HMODULE m = GetModuleHandleA("UE4SS.dll");
    if (m) {
        fnLuaCtor = (LuaCtorFn)(void *)GetProcAddress(m, "??0Lua@LuaMadeSimple@RC@@QEAA@PEAUlua_State@@@Z");
        fnLuaGet  = (LuaGetStrFn)(void *)GetProcAddress(m, "?get_string@Lua@LuaMadeSimple@RC@@QEBA?AV?$basic_string_view@DU?$char_traits@D@std@@@std@@H@Z");
        fnLuaSet  = (LuaSetStrFn)(void *)GetProcAddress(m, "?set_string@Lua@LuaMadeSimple@RC@@QEBAXPEBD_K@Z");
        fnLuaSize = (LuaSizeFn)(void *)GetProcAddress(m, "?get_stack_size@Lua@LuaMadeSimple@RC@@QEBAHXZ");
        fnLuaIs   = (LuaIsFn)(void *)GetProcAddress(m, "?is_string@Lua@LuaMadeSimple@RC@@QEBA_NH@Z");
    }
    g_luaApi = (fnLuaCtor && fnLuaGet && fnLuaSet && fnLuaSize && fnLuaIs) ? 1 : -1;
    return g_luaApi > 0;
}
static void peekText(const char *q, Buf *b)
{
    static const char hx[] = "0123456789abcdef";
    while (*q) {
        char *e; unsigned long long a = strtoull(q, &e, 16); if (e == q) break;
        q = e; long n = strtol(q, &e, 10); if (e == q) break;
        q = e; while (*q == '\r' || *q == '\n' || *q == ' ') q++;
        if (n <= 0 || n > 512 || !peek_rvOK((void *)(uintptr_t)a, (size_t)n)) { bufPrintf(b, "ERR\n"); continue; }
        if (!bufRoom(b, (size_t)n * 2 + 1)) return;
        const unsigned char *p = (const unsigned char *)(uintptr_t)a; char *o = b->p + b->n;
        for (long i = 0; i < n; i++) { *o++ = hx[p[i] >> 4]; *o++ = hx[p[i] & 15]; }
        *o++ = '\n'; b->n += (size_t)n * 2 + 1;
    }
}
static void whoText(const char *q, Buf *b)
{
    char line[512], msg[256] = "ok";
    while (*q) {
        size_t k = strcspn(q, "\n"), c = k < sizeof line - 1 ? k : sizeof line - 1;
        memcpy(line, q, c); line[c] = 0; whoLine(line, msg, sizeof msg);
        q += k; if (*q) q++;
    }
    whoAnswer(b, msg);
}
static int callText(void *L, const char *q, Buf *out)
{
    char fn[48], rn[40]; size_t k = strcspn(q, "\n");
    if (k >= sizeof fn || !q[k]) return 0;
    memcpy(fn, q, k); fn[k] = 0; q += k + 1;
    k = strcspn(q, "\n"); if (k >= sizeof rn || !q[k]) return 0;
    memcpy(rn, q, k); rn[k] = 0; q += k + 1;
    HMODULE me = NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(void *)&g_io, &me)) return 0;
    if (strncmp(fn, "ln2_", 4) || !strcmp(fn, "ln2_direct")) return 0;
    int (*f)(void *) = (int (*)(void *))(void *)GetProcAddress(me, fn);
    if (!f) return 0;
    IoCtx c = { rn[0] ? rn : NULL, q, out, GetCurrentThreadId(), g_io };
    g_io = &c; f(L); g_io = c.prev;
    return 1;
}
/* shared memory from pad_reader.ps1: int version (odd while writing), int length, text */
static void padsText(Buf *out)
{
    static volatile int *m; static DWORD tryAt;
    if (!m) {
        DWORD t = GetTickCount(); if (tryAt && t - tryAt < 1000) return;
        tryAt = t ? t : 1;
        HANDLE h = OpenFileMappingA(FILE_MAP_WRITE, FALSE, "Local\\LN2Couch_pads"); if (!h) return;
        m = (volatile int *)MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, 1024); CloseHandle(h); if (!m) return;
        m[255] = 1;   /* tells pad_reader.ps1 that the memory is read, so the file is needed only as a rare spare */
    }
    for (int i = 0; i < 50; i++) {
        int v = m[0]; MemoryBarrier();
        int n = m[1]; char b[1000];
        if (!(v & 1) && n > 0 && n < (int)sizeof b) {
            memcpy(b, (const char *)m + 8, (size_t)n); b[n] = 0; MemoryBarrier();
            if (m[0] == v) { bufPrintf(out, "%s", b); return; }
        }
        if (!v) return;
        YieldProcessor();
    }
}
__declspec(dllexport) int ln2_direct(void *L)
{
    /* the wrapper object is only fields (its constructor stores the state and zeroes the rest, 0xA8 bytes); 1 KB is ample */
    unsigned long long self[128];
    if (!L || !luaApi()) return 0;
    memset(self, 0, sizeof self); fnLuaCtor(self, L);
    if (fnLuaSize(self) != 1 || !fnLuaIs(self, 1)) return 0;
    Buf out = {0};   /* own buffer per call: a game function called from here can lead back into Lua and here again */
    SView q = {0}; fnLuaGet(self, &q, 1);   /* also takes the argument off the stack; the caller still holds the string */
    if (!q.p || !bufRoom(&out, 16)) return 0;
    out.p[0] = 0;
    if (q.p[0] == 'p') peekText(q.p + 1, &out);
    else if (q.p[0] == 'w') whoText(q.p + 1, &out);
    else if (q.p[0] == 't') bufPrintf(&out, "ok2");
    else if (q.p[0] == 'z') zoomDrain(&out);
    else if (q.p[0] == 'm') padsText(&out);
    else if (q.p[0] == 'c') { if (!callText(L, q.p + 1, &out)) { free(out.p); return 0; } }
    else { free(out.p); return 0; }
    fnLuaSet(self, out.p, out.n);
    free(out.p);
    return 1;
}

/* ======================================================================= ln2_poke */
/*
 * ln2couch_poke.dll — LN2Couch: write 4-byte values into game memory (with a check that the page is committed and
 * writable). Used to switch off a PawnTriggerVolume's "pawn left" delegate list (TArray Num at +0x2A8) for the
 * moment one hero leaves while the other is still inside, and to put it back right after.
 * Lua: package.loadlib(POKE_DLL, "ln2_poke")() on the game thread.
 *   request  ue4ss/Mods/LN2Couch/native/poke_req.txt : lines "<addr hex> <value dec>"
 *   response ue4ss/Mods/LN2Couch/native/poke_out.txt : per line "OK <old value>" | "ERR"
 * Build: x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch_poke.dll ln2couch_poke.c -Wl,--kill-at
 */
#define POKE_OUT "ue4ss/Mods/LN2Couch/native/poke_out.txt"
#define POKE_REQ "ue4ss/Mods/LN2Couch/native/poke_req.txt"
static int writable(void *p)
{
    MEMORY_BASIC_INFORMATION mi;
    if (!p || !VirtualQuery(p, &mi, sizeof mi)) return 0;
    if (mi.State != MEM_COMMIT) return 0;
    if (!(mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY))) return 0;
    if (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return 0;
    return (char *)mi.BaseAddress + mi.RegionSize >= (char *)p + 4;
}
__declspec(dllexport) int ln2_poke(void *L)
{
    (void)L;
    FILE *out = fopen(POKE_OUT, "w");
    if (!out) return 0;
    FILE *rq = fopen(POKE_REQ, "r");
    if (!rq) { fprintf(out, "ERR\n"); fclose(out); return 0; }
    unsigned long long a; long v;
    while (fscanf(rq, "%llx %ld", &a, &v) == 2) {
        int *p = (int *)(uintptr_t)a;
        if (!writable(p)) { fprintf(out, "ERR\n"); continue; }
        int old = *p; *p = (int)v;
        fprintf(out, "OK %d\n", old);
    }
    fclose(rq); fclose(out);
    return 0;
}

/* ======================================================================= ln2_ext */
/*
 * ln2couch_ext.dll — LN2Couch: put a camera manager (ACameraManager, Tarsier CameraSystemRuntime) into
 * "external camera" mode and back, i.e. what the game's StartExternalOverTime / StopExternalOverTime do.
 * In external mode the manager does NOT pick room cameras (ADollhouseCameraActor) — exe+0xA27B30 skips
 * the selection when this+0x2C60 is set — and takes the view from the given camera actor.
 * Lua: package.loadlib(EXT_DLL, "ln2_ext")() — called on the game thread, no Lua API used.
 *   request  ue4ss/Mods/LN2Couch/native/ext_req.txt : "start <manager hex> <camera actor hex> [seconds]" | "stop <manager hex> [seconds]"
 *            | "listen <AkComponent hex>" — FAkAudioDevice::AddDefaultListener (exe+0x102C360, device = exe+0x1034AB0 ())
 *            | "spatial <AkComponent hex>" — Wwise Spatial Audio listener: device+0x218 = comp, then AK::SpatialAudio::RegisterListener
 *              (exe+0x363E1B0, rcx = game object id = component address), as AddDefaultListener does when the field is empty
 *            | "track <AkComponent hex>" — the hero component the audio volumes follow (device+0x3D8, weak ptr): setter exe+0x1040760
 *              (rcx device, rdx component; sets when different). Active audio volume (device+0x3F0) is chosen from it.
 *   response ue4ss/Mods/LN2Couch/native/ext_out.txt : "OK ..." | "ERR ..."
 * Implementation RVAs (exe 90,082,816 bytes): StartExternalOverTime impl 0xA309A0 (rcx manager, rdx actor,
 * xmm2 seconds, r9b easing), StopExternalOverTime impl 0xA30CC0 (rcx manager, xmm1 seconds, r8b easing).
 * The first 16 bytes of each are checked before the call.
 * Build: x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch_ext.dll ln2couch_ext.c -Wl,--kill-at
 */
#define EXT_OUT "ue4ss/Mods/LN2Couch/native/ext_out.txt"
#define EXT_REQ "ue4ss/Mods/LN2Couch/native/ext_req.txt"
typedef void (*StartFn)(void *mgr, void *actor, float unused1, float seconds, unsigned char easing);
typedef void (*StopFn)(void *mgr, float seconds, unsigned long long unused, unsigned char easing);
static int ext_rvOK(const void *p, size_t n)
{
    MEMORY_BASIC_INFORMATION mi;
    if (!p) return 0;
    if (!VirtualQuery(p, &mi, sizeof mi)) return 0;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    return (const char *)mi.BaseAddress + mi.RegionSize >= (const char *)p + n;
}
__declspec(dllexport) int ln2_ext(void *L)
{
    (void)L;
    FILE *out = fopen(EXT_OUT, "w");
    if (!out) return 0;
    FILE *rq = fopen(EXT_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    char cmd[16] = {0}; unsigned long long mgr = 0, actor = 0; float secs = 0.0f;
    int n = fscanf(rq, "%15s %llx", cmd, &mgr);
    if (n == 2 && !strcmp(cmd, "start")) { if (fscanf(rq, "%llx", &actor) == 1) n = 3; if (fscanf(rq, "%f", &secs) != 1) secs = 0.0f; }
    else if (n == 2) { if (fscanf(rq, "%f", &secs) != 1) secs = 0.0f; }
    if (secs < 0.0f || secs > 5.0f) secs = 0.0f;
    fclose(rq);
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    if (n < 2 || (strcmp(cmd, "active") && (!mgr || !ext_rvOK((void *)(uintptr_t)mgr, (strcmp(cmd, "listen") && strcmp(cmd, "spatial") && strcmp(cmd, "track")) ? 0x3970 : 0x200))) || (!strcmp(cmd, "active") && mgr && !ext_rvOK((void *)(uintptr_t)mgr, 0x200))) { fprintf(out, "ERR запрос/менеджер\n"); fclose(out); return 0; }
    if (!strcmp(cmd, "start")) {
        unsigned char *f = RA(R_EXT_START);
        if (n < 3 || !actor || !ext_rvOK((void *)(uintptr_t)actor, 0x300)) { fprintf(out, "ERR камера\n"); fclose(out); return 0; }
        if (!f) { fprintf(out, "ERR не та версия игры (start)\n"); fclose(out); return 0; }
        /* x64: arg1 rcx, arg2 rdx, arg3 xmm2, arg4 r9 — pass seconds as the 3rd (float) argument */
        typedef void (*S3)(void *, void *, float, unsigned long long);
        ((S3)f)((void *)(uintptr_t)mgr, (void *)(uintptr_t)actor, secs, 0ULL);
        fprintf(out, "OK start, внешний=%d\n", *((unsigned char *)(uintptr_t)mgr + 0x2C60));
    } else if (!strcmp(cmd, "stop")) {
        unsigned char *f = RA(R_EXT_STOP);
        if (!f) { fprintf(out, "ERR не та версия игры (stop)\n"); fclose(out); return 0; }
        typedef void (*T3)(void *, float, unsigned long long);
        ((T3)f)((void *)(uintptr_t)mgr, secs, 0ULL);
        fprintf(out, "OK stop, внешний=%d\n", *((unsigned char *)(uintptr_t)mgr + 0x2C60));
    } else if (!strcmp(cmd, "listen")) {
        unsigned char *fa = RA(R_AK_ADDLISTENER), *fg = RA(R_AK_DEVICE);
        if (!fa || !fg) { fprintf(out, "ERR не та версия игры (listen)\n"); fclose(out); return 0; }
        typedef void *(*G0)(void);
        typedef void (*A2)(void *, void *);
        void *dev = ((G0)fg)();
        if (!dev) { fprintf(out, "ERR нет звукового устройства\n"); fclose(out); return 0; }
        ((A2)fa)(dev, (void *)(uintptr_t)mgr);   /* mgr = адрес AkComponent */
        fprintf(out, "OK listen\n");
    } else if (!strcmp(cmd, "spatial")) {
        unsigned char *fg = RA(R_AK_DEVICE), *fr = RA(R_AK_SPATIALREG);
        if (!fg || !fr) { fprintf(out, "ERR не та версия игры (spatial)\n"); fclose(out); return 0; }
        typedef void *(*G0)(void);
        typedef int (*R1)(void *);
        unsigned char *dev = (unsigned char *)((G0)fg)();
        if (!dev || !ext_rvOK(dev + 0x218, 8)) { fprintf(out, "ERR нет звукового устройства\n"); fclose(out); return 0; }
        void **slot = (void **)(dev + 0x218);
        void *old = *slot;
        if (old != (void *)(uintptr_t)mgr) { *slot = (void *)(uintptr_t)mgr; ((R1)fr)((void *)(uintptr_t)mgr); fprintf(out, "OK spatial было %llx, стало %llx\n", (unsigned long long)(uintptr_t)old, mgr); }
        else fprintf(out, "OK spatial уже %llx\n", mgr);
    } else if (!strcmp(cmd, "track")) {
        unsigned char *fg = RA(R_AK_DEVICE), *fs = RA(R_AK_SETTRACK);
        if (!fg || !fs) { fprintf(out, "ERR не та версия игры (track)\n"); fclose(out); return 0; }
        typedef void *(*G0)(void);
        typedef void (*S2)(void *, void *);
        void *dev = ((G0)fg)();
        if (!dev) { fprintf(out, "ERR нет звукового устройства\n"); fclose(out); return 0; }
        ((S2)fs)(dev, (void *)(uintptr_t)mgr);
        fprintf(out, "OK track\n");
    } else if (!strcmp(cmd, "active")) {
        /* v6.91: "active <AkAudioVolume hex | 0>" — the active audio volume of the device (device+0x3F0, weak ptr) through the
           game's own setter exe+0x104A240 (rcx device, rdx volume, r8b force): it compares with the current one, assigns, and
           (unless device+0x470) tells the ambience/state system (exe+0xDE91A0 on device+0x68). Mono's volume is given by Lua
           (AkComponent:GetCurrentAudioVolume) — after a checkpoint restart the game kept the clone's volume (AV_Attic) and
           Mono's sounds in the shed stayed muffled. Here `mgr` is the volume (0 = outside). */
        unsigned char *fg = RA(R_AK_DEVICE), *fa = RA(R_AK_SETVOLUME);
        if (!fg || !fa) { fprintf(out, "ERR не та версия игры (active)\n"); fclose(out); return 0; }
        typedef void *(*G0)(void);
        typedef void (*A3)(void *, void *, unsigned long long);
        void *dev = ((G0)fg)();
        if (!dev) { fprintf(out, "ERR нет звукового устройства\n"); fclose(out); return 0; }
        ((A3)fa)(dev, (void *)(uintptr_t)mgr, 0ULL);
        fprintf(out, "OK active\n");
    } else fprintf(out, "ERR команда\n");
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_order */
/* v7.08: приказы сценария Шестой (AIScriptedOrder). Сценарий ждёт латентного итога: действие (vtable rva 0x3CA98C0,
 * UpdateOperation exe+0x1150140) читает holder(+0x10)->mOrder(+0x28)->статус (байт +0x28): 4 Completed → Success,
 * 5 Aborted → Failure, иначе ждёт. Статусы: 0 Created, 1 Queued, 2 NextInLine, 3 InProgress, 4 Completed, 5 Aborted.
 * Выдача приказа пешке (то же, что делает AIBlueprintLibrary::AISmartPointOrder после создания) — exe+0x1143800
 * (rcx пешка, rdx приказ): событие StartOrQueueOrder (режим 0) в систему событий пешки, ИИ её подхватывает.
 * Команды (order_req.txt): "get <order>", "status <order> <v 0..5>", "queue <pawn> <order>". */
#define ORD_OUT "ue4ss/Mods/LN2Couch/native/order_out.txt"
#define ORD_REQ "ue4ss/Mods/LN2Couch/native/order_req.txt"
__declspec(dllexport) int ln2_order(void *L)
{
    (void)L;
    FILE *out = fopen(ORD_OUT, "w");
    if (!out) return 0;
    FILE *rq = fopen(ORD_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    char cmd[16] = {0}; unsigned long long a = 0, b = 0;
    int n = fscanf(rq, "%15s %llx %llx", cmd, &a, &b);
    fclose(rq);
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    if (n < 2) { fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
    if (!strcmp(cmd, "get")) {
        unsigned char *o = (unsigned char *)(uintptr_t)a;
        if (!ext_rvOK(o, 0x30)) { fprintf(out, "ERR приказ\n"); fclose(out); return 0; }
        fprintf(out, "OK %u\n", (unsigned)o[0x28]);
    } else if (!strcmp(cmd, "status")) {
        unsigned char *o = (unsigned char *)(uintptr_t)a;
        if (n < 3 || b > 5 || !ext_rvOK(o, 0x30) || o[0x28] > 5) { fprintf(out, "ERR приказ/статус\n"); fclose(out); return 0; }
        unsigned was = o[0x28];
        o[0x28] = (unsigned char)b;
        fprintf(out, "OK %u->%u\n", was, (unsigned)b);
    } else if (!strcmp(cmd, "queue")) {
        unsigned char *fq = RA(R_ORDER_GIVE);
        void *pawn = (void *)(uintptr_t)a, *ord = (void *)(uintptr_t)b;
        if (n < 3 || !ext_rvOK(pawn, 0x300) || !ext_rvOK(ord, 0x30) || ((unsigned char *)ord)[0x28] > 5) { fprintf(out, "ERR пешка/приказ\n"); fclose(out); return 0; }
        if (!fq) { fprintf(out, "ERR не та версия игры (queue)\n"); fclose(out); return 0; }
        typedef void (*Q2)(void *, void *);
        ((Q2)fq)(pawn, ord);
        fprintf(out, "OK queue %u\n", (unsigned)((unsigned char *)ord)[0x28]);
    } else if (!strcmp(cmd, "root")) {
        /* v7.16: "root <obj> <1|0>" — AddToRoot / RemoveFromRoot (бит 30 EInternalObjectFlags::RootSet в FUObjectItem.Flags,
           +8). Так же, как игра корнит LatentAIOrderHolder в exe+0x1146EBE: индекс obj+0xC, NumElements exe+0x527003C,
           таблица кусков exe+0x5270028, кусок = индекс>>16, элемент = (индекс&0xFFFF)*24. Нужно, чтобы прерванный у ИИ
           приказ (на него больше никто не ссылается) не собрал сборщик мусора, пока игрок 2 бежит к точке. */
                unsigned char *o = (unsigned char *)(uintptr_t)a;
        if (n < 3 || b > 1 || !ext_rvOK(o, 0x30)) { fprintf(out, "ERR объект\n"); fclose(out); return 0; }
        if (!RA(R_GUOBJ_NUM)) { fprintf(out, "ERR не та версия игры (root)\n"); fclose(out); return 0; }
        int idx = *(int *)(o + 0xC);
        int num = *(int *)(RA(R_GUOBJ_NUM));
        unsigned char **chunks = *(unsigned char ***)(RA(R_GUOBJ_CHUNKS));
        if (idx < 0 || idx >= num || !ext_rvOK(chunks, sizeof(void *) * ((idx >> 16) + 1))) { fprintf(out, "ERR индекс\n"); fclose(out); return 0; }
        unsigned char *item = chunks[idx >> 16];
        if (!ext_rvOK(item, (size_t)((idx & 0xFFFF) + 1) * 24)) { fprintf(out, "ERR кусок\n"); fclose(out); return 0; }
        item += (size_t)(idx & 0xFFFF) * 24;
        if (*(unsigned char **)item != o) { fprintf(out, "ERR элемент не тот объект\n"); fclose(out); return 0; }
        volatile long *fl = (volatile long *)(item + 8);
        long was = *fl;
        if (b) InterlockedOr(fl, 1L << 30); else InterlockedAnd(fl, ~(1L << 30));
        fprintf(out, "OK root %d->%d\n", (int)((was >> 30) & 1), (int)b);
    } else if (!strcmp(cmd, "idx") || !strcmp(cmd, "alive")) {
        /* v7.17: «idx <obj>» — индекс объекта в GUObjectArray (obj+0xC), пока объект точно жив.
           «alive <obj> <idx>» — жив ли объект, НЕ читая его память: элемент idx таблицы объектов указывает на obj и
           нет флагов PendingKill (бит 29) / Unreachable (бит 28). Так Lua не зовёт методы на освобождённой памяти
           (падение v7.16: ProcessEvent на объекте с мусорной таблицей функций). */
                if (!RA(R_GUOBJ_NUM)) { fprintf(out, "ERR не та версия игры (alive)\n"); fclose(out); return 0; }
        long long idx;
        if (!strcmp(cmd, "idx")) {
            unsigned char *o = (unsigned char *)(uintptr_t)a;
            if (!ext_rvOK(o, 0x10)) { fprintf(out, "ERR объект\n"); fclose(out); return 0; }
            idx = *(int *)(o + 0xC);
        } else {
            if (n < 3) { fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
            idx = (long long)b;
        }
        int num = *(int *)(RA(R_GUOBJ_NUM));
        unsigned char **chunks = *(unsigned char ***)(RA(R_GUOBJ_CHUNKS));
        if (idx < 0 || idx >= num || !ext_rvOK(chunks, sizeof(void *) * (size_t)((idx >> 16) + 1))) { fprintf(out, "NO индекс\n"); fclose(out); return 0; }
        unsigned char *item = chunks[idx >> 16];
        if (!ext_rvOK(item, (size_t)((idx & 0xFFFF) + 1) * 24)) { fprintf(out, "NO кусок\n"); fclose(out); return 0; }
        item += (size_t)(idx & 0xFFFF) * 24;
        unsigned char *io = *(unsigned char **)item;
        long fl = *(volatile long *)(item + 8);
        if (io != (unsigned char *)(uintptr_t)a) { fprintf(out, "NO другой объект\n"); fclose(out); return 0; }
        if (fl & ((1L << 29) | (1L << 28))) { fprintf(out, "NO удаляется %lX\n", (unsigned long)fl); fclose(out); return 0; }
        if (!strcmp(cmd, "idx")) fprintf(out, "OK %lld\n", idx); else fprintf(out, "OK жив %lX\n", (unsigned long)fl);
    } else fprintf(out, "ERR команда\n");
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_aud */
/*
 * ln2couch_aud.dll — LN2Couch: audio-volume occlusion for TWO heroes.
 * The game (Helios/Wwise) muffles a sound (RTPC on the emitter, exe+0x104AB90 for AkComponent) when the emitter's
 * AkAudioVolume (weak ptr comp+0x474) differs from the ONE "active" volume FAkAudioDevice+0x3F0. The function reads the
 * active volume with FWeakObjectPtr::Get (exe+0x169FAC0) at exe+0x104AC20 (emitter in r14). We redirect that call to
 * pick(): if the emitter's own volume equals the volume of hero 2 ("B", given by Lua), the emitter
 * gets B as "active" — not muffled; otherwise the game's active volume. When B is "outside" (0) and the emitter is
 * outside too, it is not muffled either. Everything else is the game's own code.
 * Second call site: exe+0x104A2BF (in exe+0x104A2B0, the per-listener choice of the active volume, rbx = listener
 * component) calls FAkAudioDevice::Get (exe+0x1034AB0); for the listener given by "skip <hex>" we return 0 and the
 * function exits — hero 2's listener hears (its listener flag +0x2F0 stays set) but does not choose the active volume.
 * Lua: package.loadlib(DLL, "ln2_aud")(); request native/aud_req.txt: "hook" | "unhook" | "b <volume hex> <on 0/1>"
 *      | "c <hero-2 AkComponent hex> <on 0/1>" (zone read live from comp+0x474 at each decision) | "skip <listener hex>"
 * response native/aud_out.txt.
 * Build: x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch_aud.dll ln2couch_aud.c -Wl,--kill-at
 */
#define AUD_OUT "ue4ss/Mods/LN2Couch/native/aud_out.txt"
#define AUD_REQ "ue4ss/Mods/LN2Couch/native/aud_req.txt"
typedef void *(*WeakGetFn)(void *);
static WeakGetFn audv_get = 0;
static void *audv_B = 0;
static unsigned char *audv_C = 0;   /* hero 2 AkComponent: its zone is read live (comp+0x474) */
static volatile int audv_on = 0;
static unsigned char *audv_tramp = 0;
static unsigned char audv_orig[2][5];
static int audv_hooked = 0;
static long long audv_hits = 0, audv_toB = 0;
#define NS 2
static const int SITE[NS] = {R_AUD_SITE1, R_AUD_SITE2};
static const int TARGET[NS] = {R_WEAKGET, R_AK_DEVICE};
static const uint32_t VOLOFF[1] = {0x474};
typedef void *(*DevGetFn)(void);
static DevGetFn audv_dev = 0;
static void *audv_skip = 0;
static long long audv_skipped = 0;
/* v7.51: звуки, чей источник принадлежит герою 2, — всегда в его зоне (у Шестой-игрока зона части её звуковых
   компонентов не ведётся: журнал v7.50 — на чердаке 27 звуков, ни один не совпал с её зоной) */
static void *volatile audv_ownc[16]; static volatile int audv_nown = 0;   /* звуковые компоненты героя 2 */
static long long audv_e0 = 0, audv_other = 0, audv_own = 0;
static void *audv_last[8][4]; static volatile int audv_lastn = 0;   /* последние «чужие» звуки: источник, его зона, активная, героя 2 */
void *__cdecl aud_pick(void *activeWeak, unsigned char *comp, int site)
{
    void *A = audv_get(activeWeak);
    if (!audv_on || !comp) return A;
    audv_hits++;
    void *E = audv_get(comp + VOLOFF[site]);
    if (E == A) return A;
    void *B = audv_B;
    if (audv_C) {
        MEMORY_BASIC_INFORMATION mi;
        if (VirtualQuery(audv_C + VOLOFF[0], &mi, sizeof mi) && mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
            B = audv_get(audv_C + VOLOFF[0]);
        else return A;
    }
    if (E == B) { audv_toB++; return B; }
    for (int i = 0; i < audv_nown; i++) if (audv_ownc[i] == (void *)comp) { audv_own++; return B ? B : A; }
    if (!E) audv_e0++; else audv_other++;
    { int k = audv_lastn & 7; audv_last[k][0] = comp; audv_last[k][1] = E; audv_last[k][2] = A; audv_last[k][3] = B; audv_lastn++; }
    return A;
}
void *__cdecl aud_dev(void *listener)
{
    if (audv_skip && listener == audv_skip) { audv_skipped++; return 0; }
    return audv_dev();
}
/* stub0: instead of WeakGet, the emitter AkComponent is in r14; stub1: instead of FAkAudioDevice::Get, listener in rbx */
__asm__(
    ".globl aud_stub0\n aud_stub0:\n mov %r14, %rdx\n xor %r8d, %r8d\n jmp aud_pick\n"
    ".globl aud_stub1\n aud_stub1:\n mov %rbx, %rcx\n jmp aud_dev\n");
extern void aud_stub0(void);
extern void aud_stub1(void);
static unsigned char *alloc_near(unsigned char *base)
{
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t g = si.dwAllocationGranularity;
    for (uintptr_t d = 0x1000000; d < 0x70000000; d += g * 16) {
        unsigned char *p = (unsigned char *)VirtualAlloc((void *)(((uintptr_t)base - d) & ~(g - 1)), 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
        p = (unsigned char *)VirtualAlloc((void *)(((uintptr_t)base + 0x6000000 + d) & ~(g - 1)), 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return 0;
}
static int patch5(unsigned char *at, const unsigned char *bytes)
{
    DWORD old;
    if (!VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy(at, bytes, 5);
    VirtualProtect(at, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
    return 1;
}
__declspec(dllexport) int ln2_aud(void *L)
{
    (void)L;
    FILE *out = fopen(AUD_OUT, "w");
    if (!out) return 0;
    FILE *rq = fopen(AUD_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    char cmd[16] = {0}; unsigned long long b = 0; int on = 0;
    int n = fscanf(rq, "%15s %llx %d", cmd, &b, &on);
    /* v7.55: «U» — список источников (по адресу в строке) после первой строки */
    static unsigned long long ulist[512]; int un = 0;
    if (n >= 1 && !strcmp(cmd, "U")) { unsigned long long a; while (un < 512 && fscanf(rq, "%llx", &a) == 1) ulist[un++] = a; }
    fclose(rq);
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    audv_get = (WeakGetFn)(RA(R_WEAKGET));
    audv_dev = (DevGetFn)(RA(R_AK_DEVICE));
    if (n >= 1 && !strcmp(cmd, "hook")) {
        if (audv_hooked) { fprintf(out, "OK уже\n"); fclose(out); return 0; }
        if (!RA(R_WEAKGET)) { fprintf(out, "ERR не та версия игры (get)\n"); fclose(out); return 0; }
        for (int i = 0; i < NS; i++) {
            unsigned char *at = RA(SITE[i]);
            if (!at || !RA(TARGET[i])) { fprintf(out, "ERR не та версия игры (место %d)\n", i); fclose(out); return 0; }
            int32_t rel = *(int32_t *)(at + 1);
            if (at[0] != 0xE8 || at + 5 + rel != RA(TARGET[i])) { fprintf(out, "ERR не та версия игры (место %d)\n", i); fclose(out); return 0; }
        }
        if (!audv_tramp) audv_tramp = alloc_near(base);
        if (!audv_tramp) { fprintf(out, "ERR нет памяти рядом с игрой\n"); fclose(out); return 0; }
        void *stubs[NS] = {(void *)aud_stub0, (void *)aud_stub1};
        for (int i = 0; i < NS; i++) {
            unsigned char *t = audv_tramp + i * 16;
            t[0] = 0xFF; t[1] = 0x25; *(int32_t *)(t + 2) = 0; *(void **)(t + 6) = stubs[i];
        }
        FlushInstructionCache(GetCurrentProcess(), audv_tramp, 64);
        for (int i = 0; i < NS; i++) {
            unsigned char *at = RA(SITE[i]);
            int64_t rel = (int64_t)((audv_tramp + i * 16) - (at + 5));
            if (rel > 0x7fffffffLL || rel < -0x80000000LL) { fprintf(out, "ERR далеко\n"); fclose(out); return 0; }
            memcpy(audv_orig[i], at, 5);
        }
        for (int i = 0; i < NS; i++) {
            unsigned char *at = RA(SITE[i]);
            unsigned char nb[5]; nb[0] = 0xE8; *(int32_t *)(nb + 1) = (int32_t)((audv_tramp + i * 16) - (at + 5));
            if (!patch5(at, nb)) { fprintf(out, "ERR защита памяти\n"); fclose(out); return 0; }
        }
        audv_hooked = 1;
        fprintf(out, "OK hook\n");
    } else if (n >= 1 && !strcmp(cmd, "unhook")) {
        if (audv_hooked) for (int i = 0; i < NS; i++) patch5(RA(SITE[i]), audv_orig[i]);
        audv_hooked = 0; audv_on = 0;
        fprintf(out, "OK unhook\n");
    } else if (n >= 3 && !strcmp(cmd, "b")) {
        audv_B = (void *)(uintptr_t)b; audv_C = 0; audv_on = on ? 1 : 0;
        fprintf(out, "OK b %llx on %d hits %lld toB %lld\n", b, audv_on, audv_hits, audv_toB);
    } else if (n >= 3 && !strcmp(cmd, "c")) {
        audv_C = (unsigned char *)(uintptr_t)b; audv_B = 0; audv_on = on ? 1 : 0;
        fprintf(out, "OK c %llx on %d hits %lld toB %lld\n", b, audv_on, audv_hits, audv_toB);
    } else if (n >= 2 && !strcmp(cmd, "o")) {
        if (!b) audv_nown = 0; else if (audv_nown < 16) { audv_ownc[audv_nown] = (void *)(uintptr_t)b; audv_nown++; }
        fprintf(out, "OK o %d own %lld e0 %lld other %lld hits %lld toB %lld\n", audv_nown, audv_own, audv_e0, audv_other, audv_hits, audv_toB);
    } else if (n >= 2 && !strcmp(cmd, "u")) {
        /* v7.55: пересчитать приглушение ОДНОГО источника: exe+0x104AB90(comp, 1) — как обёртка игры 0x103B210.
           «r» (цикл 0x104C3F0) уронил игру: в конце он зовёт то же для device+0x3A8 без проверки — там было пусто
           (дамп 19:10:45: чтение 0x2F0 в 0x104ABA3, rcx = 0) */
        typedef void (*MuteFn)(void *comp, char flag);
        unsigned char *c = (unsigned char *)(uintptr_t)b;
        if (!RA(R_AUD_MUTE)) fprintf(out, "ERR не та версия игры (источник)\n");
        else if (!c || !readable(c, 0x480)) fprintf(out, "ERR нет источника\n");
        else { ((MuteFn)(RA(R_AUD_MUTE)))(c, 1); fprintf(out, "OK u hits %lld toB %lld own %lld\n", audv_hits, audv_toB, audv_own); }
    } else if (n >= 1 && !strcmp(cmd, "U")) {
        typedef void (*MuteFn)(void *comp, char flag);
        if (!RA(R_AUD_MUTE)) fprintf(out, "ERR не та версия игры (источник)\n");
        else {
            int done = 0;
            for (int i = 0; i < un; i++) { unsigned char *c = (unsigned char *)(uintptr_t)ulist[i]; if (c && readable(c, 0x480)) { ((MuteFn)(RA(R_AUD_MUTE)))(c, 1); done++; } }
            fprintf(out, "OK U %d/%d hits %lld toB %lld own %lld\n", done, un, audv_hits, audv_toB, audv_own);
        }
    } else if (n >= 1 && !strcmp(cmd, "r")) {
        /* v7.53: пересчитать приглушение ВСЕХ источников (как игра при смене активной зоны): exe+0x104C3F0(device, 1)
           обходит зарегистрированные источники (device+0x408) и зовёт exe+0x104AB90 для каждого. Нужно, когда меняется
           зона героя 2: игра пересчитывает источник только при его переходе между зонами или при смене активной зоны */
        typedef void (*RefreshFn)(void *dev, char flag);
        void *dev = audv_dev ? audv_dev() : 0;
        if (!RA(R_AUD_REFRESH)) fprintf(out, "ERR не та версия игры (пересчёт)\n");
        else if (!dev) fprintf(out, "ERR нет звукового устройства\n");
        else { ((RefreshFn)(RA(R_AUD_REFRESH)))(dev, 1); fprintf(out, "OK r hits %lld toB %lld own %lld\n", audv_hits, audv_toB, audv_own); }
    } else if (n >= 1 && !strcmp(cmd, "s")) {
        fprintf(out, "OK s on %d C %p B %p own %d/%lld e0 %lld other %lld hits %lld toB %lld\n", audv_on, (void *)audv_C, audv_B, audv_nown, audv_own, audv_e0, audv_other, audv_hits, audv_toB);
        int m = audv_lastn < 8 ? audv_lastn : 8;
        for (int i = 0; i < m; i++) fprintf(out, "чужой %p зона %p активная %p героя2 %p\n", audv_last[i][0], audv_last[i][1], audv_last[i][2], audv_last[i][3]);
    } else if (n >= 2 && !strcmp(cmd, "skip")) {
        audv_skip = (void *)(uintptr_t)b;
        fprintf(out, "OK skip %llx skipped %lld\n", b, audv_skipped);
    } else fprintf(out, "ERR команда\n");
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_stream
   v7.31: ПОДГРУЗКА ДЛЯ ДВОИХ — системно. Игра выбирает части уровня по зоне подгрузки, куда последним вошёл Моно, и
   прячет/выгружает остальные через машину состояний частей (у каждой части объект состояния, rdi+0x30 = ULevelStreaming):
   «спрятать» exe+0x1291830 → SetShouldBeVisible(false) (вызов exe+0x2BADE50 в exe+0x1291884),
   «выгрузить» exe+0x1291920 → ULevelStreaming::SetShouldBeLoaded(false) (виртуальный +0x278, вызов в exe+0x1291952).
   Мод больше не возвращает часть ПОСЛЕ выгрузки (мигание, «не держу 20 с» — пол пропадал под Шестой): в этих двух местах
   для частей из списка «нужны второму герою» (Lua: зоны подгрузки, где стоит Шестая) игра получает true вместо false —
   часть остаётся загруженной и видимой. Список пуст — поведение игры без изменений. */
#define STR_OUT "ue4ss/Mods/LN2Couch/native/stream_out.txt"
#define STR_REQ "ue4ss/Mods/LN2Couch/native/stream_req.txt"
#define STR_MAX 64
static void *volatile str_keep[STR_MAX];
static volatile int str_n = 0;
static int str_hooked = 0;
static unsigned char *str_tramp = 0;
static unsigned char str_origA[5], str_origB[6], str_origC[5], str_origD[6];
static int str_hookedCD = 0;
static volatile long long str_keptHide = 0, str_keptUnload = 0, str_seenHide = 0, str_seenUnload = 0;
/* v0.9.325: ПАМЯТЬ ЖЕЛАНИЙ ИГРЫ. Каждая задача машины частей (показать / спрятать / загрузить / выгрузить) выполняется
   ОДИН раз и ставит себе «сделано» (+0x28). Когда перехват оставлял часть видимой/загруженной вместо «спрятать/выгрузить»,
   игра считала дело сделанным и больше не повторяла — после снятия удержания часть так и оставалась (журнал 21:02:21:
   LVL_4_117 в списке «для Шестой», кооператив выключился, стена детской перед камерой Моно навсегда; мост hz13).
   Теперь все четыре места пишут последнее желание игры по каждой части, а при снятии части из списка удержания
   (команда keep) DLL сразу применяет то, чего игра хотела последним. vis/load: -1 — не знаем, 0 — спрятать/выгрузить,
   1 — показать/загрузить; vt — таблица виртуальных функций части при записи (проверка, что объект тот же). */
#define STR_WMAX 256
typedef struct { void *lvl; void *vt; signed char vis, load; } StrWish;
static StrWish str_wish[STR_WMAX];
static int str_wn = 0, str_wnext = 0;
static volatile long long str_applied = 0;
static StrWish *str_wishOf(void *lvl, int create)
{
    for (int i = 0; i < str_wn; i++) if (str_wish[i].lvl == lvl) return &str_wish[i];
    if (!create) return 0;
    StrWish *w;
    if (str_wn < STR_WMAX) w = &str_wish[str_wn++];
    else { w = &str_wish[str_wnext]; str_wnext = (str_wnext + 1) % STR_WMAX; }
    w->lvl = lvl; w->vt = 0; w->vis = -1; w->load = -1;
    return w;
}
/* kind: 0 спрятать, 1 выгрузить, 2 показать, 3 загрузить */
void __cdecl str_note(void *lvl, int kind)
{
    if (!lvl || !readable(lvl, 8)) return;
    StrWish *w = str_wishOf(lvl, 1);
    w->vt = *(void **)lvl;
    if (kind == 0) w->vis = 0; else if (kind == 2) w->vis = 1;
    else if (kind == 1) w->load = 0; else if (kind == 3) w->load = 1;
}
int __cdecl str_has(void *lvl, int kind)
{
    str_note(lvl, kind);
    if (kind) str_seenUnload++; else str_seenHide++;
    int n = str_n;
    for (int i = 0; i < n && i < STR_MAX; i++) if (str_keep[i] == lvl) { if (kind) str_keptUnload++; else str_keptHide++; return 1; }
    return 0;
}
void *str_realVis = 0;
__asm__(
    /* A: вместо call SetShouldBeVisible(level=rcx, dl=0) */
    ".globl str_stubA\n str_stubA:\n"
    " push %rcx\n push %rdx\n push %r8\n push %r9\n push %r10\n push %r11\n sub $0x28, %rsp\n"
    " xor %edx, %edx\n call str_has\n"
    " add $0x28, %rsp\n pop %r11\n pop %r10\n pop %r9\n pop %r8\n pop %rdx\n pop %rcx\n"
    " test %eax, %eax\n jz 1f\n mov $1, %dl\n"
    "1:\n jmp *str_realVis(%rip)\n"
    /* B: вместо call [rax+0x278] = SetShouldBeLoaded(level=rcx, edx=0) */
    ".globl str_stubB\n str_stubB:\n"
    " push %rcx\n push %rdx\n push %r8\n push %r9\n push %r10\n push %r11\n sub $0x28, %rsp\n"
    " mov $1, %edx\n call str_has\n"
    " add $0x28, %rsp\n pop %r11\n pop %r10\n pop %r9\n pop %r8\n pop %rdx\n pop %rcx\n"
    " test %eax, %eax\n jz 2f\n mov $1, %edx\n"
    "2:\n mov (%rcx), %rax\n jmp *0x278(%rax)\n"
    /* C: вместо call SetShouldBeVisible(level=rcx, dl=1) — записать «показать» и вызвать как было */
    ".globl str_stubC\n str_stubC:\n"
    " push %rcx\n push %rdx\n push %r8\n push %r9\n push %r10\n push %r11\n sub $0x28, %rsp\n"
    " mov $2, %edx\n call str_note\n"
    " add $0x28, %rsp\n pop %r11\n pop %r10\n pop %r9\n pop %r8\n pop %rdx\n pop %rcx\n"
    " jmp *str_realVis(%rip)\n"
    /* D: вместо call [rax+0x278] = SetShouldBeLoaded(level=rcx, dl=1) — записать «загрузить» и вызвать как было */
    ".globl str_stubD\n str_stubD:\n"
    " push %rcx\n push %rdx\n push %r8\n push %r9\n push %r10\n push %r11\n sub $0x28, %rsp\n"
    " mov $3, %edx\n call str_note\n"
    " add $0x28, %rsp\n pop %r11\n pop %r10\n pop %r9\n pop %r8\n pop %rdx\n pop %rcx\n"
    " mov (%rcx), %rax\n jmp *0x278(%rax)\n");
extern void str_stubA(void);
extern void str_stubB(void);
extern void str_stubC(void);
extern void str_stubD(void);
__declspec(dllexport) int ln2_stream(void *L)
{
    (void)L;
    FILE *out = fopen(STR_OUT, "w");
    if (!out) return 0;
    FILE *rq = fopen(STR_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    char cmd[16] = {0};
    if (fscanf(rq, "%15s", cmd) != 1) { fclose(rq); fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    if (!strcmp(cmd, "hook")) {
        fclose(rq);
        if (str_hooked) { fprintf(out, "OK уже\n"); fclose(out); return 0; }
        static const unsigned char SIG_A[20] = {0x48,0x8b,0x4f,0x40,0x48,0x8b,0xd0,0xe8,0x52,0x63,0x00,0x00,0x48,0x8b,0x4f,0x30,0x33,0xd2,0xe8,0xc7};
        static const unsigned char SIG_B[16] = {0x48,0x8b,0x4f,0x30,0x33,0xd2,0x48,0x8b,0x01,0xff,0x90,0x78,0x02,0x00,0x00,0x48};
        unsigned char *a = RA(R_LVL_SITE_HIDE), *b = RA(R_LVL_SITE_UNLOAD);
        if (!a || !b || memcmp(a - 18, SIG_A, 8) || memcmp(a - 6, SIG_A + 12, 7) || a + 5 + *(int32_t *)(a + 1) != RA(R_LVL_SETVIS)) { fprintf(out, "ERR не та версия игры (спрятать)\n"); fclose(out); return 0; }
        if (memcmp(b - 9, SIG_B, 16)) { fprintf(out, "ERR не та версия игры (выгрузить)\n"); fclose(out); return 0; }
        /* v0.9.325: «показать» (0x129180F, call SetShouldBeVisible dl=1) и «загрузить» (0x12918D2, call [rax+0x278] dl=1) */
        unsigned char *c = RA(R_LVL_SITE_SHOW), *dd = RA(R_LVL_SITE_LOAD);
        static const unsigned char SIG_D[6] = {0xff,0x90,0x78,0x02,0x00,0x00};
        int haveCD = c && dd && c[0] == 0xE8 && c + 5 + *(int32_t *)(c + 1) == RA(R_LVL_SETVIS) && !memcmp(dd, SIG_D, 6);
        str_realVis = RA(R_LVL_SETVIS);
        if (!str_tramp) str_tramp = alloc_near(base);
        if (!str_tramp) { fprintf(out, "ERR нет памяти рядом с игрой\n"); fclose(out); return 0; }
        void *stubs[4] = {(void *)str_stubA, (void *)str_stubB, (void *)str_stubC, (void *)str_stubD};
        for (int i = 0; i < 4; i++) { unsigned char *t = str_tramp + i * 16; t[0] = 0xFF; t[1] = 0x25; *(int32_t *)(t + 2) = 0; *(void **)(t + 6) = stubs[i]; }
        FlushInstructionCache(GetCurrentProcess(), str_tramp, 64);
        memcpy(str_origA, a, 5); memcpy(str_origB, b, 6);
        if (haveCD) {
            memcpy(str_origC, c, 5); memcpy(str_origD, dd, 6);
            unsigned char nc[5]; nc[0] = 0xE8; *(int32_t *)(nc + 1) = (int32_t)((str_tramp + 32) - (c + 5));
            unsigned char nd[6]; nd[0] = 0xE8; *(int32_t *)(nd + 1) = (int32_t)((str_tramp + 48) - (dd + 5)); nd[5] = 0x90;
            DWORD o2;
            if (patch5(c, nc) && VirtualProtect(dd, 6, PAGE_EXECUTE_READWRITE, &o2)) {
                memcpy(dd, nd, 6); VirtualProtect(dd, 6, o2, &o2); FlushInstructionCache(GetCurrentProcess(), dd, 6);
                str_hookedCD = 1;
            } else patch5(c, str_origC);
        }
        unsigned char na[5]; na[0] = 0xE8; *(int32_t *)(na + 1) = (int32_t)(str_tramp - (a + 5));
        unsigned char nb[6]; nb[0] = 0xE8; *(int32_t *)(nb + 1) = (int32_t)((str_tramp + 16) - (b + 5)); nb[5] = 0x90;
        DWORD old;
        if (!VirtualProtect(b, 6, PAGE_EXECUTE_READWRITE, &old)) { fprintf(out, "ERR защита памяти\n"); fclose(out); return 0; }
        memcpy(b, nb, 6); VirtualProtect(b, 6, old, &old); FlushInstructionCache(GetCurrentProcess(), b, 6);
        if (!patch5(a, na)) { fprintf(out, "ERR защита памяти\n"); fclose(out); return 0; }
        str_hooked = 1;
        fprintf(out, "OK hook%s\n", str_hookedCD ? " (+показать/загрузить: память желаний)" : " (без памяти желаний: места «показать/загрузить» не найдены)");
    } else if (!strcmp(cmd, "keep")) {
        int n = 0; unsigned long long v; void *tmp[STR_MAX];
        while (n < STR_MAX && fscanf(rq, "%llx", &v) == 1) tmp[n++] = (void *)(uintptr_t)v;
        fclose(rq);
        /* v0.9.325: части, которые уходят из списка, — получают последнее желание игры (если оно — спрятать/выгрузить) */
        void *gone[STR_MAX]; int ng = 0;
        for (int i = 0; i < str_n && i < STR_MAX; i++) {
            int still = 0; for (int j = 0; j < n; j++) if (tmp[j] == str_keep[i]) still = 1;
            if (!still) gone[ng++] = str_keep[i];
        }
        str_n = 0;
        for (int i = 0; i < n; i++) str_keep[i] = tmp[i];
        str_n = n;
        int hid = 0, unl = 0;
        if (str_hookedCD) for (int i = 0; i < ng; i++) {
            StrWish *w = str_wishOf(gone[i], 0);
            if (!w || !readable(gone[i], 8) || *(void **)gone[i] != w->vt) continue;
            if (w->vis == 0) { ((void (*)(void *, char))str_realVis)(gone[i], 0); hid++; }
            if (w->load == 0) { void **vt = *(void ***)gone[i]; ((void (*)(void *, char))vt[0x278 / 8])(gone[i], 0); unl++; }
        }
        str_applied += hid + unl;
        fprintf(out, "OK keep %d | спрятать: всего %lld, оставлено %lld | выгрузить: всего %lld, оставлено %lld | снято %d: игре вернул спрятать %d, выгрузить %d\n",
            n, str_seenHide, str_keptHide, str_seenUnload, str_keptUnload, ng, hid, unl);
    } else if (!strcmp(cmd, "forget")) {
        /* новый мир: части прежнего удалены — память желаний не применять к ним */
        fclose(rq);
        str_n = 0; str_wn = 0; str_wnext = 0;
        fprintf(out, "OK forget\n");
    } else if (!strcmp(cmd, "unhook")) {
        fclose(rq);
        str_n = 0;
        if (str_hooked) {
            unsigned char *a = RA(R_LVL_SITE_HIDE), *b = RA(R_LVL_SITE_UNLOAD); DWORD old;
            patch5(a, str_origA);
            if (VirtualProtect(b, 6, PAGE_EXECUTE_READWRITE, &old)) { memcpy(b, str_origB, 6); VirtualProtect(b, 6, old, &old); FlushInstructionCache(GetCurrentProcess(), b, 6); }
            if (str_hookedCD) {
                unsigned char *c = RA(R_LVL_SITE_SHOW), *dd = RA(R_LVL_SITE_LOAD);
                patch5(c, str_origC);
                if (VirtualProtect(dd, 6, PAGE_EXECUTE_READWRITE, &old)) { memcpy(dd, str_origD, 6); VirtualProtect(dd, 6, old, &old); FlushInstructionCache(GetCurrentProcess(), dd, 6); }
                str_hookedCD = 0;
            }
        }
        str_hooked = 0;
        fprintf(out, "OK unhook\n");
    } else { fclose(rq); fprintf(out, "ERR команда\n"); }
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_pe */
/* v8.20: вызов UFunction у объекта через UObject::ProcessEvent (vtable +0x228, журнал UE4SS «UObject::ProcessEvent =
   0x228») с ГОТОВЫМ буфером параметров. Нужен для зеркала подписок на доску героя: Lua не может передать делегат
   (опыт bk55: вызов из Lua с делегатом-таблицей — фатал 02:48:40). Lua из перехвата BindOnValueChanged отдаёт адрес
   буфера параметров самой игры (он жив, пока идёт исходный вызов), объект-доску Шестой и функцию.
   Запрос pe_req.txt: строки «call <объект> <функция> <параметры> <размер>» (hex, размер — dec).
   Проверки: объект и функция живы по таблице объектов (как «alive»), таблица функций объекта — внутри exe,
   буфер читаем. */
#define PE_REQ "ue4ss/Mods/LN2Couch/native/pe_req.txt"
#define PE_OUT "ue4ss/Mods/LN2Couch/native/pe_out.txt"
static int pe_alive(unsigned char *base, unsigned char *o)
{
    if (!ext_rvOK(o, 0x10)) return 0;
    int idx = *(int *)(o + 0xC);
    int num = *(int *)(RA(R_GUOBJ_NUM));
    unsigned char **chunks = *(unsigned char ***)(RA(R_GUOBJ_CHUNKS));
    if (idx < 0 || idx >= num || !ext_rvOK(chunks, sizeof(void *) * (size_t)((idx >> 16) + 1))) return 0;
    unsigned char *item = chunks[idx >> 16];
    if (!ext_rvOK(item, (size_t)((idx & 0xFFFF) + 1) * 24)) return 0;
    item += (size_t)(idx & 0xFFFF) * 24;
    if (*(unsigned char **)item != o) return 0;
    long fl = *(volatile long *)(item + 8);
    return (fl & ((1L << 29) | (1L << 28))) == 0;
}
typedef void (*PE_FN)(void *obj, void *fn, void *params);
__declspec(dllexport) int ln2_pe(void *L)
{
    (void)L;
    FILE *out = fopen(PE_OUT, "w");
    if (!out) return 0;
    FILE *rq = fopen(PE_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    if (!RA(R_GUOBJ_NUM)) { fprintf(out, "ERR не та версия игры\n"); fclose(out); fclose(rq); return 0; }
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)(base + dh->e_lfanew);
    unsigned char *lo = base, *hi = base + nh->OptionalHeader.SizeOfImage;
    char cmd[16]; unsigned long long o, f, p; int sz;
    while (fscanf(rq, "%15s %llx %llx %llx %d", cmd, &o, &f, &p, &sz) == 5) {
        unsigned char *obj = (unsigned char *)(uintptr_t)o, *fn = (unsigned char *)(uintptr_t)f, *par = (unsigned char *)(uintptr_t)p;
        if (strcmp(cmd, "call")) { fprintf(out, "ERR команда\n"); continue; }
        if (!pe_alive(base, obj)) { fprintf(out, "ERR объект не жив\n"); continue; }
        if (!pe_alive(base, fn)) { fprintf(out, "ERR функция не жива\n"); continue; }
        if (sz <= 0 || sz > 4096 || !ext_rvOK(par, (size_t)sz)) { fprintf(out, "ERR параметры\n"); continue; }
        void **vt = *(void ***)obj;
        if (!ext_rvOK(vt, 0x230)) { fprintf(out, "ERR таблица функций\n"); continue; }
        unsigned char *pe = (unsigned char *)vt[0x228 / 8];
        if (pe < lo || pe >= hi) { fprintf(out, "ERR ProcessEvent вне exe\n"); continue; }
        ((PE_FN)pe)(obj, fn, par);
        fprintf(out, "OK\n");
    }
    fclose(rq);
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_chalk */
/* v8.22: записи подписок на доску героя (для повтора на доске Шестой, в том числе позже — новая Шестая появляется
   после подписок). Ключ (FChalkboardSectionKey, со строками/массивами) копируется глубоко самой игрой:
   UChalkboardBlueprintsLibrary.MakeChalkboardSectionKey(Value) → ReturnValue (наш буфер; копия наша навсегда).
   chalk_req.txt, строки:
     rec <id> <key> <cb> <mkFn> <libCDO> <keySize> <retOff> <cbSize>  — запомнить: глубокая копия ключа + делегат
     play <dst> <bindFn> <id> <cbOff>                                — вызвать bindFn у dst с записью id
     drop <id>
     alive <id>                                                         — объект делегата записи жив?
   Ответ chalk_out.txt — строка на запрос. */
#define CH_REQ "ue4ss/Mods/LN2Couch/native/chalk_req.txt"
#define CH_OUT "ue4ss/Mods/LN2Couch/native/chalk_out.txt"
#define CH_MAX 512
static struct { int used; unsigned char *buf; int keySize, cbSize; } g_ch[CH_MAX];
static PE_FN ch_pe(unsigned char *base, unsigned char *obj)
{
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)(base + dh->e_lfanew);
    unsigned char *lo = base, *hi = base + nh->OptionalHeader.SizeOfImage;
    void **vt = *(void ***)obj;
    if (!ext_rvOK(vt, 0x230)) return NULL;
    unsigned char *pe = (unsigned char *)vt[0x228 / 8];
    if (pe < lo || pe >= hi) return NULL;
    return (PE_FN)pe;
}
static int ch_idx_alive(unsigned char *base, int idx)
{
    int num = *(int *)(RA(R_GUOBJ_NUM));
    unsigned char **chunks = *(unsigned char ***)(RA(R_GUOBJ_CHUNKS));
    if (idx <= 0 || idx >= num || !ext_rvOK(chunks, sizeof(void *) * (size_t)((idx >> 16) + 1))) return 0;
    unsigned char *item = chunks[idx >> 16];
    if (!ext_rvOK(item, (size_t)((idx & 0xFFFF) + 1) * 24)) return 0;
    item += (size_t)(idx & 0xFFFF) * 24;
    if (!*(unsigned char **)item) return 0;
    long fl = *(volatile long *)(item + 8);
    return (fl & ((1L << 29) | (1L << 28))) == 0;
}
__declspec(dllexport) int ln2_chalk(void *L)
{
    (void)L;
    FILE *out = fopen(CH_OUT, "w");
    if (!out) return 0;
    FILE *rq = fopen(CH_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    if (!RA(R_GUOBJ_NUM)) { fprintf(out, "ERR не та версия игры\n"); fclose(out); fclose(rq); return 0; }
    char line[512];
    while (fgets(line, sizeof line, rq)) {
        char cmd[16] = {0}; unsigned long long a[8] = {0};
        int n = sscanf(line, "%15s %llx %llx %llx %llx %llx %llx %llx %llx", cmd, &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &a[6], &a[7]);
        if (n < 2) continue;
        if (!strcmp(cmd, "rec") && n >= 9) {
            int id = (int)a[0]; unsigned char *key = (unsigned char *)(uintptr_t)a[1], *cb = (unsigned char *)(uintptr_t)a[2];
            unsigned char *mk = (unsigned char *)(uintptr_t)a[3], *lib = (unsigned char *)(uintptr_t)a[4];
            int ks = (int)a[5], ro = (int)a[6], cs = (int)a[7];
            if (id < 0 || id >= CH_MAX || ks <= 0 || ks > 1024 || ro < ks || ro > 2048 || cs != 16) { fprintf(out, "ERR параметры\n"); continue; }
            if (!ext_rvOK(key, (size_t)ks) || !ext_rvOK(cb, 16)) { fprintf(out, "ERR память\n"); continue; }
            if (!pe_alive(base, mk) || !pe_alive(base, lib)) { fprintf(out, "ERR функция/библиотека\n"); continue; }
            PE_FN pe = ch_pe(base, lib); if (!pe) { fprintf(out, "ERR ProcessEvent\n"); continue; }
            unsigned char *tmp = (unsigned char *)calloc(1, (size_t)ro + (size_t)ks + 64);
            unsigned char *rec = (unsigned char *)calloc(1, (size_t)ks + 16 + 16);
            if (!tmp || !rec) { free(tmp); free(rec); fprintf(out, "ERR память\n"); continue; }
            memcpy(tmp, key, (size_t)ks);              /* мелкая копия: живёт, пока идёт исходный вызов */
            pe(lib, mk, tmp);                          /* ReturnValue = глубокая копия Value */
            memcpy(rec, tmp + ro, (size_t)ks);         /* глубокая копия — наша (без деструктора) */
            memcpy(rec + ks, cb, 16);
            free(tmp);                                 /* мелкая копия: только память буфера, без освобождения строк */
            if (g_ch[id].used) free(g_ch[id].buf);     /* старая запись: строки копии оставляем (крошечная утечка) */
            g_ch[id].used = 1; g_ch[id].buf = rec; g_ch[id].keySize = ks; g_ch[id].cbSize = 16;
            fprintf(out, "OK\n");
        } else if (!strcmp(cmd, "play") && n >= 5) {
            unsigned char *dst = (unsigned char *)(uintptr_t)a[0], *fn = (unsigned char *)(uintptr_t)a[1];
            int id = (int)a[2], cbOff = (int)a[3];
            if (id < 0 || id >= CH_MAX || !g_ch[id].used) { fprintf(out, "ERR нет записи\n"); continue; }
            if (cbOff != g_ch[id].keySize) { fprintf(out, "ERR раскладка\n"); continue; }
            if (!pe_alive(base, dst) || !pe_alive(base, fn)) { fprintf(out, "ERR объект/функция\n"); continue; }
            int oi = *(int *)(g_ch[id].buf + g_ch[id].keySize);
            if (!ch_idx_alive(base, oi)) { fprintf(out, "DEAD\n"); continue; }
            PE_FN pe = ch_pe(base, dst); if (!pe) { fprintf(out, "ERR ProcessEvent\n"); continue; }
            pe(dst, fn, g_ch[id].buf);
            fprintf(out, "OK\n");
        } else if (!strcmp(cmd, "alive")) {
            int id = (int)a[0];
            if (id < 0 || id >= CH_MAX || !g_ch[id].used) { fprintf(out, "NO\n"); continue; }
            fprintf(out, ch_idx_alive(base, *(int *)(g_ch[id].buf + g_ch[id].keySize)) ? "OK\n" : "DEAD\n");
        } else if (!strcmp(cmd, "idx")) {
            /* v8.24: жив ли объект с этим индексом таблицы (для проверки делегата, не читая имён) */
            fprintf(out, ch_idx_alive(base, (int)a[0]) ? "OK\n" : "NO\n");
        } else if (!strcmp(cmd, "drop")) {
            int id = (int)a[0];
            if (id >= 0 && id < CH_MAX && g_ch[id].used) { free(g_ch[id].buf); g_ch[id].used = 0; }
            fprintf(out, "OK\n");
        } else fprintf(out, "ERR команда\n");
    }
    fclose(rq); fclose(out);
    return 0;
}

/* ======================================================================= ln2_retarget */
/*
 * v8.45: an enemy's UTargetAnalyzer keeps its target until it is unavailable (exe+0x111F4E0). Lua masks the current
 * target's pawn type out of mTargetablePawns, then calls this: the game's own "drop target" (exe+0x110B8C0) and
 * "choose target" (exe+0x11137A0) on that analyzer, both taking only the analyzer — exactly what the game's tick does
 * when the target becomes unavailable. Lua restores the mask right after. Game thread only (Lua tick).
 *   request  native/rt_req.txt : "<analyzer hex> <object index>"
 *   response native/rt_out.txt : "OK" | "ERR <why>"
 */
#define RT_REQ "ue4ss/Mods/LN2Couch/native/rt_req.txt"
#define RT_OUT "ue4ss/Mods/LN2Couch/native/rt_out.txt"
typedef void (*TaFn)(void *ta);
__declspec(dllexport) int ln2_retarget(void *L)
{
    (void)L;
    FILE *out = fopen(RT_OUT, "w"); if (!out) return 0;
    FILE *rq = fopen(RT_REQ, "r"); if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned long long a = 0; int idx = -1;
    int n = fscanf(rq, "%llx %d", &a, &idx); fclose(rq);
    if (n != 2 || !a) { fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    if (!readable(RA(R_TA_DROP), 16) || !RA(R_TA_DROP) || !readable(RA(R_TA_CHOOSE), 16) || !RA(R_TA_CHOOSE)) {
        fprintf(out, "ERR не та версия игры\n"); fclose(out); return 0;
    }
    void *ta = (void *)(uintptr_t)a;
    if (!readable(ta, 0x100) || *(int *)((char *)ta + 0xC) != idx || (g_uoaOk && !uoAlive(ta, idx))) { fprintf(out, "ERR анализатор не жив\n"); fclose(out); return 0; }
    ((TaFn)(RA(R_TA_DROP)))(ta);
    ((TaFn)(RA(R_TA_CHOOSE)))(ta);
    fprintf(out, "OK\n"); fclose(out);
    return 0;
}

/* ======================================================================= ln2_addcand */
/*
 * v8.59: Six is seen and identified by the enemy, but never becomes a target candidate (UTargetAnalyzer +0xC8),
 * though all conditions read fine from Lua. This runs the game's own steps on the enemy's perception record of Six
 * and reports each sub-result, then (if the game's own check passes) hands the record to the analyzer the way the
 * perception event does (UTargetAnalyzer::OnObjectIdentified, exe+0x110EBF0). Game thread only (Lua tick).
 * Records: UPerceptionAnalyzer +0xD8 TArray<TSharedPtr<record>> (16-byte {ptr, controller}); record +0x30 awareness,
 * +0x34 identified, +0x80 weak object, +0x88 weak pawn-properties component. Controller +8 = shared ref count.
 *   request  native/ac_req.txt : "<ta hex> <ta idx> <pa hex> <pa idx> <six idx> <add 0|1>"
 *   response native/ac_out.txt : one line of sub-results, or "ERR <why>"
 */
#define AC_REQ "ue4ss/Mods/LN2Couch/native/ac_req.txt"
#define AC_OUT "ue4ss/Mods/LN2Couch/native/ac_out.txt"
typedef char (*CandFn)(void *ta, void *sp);
typedef char (*TgtFn)(void *ta, void *comp, void *pawn);
typedef char (*VisFn)(void *rec);
typedef void (*IdFn)(void *ta, void *sp);
static void *uoWeak(const unsigned char *wp)
{
    if (!g_uoa || !readable(wp, 8)) return NULL;
    int idx = *(const int *)wp, serial = *(const int *)(wp + 4);
    void **chunks = (void **)rdp(g_uoa, 0x10);
    if (!chunks || idx < 0 || !readable(g_uoa + 0x24, 4) || idx >= *(int *)(g_uoa + 0x24)) return NULL;
    unsigned char *chunk = (unsigned char *)rdp(chunks, (idx >> 16) * 8); if (!chunk) return NULL;
    unsigned char *item = chunk + (size_t)(idx & 0xFFFF) * 0x18;
    if (!readable(item, 0x18) || *(int *)(item + 0x14) != serial) return NULL;
    void *obj = *(void **)item;
    return (obj && (*(int *)(item + 8) & ((1 << 28) | (1 << 29))) == 0) ? obj : NULL;
}
__declspec(dllexport) int ln2_addcand(void *L)
{
    (void)L;
    FILE *out = fopen(AC_OUT, "w"); if (!out) return 0;
    FILE *rq = fopen(AC_REQ, "r"); if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned long long ta_ = 0, pa_ = 0; int tai = -1, pai = -1, six = -1, add = 0;
    int n = fscanf(rq, "%llx %d %llx %d %d %d", &ta_, &tai, &pa_, &pai, &six, &add); fclose(rq);
    if (n != 6) { fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    if (!RA(R_TA_CANDCHECK) || !RA(R_TA_IDENTIFIED) || !RA(R_TA_TARGETABLE) || !RA(R_PR_VISIBLE)) {
        fprintf(out, "ERR не та версия игры\n"); fclose(out); return 0;
    }
    unsigned char *ta = (unsigned char *)(uintptr_t)ta_, *pa = (unsigned char *)(uintptr_t)pa_;
    if (!g_uoaOk || !uoAlive(ta, tai) || !uoAlive(pa, pai)) { fprintf(out, "ERR анализатор не жив\n"); fclose(out); return 0; }
    unsigned char *arr = (unsigned char *)rdp(pa, 0xD8); int cnt = 0; rd32(pa + 0xE0, &cnt);
    if (!arr || cnt <= 0 || cnt > 64 || !readable(arr, (size_t)cnt * 16)) { fprintf(out, "NOREC записей %d\n", cnt); fclose(out); return 0; }
    for (int i = 0; i < cnt; i++) {
        unsigned char *rec = *(unsigned char **)(arr + i * 16), *ctl = *(unsigned char **)(arr + i * 16 + 8);
        if (!rec || !ctl || !readable(rec, 0x90) || !readable(ctl, 0x10)) continue;
        if (*(int *)(rec + 0x80) != six) continue;
        void *obj = uoWeak(rec + 0x80), *comp = uoWeak(rec + 0x88);
        float aw = *(float *)(rec + 0x30); int ident = rec[0x34];
        unsigned chars = comp && readable((char *)comp + 0xB0, 0x14) ? *(unsigned *)((char *)comp + 0xB0) : 0xFFFFFFFF;
        unsigned chars2 = comp && readable((char *)comp + 0xB4, 4) ? *(unsigned *)((char *)comp + 0xB4) : 0xFFFFFFFF;
        int ptype = comp && readable((char *)comp + 0xC0, 1) ? *((unsigned char *)comp + 0xC0) : -1;
        unsigned types = *(unsigned *)(ta + 0x78), filt = *(unsigned *)(ta + 0x80); int pawns = *(int *)(ta + 0x7C);
        int vis = ((VisFn)(RA(R_PR_VISIBLE)))(rec) ? 1 : 0;
        int tg = (obj && comp) ? (((TgtFn)(RA(R_TA_TARGETABLE)))(ta, comp, obj) ? 1 : 0) : -1;
        (*(int *)(ctl + 8))++;                               /* our copy for CandidateCheck (it releases it) */
        unsigned char sp[16]; memcpy(sp, arr + i * 16, 16);
        int cc = ((CandFn)(RA(R_TA_CANDCHECK)))(ta, sp) ? 1 : 0;
        int ncand0 = 0; rd32(ta + 0xD0, &ncand0);
        int added = 0;
        if (add && cc) {
            int have = 0; unsigned char *ca = (unsigned char *)rdp(ta, 0xC8);
            for (int k = 0; ca && k < ncand0 && k < 64; k++) { unsigned char *cr = *(unsigned char **)(ca + k * 16); if (cr == rec) have = 1; }
            if (!have) { (*(int *)(ctl + 8))++; memcpy(sp, arr + i * 16, 16); ((IdFn)(RA(R_TA_IDENTIFIED)))(ta, sp); added = 1; }
        }
        int ncand1 = 0; rd32(ta + 0xD0, &ncand1);
        fprintf(out, "OK запись: осв %.2f опозн %d объект %s комп %s | признаки %u (+B4 %u) тип %d | цель: типы %u маска %d фильтр %u | видна %d можно_целить %d проверка_кандидата %d | кандидатов %d->%d %s\n",
                aw, ident, obj ? "жив" : "НЕТ", comp ? "жив" : "НЕТ", chars, chars2, ptype, types, pawns, filt, vis, tg, cc, ncand0, ncand1, added ? "добавлена" : "");
        fclose(out); return 0;
    }
    fprintf(out, "NOREC записи Шестой нет (записей %d)\n", cnt); fclose(out); return 0;
}

/* ======================================================================= ln2_trace */
/*
 * v8.66: KNOW, NOT GUESS — who calls a native UFunction, from which line of which Blueprint. A native function called
 * from script gets the CALLER's FFrame: Node (the Blueprint function running), Object (whose), Code (the position in its
 * bytecode). The shim records that and up to 4 frames up the chain (PreviousFrame), with bytecode offsets — so the
 * exact call site can be read in the level/enemy bytecode listing. Then calls the real function. Read-only.
 * UStruct::Script (TArray<uint8>) — offset found per Node (0x60 expected), offset printed only if Code lies inside it.
 *   request  native/tr_req.txt : lines "<label> <UFunction hex>"
 *   log      native/trace_log.txt (appended): time | label | ctx | chain Object.Function@offset < ...
 */
#define TR_MAX 8
#define TR_LOG "ue4ss/Mods/LN2Couch/native/trace_log.txt"
static struct { char label[32]; void **slot; NativeFn prev; uint64_t lastKey; unsigned long long lastAt; } g_tr[TR_MAX];
static int g_ntr = 0;
static int scriptOff(void *node, unsigned char *code)
{
    static const int offs[] = { 0x60, 0x58, 0x68, 0x70, 0x50 };
    for (int k = 0; k < 5; k++) {
        unsigned char *data = (unsigned char *)rdp(node, offs[k]); int num = 0; rd32((char *)node + offs[k] + 8, &num);
        if (data && num > 0 && num < 0x400000 && code >= data && code <= data + num) return (int)(code - data);
    }
    return -1;
}
static void trLog(int i, void *ctx, unsigned char *stack, void *result)
{
    char line[1024]; int n = 0; char b1[96], b2[96], b3[96];
    /* v8.68: label "Lvl…" — only calls from a level script (caller object name starts with LVL_), logged after the call
       with the answer (*result — an object pointer, e.g. GetHeliosPlayerPawn) */
    int lvl = !strncmp(g_tr[i].label, "Lvl", 3);
    if (lvl) {
        void *o0 = stack && readable(stack, 0x20) ? rdp(stack, FRAME_OBJECT) : 0;
        if (!o0 || strncmp(nameStr(nameOf(o0), b1, sizeof b1), "LVL_", 4)) return;
    }
    uint64_t key = 0; unsigned long long now = GetTickCount64();
    if (lvl) { void *r = result && readable(result, 8) ? *(void **)result : 0;
        n += snprintf(line + n, sizeof line - n, "%llu\t%s\t=%s", now, g_tr[i].label, r ? (r == g_mono ? "Моно" : (r == g_clone ? "Шестая" : nameStr(nameOf(r), b1, sizeof b1))) : "-"); }
    else n += snprintf(line + n, sizeof line - n, "%llu\t%s\t%s", now, g_tr[i].label, ctx ? nameStr(nameOf(ctx), b1, sizeof b1) : "-");
    unsigned char *fr = stack;
    for (int d = 0; d < 5 && fr && readable(fr, 0x78); d++) {
        void *node = rdp(fr, FRAME_NODE), *obj = rdp(fr, FRAME_OBJECT); unsigned char *code = (unsigned char *)rdp(fr, 0x20);
        int off = node && code ? scriptOff(node, code) : -1;
        if (d == 0) key = (uint64_t)(uintptr_t)node ^ ((uint64_t)off << 40);
        n += snprintf(line + n, sizeof line - n, "%s%s.%s@%d", d == 0 ? "\t" : " < ",
                      obj ? nameStr(nameOf(obj), b2, sizeof b2) : "-", node ? nameStr(nameOf(node), b3, sizeof b3) : "-", off);
        if (n > (int)sizeof line - 200) break;
        fr = (unsigned char *)rdp(fr, FRAME_PREV);
    }
    if (key == g_tr[i].lastKey && now - g_tr[i].lastAt < 1000) return;   /* same call site within 1 s (aim every tick) */
    g_tr[i].lastKey = key; g_tr[i].lastAt = now;
    FILE *f = fopen(TR_LOG, "a"); if (f) { fprintf(f, "%s\n", line); fclose(f); }
}
#define TRT(i) static void trThunk##i(void *ctx, unsigned char *stack, void *result) { \
    if (g_tr[i].label[0] == 'L') { g_tr[i].prev(ctx, stack, result); trLog(i, ctx, stack, result); } \
    else { trLog(i, ctx, stack, 0); g_tr[i].prev(ctx, stack, result); } }
TRT(0) TRT(1) TRT(2) TRT(3) TRT(4) TRT(5) TRT(6) TRT(7)
static void *g_trThunks[TR_MAX] = { (void *)trThunk0, (void *)trThunk1, (void *)trThunk2, (void *)trThunk3, (void *)trThunk4, (void *)trThunk5, (void *)trThunk6, (void *)trThunk7 };
__declspec(dllexport) int ln2_trace(void *L)
{
    (void)L;
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/tr_out.txt", "w"); if (!out) return 0;
    FILE *rq = fopen("ue4ss/Mods/LN2Couch/native/tr_req.txt", "r"); if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    char lab[32], hx[32];
    while (fscanf(rq, "%31s %31s", lab, hx) == 2) {
        int dup = 0; for (int i = 0; i < g_ntr; i++) if (!strcmp(g_tr[i].label, lab)) dup = 1;
        if (dup) { fprintf(out, "%s уже\n", lab); continue; }
        if (g_ntr >= TR_MAX) { fprintf(out, "%s нет места\n", lab); continue; }
        int i = g_ntr; char msg[64];
        strncpy(g_tr[i].label, lab, 31); g_tr[i].label[31] = 0; g_tr[i].slot = 0; g_tr[i].prev = 0;
        if (hookFunc(hx, &g_tr[i].slot, &g_tr[i].prev, g_trThunks[i], msg, sizeof msg)) g_ntr++;
        fprintf(out, "%s %s\n", lab, msg);
    }
    fclose(rq); fclose(out);
    return 0;
}

/* ======================================================================= ln2_autohit */
/*
 * v8.69: FOUND BY TRACE + DECOMPILATION. The hunter's own shooting pattern (UShootAfterAimingPattern, exe+0x1170FF0)
 * reads the chalkboard flag /AI/ForceShotAutoHit (set by the level script, e.g. HuntingGrounds) and then shoots with a
 * guaranteed hit at GetHeliosPlayerPawn() — called natively (exe+0x1171056), so the mod's "who is the player" (which
 * works on script calls) never sees it: the auto-hit always went to Mono, whoever was closer. This replaces that one
 * call: the hero nearer to the enemy the level is chasing with (the same choice the level script gets, hysteresis
 * 150 cm); if anything is unknown — the game's answer (Mono). A tiny stub near the exe (rel32 reach) jumps here.
 *   ln2_autohit(): installs once; native/ah_out.txt — "OK"/"ERR …" and counters
 */
static void *g_ahStub = 0; static long long g_ahCalls = 0, g_ahSix = 0;
typedef void *(*GetPawnFn)(void);
static void ahLog(const char *why, double em, double ec, void *pick, void *mono)
{
    static const char *lastWhy = 0; static void *lastPick = 0; static unsigned long long lastAt = 0;
    unsigned long long now = GetTickCount64();
    if (why == lastWhy && pick == lastPick && now - lastAt < 5000) return;   /* v8.79: no spam (tick functions) */
    lastWhy = why; lastPick = pick; lastAt = now;
    FILE *f = fopen("ue4ss/Mods/LN2Couch/native/ah_log.txt", "a"); if (!f) return;
    fprintf(f, "%llu\t%s\tдо Моно %.0f\tдо Шестой %.0f\t→ %s\n", GetTickCount64(), why, em, ec, pick == mono ? "Моно" : (pick == g_clone ? "Шестая" : "?"));
    fclose(f);
}
static void *ahPick(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    void *mono = ((GetPawnFn)(RA(R_GETPLAYERPAWN)))();
    g_ahCalls++;
    if (!mono || !g_clone || !g_lvlEnemy || !g_uoaOk) { ahLog(!g_clone ? "нет Шестой" : (!g_lvlEnemy ? "нет врага уровня" : "нет таблицы"), -1, -1, mono, mono); return mono; }
    if (!uoAlive(g_lvlEnemy, g_lvlEnemyIdx) || !uoAlive(g_clone, g_cloneIdx)) { ahLog(!uoAlive(g_clone, g_cloneIdx) ? "Шестая не жива (устарела)" : "враг уровня устарел", -1, -1, mono, mono); return mono; }
    /* v8.71: Mono — the game's own answer (after a respawn g_mono is stale for a moment: journal 20:41–20:44) */
    if (!mono || !g_clone || !g_lvlEnemy || !g_uoaOk) return mono;
    if (!uoAlive(g_lvlEnemy, g_lvlEnemyIdx) || !uoAlive(g_clone, g_cloneIdx)) return mono;
    float le[3], lm[3], lc[3];
    if (!actorLoc(g_lvlEnemy, le) || !actorLoc(mono, lm) || !actorLoc(g_clone, lc)) return mono;
    double em = dist3(le, lm), ec = dist3(le, lc);
    void *pick = g_lvlLast == g_clone ? (em + 150.0 < ec ? mono : g_clone) : (ec + 150.0 < em ? g_clone : mono);
    g_lvlLast = pick == mono ? g_mono : pick;
    if (pick == g_clone) g_ahSix++;
    ahLog("ближний к врагу уровня", em, ec, pick, mono);
    return pick;
}
__declspec(dllexport) int ln2_autohit(void *L)
{
    (void)L;
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/ah_out.txt", "w"); if (!out) return 0;
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    unsigned char *site = RA(R_AUTOHIT_SITE);
    if (g_ahStub) { fprintf(out, "OK уже стоит; вызовов %lld, Шестой %lld\n", g_ahCalls, g_ahSix); fclose(out); return 0; }
    if (!readable(site, 5) || site[0] != 0xE8 || site + 5 + *(int *)(site + 1) != RA(R_GETPLAYERPAWN)) { fprintf(out, "ERR не та версия игры\n"); fclose(out); return 0; }
    /* stub within ±2 GB of the call site: mov rax, imm64; jmp rax */
    unsigned char *stub = 0;
    for (uintptr_t a = ((uintptr_t)base - 0x10000000) & ~(uintptr_t)0xFFFF; a > (uintptr_t)base - 0x70000000 && !stub; a -= 0x10000)
        stub = (unsigned char *)VirtualAlloc((void *)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!stub) { fprintf(out, "ERR нет памяти у exe\n"); fclose(out); return 0; }
    long long rel = (long long)(stub - (site + 5));
    if (rel > 0x7FFFFFFFLL || rel < -0x80000000LL) { fprintf(out, "ERR далеко\n"); fclose(out); return 0; }
    stub[0] = 0x48; stub[1] = 0xB8; *(void **)(stub + 2) = (void *)ahPick; stub[10] = 0xFF; stub[11] = 0xE0;
    DWORD old;
    if (!VirtualProtect(site + 1, 4, PAGE_EXECUTE_READWRITE, &old)) { fprintf(out, "ERR защита\n"); fclose(out); return 0; }
    *(int *)(site + 1) = (int)rel;
    VirtualProtect(site + 1, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    g_ahStub = stub;
    fprintf(out, "OK поставлено\n"); fclose(out);
    return 0;
}

/* ======================================================================= ln2_chalk_target */
/*
 * v8.72: what the enemy's PATTERNS see as their target. The close-kill pattern (CloseKillWhenTargetInRange.OnEvaluate)
 * asks CurrentTarget (exe+0x1164150), which reads the brain's chalkboard: /AI/Has Target (0x145148a10), /AI/Actor
 * Target (0x145148a40), /AI/Target Distance (0x145148ad0); kill if Has && alive && Distance < 350. The analyzer's own
 * target (+0x98) may differ from it. This reads those three values with the game's own readers (exe+0x10E3650 bool,
 * +0x10E39A0 object, +0x10E32C0 float); chalkboard = *(brain + 0x28). Read-only, game thread.
 *   request native/ct_req.txt "<target analyzer hex> <idx>"   response native/ct_out.txt one line
 */
typedef void *(*ChRd)(void *chalk, void *out, void *key);
__declspec(dllexport) int ln2_chalk_target(void *L)
{
    (void)L;
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/ct_out.txt", "w"); if (!out) return 0;
    FILE *rq = fopen("ue4ss/Mods/LN2Couch/native/ct_req.txt", "r"); if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned long long b_ = 0; int bi = -1; int n = fscanf(rq, "%llx %d", &b_, &bi); fclose(rq);
    if (n != 2) { fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    if (!RA(R_CH_RDBOOL) || !RA(R_CH_RDOBJ) || !RA(R_CH_RDFLOAT)) { fprintf(out, "ERR не та версия игры\n"); fclose(out); return 0; }
    /* v8.75: the AI chalkboard (what patterns read) is the BRAIN's: the target analyzer's tick (exe+0x111F4E0) writes
       /AI/Actor Target every tick into *(*(brain+0xE8)+0x28), brain = analyzer+0x38. v8.74 read the pawn's own
       chalkboard (pawn+0x500) — no such keys there (all "?"). Guards: brain class name has "Brain", wrapper — "Chalkboard" */
    void *ta = (void *)(uintptr_t)b_;
    if (!g_uoaOk || !uoAlive(ta, bi)) { fprintf(out, "ERR анализатор не жив\n"); fclose(out); return 0; }
    void *brain = rdp(ta, 0x38);
    char cb[96];
    { void *bc = brain && readable(brain, 0x100) ? rdp(brain, OFF_CLASS) : 0; const char *cn = bc ? nameStr(nameOf(bc), cb, sizeof cb) : "-";
      if (!strstr(cn, "Brain")) { fprintf(out, "ERR +0x38 не мозг (%s)\n", cn); fclose(out); return 0; } }
    void *wr = rdp(brain, 0xE8);
    if (!wr || !readable(wr, 0x30)) { fprintf(out, "ERR нет обёртки доски\n"); fclose(out); return 0; }
    { void *wc = rdp(wr, OFF_CLASS); const char *cn = wc ? nameStr(nameOf(wc), cb, sizeof cb) : "-";
      if (!strstr(cn, "Chalkboard")) { fprintf(out, "ERR +0xE8 не доска (%s)\n", cn); fclose(out); return 0; } }
    void *chalk = rdp(wr, 0x28);
    if (!chalk || !readable(chalk, 0x200)) { fprintf(out, "ERR нет доски\n"); fclose(out); return 0; }
    unsigned char bo[64] = {0}, oo[0x100] = {0}, fo[64] = {0};
    ((ChRd)(RA(R_CH_RDBOOL)))(chalk, bo, RA(R_KEY_HASTARGET));
    ((ChRd)(RA(R_CH_RDOBJ)))(chalk, oo, RA(R_KEY_ACTORTARGET));
    ((ChRd)(RA(R_CH_RDFLOAT)))(chalk, fo, RA(R_KEY_TARGETDIST));
    void *obj = oo[0x20] ? *(void **)oo : 0;
    char nb[96];
    fprintf(out, "есть цель %s | цель %s | расстояние %s%.0f\n",
            bo[1] ? (bo[0] ? "да" : "нет") : "?",
            !oo[0x20] ? "?" : (!obj ? "нет" : (obj == g_mono ? "Моно" : (obj == g_clone ? "Шестая" : nameStr(nameOf(obj), nb, sizeof nb)))),
            fo[4] ? "" : "?", fo[4] ? *(float *)fo : 0.0f);
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_playerpick */
/*
 * v8.78: the hunter's shooting/flow patterns take "the player" NATIVELY at their start: Overseer player-pawn weak
 * pointer (exe+0x125A930(overseer) = *(overseer+0xE0)), stored in the pattern (+0x3C8) and shot at — e.g.
 * exe+0x117B3A0 (start), 0x117B570, 0x117C680, 0x117CAD0. The mod's "who is the player" only sees script calls, so these
 * always got Mono (journal v8.77 21:25: chalkboard target Six, hunter walked past her at 2.4 m and shot Mono 0 cm).
 * These call sites are redirected to a picker: the game's answer, or the hero nearer to the enemy the level is chasing
 * with (same choice as the level script, hysteresis 150 cm). Only the listed sites; each checked to be E8 → 0x125A930.
 */
typedef void *(*OvPawnFn)(void *ov);
static void *g_ppStub = 0;
static void *ppPickCore(void *mono);
static void *ppPick(void *ov)
{
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    return ppPickCore(((OvPawnFn)(RA(R_OV_PAWN)))(ov));
}
/* v8.81: the hunter's aim pattern (exe+0x112C240) aims AimAtActor at exe+0x125AAC0(Overseer) = *(Overseer+0xE8) — a
   second "player" getter. Found by the v8.80 shot detour: Shoot called from exe+0x1129519 (lambda of that pattern) */
static void *ppPick2(void *ov)
{
    /* v8.82: *(Overseer+0xE8) is NOT a hero (journal v8.81: "не герой" — Mono's controller, probably). Only at the aim
       site (0x112C251, AimAtActor + AimAction target — both take any actor): if the nearer hero is Six, give her pawn;
       otherwise the game's own answer. The other two callers of 0x125AAC0 stay untouched */
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    void *orig = ((OvPawnFn)(RA(R_OV_PAWN2)))(ov);
    void *m = ((OvPawnFn)(RA(R_OV_PAWN)))(ov);
    void *p = ppPickCore(m);
    return (p && p == g_clone && p != m) ? p : orig;
}
static void *ppPickCore(void *mono)
{
    /* only if the answer is the player hero (Mono or a new Mono of the same class) — the getter is generic */
    if (!mono || (mono != g_mono && (!g_monoCls || !readable(mono, 0x18) || rdp(mono, OFF_CLASS) != g_monoCls))) {
        if (mono) ahLog("ответ игры — не герой (оставлен)", -1, -1, 0, mono);
        return mono;
    }
    if (!g_clone || !g_lvlEnemy || !g_uoaOk) return mono;
    if (!uoAlive(g_lvlEnemy, g_lvlEnemyIdx) || !uoAlive(g_clone, g_cloneIdx)) return mono;
    float le[3], lm[3], lc[3];
    if (!actorLoc(g_lvlEnemy, le) || !actorLoc(mono, lm) || !actorLoc(g_clone, lc)) return mono;
    double em = dist3(le, lm), ec = dist3(le, lc);
    void *pick = g_lvlLast == g_clone ? (em + 150.0 < ec ? mono : g_clone) : (ec + 150.0 < em ? g_clone : mono);
    g_lvlLast = pick == mono ? g_mono : pick;
    ahLog("шаблон стрельбы: игрок", em, ec, pick, mono);
    return pick;
}
__declspec(dllexport) int ln2_playerpick(void *L)
{
    (void)L;
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/pp_out.txt", "w"); if (!out) return 0;
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    /* v8.79: all native "player" lookups in the enemy-AI code (perception 0x10F…, analyzers, patterns up to 0x11D…) —
       v8.78's 4 pattern sites returned Six (ah_log) yet the aim still went to Mono (perception tracks "the player") */
    static const int sites[] = { R_PP_1, R_PP_2, R_PP_3, R_PP_4, R_PP_5, R_PP_6, R_PP_7, R_PP_8, R_PP_9, R_PP_10, R_PP_11, R_PP_12, R_PP_13, R_PP_14, R_PP_15, R_PP_16, R_PP_17 };
    if (!g_ppStub) {
        unsigned char *stub = 0;
        for (uintptr_t a = ((uintptr_t)base - 0x10000000) & ~(uintptr_t)0xFFFF; a > (uintptr_t)base - 0x70000000 && !stub; a -= 0x10000)
            stub = (unsigned char *)VirtualAlloc((void *)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!stub) { fprintf(out, "ERR нет памяти у exe\n"); fclose(out); return 0; }
        stub[0] = 0x48; stub[1] = 0xB8; *(void **)(stub + 2) = (void *)ppPick; stub[10] = 0xFF; stub[11] = 0xE0;
        g_ppStub = stub;
    }
    int ok = 0;
    for (unsigned i = 0; i < sizeof sites / sizeof sites[0]; i++) {
        unsigned char *site = RA(sites[i]);
        if (!readable(site, 5) || site[0] != 0xE8) { fprintf(out, "%s не call\n", SIGS[sites[i]].name); continue; }
        unsigned char *tgt = site + 5 + *(int *)(site + 1);
        if (tgt == (unsigned char *)g_ppStub) { ok++; continue; }
        if (tgt != RA(R_OV_PAWN)) { fprintf(out, "%s не туда\n", SIGS[sites[i]].name); continue; }
        long long rel = (long long)((unsigned char *)g_ppStub - (site + 5));
        if (rel > 0x7FFFFFFFLL || rel < -0x80000000LL) { fprintf(out, "%s далеко\n", SIGS[sites[i]].name); continue; }
        DWORD old; if (!VirtualProtect(site + 1, 4, PAGE_EXECUTE_READWRITE, &old)) continue;
        *(int *)(site + 1) = (int)rel; VirtualProtect(site + 1, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), site, 5); ok++;
    }
    fprintf(out, "OK %d из %d", ok, (int)(sizeof sites / sizeof sites[0]));
    /* GetHeliosPlayerPawn() called natively in the AI code (0x1171056 is ln2_autohit's): same picker without argument */
    static const int sites2[] = { R_GP_1, R_GP_2, R_GP_3 };
    static unsigned char *stub2 = 0;
    if (!stub2) {
        for (uintptr_t a = ((uintptr_t)base - 0x10000000) & ~(uintptr_t)0xFFFF; a > (uintptr_t)base - 0x70000000 && !stub2; a -= 0x10000)
            stub2 = (unsigned char *)VirtualAlloc((void *)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (stub2) { stub2[0] = 0x48; stub2[1] = 0xB8; *(void **)(stub2 + 2) = (void *)ahPick; stub2[10] = 0xFF; stub2[11] = 0xE0; }
    }
    int ok2 = 0;
    for (unsigned i = 0; stub2 && i < sizeof sites2 / sizeof sites2[0]; i++) {
        unsigned char *site = RA(sites2[i]);
        if (!readable(site, 5) || site[0] != 0xE8) continue;
        unsigned char *tgt = site + 5 + *(int *)(site + 1);
        if (tgt == stub2) { ok2++; continue; }
        if (tgt != RA(R_GETPLAYERPAWN)) continue;
        long long rel = (long long)(stub2 - (site + 5));
        if (rel > 0x7FFFFFFFLL || rel < -0x80000000LL) continue;
        DWORD old; if (!VirtualProtect(site + 1, 4, PAGE_EXECUTE_READWRITE, &old)) continue;
        *(int *)(site + 1) = (int)rel; VirtualProtect(site + 1, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), site, 5); ok2++;
    }
    fprintf(out, "; GetHeliosPlayerPawn %d из %d", ok2, (int)(sizeof sites2 / sizeof sites2[0]));
    static const int sites3[] = { R_PP2_1 };
    static unsigned char *stub3 = 0;
    if (!stub3) {
        for (uintptr_t a = ((uintptr_t)base - 0x10000000) & ~(uintptr_t)0xFFFF; a > (uintptr_t)base - 0x70000000 && !stub3; a -= 0x10000)
            stub3 = (unsigned char *)VirtualAlloc((void *)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (stub3) { stub3[0] = 0x48; stub3[1] = 0xB8; *(void **)(stub3 + 2) = (void *)ppPick2; stub3[10] = 0xFF; stub3[11] = 0xE0; }
    }
    int ok3 = 0;
    for (unsigned i = 0; stub3 && i < sizeof sites3 / sizeof sites3[0]; i++) {
        unsigned char *site = RA(sites3[i]);
        if (!readable(site, 5) || site[0] != 0xE8) continue;
        unsigned char *tgt = site + 5 + *(int *)(site + 1);
        if (tgt == stub3) { ok3++; continue; }
        if (tgt != RA(R_OV_PAWN2)) continue;
        long long rel = (long long)(stub3 - (site + 5));
        if (rel > 0x7FFFFFFFLL || rel < -0x80000000LL) continue;
        DWORD old; if (!VirtualProtect(site + 1, 4, PAGE_EXECUTE_READWRITE, &old)) continue;
        *(int *)(site + 1) = (int)rel; VirtualProtect(site + 1, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), site, 5); ok3++;
    }
    fprintf(out, "; прицел (Overseer+0xE8) %d из %d\n", ok3, (int)(sizeof sites3 / sizeof sites3[0]));
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_shoothook */
/*
 * v8.80: KNOW WHO SHOOTS. Every shot of the hunter is UFirearmComponent::Shoot (exe+0x1205230) or ShootAutoHit
 * (exe+0x1205630). A detour at their entry records the return address (the exact native caller) and a counter, then
 * runs the original prologue (relocated: no rip-relative bytes) and continues. Journal v8.79: all native "player"
 * lookups in the AI code gave Six, yet two shots went through Mono (25 and 4 cm) — the aim comes from elsewhere.
 *   ln2_shoothook(): install once (checks exact prologue bytes); ln2_shootinfo(): native/sh_out.txt
 */
static volatile unsigned long long g_shRet = 0, g_ahRet = 0, g_shN = 0, g_ahN = 0;
static unsigned char *g_shStub = 0;
static int detour(unsigned char *fn, const unsigned char *pro, int n, unsigned char *stub, volatile unsigned long long *retVar, volatile unsigned long long *cnt)
{
    if (memcmp(fn, pro, n)) return 0;
    unsigned char *p = stub;
    /* mov rax,[rsp] ; mov [retVar],rax ; mov rax,[cnt] ; inc rax ; mov [cnt],rax */
    *p++ = 0x48; *p++ = 0x8B; *p++ = 0x04; *p++ = 0x24;
    *p++ = 0x48; *p++ = 0xA3; *(unsigned long long *)p = (unsigned long long)(uintptr_t)retVar; p += 8;
    *p++ = 0x48; *p++ = 0xA1; *(unsigned long long *)p = (unsigned long long)(uintptr_t)cnt; p += 8;
    *p++ = 0x48; *p++ = 0xFF; *p++ = 0xC0;
    *p++ = 0x48; *p++ = 0xA3; *(unsigned long long *)p = (unsigned long long)(uintptr_t)cnt; p += 8;
    memcpy(p, pro, n); p += n;                                   /* original prologue */
    *p++ = 0xFF; *p++ = 0x25; *(int *)p = 0; p += 4; *(unsigned long long *)p = (unsigned long long)(uintptr_t)(fn + n); p += 8;
    DWORD old; if (!VirtualProtect(fn, 14, PAGE_EXECUTE_READWRITE, &old)) return 0;
    unsigned char j[14] = { 0xFF, 0x25, 0, 0, 0, 0 }; *(unsigned long long *)(j + 6) = (unsigned long long)(uintptr_t)stub;
    memcpy(fn, j, 14);                                           /* 14 ≤ n bytes replaced; the rest of the prologue is never reached */
    VirtualProtect(fn, 14, old, &old);
    FlushInstructionCache(GetCurrentProcess(), fn, 14);
    return 1;
}
__declspec(dllexport) int ln2_shoothook(void *L)
{
    (void)L;
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/sh_out.txt", "w"); if (!out) return 0;
    if (g_shStub) { fprintf(out, "OK уже\n"); fclose(out); return 0; }
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    static const unsigned char P1[15] = {0x48,0x8b,0xc4,0x48,0x89,0x58,0x10,0x48,0x89,0x70,0x18,0x55,0x57,0x41,0x56};
    static const unsigned char P2[19] = {0x4c,0x8b,0xdc,0x55,0x53,0x49,0x8d,0xab,0x98,0xfe,0xff,0xff,0x48,0x81,0xec,0x58,0x02,0x00,0x00};
    unsigned char *stub = (unsigned char *)VirtualAlloc(0, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!stub) { fprintf(out, "ERR память\n"); fclose(out); return 0; }
    int a = detour(RA(R_FA_SHOOT), P1, 15, stub, &g_shRet, &g_shN);
    int b = detour(RA(R_FA_SHOOTAH), P2, 19, stub + 0x100, &g_ahRet, &g_ahN);
    g_shStub = stub;
    fprintf(out, "OK Shoot %s, ShootAutoHit %s\n", a ? "поставлено" : "НЕТ", b ? "поставлено" : "НЕТ");
    fclose(out);
    return 0;
}
__declspec(dllexport) int ln2_shootinfo(void *L)
{
    (void)L;
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/si_out.txt", "w"); if (!out) return 0;
    unsigned long long base = (unsigned long long)(uintptr_t)GetModuleHandleA(NULL);
    fprintf(out, "Shoot %llu, последний из exe+0x%llX | ShootAutoHit %llu, последний из exe+0x%llX\n",
            g_shN, g_shRet ? g_shRet - base : 0, g_ahN, g_ahRet ? g_ahRet - base : 0);
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_removelp */
/*
 * v8.84: a LocalPlayer left without a PlayerController (death/respawn race) cannot be removed from Lua
 * (RemovePlayer needs the controller), and CreatePlayer refuses its gamepad id — Six stays with the AI. The game's own
 * UGameplayStatics::RemovePlayer (exe+0x2AF3800) does: GameInstance (world+0x180) -> vtable+0x2F0 RemoveLocalPlayer(lp).
 * This calls that same virtual directly with the orphan LocalPlayer. Guards: both alive in GUObjectArray, class names
 * contain "GameInstance" / "LocalPlayer". Game thread (Lua tick).
 *   request native/rl_req.txt "<gi hex> <gi idx> <lp hex> <lp idx>"   response native/rl_out.txt
 */
typedef char (*RemoveLpFn)(void *gi, void *lp);
__declspec(dllexport) int ln2_removelp(void *L)
{
    (void)L;
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/rl_out.txt", "w"); if (!out) return 0;
    FILE *rq = fopen("ue4ss/Mods/LN2Couch/native/rl_req.txt", "r"); if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned long long g = 0, l = 0; int gi_ = -1, li_ = -1;
    int n = fscanf(rq, "%llx %d %llx %d", &g, &gi_, &l, &li_); fclose(rq);
    if (n != 4) { fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
    void *gi = (void *)(uintptr_t)g, *lp = (void *)(uintptr_t)l;
    /* in a freshly loaded copy of the DLL (bridge, game running) the object table and names are not set up: then the
       index stored in the object must match what Lua read, and Lua has checked the classes by name */
    if (g_uoaOk) { if (!uoAlive(gi, gi_) || !uoAlive(lp, li_)) { fprintf(out, "ERR не живы\n"); fclose(out); return 0; } }
    else if (!readable((char *)gi + 0xC, 4) || !readable((char *)lp + 0xC, 4) || *(int *)((char *)gi + 0xC) != gi_ || *(int *)((char *)lp + 0xC) != li_) { fprintf(out, "ERR индексы\n"); fclose(out); return 0; }
    char b1[96], b2[96]; const char *c2 = "LocalPlayer";
    if (g_toStr) {
        const char *c1 = nameStr(nameOf(rdp(gi, OFF_CLASS)), b1, sizeof b1); c2 = nameStr(nameOf(rdp(lp, OFF_CLASS)), b2, sizeof b2);
        if (!strstr(c1, "GameInstance") || !strstr(c2, "LocalPlayer")) { fprintf(out, "ERR классы %s / %s\n", c1, c2); fclose(out); return 0; }
    }
    void **vt = (void **)rdp(gi, 0);
    if (!vt || !readable(vt + 0x2F0 / 8, 8)) { fprintf(out, "ERR vtable\n"); fclose(out); return 0; }
    char r = ((RemoveLpFn)vt[0x2F0 / 8])(gi, lp);
    fprintf(out, "OK удалён %d (%s)\n", (int)r, c2);
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_aimhook */
/*
 * v8.85: the gun's aim point is set by UFirearmComponent::AimAt(location) (exe+0x11E1D00). Bridge probe 21:57 (Mono
 * lifted 60 m): aim actor −1, aim point = Mono's position in the sky → AimAt with Mono's location. A detour at AimAt
 * records the return address (who aims) — same technique as ln2_shoothook.
 */
static volatile unsigned long long g_aimRet = 0, g_aimN = 0;
static unsigned char *g_aimStub = 0;
__declspec(dllexport) int ln2_aimhook(void *L)
{
    (void)L;
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/aim_out.txt", "w"); if (!out) return 0;
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    if (!g_aimStub) {
        static const unsigned char PA[17] = {0xf2,0x0f,0x10,0x02,0x8b,0x42,0x08,0xc7,0x81,0x20,0x02,0x00,0x00,0xff,0xff,0xff,0xff};
        unsigned char *stub = (unsigned char *)VirtualAlloc(0, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!stub) { fprintf(out, "ERR память\n"); fclose(out); return 0; }
        int a = detour(RA(R_FA_AIMAT), PA, 17, stub, &g_aimRet, &g_aimN);
        g_aimStub = stub;
        fprintf(out, "%s\n", a ? "OK поставлено" : "ERR не те байты");
    } else fprintf(out, "AimAt %llu, последний из exe+0x%llX\n", g_aimN, g_aimRet ? g_aimRet - (unsigned long long)(uintptr_t)base : 0);
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_abirm */
/*
 * v0.9.109: снять переопределение умений героя так, как это делает сама игра.
 * UFlowControlComponent::ApplyAbilitySetOverride (exe 0x118CB10) кладёт запись 0x90 байт в список (+0x3F0 встроенный /
 * +0x630 куча, число +0x638) и хранит по +0x88 АДРЕС исходных данных — переменную, которую Blueprint передал по ссылке.
 * RemoveAbilitySetOverride (ABI_REMOVE, exe 0x11A7090(flow, адрес данных, источник)) ищет запись по этому адресу.
 * Из Lua UFunction получает копию данных — адрес другой, запрет не снимается (журнал 12.12 14:21:48).
 * Здесь Remove самой игры зовётся с адресом из записи. Причина: сценарий сарая ставит ИИ-напарнице StopIK (выключает
 * присед) — у Шестой игрока 2 его надо снимать (мод, abiHook). Поток игры (такт Lua / «после вызова» UFunction).
 *   запрос native/abi_req.txt "<flow hex> <адрес данных hex> <источник hex>"   ответ native/abi_out.txt
 *   "OK было N стало M ответ R запись I" | "ERR …"
 */
typedef char (*AbiRemoveFn)(void *flow, void *data, void *caller);
__declspec(dllexport) int ln2_abirm(void *L)
{
    (void)L;
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/abi_out.txt", "w"); if (!out) return 0;
    FILE *rq = fopen("ue4ss/Mods/LN2Couch/native/abi_req.txt", "r"); if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned long long flow = 0, key = 0, caller = 0;
    int n = fscanf(rq, "%llx %llx %llx", &flow, &key, &caller); fclose(rq);
    if (n != 3) { fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
    unsigned char *f = RA(R_ABI_REMOVE);
    if (!f) { fprintf(out, "ERR не та версия игры (ABI_REMOVE)\n"); fclose(out); return 0; }
    if (!readable((void *)(uintptr_t)flow, 0x640) || !readable((void *)(uintptr_t)caller, 0x20)) { fprintf(out, "ERR адреса\n"); fclose(out); return 0; }
    int before = *(int *)(uintptr_t)(flow + 0x638);
    unsigned long long heap = *(unsigned long long *)(uintptr_t)(flow + 0x630);
    unsigned long long arr = heap ? heap : flow + 0x3F0;
    int found = -1;
    for (int i = 0; i < before && i < 64; i++) {
        if (!readable((void *)(uintptr_t)(arr + i * 0x90ULL), 0x90)) break;
        if (*(unsigned long long *)(uintptr_t)(arr + i * 0x90ULL + 0x88) == key) { found = i; break; }
    }
    if (found < 0) { fprintf(out, "ERR ключа нет в списке (записей %d)\n", before); fclose(out); return 0; }
    char r = ((AbiRemoveFn)f)((void *)(uintptr_t)flow, (void *)(uintptr_t)key, (void *)(uintptr_t)caller);
    fprintf(out, "OK было %d стало %d ответ %d запись %d\n", before, *(int *)(uintptr_t)(flow + 0x638), (int)r, found);
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_abiset */
/*
 * v0.9.118: «стоит на месте» — запрет ходьбы, прыжков, подкатов и хватов герою так, как это делает сама игра
 * (ApplyAbilitySetOverride, exe 0x118CB10(flow, данные, источник)). Данные — НАШ постоянный буфер (FAbilitySetOverride,
 * конструктор exe 0x1158470): игра хранит по +0x88 записи его адрес, по нему же снимаем (Remove, как ln2_abirm). Раскладка
 * (мост aso3): mCategories 0x0[9], mGrabs 0x9[6], mJumps 0xF[4], mLocomotion 0x13[4], mSlides 0x17[2]; 2 = Disable.
 * Пользователь: «Моно может прыгать и плавать в анимации, когда держит ружьё».
 *   запрос native/abis_req.txt "<flow hex> <источник hex> <1 — поставить | 0 — снять>"   ответ native/abis_out.txt
 */
typedef void (*AbiApplyFn)(void *flow, void *data, void *caller);
typedef void (*AbiCtorFn)(void *data);
static unsigned char g_abiHold[0x100]; static int g_abiHoldInit = 0;
__declspec(dllexport) int ln2_abiset(void *L)
{
    (void)L;
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/abis_out.txt", "w"); if (!out) return 0;
    FILE *rq = fopen("ue4ss/Mods/LN2Couch/native/abis_req.txt", "r"); if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned long long flow = 0, caller = 0; int on = 0;
    int n = fscanf(rq, "%llx %llx %d", &flow, &caller, &on); fclose(rq);
    if (n != 3) { fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
    unsigned char *fa = RA(R_ABI_APPLY), *fr = RA(R_ABI_REMOVE), *fc = RA(R_ABI_CTOR);
    if (!fa || !fr || !fc) { fprintf(out, "ERR не та версия игры (ABI_APPLY/REMOVE/CTOR)\n"); fclose(out); return 0; }
    if (!readable((void *)(uintptr_t)flow, 0x640) || !readable((void *)(uintptr_t)caller, 0x20)) { fprintf(out, "ERR адреса\n"); fclose(out); return 0; }
    if (!g_abiHoldInit) {
        memset(g_abiHold, 0, sizeof g_abiHold);
        ((AbiCtorFn)fc)(g_abiHold);
        memset(g_abiHold + 0x9, 2, 6);    /* хваты */
        memset(g_abiHold + 0xF, 2, 4);    /* прыжки */
        memset(g_abiHold + 0x13, 2, 4);   /* ходьба/бег/присед */
        memset(g_abiHold + 0x17, 2, 2);   /* подкаты */
        g_abiHoldInit = 1;
    }
    int before = *(int *)(uintptr_t)(flow + 0x638);
    unsigned long long heap = *(unsigned long long *)(uintptr_t)(flow + 0x630);
    unsigned long long arr = heap ? heap : flow + 0x3F0;
    int found = -1;
    for (int i = 0; i < before && i < 64; i++) {
        if (!readable((void *)(uintptr_t)(arr + i * 0x90ULL), 0x90)) break;
        if (*(unsigned long long *)(uintptr_t)(arr + i * 0x90ULL + 0x88) == (unsigned long long)(uintptr_t)g_abiHold) { found = i; break; }
    }
    if (on) {
        if (found >= 0) { fprintf(out, "OK уже стоит (записей %d)\n", before); fclose(out); return 0; }
        ((AbiApplyFn)fa)((void *)(uintptr_t)flow, g_abiHold, (void *)(uintptr_t)caller);
    } else {
        if (found < 0) { fprintf(out, "OK и так нет (записей %d)\n", before); fclose(out); return 0; }
        ((AbiRemoveFn)fr)((void *)(uintptr_t)flow, g_abiHold, (void *)(uintptr_t)caller);
    }
    fprintf(out, "OK было %d стало %d\n", before, *(int *)(uintptr_t)(flow + 0x638));
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_camdiag */
/*
 * v0.9.302: ДИАГНОСТИКА РОДНОЙ КАМЕРЫ КОМНАТЫ. Камера Шестой в разделённом экране (родной режим менеджера игрока 2)
 * в лобби смотрит на −87°, хотя наша камера и камера Моно в той же комнате — верно (BUGS.md, 16.12). Перехват слота
 * vtable ADollhouseCameraActor (+0x640, расчёт позы камеры для точки фокуса): пишет вход (фокус, преобразование
 * компонента камеры) и выход для одной камеры, только пока включено и не больше заданного числа вызовов.
 * Lua: package.loadlib(DLL, "ln2_camdiag")(); запрос native/camdiag_req.txt:
 *   "install <vtable hex> <slot hex> <камера hex> <вызовов>" | "uninstall"
 * журнал native/camdiag_log.txt, ответ native/camdiag_out.txt.
 */
typedef void (__fastcall *CamPoseFn)(void *self, void *out, void *focus, void *a4, void *a5);
static CamPoseFn camd_orig = 0;
static void **camd_slot = 0;
static void *camd_self = 0;
static volatile LONG camd_left = 0;
static FILE *camd_log = 0;
static int camd_rd(const void *p, size_t n) { return peek_rvOK((void *)p, n); }
static void camd_floats(FILE *f, const char *tag, const void *p, int n)
{
    if (!p || !camd_rd(p, (size_t)n * 4)) { fprintf(f, " %s=?", tag); return; }
    const float *v = (const float *)p;
    fprintf(f, " %s=", tag);
    for (int i = 0; i < n; i++) fprintf(f, "%s%.3f", i ? "," : "", v[i]);
}
static void __fastcall camd_hook(void *self, void *out, void *focus, void *a4, void *a5)
{
    int log = camd_self && self == camd_self && camd_left > 0 && camd_log;
    if (log) {
        InterlockedDecrement(&camd_left);
        fprintf(camd_log, "t=%lu ret=%p", GetTickCount(), __builtin_return_address(0));
        camd_floats(camd_log, "focus", focus, 3);
        void *comp = 0;
        if (camd_rd((char *)self + 0x3B8, 8)) comp = *(void **)((char *)self + 0x3B8);
        if (comp) camd_floats(camd_log, "comp_q_t_s", (char *)comp + 0x1C0, 12);
        /* базовый вид камеры, как его берёт расчёт позы (exe+0xA2DA00): GetCameraView компонента (vtable +0x550) */
        if (comp && camd_rd(comp, 8)) {
            typedef void (__fastcall *GetViewFn)(void *c, float dt, void *view);
            void **cvt = *(void ***)comp;
            if (camd_rd(cvt + 0x550 / 8, 8)) {
                /* FMinimalViewInfo с настройками постобработки — ~0x5A0 байт; буфер с запасом, обнулён (пустые TArray) */
                static __attribute__((aligned(16))) float view[4096];
                memset(view, 0, sizeof view);
                ((GetViewFn)cvt[0x550 / 8])(comp, 0.0f, view);
                camd_floats(camd_log, "compView", view, 8);
            }
        }
        camd_floats(camd_log, "st340", (char *)self + 0x340, 4);
        camd_floats(camd_log, "st350", (char *)self + 0x350, 4);
        camd_floats(camd_log, "st360", (char *)self + 0x360, 3);
        camd_floats(camd_log, "st380", (char *)self + 0x380, 4);
        camd_floats(camd_log, "a4", a4, 3);
        camd_floats(camd_log, "a5", a5, 3);
    }
    camd_orig(self, out, focus, a4, a5);
    if (log) {
        camd_floats(camd_log, "| out", out, 16);
        camd_floats(camd_log, "st340'", (char *)self + 0x340, 4);
        camd_floats(camd_log, "st380'", (char *)self + 0x380, 4);
        fprintf(camd_log, "\n");
        if (camd_left <= 0) { fflush(camd_log); }
    }
}
__declspec(dllexport) int ln2_camdiag(void *L)
{
    (void)L;
    FILE *rq = fopen("ue4ss/Mods/LN2Couch/native/camdiag_req.txt", "r");
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/camdiag_out.txt", "w");
    if (!out) { if (rq) fclose(rq); return 0; }
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    char cmd[32] = {0};
    unsigned long long vt = 0, slot = 0, cam = 0; long n = 0;
    int k = fscanf(rq, "%31s %llx %llx %llx %ld", cmd, &vt, &slot, &cam, &n);
    fclose(rq);
    if (k >= 1 && !strcmp(cmd, "install") && k == 5) {
        void **s = (void **)(uintptr_t)(vt + slot);
        if (!camd_rd(s, 8)) { fprintf(out, "ERR слот не читается\n"); fclose(out); return 0; }
        if (camd_slot) { /* уже стоит — только новая цель и счётчик */
            camd_self = (void *)(uintptr_t)cam; camd_left = n;
            fprintf(out, "OK уже, цель %p, вызовов %ld\n", camd_self, n); fclose(out); return 0;
        }
        if (!camd_log) camd_log = fopen("ue4ss/Mods/LN2Couch/native/camdiag_log.txt", "w");
        camd_orig = (CamPoseFn)*s;
        camd_self = (void *)(uintptr_t)cam; camd_left = n;
        DWORD old;
        if (!VirtualProtect(s, 8, PAGE_READWRITE, &old)) { fprintf(out, "ERR VirtualProtect\n"); fclose(out); return 0; }
        *s = (void *)camd_hook;
        VirtualProtect(s, 8, old, &old);
        camd_slot = s;
        fprintf(out, "OK стоит: слот %p было %p, цель %p, вызовов %ld\n", (void *)s, (void *)camd_orig, camd_self, n);
    } else if (k >= 1 && !strcmp(cmd, "uninstall")) {
        if (camd_slot) {
            DWORD old;
            VirtualProtect(camd_slot, 8, PAGE_READWRITE, &old);
            *camd_slot = (void *)camd_orig;
            VirtualProtect(camd_slot, 8, old, &old);
            camd_slot = 0;
        }
        camd_self = 0; camd_left = 0;
        if (camd_log) { fflush(camd_log); }
        fprintf(out, "OK снят\n");
    } else fprintf(out, "ERR команда\n");
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_campose */
/*
 * v0.9.303: ПОЗА КАМЕРЫ КОМНАТЫ ИЗ РАСЧЁТА САМОЙ ИГРЫ. Наша камера Шестой (RC.pose в main.lua) была упрощённой копией
 * расчёта игры: без наклона объёма камеры и поправок наклона по сторонам комнаты — у Шестой срезало ноги там, где
 * родная камера держит её целиком. Теперь поза берётся у функции камеры комнаты (vtable ADollhouseCameraActor +0x640,
 * exe+0xA295F0 → exe+0xA2DA00): точка фокуса → положение, поворот, угол. Функция только считает (её сглаживание
 * ведёт менеджер камеры, exe+0xA29C90), поэтому вызывать её для своей точки можно, не мешая камере Моно.
 * Lua: package.loadlib(DLL, "ln2_campose")(); запрос native/campose_req.txt: строки "<камера hex> <x> <y> <z>"
 * ответ native/campose_out.txt: на строку "OK x y z pitch yaw roll fov" | "ERR <причина>".
 */
typedef void (__fastcall *CamPoseFn2)(void *self, void *out, const float *focus, float *a4, float *a5);
static __attribute__((aligned(16))) unsigned char campose_view[0x4000];   /* FMinimalViewInfo (~0x5A0) с запасом; один на все вызовы: его TArray переиспользуются */
static int campose_inExe(const void *p)
{
    static uintptr_t lo = 0, hi = 0;
    if (!lo) {
        HMODULE m = GetModuleHandleA(NULL);
        IMAGE_DOS_HEADER *d = (IMAGE_DOS_HEADER *)m;
        IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((char *)m + d->e_lfanew);
        lo = (uintptr_t)m; hi = lo + nt->OptionalHeader.SizeOfImage;
    }
    return (uintptr_t)p >= lo && (uintptr_t)p < hi;
}
__declspec(dllexport) int ln2_campose(void *L)
{
    (void)L;
    FILE *rq = fopen("ue4ss/Mods/LN2Couch/native/campose_req.txt", "r");
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/campose_out.txt", "w");
    if (!out) { if (rq) fclose(rq); return 0; }
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned long long cam; float x, y, z; int lines = 0;
    while (lines < 16 && fscanf(rq, "%llx %f %f %f", &cam, &x, &y, &z) == 4) {
        lines++;
        void *self = (void *)(uintptr_t)cam;
        if (!peek_rvOK(self, 0x430)) { fprintf(out, "ERR камера не читается\n"); continue; }
        void **vt = *(void ***)self;
        if (!campose_inExe(vt) || !peek_rvOK(vt + 0x640 / 8, 8) || !campose_inExe(vt[0x640 / 8])) { fprintf(out, "ERR не камера игры\n"); continue; }
        /* другая сборка: слот 0x640 мог сдвинуться — вызываем, только если там та самая функция (её начало, как в
         * Steam Enhanced 90 082 816 байт; ?? — смещение вызова, оно у сборок разное). Иначе Lua берёт свой расчёт */
        {
            static const short SIG[] = { 0x40,0x55,0x56,0x41,0x54,0x41,0x55,0x41,0x56,0x48,0x8d,0xac,0x24,0x90,0xe8,0xff,0xff,
                                         0xb8,0x70,0x18,0x00,0x00,0xe8,-1,-1,-1,-1,0x48,0x2b,0xe0 };
            const unsigned char *fn = (const unsigned char *)vt[0x640 / 8];
            int okSig = peek_rvOK(fn, sizeof SIG / sizeof SIG[0]);
            for (size_t i = 0; okSig && i < sizeof SIG / sizeof SIG[0]; i++) if (SIG[i] >= 0 && fn[i] != (unsigned char)SIG[i]) okSig = 0;
            if (!okSig) { fprintf(out, "ERR в слоте 0x640 не та функция (другая сборка игры)\n"); continue; }
        }
        float focus[3] = { x, y, z }, b1[3], b2[3];
        ((CamPoseFn2)vt[0x640 / 8])(self, campose_view, focus, b1, b2);
        const float *v = (const float *)campose_view;   /* FMinimalViewInfo: Location, Rotation (Pitch, Yaw, Roll), FOV */
        fprintf(out, "OK %.3f %.3f %.3f %.4f %.4f %.4f %.4f\n", v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
    }
    fclose(rq); fclose(out);
    return 0;
}


/* ======================================================================= ln2_pzact */
/*
 * v0.9.306: КТО ДЕЙСТВУЕТ С ЧАСТЬЮ ПАЗЛА. Игра сообщает предмету начало действия (событие ReceivePieceStartAction) из
 * Puzzle_StartAction (exe+0x12C0980, образец PZ_STARTACTION; часть, isPlayer, isPlaypal) — вызовов в коде 6 (взятие
 * рукой, вставка в гнездо, из скрипта…). Героя знает только Puzzle_RoleCheck (exe+0x12B93D0, PZ_ROLECHECK; часть, ?,
 * герой: по признакам героя решает роль, зовёт Puzzle_StartAction, дописывает героя в +0x550). На время обоих вызовов
 * запоминаем часть (и героя, если он известен). Места — call и jmp rel32 (хвостовые: 0x129AD3C, 0x12C0AE7) — decide() отвечает на «кто игрок» этой части тем, кто взялся, а если
 * героя не передали — ближним к части. Все call rel32 обеих функций подменяются переходом через заглушки рядом с игрой.
 * Lua: package.loadlib(DLL, "ln2_pzact")(); запрос native/pzact_req.txt: "hook" | "unhook"
 */
typedef void (__fastcall *PzRoleFn)(void *piece, void *a2, void *pawn);
typedef void (__fastcall *PzStartFn)(void *piece, unsigned char isPlayer, unsigned char isPlaypal);
static PzRoleFn pz_role = 0;
static PzStartFn pz_start = 0;
static unsigned char *pz_tramp = 0;
static unsigned char *pz_sites[48]; static unsigned char pz_saved[48][5]; static int pz_n = 0;
/* v0.9.380: Puzzle_StartActionForPawn(часть, герой) — взятие рукой, замки: роль считает по признакам героя и уходит переходом в
 * Puzzle_StartAction, где героя уже нет. Шестая игрока 2 носит признак «игрок» (враги её видят), замок спрашивал «кто игрок», ответ был
 * «ближний» — Моно: ключ вставляла Шестая, а анимация доставалась Моно. Адрес — от самого перехода: начало функции за 0x87 байт */
typedef void (__fastcall *PzPawnFn)(void *piece, void *pawn);
static PzPawnFn pz_pawn = 0;
static void __fastcall pz_pawnThunk(void *piece, void *pawn)
{
    void *pp = g_actPiece, *pw = g_actPawn;
    g_actPiece = piece; g_actPawn = pawn;
    pz_pawn(piece, pawn);
    g_actPiece = pp; g_actPawn = pw;
}
static unsigned char *pz_findPawn(unsigned char **ss, int ns)
{
    static const unsigned char SIG[] = { 0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x20,0x48,0x8b,0xda,0x48,0x8b,0xf1,0x48,0x85,0xd2 };
    for (int i = 0; i < ns; i++) if (ss[i][0] == 0xE9 && !memcmp(ss[i] - 0x87, SIG, sizeof SIG)) return ss[i] - 0x87;
    return 0;
}
static void __fastcall pz_roleThunk(void *piece, void *a2, void *pawn)
{
    void *pp = g_actPiece, *pw = g_actPawn;
    g_actPiece = piece; g_actPawn = pawn;
    pz_role(piece, a2, pawn);
    g_actPiece = pp; g_actPawn = pw;
}
static void __fastcall pz_startThunk(void *piece, unsigned char isPlayer, unsigned char isPlaypal)
{
    if (g_actPiece == piece) { pz_start(piece, isPlayer, isPlaypal); return; }   /* из Puzzle_RoleCheck — герой уже известен */
    void *pp = g_actPiece, *pw = g_actPawn;
    g_actPiece = piece; g_actPawn = 0;
    pz_start(piece, isPlayer, isPlaypal);
    g_actPiece = pp; g_actPawn = pw;
}
static int pz_scan(unsigned char *fn, unsigned char **found, int max)
{
    HMODULE m = GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((char *)m + ((IMAGE_DOS_HEADER *)m)->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    unsigned char *t0 = 0, *t1 = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) if (!memcmp(sec[i].Name, ".text", 5)) { t0 = (unsigned char *)m + sec[i].VirtualAddress; t1 = t0 + sec[i].Misc.VirtualSize; }
    if (!t0) return -1;
    int nf = 0;
    for (unsigned char *p = t0; p + 5 <= t1; p++) {
        /* call rel32 и jmp rel32 (хвостовой вызов: компилятор кончает функцию переходом — так зовёт гнездо PuzzleSlotActor) */
        if ((*p != 0xE8 && *p != 0xE9) || p + 5 + *(int32_t *)(p + 1) != fn) continue;
        if (nf < max) found[nf] = p;
        nf++;
    }
    return nf;
}
__declspec(dllexport) int ln2_pzact(void *L)
{
    (void)L;
    FILE *rq = fopen("ue4ss/Mods/LN2Couch/native/pzact_req.txt", "r");
    FILE *out = fopen("ue4ss/Mods/LN2Couch/native/pzact_out.txt", "w");
    if (!out) { if (rq) fclose(rq); return 0; }
    char cmd[16] = {0};
    if (!rq || fscanf(rq, "%15s", cmd) != 1) { if (rq) fclose(rq); fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    fclose(rq);
    if (!strcmp(cmd, "hook")) {
        if (pz_n) { fprintf(out, "OK уже, мест %d\n", pz_n); fclose(out); return 0; }
        unsigned char *fr = RA(R_PZ_ROLECHECK), *fs = RA(R_PZ_STARTACTION);
        if (!fr || !fs) { fprintf(out, "ERR не та версия игры (функций нет: роль %p, начало %p)\n", (void *)fr, (void *)fs); fclose(out); return 0; }
        unsigned char *sr[8], *ss[16];
        int nr = pz_scan(fr, sr, 8), ns = pz_scan(fs, ss, 16);
        if (nr < 1 || nr > 8 || ns < 1 || ns > 16) { fprintf(out, "ERR вызовов: роль %d, начало %d\n", nr, ns); fclose(out); return 0; }
        if (!pz_tramp) pz_tramp = alloc_near(fs);
        if (!pz_tramp) { fprintf(out, "ERR нет памяти рядом с игрой\n"); fclose(out); return 0; }
        pz_tramp[0] = 0xFF; pz_tramp[1] = 0x25; *(int32_t *)(pz_tramp + 2) = 0; *(void **)(pz_tramp + 6) = (void *)pz_roleThunk;
        pz_tramp[16] = 0xFF; pz_tramp[17] = 0x25; *(int32_t *)(pz_tramp + 18) = 0; *(void **)(pz_tramp + 22) = (void *)pz_startThunk;
        FlushInstructionCache(GetCurrentProcess(), pz_tramp, 64);
        pz_role = (PzRoleFn)fr; pz_start = (PzStartFn)fs;
        unsigned char *fp = pz_findPawn(ss, ns), *sp[20]; int np = fp ? pz_scan(fp, sp, 20) : 0;
        if (np < 0 || np > 20) np = 0;
        if (np) {
            pz_pawn = (PzPawnFn)fp;
            pz_tramp[32] = 0xFF; pz_tramp[33] = 0x25; *(int32_t *)(pz_tramp + 34) = 0; *(void **)(pz_tramp + 38) = (void *)pz_pawnThunk;
            FlushInstructionCache(GetCurrentProcess(), pz_tramp, 64);
        }
        unsigned char *all[48], *to[48]; int na = 0;
        for (int i = 0; i < np; i++) { all[na] = sp[i]; to[na++] = pz_tramp + 32; }
        for (int i = 0; i < nr; i++) { all[na] = sr[i]; to[na++] = pz_tramp; }
        for (int i = 0; i < ns; i++) { all[na] = ss[i]; to[na++] = pz_tramp + 16; }
        for (int i = 0; i < na; i++) {
            int64_t rel = (int64_t)(to[i] - (all[i] + 5));
            if (rel > 0x7fffffffLL || rel < -0x80000000LL) { fprintf(out, "ERR далеко\n"); fclose(out); return 0; }
        }
        for (int i = 0; i < na; i++) {
            unsigned char nb[5]; nb[0] = all[i][0]; *(int32_t *)(nb + 1) = (int32_t)(to[i] - (all[i] + 5));   /* тот же код: call или jmp */
            memcpy(pz_saved[i], all[i], 5);
            if (!patch5(all[i], nb)) { fprintf(out, "ERR защита памяти\n"); fclose(out); return 0; }
            pz_sites[i] = all[i]; pz_n = i + 1;
        }
        { int nj = 0; for (int i = 0; i < na; i++) if (all[i][0] == 0xE9) nj++;
          fprintf(out, "OK hook: вызовов роли %d, начала действия %d (из них переходов jmp %d), с героем %d\n", nr, ns, nj, np); }
    } else if (!strcmp(cmd, "unhook")) {
        for (int i = 0; i < pz_n; i++) patch5(pz_sites[i], pz_saved[i]);
        pz_n = 0; g_actPiece = 0; g_actPawn = 0;
        fprintf(out, "OK unhook\n");
    } else fprintf(out, "ERR команда\n");
    fclose(out);
    return 0;
}

/* ======================================================================= ln2_weakarr */
/*
 * v0.9.318: fill a TArray<TWeakObjectPtr<…>> (e.g. APlayerController::HiddenPrimitiveComponents) with objects.
 * UE4SS refuses to write UObjects into weak-pointer arrays ("[push_weakobjectproperty] Value must be UObject…" even for
 * objects from FindAllOf), so Lua sizes the array with nil writes (UE4SS allocates them as empty weak pointers
 * {INDEX_NONE,0}, checked by bridge wk1) and here each slot gets the engine's own FWeakObjectPtr::operator=(UObject*)
 * (R_WEAKSET), which also allocates the object's serial number.
 *   request  native/weakarr_req.txt : line 1 "<address of the TArray struct hex>", then "<object address hex>" per slot
 *   response native/weakarr_out.txt : "OK <n>" | "ERR <reason>"
 */
#define WA_REQ "ue4ss/Mods/LN2Couch/native/weakarr_req.txt"
#define WA_OUT "ue4ss/Mods/LN2Couch/native/weakarr_out.txt"
__declspec(dllexport) int ln2_weakarr(void *L)
{
    (void)L;
    FILE *out = fopen(WA_OUT, "w");
    if (!out) return 0;
    FILE *rq = fopen(WA_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    if (rmemcmp(RA(R_WEAKSET), SIG_WEAKSET, sizeof SIG_WEAKSET)) {
        fclose(rq); fprintf(out, "ERR версия игры другая — FWeakObjectPtr::operator= не найден\n"); fclose(out); return 0;
    }
    WeakSetFn weakSet = (WeakSetFn)(RA(R_WEAKSET));
    unsigned long long aa = 0, o;
    if (fscanf(rq, "%llx", &aa) != 1 || !readable((void *)(uintptr_t)aa, sizeof(Arr))) {
        fclose(rq); fprintf(out, "ERR нет массива\n"); fclose(out); return 0;
    }
    Arr *arr = (Arr *)(uintptr_t)aa;
    void *objs[4096]; int n = 0;
    while (n < 4096 && fscanf(rq, "%llx", &o) == 1) objs[n++] = (void *)(uintptr_t)o;
    fclose(rq);
    if (arr->num != n || arr->max < n || n == 0) { fprintf(out, "ERR размер %d, объектов %d\n", arr->num, n); fclose(out); return 0; }
    if (!writable(arr->data) || !writable((char *)arr->data + (size_t)n * 8 - 4)) {
        fprintf(out, "ERR память массива\n"); fclose(out); return 0;
    }
    int done = 0;
    for (int i = 0; i < n; i++) {
        int *slot = (int *)((char *)arr->data + (size_t)i * 8);
        /* only an empty slot ({INDEX_NONE,0} as Lua made it), only a live-looking object (readable, InternalIndex >= 0) */
        if (!readable(objs[i], 0x10) || *(int *)((char *)objs[i] + 0xc) < 0) continue;
        if (slot[0] != -1 && slot[0] != 0) continue;
        weakSet(slot, objs[i]);
        if (slot[0] == *(int *)((char *)objs[i] + 0xc)) done++;
    }
    fprintf(out, "OK %d\n", done);
    fclose(out);
    return 0;
}


/* ======================================================================= ln2_kill */
/*
 * v0.9.342: DeathSystem::Kill with a death-handler asset. The UFunction's second parameter is a TSoftObjectPtr
 * (FSoftObjectPtr 0x28: FWeakObjectPtr +0, TagAtLastTest +8, FSoftObjectPath{FName +0x10, FString +0x18}); UE4SS
 * copied a UObject pointer into it — fatal 20.12 21:19:42 (VCRUNTIME memcpy). Here the soft pointer is built the engine's
 * way: the weak part by FWeakObjectPtr::operator= (R_WEAKSET), so Get() returns the object without resolving the path;
 * the path FName is the asset's own name (non-empty — Kill checks it). Native Kill (exe 0x128E170, by execKill
 * 0x1323910): Kill(pawn, FSoftObjectPtr*, FVector* worldDirection, uint8 cause, bool force).
 *   request  native/kill_req.txt : "<pawn hex> <asset hex> <cause dec> <force 0|1>"
 *   response native/kill_out.txt : "OK" | "ERR <reason>"
 */
#define KL_REQ "ue4ss/Mods/LN2Couch/native/kill_req.txt"
#define KL_OUT "ue4ss/Mods/LN2Couch/native/kill_out.txt"
typedef void (*DsKillFn)(void *pawn, void *softPtr, float *dir, unsigned char cause, unsigned char force);
__declspec(dllexport) int ln2_kill(void *L)
{
    (void)L;
    FILE *out = fopen(KL_OUT, "w");
    if (!out) return 0;
    FILE *rq = fopen(KL_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned long long pa = 0, aa = 0; int cause = 0, force = 0;
    int n = fscanf(rq, "%llx %llx %d %d", &pa, &aa, &cause, &force);
    fclose(rq);
    if (n != 4) { fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
    unsigned char *k = RA(R_DS_KILL);
    if (!k) { fprintf(out, "ERR не та версия игры (DS_KILL)\n"); fclose(out); return 0; }
    if (rmemcmp(RA(R_WEAKSET), SIG_WEAKSET, sizeof SIG_WEAKSET)) { fprintf(out, "ERR не та версия игры (WEAKSET)\n"); fclose(out); return 0; }
    void *pawn = (void *)(uintptr_t)pa, *asset = (void *)(uintptr_t)aa;
    if (!readable(pawn, 0x20) || *(int *)((char *)pawn + 0xc) < 0) { fprintf(out, "ERR пешка\n"); fclose(out); return 0; }
    if (!readable(asset, 0x20) || *(int *)((char *)asset + 0xc) < 0) { fprintf(out, "ERR данные смерти\n"); fclose(out); return 0; }
    static unsigned char sp[0x28];
    memset(sp, 0, sizeof sp);
    *(int *)sp = -1;
    ((WeakSetFn)(RA(R_WEAKSET)))(sp, asset);
    if (*(int *)sp != *(int *)((char *)asset + 0xc)) { fprintf(out, "ERR слабая ссылка не легла\n"); fclose(out); return 0; }
    memcpy(sp + 0x10, (char *)asset + 0x18, 8);           /* FName NamePrivate объекта — путь не пустой */
    float dir[3] = { 0, 0, 0 };
    ((DsKillFn)k)(pawn, sp, dir, (unsigned char)cause, (unsigned char)(force != 0));
    fprintf(out, "OK\n");
    fclose(out);
    return 0;
}
