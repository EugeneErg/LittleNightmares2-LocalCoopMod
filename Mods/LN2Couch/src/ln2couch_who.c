// LN2Couch: «кто игрок» — по тому, кто спрашивает.
// Заменяет UFunction::Func у OverseerBlueprintLibrary.GetHeliosPlayerPawn своей прослойкой.
// Ставится РАНЬШЕ перехватов UE4SS — UE4SS потом оборачивает её как «оригинал», поэтому
// ответы Lua-перехватов (люк вдвоём и т.п.) главнее. Прослойка: зовёт настоящую функцию,
// смотрит, чей скрипт спрашивает (FFrame::Object), и если это вещь в мире рядом с героями —
// отвечает тем героем (Моно или клон), кто к ней ближе. Компоненты/части самих героев
// получают своего героя. Остальное (менеджеры, сценарий уровня) — как в игре (Моно).
// Настройка — файл native/who_req.txt (ключ=значение), вызов ln2_who() из Lua.
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

typedef void (*NativeFn)(void* ctx, unsigned char* stack, void* result);

static NativeFn g_prev = 0;
static void** g_slot = 0;
static void* g_thunkFn = 0;
static volatile int g_on = 0, g_block = 0, g_ownerRule = 1;
static void *g_mono = 0, *g_clone = 0, *g_monoCls = 0, *g_cloneCls = 0;
static void *cActor = 0, *cComp = 0, *cScene = 0;
static void* cExcl[16]; static int nExcl = 0;
static int offRoot = -1, offRel = -1, offOwner = -1, offAttach = -1;
static double g_radius = 3000.0;
static long long st_calls = 0, st_mono = 0, st_clone = 0, st_keep = 0, st_noloc = 0, st_excl = 0, st_far = 0, st_own = 0;
static void* st_lastCaller = 0; static void* st_lastCloneCaller = 0;

#define OFF_CLASS 0x10
#define OFF_OUTER 0x20
#define OFF_SUPER 0x40
#define OFF_FUNC  0xD8
#define FRAME_OBJECT 0x18

static int readable(const void* p, size_t n) {
  if (!p || (unsigned long long)p < 0x10000) return 0;
  MEMORY_BASIC_INFORMATION mbi;
  if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
  if (mbi.State != MEM_COMMIT) return 0;
  if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
  unsigned char* end = (unsigned char*)mbi.BaseAddress + mbi.RegionSize;
  return (unsigned char*)p + n <= end;
}
static void* rdp(const void* base, int off) { const unsigned char* a = (const unsigned char*)base + off; if (!readable(a, 8)) return 0; return *(void* const*)a; }
static int isA(void* obj, void* cls) {
  if (!obj || !cls) return 0;
  void* c = rdp(obj, OFF_CLASS);
  for (int i = 0; c && i < 40; i++) { if (c == cls) return 1; c = rdp(c, OFF_SUPER); }
  return 0;
}
static int heroOk(void* p, void* cls) { return p && readable(p, 0x40) && rdp(p, OFF_CLASS) == cls; }
// мировое место актёра: корень → (наверх по креплениям) → RelativeLocation
static int actorLoc(void* actor, float out[3]) {
  if (offRoot < 0 || offRel < 0) return 0;
  void* sc = rdp(actor, offRoot);
  for (int i = 0; sc && offAttach >= 0 && i < 8; i++) { void* par = rdp(sc, offAttach); if (!par) break; sc = par; }
  if (!sc) return 0;
  const unsigned char* a = (const unsigned char*)sc + offRel;
  if (!readable(a, 12)) return 0;
  memcpy(out, a, 12);
  if (out[0] != out[0] || fabsf(out[0]) > 1e7f) return 0;
  return 1;
}
static double dist3(const float a[3], const float b[3]) { double x = a[0]-b[0], y = a[1]-b[1], z = (a[2]-b[2]) * 2.0; return sqrt(x*x + y*y + z*z); }

static void thunk(void* ctx, unsigned char* stack, void* result) {
  g_prev(ctx, stack, result);
  st_calls++;
  if (!g_on || g_block || !result) return;
  if (!heroOk(g_mono, g_monoCls) || !heroOk(g_clone, g_cloneCls)) return;
  void* cur = *(void**)result;
  if (cur != g_mono) { st_keep++; return; }   // кто-то (перехват Lua) уже решил иначе — не трогаем
  void* caller = rdp(stack, FRAME_OBJECT);
  if (!caller) return;
  st_lastCaller = caller;
  // до актёра: сам актёр / владелец компонента / внешние объекты (анимация → сетка → актёр)
  void* actor = 0; void* o = caller;
  for (int i = 0; o && i < 6; i++) {
    if (isA(o, cActor)) { actor = o; break; }
    if (offOwner >= 0 && isA(o, cComp)) { void* own = rdp(o, offOwner); if (own && isA(own, cActor)) { actor = own; break; } }
    o = rdp(o, OFF_OUTER);
  }
  if (!actor) { st_noloc++; return; }
  if (actor == g_clone) { if (g_ownerRule) { *(void**)result = g_clone; st_own++; st_clone++; st_lastCloneCaller = caller; } return; }
  if (actor == g_mono) { st_own++; st_mono++; return; }
  for (int i = 0; i < nExcl; i++) if (isA(actor, cExcl[i])) { st_excl++; return; }
  float la[3], lm[3], lc[3];
  if (!actorLoc(actor, la) || !actorLoc(g_mono, lm) || !actorLoc(g_clone, lc)) { st_noloc++; return; }
  double dm = dist3(la, lm), dc = dist3(la, lc);
  if (dm > g_radius && dc > g_radius) { st_far++; return; }
  if (dc + 1.0 < dm) { *(void**)result = g_clone; st_clone++; st_lastCloneCaller = caller; } else st_mono++;
}

static void* hexp(const char* s) { return (void*)(unsigned long long)_strtoui64(s, 0, 16); }

static void writeOut(const char* msg) {
  FILE* f = fopen("ue4ss/Mods/LN2Couch/native/who_out.txt", "w");
  if (!f) return;
  fprintf(f, "%s\ninstalled=%d on=%d block=%d owner=%d slot=%p prev=%p mono=%p clone=%p offs=%d,%d,%d,%d excl=%d radius=%.0f\n",
    msg, g_slot != 0, g_on, g_block, g_ownerRule, (void*)g_slot, (void*)g_prev, g_mono, g_clone, offRoot, offRel, offOwner, offAttach, nExcl, g_radius);
  fprintf(f, "calls=%lld mono=%lld clone=%lld keep=%lld own=%lld excl=%lld far=%lld noloc=%lld last=%p lastClone=%p\n",
    st_calls, st_mono, st_clone, st_keep, st_own, st_excl, st_far, st_noloc, st_lastCaller, st_lastCloneCaller);
  fclose(f);
}

__declspec(dllexport) int ln2_who(void* L) {
  (void)L;
  FILE* f = fopen("ue4ss/Mods/LN2Couch/native/who_req.txt", "r");
  if (!f) { writeOut("нет who_req.txt"); return 0; }
  char line[512]; char msg[256] = "ok";
  while (fgets(line, sizeof(line), f)) {
    char* eq = strchr(line, '='); if (!eq) continue;
    *eq = 0; char* k = line; char* v = eq + 1;
    v[strcspn(v, "\r\n")] = 0;
    if (!strcmp(k, "install")) {
      void* fn = hexp(v);
      if (!g_slot && fn && readable((unsigned char*)fn + OFF_FUNC, 8)) {
        g_slot = (void**)((unsigned char*)fn + OFF_FUNC);
        g_prev = (NativeFn)*g_slot;
        g_thunkFn = (void*)thunk;
        if (g_prev && (void*)g_prev != g_thunkFn) { *g_slot = g_thunkFn; snprintf(msg, sizeof msg, "поставлено"); }
        else { g_slot = 0; snprintf(msg, sizeof msg, "Func пустой"); }
      } else if (g_slot) snprintf(msg, sizeof msg, "уже стоит");
      else snprintf(msg, sizeof msg, "плохой адрес функции");
    }
    else if (!strcmp(k, "on")) g_on = atoi(v);
    else if (!strcmp(k, "block")) g_block = atoi(v);
    else if (!strcmp(k, "owner")) g_ownerRule = atoi(v);
    else if (!strcmp(k, "radius")) g_radius = atof(v);
    else if (!strcmp(k, "mono")) { g_mono = hexp(v); g_monoCls = g_mono && readable(g_mono, 0x20) ? rdp(g_mono, OFF_CLASS) : 0; }
    else if (!strcmp(k, "clone")) { g_clone = hexp(v); g_cloneCls = g_clone && readable(g_clone, 0x20) ? rdp(g_clone, OFF_CLASS) : 0; }
    else if (!strcmp(k, "actor")) cActor = hexp(v);
    else if (!strcmp(k, "comp")) cComp = hexp(v);
    else if (!strcmp(k, "scene")) cScene = hexp(v);
    else if (!strcmp(k, "exclclear")) nExcl = 0;
    else if (!strcmp(k, "excl")) { if (nExcl < 16) cExcl[nExcl++] = hexp(v); }
    else if (!strcmp(k, "offroot")) offRoot = atoi(v);
    else if (!strcmp(k, "offrel")) offRel = atoi(v);
    else if (!strcmp(k, "offowner")) offOwner = atoi(v);
    else if (!strcmp(k, "offattach")) offAttach = atoi(v);
    else if (!strcmp(k, "stats")) { }
  }
  fclose(f);
  writeOut(msg);
  return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID p) { (void)h; (void)r; (void)p; return TRUE; }
