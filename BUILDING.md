# Living Lethal Skies 1.0: source code

The source of the PC version of *Lethal Skies: Elite Pilot - Team SW*, a fan-made preservation project.

**Living Lethal Skies, Copyright (C) 2026 [itzfor](https://github.com/itzfor)**, creator and director. Who did what: `AUTHORS.txt`.

PS2Recomp, our changes to it and our tools are under the GNU General Public License 3 (`LICENSE`), with additional terms (`NOTICE.txt`): keep the credits, mark changed versions as changed, and give them a name of their own.

## What is here

| Folder | What |
|---|---|
| `recomp/PS2Recomp` | [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j with our changes, begun from commit `a25c97a4284aab547cbf6f50758238c8cf4ac827`: the renderer, Living Skies, arcade flight, options, sound, HD textures |
| `recomp/vu1aot` | translates the game's VU1 programs to C++ |
| `recomp/config.toml` | the settings of the translation; put your own paths in |
| `launcher` | the launcher |
| `maker`, `textures` | the tools that make the HD textures from your own disc |
| `living_skies` | our models, materials and looks, and the Blender scripts that make them |
| `release` | scripts that make the release |
| `licences` | licences of everything used |

## Made from your own copy

The translated game code is not included; you generate it from your own copy of the game (see Building):

- `ps2xRuntime/src/runner/*`, with `ps2_recompiled_functions.h` and `ps2_recompiled_stubs.h` in `ps2xRuntime/include`
- `vu1_aot_generated.cpp` and `vu1_aot_programs.inc` in `ps2xRuntime/src/lib/vu`
- the button signs (`textures/make_signs.py`)

Empty stand-ins let the source compile without them. The large model files (`models/*.bin`, `looks/*.bin`, `ground_prints.bin`) are in the folder `data` of the released game; copy them to `textures/remaster`.

## Building

You need Windows, Visual Studio 2022 Build Tools (C++, CMake, Ninja), Git and Python 3 with NumPy and Pillow. In a "x64 Native Tools" prompt, in this folder:

```
cmake -S recomp/PS2Recomp -B recomp/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build recomp/build --target ps2_recomp ps2EntryRunner
```

This builds as it is, but the program has no game in it yet. For the real one, with `SLUS_203.86` from your own disc:

1. Set `input` and `output` in `recomp/config.toml` and run `ps2_recomp recomp/config.toml`.
2. Copy the `.cpp` files it wrote to `recomp/PS2Recomp/ps2xRuntime/src/runner` (over the stand-in) and the `.h` files to `ps2xRuntime/include`.
3. For full speed: `python recomp/vu1aot/extract_programs.py SLUS_203.86 <folder>`, then `python recomp/vu1aot/vu1aot.py --programs <folder> <out.inc>`. The first lines of the scripts explain both ways.
4. Build again.

Steps 1 to 4 have not been tested from this folder yet.
