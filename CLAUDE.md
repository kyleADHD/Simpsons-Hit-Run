# Working on SRR2

- Start with the Windows desktop target unless the task mentions UWP. This is a C++20 Visual Studio repository. Open `SRR2.sln` or build `src/srr2/SRR2.vcxproj` as `ReleaseWindows | x64` with the installed MSVC toolset.
- Initialize the vcpkg submodule and follow the setup in README.md. Launch `SRR2.exe` from its output folder with a compatible desktop SDL2 runtime and authorized game data. Preserve `simpsons.ini` and `Save1` through `Save4` when preparing a test build.
- Windows bindings live under `src/game/input`. Keep existing saved binding IDs stable when adding actions. Camera code is in `src/game/camera`. On-foot input routes through `charactermappable.cpp` and the locomotion state in `src/game/ai/state.cpp`. Timed actions live under `src/game/ai/sequencer`.
- Use original animation, code, and test fixtures for new work. Keep third-party game data and runtime downloads out of commits. Retain existing source attribution and license notices.
- Reuse the input maps and action sequencer for gameplay changes. Check a Windows x64 build and report any physical controller or gameplay checks that still need a person.
