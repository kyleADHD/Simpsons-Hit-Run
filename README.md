# SRR2 Windows Port

This repository maintains a C++20 port with a 64-bit Windows build, vcpkg dependency management, and a separate UWP target. The Windows work covers borderless display, widescreen camera projection, controller input, texture filtering, and save validation.

## Build and run on Windows

1. Use Visual Studio 2026 with Desktop development with C++ and a Windows SDK.
2. Initialize the dependency submodule with `git submodule update --init --recursive`.
3. Run `tools\vcpkg\bootstrap-vcpkg.bat`, then `tools\vcpkg\vcpkg.exe integrate install`.
4. Open `SRR2.sln` and build the desktop target with `ReleaseWindows | x64`. If the project requests a toolset you do not have, select the installed toolset in Visual Studio.
5. Place the compatible desktop SDL2 runtime and game data you have permission to use beside `SRR2.exe` in `build\WINDOWS-bin-x64-ReleaseWindows`. Launch it from that directory. The clone contains source and build dependencies. Game data is supplied separately.

Choose **Options → Display → Borderless** to use your monitor’s desktop resolution. Confirm within 15 seconds to keep the change.

To enable optional 2× filtering on eligible world textures, run the following from the game directory.

~~~powershell
$env:SRR2_TEXTURE_UPSCALE = '2'
.\SRR2.exe
~~~

Use a fresh PowerShell session to run with native textures. Windows saves use the files `Save1` through `Save4` in the game directory.

These environment variables also change the Windows build. Set them before launching `SRR2.exe`, as above.

| Variable | Effect |
| --- | --- |
| `SRR2_FPS_LIMIT` | Caps the frame rate, for example `60` or `144`. Accepts 10 to 1000. Unset means no cap. |
| `SRR2_GAMEPAD_BACKEND` | Set to `dinput` to read gamepads through DirectInput instead of SDL. By default, any gamepad SDL recognises uses SDL, which adds hot-plugging and rumble. |
| `SRR2_FRAME_REPORT` | Writes per-frame work times to the given CSV path. |
| `SRR2_FONT_UPSCALE` | Sets how much the game's fonts are enlarged and sharpened when they load: `1` (original), `2` or `4`. Unset means 2 below 1440 lines and 4 at 1440 and above. |

Gamepads read through SDL keep the button layout DirectInput reported for Xbox-style controllers, so bindings saved in `simpsons.ini` still apply.

## UWP

Use the UWP configuration and the Visual Studio UWP C++ workload for this target. Desktop and UWP builds have different runtime dependencies.

## Project and rights

This is an unofficial, non-commercial preservation and enhancement project. It is not affiliated with or endorsed by the original publishers or rights holders. Original assets, audio, trademarks, and branding belong to their respective owners. Commercial redistribution of the project or its builds is not permitted.
