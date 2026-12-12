# Tasks for GPT (parallel work)

These tasks avoid the files Claude is changing, so the two agents can work at the same time without conflicts. Follow CLAUDE.md. Build `ReleaseWindows | x64` before finishing each task. Use **F12** in-game to save screenshots to `screenshots\`. GDI screen capture can show stale frames in borderless mode. Keep game data, screenshots and runtime downloads out of commits.

**Files Claude owns right now. Don't edit them:** `src/game/input/*`, `src/game/presentation/gui/ingame/guiscreenhud.*`, `guiscreentutorial.cpp`, `guisystem.cpp`, `src/libs/scrooby/src/FeText.cpp`, `src/libs/scrooby/include/Text.h`, `src/libs/pure3d/pddi/gl/*`, `src/libs/radcore/src/radcontroller/*`, `src/game/main/framepacer.*`, `win32main.cpp`.

## 1. Reproducible build script
Add `tools/build-windows.ps1`. It builds `ReleaseWindows | x64` with the installed MSVC toolset (v145, SDK 10.0.22621) and imports `tools\vcpkg\scripts\buildsystems\msbuild\vcpkg.targets` with `VcpkgInstalledDir=vcpkg_installed\x64-windows\`. Document it in README.md.
**Done when** a clean clone builds with one command.

## 2. CI on push and pull request
Update `.github/workflows/build.yml` so it runs on push and pull_request, and builds `ReleaseWindows | x64` by default rather than `DebugUwp`.
**Done when** a push shows a green build.

## 3. Repo hygiene
Remove the tracked `*.vcxproj.user` files and add them to `.gitignore`. Add a `.gitattributes` with `* text=auto` and `*.vcxproj* eol=crlf`. Investigate moving `deps/lib/SDL2.lib` and `z.lib` to vcpkg ports.
**Done when** `git status` is clean after a build.

## 4. Settings menu entries for new options
Settings currently live only in environment variables: `SRR2_FPS_LIMIT`, `SRR2_FONT_UPSCALE`, `SRR2_PROMPTS`, `SRR2_GAMEPAD_BACKEND` (see the README). Persist them in `simpsons.ini` through a `GameConfigHandler`, like `win32platform.cpp` does for display. Environment variables should still override the ini.
**Done when** each setting survives a restart.

## 5. Atomic save writes
Write `Save1`–`Save4` to a temporary file, then replace the slot (roadmap item 5 in PROJECT_NOTES.md). Test that an interrupted write leaves the old save intact.

## 6. Unit tests for pure logic
Add a small test project covering `FramePacer` (millisecond carry, clamp, `SecondsFor`), the `ControllerPrompts::Filter` token rules (fixed tokens), and save-slot validation.
**Done when** the tests run in CI.

## 7. Photo mode (roadmap item 6)
Add a free camera and a HUD toggle, building on the existing debug camera in `src/game/camera`. Coordinate with Claude before touching HUD files.
