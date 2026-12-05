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
#include <windows.h>
#include <stdio.h>
#include <string.h>
#define OUT_PATH "ue4ss/Mods/LN2Couch/native/ext_out.txt"
#define REQ_PATH "ue4ss/Mods/LN2Couch/native/ext_req.txt"
static const unsigned char START_SIG[16] = {0x48,0x89,0x5c,0x24,0x20,0x55,0x56,0x57,0x48,0x8d,0x6c,0x24,0x90,0x48,0x81,0xec};
static const unsigned char STOP_SIG[16]  = {0x48,0x89,0x5c,0x24,0x18,0x57,0x48,0x81,0xec,0x40,0x01,0x00,0x00,0x44,0x0f,0x29};
typedef void (*StartFn)(void *mgr, void *actor, float unused1, float seconds, unsigned char easing);
typedef void (*StopFn)(void *mgr, float seconds, unsigned long long unused, unsigned char easing);
static int rvOK(const void *p, size_t n)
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
    FILE *out = fopen(OUT_PATH, "w");
    if (!out) return 0;
    FILE *rq = fopen(REQ_PATH, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    char cmd[16] = {0}; unsigned long long mgr = 0, actor = 0; float secs = 0.0f;
    int n = fscanf(rq, "%15s %llx", cmd, &mgr);
    if (n == 2 && !strcmp(cmd, "start")) { if (fscanf(rq, "%llx", &actor) == 1) n = 3; if (fscanf(rq, "%f", &secs) != 1) secs = 0.0f; }
    else if (n == 2) { if (fscanf(rq, "%f", &secs) != 1) secs = 0.0f; }
    if (secs < 0.0f || secs > 5.0f) secs = 0.0f;
    fclose(rq);
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    if (n < 2 || !mgr || !rvOK((void *)(uintptr_t)mgr, (strcmp(cmd, "listen") && strcmp(cmd, "spatial") && strcmp(cmd, "track")) ? 0x3970 : 0x200)) { fprintf(out, "ERR запрос/менеджер\n"); fclose(out); return 0; }
    if (!strcmp(cmd, "start")) {
        unsigned char *f = base + 0xA309A0;
        if (n < 3 || !actor || !rvOK((void *)(uintptr_t)actor, 0x300)) { fprintf(out, "ERR камера\n"); fclose(out); return 0; }
        if (!rvOK(f, 16) || memcmp(f, START_SIG, 16)) { fprintf(out, "ERR не та версия игры (start)\n"); fclose(out); return 0; }
        /* x64: arg1 rcx, arg2 rdx, arg3 xmm2, arg4 r9 — pass seconds as the 3rd (float) argument */
        typedef void (*S3)(void *, void *, float, unsigned long long);
        ((S3)f)((void *)(uintptr_t)mgr, (void *)(uintptr_t)actor, secs, 0ULL);
        fprintf(out, "OK start, внешний=%d\n", *((unsigned char *)(uintptr_t)mgr + 0x2C60));
    } else if (!strcmp(cmd, "stop")) {
        unsigned char *f = base + 0xA30CC0;
        if (!rvOK(f, 16) || memcmp(f, STOP_SIG, 16)) { fprintf(out, "ERR не та версия игры (stop)\n"); fclose(out); return 0; }
        typedef void (*T3)(void *, float, unsigned long long);
        ((T3)f)((void *)(uintptr_t)mgr, secs, 0ULL);
        fprintf(out, "OK stop, внешний=%d\n", *((unsigned char *)(uintptr_t)mgr + 0x2C60));
    } else if (!strcmp(cmd, "listen")) {
        static const unsigned char ADD_SIG[16] = {0x40,0x55,0x53,0x41,0x55,0x41,0x56,0x48,0x8d,0x6c,0x24,0xc1,0x48,0x81,0xec,0xb8};
        static const unsigned char GET_SIG[16] = {0x48,0x83,0xec,0x28,0x80,0x3d,0x8e,0x4a,0x10,0x04,0x00,0x75,0x7b,0x65,0x48,0x8b};
        unsigned char *fa = base + 0x102C360, *fg = base + 0x1034AB0;
        if (!rvOK(fa, 16) || memcmp(fa, ADD_SIG, 16) || !rvOK(fg, 16) || memcmp(fg, GET_SIG, 16)) { fprintf(out, "ERR не та версия игры (listen)\n"); fclose(out); return 0; }
        typedef void *(*G0)(void);
        typedef void (*A2)(void *, void *);
        void *dev = ((G0)fg)();
        if (!dev) { fprintf(out, "ERR нет звукового устройства\n"); fclose(out); return 0; }
        ((A2)fa)(dev, (void *)(uintptr_t)mgr);   /* mgr = адрес AkComponent */
        fprintf(out, "OK listen\n");
    } else if (!strcmp(cmd, "spatial")) {
        static const unsigned char GET_SIG[16] = {0x48,0x83,0xec,0x28,0x80,0x3d,0x8e,0x4a,0x10,0x04,0x00,0x75,0x7b,0x65,0x48,0x8b};
        static const unsigned char REG_SIG[16] = {0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0xd9,0xe8,0xf2,0x7e,0x67,0xfd,0x48,0x8b};
        unsigned char *fg = base + 0x1034AB0, *fr = base + 0x363E1B0;
        if (!rvOK(fg, 16) || memcmp(fg, GET_SIG, 16) || !rvOK(fr, 16) || memcmp(fr, REG_SIG, 16)) { fprintf(out, "ERR не та версия игры (spatial)\n"); fclose(out); return 0; }
        typedef void *(*G0)(void);
        typedef int (*R1)(void *);
        unsigned char *dev = (unsigned char *)((G0)fg)();
        if (!dev || !rvOK(dev + 0x218, 8)) { fprintf(out, "ERR нет звукового устройства\n"); fclose(out); return 0; }
        void **slot = (void **)(dev + 0x218);
        void *old = *slot;
        if (old != (void *)(uintptr_t)mgr) { *slot = (void *)(uintptr_t)mgr; ((R1)fr)((void *)(uintptr_t)mgr); fprintf(out, "OK spatial было %llx, стало %llx\n", (unsigned long long)(uintptr_t)old, mgr); }
        else fprintf(out, "OK spatial уже %llx\n", mgr);
    } else if (!strcmp(cmd, "track")) {
        static const unsigned char GET_SIG[16] = {0x48,0x83,0xec,0x28,0x80,0x3d,0x8e,0x4a,0x10,0x04,0x00,0x75,0x7b,0x65,0x48,0x8b};
        static const unsigned char SET_SIG[16] = {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x20,0x48};
        unsigned char *fg = base + 0x1034AB0, *fs = base + 0x1040760;
        if (!rvOK(fg, 16) || memcmp(fg, GET_SIG, 16) || !rvOK(fs, 16) || memcmp(fs, SET_SIG, 16)) { fprintf(out, "ERR не та версия игры (track)\n"); fclose(out); return 0; }
        typedef void *(*G0)(void);
        typedef void (*S2)(void *, void *);
        void *dev = ((G0)fg)();
        if (!dev) { fprintf(out, "ERR нет звукового устройства\n"); fclose(out); return 0; }
        ((S2)fs)(dev, (void *)(uintptr_t)mgr);
        fprintf(out, "OK track\n");
    } else fprintf(out, "ERR команда\n");
    fclose(out);
    return 0;
}
