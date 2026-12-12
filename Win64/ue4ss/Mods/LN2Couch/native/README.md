# ln2couch.dll

Native helper for the LN2Couch mod. The Lua mod (`Scripts/main.lua`) loads it with `package.loadlib`
and talks to it through small request/answer text files in this folder (`*_req.txt` → `*_out.txt`).

What it does (details in the comments of `ln2couch.c`):

- input of the second gamepad and the second local player;
- split-screen layout (left/right, top/bottom) and the camera of Player 2;
- sound for both heroes (which sound zone is active, the second listener);
- answers the game's "who is the player" questions for both heroes (enemies, level scripts);
- safe memory reads/writes the Lua side needs (checked memory only);
- removes an AI-partner ability override from Six when Player 2 controls her, with the game's own Remove function
  (`ln2_abirm`; the game finds the override by the address of the original data, which Lua cannot pass).
- `ln2_abiset` — puts/removes the game's own ability override (no walking, jumping, sliding, grabbing) on a hero, from a persistent buffer in the DLL (ApplyAbilitySetOverride/RemoveAbilitySetOverride of the game, found by byte patterns ABI_APPLY/ABI_CTOR/ABI_REMOVE). Used while a hero holds the rifle in the tool shed.

It patches a few call sites of `Little_Nightmares_II_Enhanced-Win64-Shipping.exe`. It does not use fixed addresses:
on first use it scans the game's code section once for byte patterns (`SIGS[]` in `ln2couch.c`, `??` = bytes that differ
between builds, such as call targets and data references). Every pattern matches exactly once in the Steam Enhanced build
it was made from; a pattern with no match or with two matches is treated as missing, and the features that need it are
switched off instead of guessing. `ln2_compat` writes `native/compat_out.txt` (`found/total` and missing names); when
something is missing, `compat_report.txt` next to the mod lists the executable's size and timestamp, what was found where,
and the closest byte matches for each missing pattern, so a new build can be added.

## Build

```
x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch.dll ln2couch.c -Wl,--kill-at
```

The file name stays the same between versions.
