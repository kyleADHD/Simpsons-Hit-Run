# Windows Port Progress and Roadmap

This fork builds on 3UR’s Windows port of The Simpsons: Hit & Run. The work so far makes the desktop build easier to launch, improves how it renders on modern displays, and helps protect progress when a save file is damaged.

## What changed

| Area | Changes |
| --- | --- |
| Startup | Fixed a DirectInput loop that could hang while waiting for input focus. The local playable build uses desktop menu files from the upstream repository’s history. |
| Display | Added borderless fullscreen and a 15-second confirmation for display changes. Unconfirmed changes roll back. |
| Controls | Added a per-controller `gamepaddeadzone` setting in `simpsons.ini`. It defaults to `0.10` and accepts values from `0` to `0.50`. |
| Textures and lighting | Added optional 2× filtering for eligible world textures across all seven levels and bonus tracks. Kept textures alive across display mode changes, corrected spotlight rendering, and made brightness more consistent between compressed and uncompressed textures. |
| Camera | Updated the world camera projection to match the actual viewport, including widescreen and split views. |
| Performance | Reused GPU texture storage for updates and removed redundant VSync requests. Set `SRR2_FRAME_REPORT` to a CSV path to record frame timings. |
| Save and load | Kept the four existing Windows save slots and added validation so truncated files are flagged and refused before loading. |

Set `SRR2_TEXTURE_UPSCALE=2` before launching the Windows executable to try the world texture filter. The filter operates at runtime and keeps the source assets intact.

## What we verified

- All seven levels reached gameplay with 2× textures enabled. Level 5 crashed once at startup and passed on retry.
- The world camera reported a 16:9 aspect ratio at 1920×1080.
- A Windows save round trip passed. The game identified a deliberately truncated slot and rejected the load.
- Frame recording produced gameplay samples. A controlled before-and-after benchmark, a physical gamepad test, and visual testing of the display rollback are still pending.

## Ideas for the next round

1. **Make the Windows build reproducible.** Add a repeatable build and launch script, then document exactly which desktop data files and SDL2 runtime it expects.
2. **Make gamepads easier to use.** Add SDL standard controller mapping, reconnect support, and a dead-zone slider in the controls menu. Test with a physical Xbox-style controller and a second controller type.
3. **Measure and reduce stutter.** Record the same driving route with native and 2× textures. Compare 95th-percentile frame times, streaming pauses, and graphics memory use before raising the texture size limit.
4. **Polish the look and feel.** Compare daytime interiors and nighttime streets for lighting regressions. Add camera sensitivity and invert-Y options, and test chase-camera behavior near walls.
5. **Make saves more resilient.** Write Windows saves to a temporary file before replacing a slot, and test recovery after an interrupted write. Investigate Xbox Dev Mode persistence separately using the app’s LocalState directory. [Upstream Xbox save request](https://github.com/3UR/Simpsons-Hit-Run/issues/24)
6. **Add photo mode.** Start with a free camera and a HUD toggle, then add field-of-view controls and screenshot export.
