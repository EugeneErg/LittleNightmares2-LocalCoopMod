# ln2couch42.dll

Native helper for the LN2Couch mod. The Lua mod (`Scripts/main.lua`) loads it with `package.loadlib`
and talks to it through small request/answer text files in this folder (`*_req.txt` → `*_out.txt`).

What it does (details in the comments of `ln2couch.c`):

- input of the second gamepad and the second local player;
- split-screen layout (left/right, top/bottom) and the camera of Player 2;
- sound for both heroes (which sound zone is active, the second listener);
- answers the game's "who is the player" questions for both heroes (enemies, level scripts);
- safe memory reads/writes the Lua side needs (checked memory only).

It patches a few call sites of `Little_Nightmares_II_Enhanced-Win64-Shipping.exe` and checks the original
bytes first; if a game update changes them, the helper leaves that place alone and logs it.

## Build

```
x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch42.dll ln2couch.c -Wl,--kill-at
```

The number in the file name grows when the helper changes (a running game keeps the old file locked);
`Scripts/main.lua` names the file it loads.
