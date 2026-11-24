# WinScreenWiper

A Windows screensaver host for one HLSL pixel shader and one configurable image.

## Build and run

Double-click `build.bat` to build and launch the development window.

Use CMake with a Windows C++ compiler. From a shell where your compiler is available, run:

```powershell
cmake -S . -B build
cmake --build build --config Release
```

If you're using MinGW and Ninja, add `-G Ninja` to the first command. Look in `build` or `build\Release` for `WinScreenWiper.exe`, `WinScreenWiper.scr`, and `effect.hlsl`. Keep the shader beside the executable you run.

- Double-click the `.exe` for a resizable development window. Press **F5** to reload the adjacent `effect.hlsl` and **Esc** to close. Run it from the build directory and edit that copy for live iteration, then save your changes to the repository's `effect.hlsl` before rebuilding.
- Run `.\WinScreenWiper.scr /s` from the output directory to test fullscreen on the primary monitor. Move the mouse or press a key to exit.
- Right-click the `.scr` in Explorer and choose **Install** to select it as your screensaver. Windows can host its embedded preview using `/p <HWND>`.

## Set the texture

Use **Settings** in Windows Screen Saver Settings or run `.\WinScreenWiper.exe /c` from the output directory. Either opens `%LOCALAPPDATA%\WinScreenWiper\settings.ini` in Notepad.

```ini
[Texture]
Path=C:\Users\User\Pictures\wiper.png
```

Use an absolute image path or a path relative to the INI file. PNG, JPEG, and BMP work through Windows Imaging Component. Restart the app after changing the file or the path. A blank or unreadable texture uses the built-in checkerboard.

## Write the shader

Edit the pixel shader entry point `main` in `effect.hlsl`. The wrapper draws a fullscreen quad and passes `TEXCOORD0` as normalized UVs with `(0, 0)` at the top left. The shader receives `SV_Position` in render-target pixels.

| Binding | Value |
| --- | --- |
| `b0` | `resolution` and `textureResolution` in pixels, `time` and `deltaTime` in seconds |
| `t0` | `inputTexture` |
| `s0` | `inputSampler`, linear filtering with clamp addressing |

If an F5 reload fails, the window shows the compiler diagnostic and keeps the last working shader. If the app cannot compile or find the shader at startup, it uses its built-in texture pass-through.
