# WinScreenWiper

A Windows screensaver host with an HLSL fullscreen effect and an animated sprite overlay.

## Build and run

Double-click `build.bat` to build and launch the development window.

Use CMake with a Windows C++ compiler. From a shell where your compiler is available, run:

```powershell
cmake -S . -B build
cmake --build build --config Release
```

If you're using MinGW and Ninja, add `-G Ninja` to the first command. Look in `build` or `build\Release` for `WinScreenWiper.exe`, `WinScreenWiper.scr`, `effect.hlsl`, and `sprite.hlsl`. Keep both shaders beside the executable you run.

- Double-click the `.exe` for a resizable development window. Press **F5** to reload both adjacent shaders and **Esc** to close. Edit the build copies for live iteration, then save your changes to the repository's shader files before rebuilding.
- Run `.\WinScreenWiper.scr /s` from the output directory to test fullscreen on the primary monitor. Move the mouse or press a key to exit.
- Right-click the `.scr` in Explorer and choose **Install** to select it as your screensaver. Windows can host its embedded preview using `/p <HWND>`.

## Configure textures and sprites

Use **Settings** in Windows Screen Saver Settings or run `.\WinScreenWiper.exe /c` from the output directory. Either opens `%LOCALAPPDATA%\WinScreenWiper\settings.ini` in Notepad.

```ini
[Texture]
Path=C:\Users\User\Pictures\wiper.png

[Sparkle]
Path=textures\sparkle.png

[Sprites]
SheetPath=textures\sprites.png
TileCount=6
SpawnCount=12
```

Add the new sections to an existing INI. Paths can be absolute or relative to the INI file. PNG, JPEG, and BMP work through Windows Imaging Component. Use a PNG with alpha for transparent sprites. Restart the app after changing the settings or image files.

- `[Texture]` uses the built-in checkerboard when the image is missing or unreadable. `[Sparkle]` uses transparent black in that case.
- The sprite sheet is 2048×2048 with sixteen 512×512 tiles. Set `TileCount` to the number of populated tiles (0–16), starting at the top left and filling each row left to right. The default is 0.
- `SpawnCount` defaults to 12 and accepts 0–1024. Either count set to 0, or a missing or invalid sheet, disables sprites. Sprites drift diagonally and wrap once they leave the viewport, picking a different populated tile each time if at least two are available. Each sprite is square with a side length of 10% of the viewport height.

## Write the shaders

Both pixel shaders use entry point `main`. The wrapper passes `TEXCOORD0` as local normalized UVs with `(0, 0)` at the top left of each quad, and `SV_Position` in render-target pixels.

| Binding | Fullscreen pass (`effect.hlsl`) | Sprite pass (`sprite.hlsl`) |
| --- | --- | --- |
| `b0` | `resolution`, `textureResolution` (main image size), `time`, `deltaTime` | Same frame values, with `textureResolution` set to the sprite sheet size |
| `b1` | | `spriteTopLeft` and `spriteSize` in pixels, plus zero-based `uint tileIndex` |
| `t0` | `inputTexture` | `spriteSheet` |
| `t1` | `sparkleTexture` | |
| `s0` | `inputSampler` | `spriteSampler` |

Both samplers use linear filtering and clamp addressing. Frame sizes are in pixels and times are in seconds. The starter sprite shader converts `tileIndex` and local UVs to atlas UVs and returns straight-alpha RGBA for blending. Sample `sparkleTexture` from the fullscreen shader wherever you want to use it.

If an F5 reload fails, the window shows the compiler diagnostic and keeps the last working shader for that pass. At startup the fullscreen pass has a built-in texture pass-through, and sprites begin drawing once their shader compiles.

Both passes use 4× MSAA when available and resolve together before presenting. MSAA smooths quad edges. Edges inside a sprite quad use the texture's alpha and filtering.
