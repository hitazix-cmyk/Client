# Client Mod (LeviLauncher native mod)

One `.so` mod for LeviLauncher (Android, arm64). Modules appear in LeviLauncher's in-game Mod Menu:

- Watermark, FPS Counter, CPS Counter (screen taps), Clock
- Custom Crosshair (length, thickness, gap, color)
- Uncap FPS (turns vsync off through the system EGL calls)

No Minecraft-version offsets are used, so it should survive game updates.
Credit: built on the LeviLauncher / preloader-android mod API (Apache-2.0).

## Install
1. Repo > Releases > latest `mod-N` > download `ClientMod.levipack` (or `libclient_mod.so`).
2. In LeviLauncher: import the mod, then launch Minecraft through LeviLauncher.
3. In game open the Mod Menu and toggle modules.

## Skins (4D / custom geometry)
Import the skin pack (.mcpack) through LeviLauncher's own content manager, not through this mod.
