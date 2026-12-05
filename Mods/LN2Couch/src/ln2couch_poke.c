/*
 * ln2couch_poke.dll — LN2Couch: write 4-byte values into game memory (with a check that the page is committed and
 * writable). Used to switch off a PawnTriggerVolume's "pawn left" delegate list (TArray Num at +0x2A8) for the
 * moment one hero leaves while the other is still inside, and to put it back right after.
 * Lua: package.loadlib(POKE_DLL, "ln2_poke")() on the game thread.
 *   request  ue4ss/Mods/LN2Couch/native/poke_req.txt : lines "<addr hex> <value dec>"
 *   response ue4ss/Mods/LN2Couch/native/poke_out.txt : per line "OK <old value>" | "ERR"
 * Build: x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch_poke.dll ln2couch_poke.c -Wl,--kill-at
 */
#include <windows.h>
#include <stdio.h>
#define OUT_PATH "ue4ss/Mods/LN2Couch/native/poke_out.txt"
#define REQ_PATH "ue4ss/Mods/LN2Couch/native/poke_req.txt"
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
    FILE *out = fopen(OUT_PATH, "w");
    if (!out) return 0;
    FILE *rq = fopen(REQ_PATH, "r");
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
