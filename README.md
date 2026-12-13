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

These settings change the Windows build. Put them in `srr2.ini` next to `SRR2.exe`, one `name = value` per line with or without the `SRR2_` prefix (for example `shadows = 0`). The game creates the file with every setting commented out the first time it runs, and logs any name it does not recognise. The same names also work as environment variables set before launching `SRR2.exe`, as above, and those win over the file. The game's own options stay in `simpsons.ini`.

In game, **Options → Display → Graphics** picks a preset and applies it at once: **Classic** (the original renderer), **Low** (modern renderer, outlines and cel shading), **Medium** (adds screen effects and real-time shadows) or **High** (adds ambient occlusion). **Custom** keeps whatever `srr2.ini` or the F-key toggles had set. Leaving the screen saves the choice to `srr2.ini`. This row replaced the old 16/32-bit colour depth setting, which made no difference on modern displays.

| Variable | Effect |
| --- | --- |
| `SRR2_FPS_LIMIT` | Caps the frame rate, for example `60` or `144`. Accepts 10 to 1000. Unset means no cap. |
| `SRR2_GAMEPAD_BACKEND` | Set to `dinput` to read gamepads through DirectInput instead of SDL. By default, any gamepad SDL recognises uses SDL, which adds hot-plugging and rumble. |
| `SRR2_FRAME_REPORT` | Writes per-frame work times to the given CSV path. |
| `SRR2_RENDERER` | `classic` uses the original fixed-function renderer. By default the game lights per pixel and uses mipmaps with anisotropic filtering. Press **F11** in game to switch between the two. |
| `SRR2_MSAA` | Anti-aliasing samples: `0`, `2`, `4` (default) or `8`. |
| `SRR2_OUTLINES` | `0` turns off the cartoon outlines drawn around characters and lit objects. Press **F10** in game to toggle them. Outlines need the default renderer. |
| `SRR2_CEL` | `0` turns off cel shading, which lights characters and cars with two flat tones instead of a smooth gradient. Press **F9** in game to toggle it. Needs the default renderer. |
| `SRR2_LIGHTING` | `vertex` lights per vertex like the classic renderer instead of per pixel. `split` and `classicsplit` are comparison modes that light the left half of the screen per vertex or with the classic renderer and the right half per pixel, in the same frame; `classicsplit` draws every mesh twice. Press **F8** in game to cycle the modes. |
| `SRR2_POST` | `0` turns off the screen effects applied to the 3D world: sharpening, a soft glow around bright areas, richer colour and a light vignette. `split` leaves the left half of the screen untouched for comparison. Menus, the HUD, movies and fades are never affected. Press **F7** in game to cycle on, split and off. Needs the default renderer and OpenGL 3.0. |
| `SRR2_AO` | Strength of ambient occlusion, from `0` (off) to `1`; default `0.85`. It darkens corners, creases and the ground under characters and cars in proportion to how hidden they are, computed from the depth buffer at half resolution. `debug` shows the occlusion alone. It is part of the screen effects, so `SRR2_POST=split` compares it too, and it is skipped in split-screen modes. Costs about 1 ms per frame on a laptop RTX 4050. |
| `SRR2_ALPHA_COVERAGE` | `0` turns off alpha to coverage. When anti-aliasing is on, cut-out textures such as leaves, hedges, fences and grilles are drawn with alpha to coverage instead of a hard alpha test, so multisampling smooths their edges too. The shader keeps their insides solid. |
| `SRR2_MOVIE_FILTER` | `0` stretches the 640×480 movies with plain bilinear filtering, as the original did. By default they are scaled with Catmull-Rom (bicubic) filtering, which keeps outlines crisper. |
| `SRR2_RIM` | Strength of the rim light on characters, cars and props, from `0` (off) to `2`; default `0.35`. Their edges facing away from the camera brighten in proportion to their own lighting, which separates silhouettes from the background without making them glow at night. |
| `SRR2_SHADOWS` | `0` turns off real-time sun shadows cast by characters, cars and props onto the world. Within about 30 m of the camera they replace the original blob shadows under characters; farther out the blobs remain. `debug` tints the area the shadow map covers green and shadowed ground red. Press **F6** in game to toggle them. Needs the default renderer and OpenGL 3.0. |
| `SRR2_SHADOW_SUN` | Overrides the sun direction for shadows with the direction sunlight travels in the world, for example `1,-0.8,0`. By default the scene's brightest directional light is used. Either way the sun is kept between about 33° and 49° above the horizon. |
| `SRR2_LOG_FILE` | Also appends the game's log messages to this file, for example the renderer's start-up report. |
| `SRR2_PROMPTS` | `gamepad` or `keyboard` fixes the on-screen prompt style. By default prompts follow the last device used. |
| `SRR2_FONT_UPSCALE` | Sets how much the game's fonts are enlarged and sharpened when they load: `1` (original), `2` or `4`. Unset means 2 below 1440 lines and 4 at 1440 and above. |

| `SRR2_COIN_MAGNET` | How far away coins are picked up on foot, as a multiple of the original 2.25 m, from `1` (original) to `3`; default `1.9`. Coins in range fly to the player with the game's own pick-up animation. Height range is unchanged, so coins on another floor stay put. In a car, the original wider range still applies. |
| `SRR2_DRAW_DISTANCE` | How much farther than the original game the world is drawn, from `0.5` to `4`; the default is `1.5` and `1` matches the original. It scales the world cull distance (200 m, or less where a level sets it), the distance small objects such as mailboxes and hydrants disappear (about 63 m), and the distances characters switch to simpler models (30 m and 80 m). Areas the game has not loaded stay hidden whatever the setting. |
| `SRR2_WIDESCREEN_FOV` | `0` keeps the original widescreen framing. By default, on screens wider than 4:3, gameplay cameras widen their view to show the same height the game was designed around (about 94° across at 16:9 instead of 78°), rather than cropping the top and bottom. Cameras use the display's real shape, so 16:10 and ultrawide screens are not stretched. Cutscenes keep their authored framing. |
| `SRR2_FOV` | Scales the gameplay camera's field of view, from `0.5` to `2`; `1.1` is 10% wider. |
| `SRR2_LEAN` | `0` turns off banking: characters on foot tilt into turns, up to about 10°, by how hard they are actually turning, like a runner leaning into a curve. Only how they are drawn changes. |
| `SRR2_TEXTURE_PACK` | Folder to load replacement textures from. Defaults to `texturepack` in the game directory. See [Texture packs](#texture-packs). |
| `SRR2_TEXTURE_DUMP` | `1` saves every texture the game loads to `texturedump\` as PNG, to start a texture pack from. |

Press **F12** in game to save a screenshot to `screenshots\` in the game directory.

### Photo mode

Press **F5** during gameplay for photo mode. The world freezes, the interface hides and the camera is free: **W A S D** move, **Q**/**E** go down/up, the **arrow keys** look around, **Shift**/**Ctrl** move faster/slower, and **-**/**=** narrow or widen the field of view. Press **F12** to save a screenshot and **F5** again to return to the game with the camera where it was. Opening the pause menu also leaves photo mode.

### Attack combo

On foot, attack strings into a combo: two quick hand strikes, then a kick finisher that hits 1.6 times as hard, all using the characters' own animations. The first press strikes at once. One press made once a strike is under way is remembered and plays as soon as that strike ends, so mashing does not queue up a backlog. If you wait more than 0.4 seconds after a strike, the combo starts again. The mouse attack on the ground uses the same combo as the gamepad; in the air it is still the stomp. Dodge is the evasive move; attack no longer rolls on a double tap.

### Sprint slide

Press **Dodge** (Left Ctrl, or the gamepad's dodge button) while sprinting to slide along the ground instead of dodging. The slide starts a little faster than the run and slows to a stop within about 0.7 seconds, in the character's surf stance, kicking anyone in its path over. Dodge while walking or standing still is the usual dodge.

### Nitro boost

Every car in the main game has a nitro boost: **Left Ctrl** on the keyboard, or **A** on a gamepad. Each press spends one of three charges for a second of extra push along the car's facing. The boost only pushes while the wheels are on the ground and stops adding speed at 1.45 times the car's top speed. Charges refill at one every 10 seconds, and the camera widens slightly while a boost is on. Three bars at the bottom centre of the screen show the charges while you drive: a full charge is bright orange, a refilling one fills in dim amber, and ready charges turn near white during a boost. **Drift bursts:** hold the handbrake while the car slides at speed, angled between about 12° and 80° from where it is going, then let go of the handbrake. Slides of 0.6, 1.3 and 2.2 seconds give bursts of 0.3, 0.6 and 0.9 seconds of the same push, at no cost in charges. A slide that straightens out for more than a quarter of a second, or ends with the handbrake still held, gives nothing. Super Sprint keeps its own nitro on the horn.

**Air control:** after a car has been off the ground for 0.15 seconds, steering turns it in the air, up to about 115° a second, to line up a landing. Holding brake/reverse lifts the nose, against nose-first landings. Holding the gas through a jump flies the car as before. Each car works out which way steering turns it the first time it is driven round a corner, so air steering starts after that. The Boost action is added after all the existing ones, so saved bindings keep their IDs; profiles saved before it existed pick up the default keys.

### Texture packs

The game can draw higher-resolution copies of its textures in place of the originals. Most world textures are only 64×64 pixels, so this is the main way to make buildings, signs and roads look sharper.

1. Run the game once with `SRR2_TEXTURE_DUMP=1` and play through the areas you want to improve. Each texture is saved as `texturedump\<archive>\<texture>.png`, where `<archive>` is the `.p3d` file it came from, for example `texturedump\l1z1\Simpson_house_A1.png`.
2. Make a larger copy of each texture you want to change, for example with an image upscaler or by repainting it. Keep the aspect ratio; the size does not need to be a power of two.
3. Save it under `texturepack\` in the game directory with the same name. Either keep the archive folder (`texturepack\l1z1\Simpson_house_A1.png`), which applies to that archive only, or put it directly in `texturepack\` (`texturepack\Simpson_house_A1.png`) to apply it wherever a texture of that name loads. The archive folder wins if both exist.

#### Making a whole pack with Real-ESRGAN

`tools\texturepack` builds a pack of every texture in the game at four times its size, using [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN/releases) on any Vulkan graphics card. It needs Python 3 with Pillow and NumPy (`pip install pillow numpy`). The pack itself is never committed, because it is the game's artwork, but one command rebuilds it in a few minutes:

```powershell
powershell -ExecutionPolicy Bypass -File tools\texturepack\build_pack.ps1 -Game <game folder>
```

The first run downloads Real-ESRGAN (about 45 MB, checked against a known checksum) into `%LOCALAPPDATA%\SRR2-texturepack`. Later runs reuse it and only upscale textures that are missing from the pack. The two steps it runs can also be used on their own:

```powershell
python tools\texturepack\extract_textures.py <game folder>\art texture-originals
```

```powershell
python tools\texturepack\make_pack.py texture-originals <game folder>\texturepack --upscaler <unzipped folder>\realesrgan-ncnn-vulkan.exe
```

`extract_textures.py` reads the `.p3d` files directly, so you don't need to play through the game, and writes the same layout as `SRR2_TEXTURE_DUMP`. `make_pack.py` upscales with the `realesr-animevideov3-x4` model, which keeps flat cartoon colours clean without wiping out grain such as grass. Repeating textures are padded with their opposite edges first, so they still tile without seams. Cut-out textures, such as leaves and fences, keep smooth alpha edges without dark fringes. Results are capped at 1024 pixels on the longest side (`--max-size`). The opening area then uses about 500 MB of video memory. The script skips textures it has already finished, so it can be stopped and restarted.

Menus, loading screens and HUD art are stored as sprites cut into tiles. The extractor puts each one back together as a single image (`texturepack\<archive>\<sprite>.png`, for example `texturepack\loading1\loading1.png`), and the game cuts the replacement back into matching tiles. Screen art is capped at 2048 pixels (`--sprite-max-size`), since loading screens fill the screen.

Replacements are read as each area loads, so new files take effect the next time the area that uses them loads. Characters are mostly coloured from a small palette texture (`char_swatches_lit`), so packs change them little. Keep texture packs and dumps out of commits: they are game artwork.

Gamepads read through SDL keep the button layout DirectInput reported for Xbox-style controllers, so bindings saved in `simpsons.ini` still apply.

## UWP

Use the UWP configuration and the Visual Studio UWP C++ workload for this target. Desktop and UWP builds have different runtime dependencies.

## Project and rights

This is an unofficial, non-commercial preservation and enhancement project. It is not affiliated with or endorsed by the original publishers or rights holders. Original assets, audio, trademarks, and branding belong to their respective owners. Commercial redistribution of the project or its builds is not permitted.
