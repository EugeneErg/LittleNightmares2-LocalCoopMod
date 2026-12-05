/*
 * ln2couch_peek.dll — LN2Couch: safe read of game memory for diagnostics.
 * Lua: package.loadlib(PEEK_DLL, "ln2_peek")() — no Lua API is used.
 *   request  ue4ss/Mods/LN2Couch/native/peek_req.txt : lines "<addr hex> <bytes dec>" (up to 64 lines, bytes <= 512)
 *   response ue4ss/Mods/LN2Couch/native/peek_out.txt : one line per request: hex bytes, or "ERR"
 * Build: x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch_peek.dll ln2couch_peek.c -Wl,--kill-at
 */
#include <windows.h>
#include <stdio.h>
#define OUT_PATH "ue4ss/Mods/LN2Couch/native/peek_out.txt"
#define REQ_PATH "ue4ss/Mods/LN2Couch/native/peek_req.txt"
static int rvOK(const void *p, size_t n)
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
    FILE *rq = fopen(REQ_PATH, "r");
    FILE *out = fopen(OUT_PATH, "w");
    if (!out) { if (rq) fclose(rq); return 0; }
    if (!rq) { fprintf(out, "ERR\n"); fclose(out); return 0; }
    unsigned long long a; int n, lines = 0;
    while (lines < 64 && fscanf(rq, "%llx %d", &a, &n) == 2) {
        lines++;
        if (n <= 0 || n > 512 || !rvOK((void *)(uintptr_t)a, (size_t)n)) { fprintf(out, "ERR\n"); continue; }
        const unsigned char *p = (const unsigned char *)(uintptr_t)a;
        for (int i = 0; i < n; i++) fprintf(out, "%02x", p[i]);
        fprintf(out, "\n");
    }
    fclose(rq); fclose(out);
    return 0;
}
