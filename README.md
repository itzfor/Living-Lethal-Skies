# Living Lethal Skies

<img width="1920" height="1080" alt="1 main picture" src="https://github.com/user-attachments/assets/59e1200d-5eee-4727-99b2-574dc9ff1a3b" />

**A PC version of the PlayStation 2 air combat game *Lethal Skies: Elite Pilot - Team SW*, with new skies, light, clouds, fire and smoke in all 20 missions, HD textures, widescreen, modern controls and an arcade flight mode.**

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

It runs as a normal Windows program: no emulator and no BIOS. You need your own copy of the game (US version) as an ISO file.

> **Play it with the HD textures!** The game was built and tuned with them, and it takes one click to get them. [See why](#hd-textures-strongly-recommended).

---

## Quick start

1. Download `Living Lethal Skies 1.0.zip` and unpack it into a normal folder, for example `C:\Games`. Don't use `Program Files`.
2. Start `Living Lethal Skies.exe` and press **Choose ISO**. Pick the ISO made from your own disc. You do this only once.
3. Press **HD textures**, then **Download**.
4. Press **Play**.

The program isn't signed, so Windows may show "Windows protected your PC". Press **More info**, then **Run anyway**.

---

## HD textures (strongly recommended)

The game runs without them, but you'd miss half of the new look.

**Living Lethal Skies was developed with the HD textures in mind.** The new sunlight, reflections, shadows, clouds and ground detail were adjusted with the HD textures switched on. A modern light on a tiny PS2 picture shows every blurry pixel. On the HD textures it shows panel lines, rivets, markings and bare metal.

What you get:

- **All planes**, yours and the enemy's, with sharp paint, writing and emblems
- **Surface maps** for planes and giant enemies: shine, metal, seams and rivets that react to the light. These come only with the **Download**.
- **The ground** of the missions, sharper when you fly low
- **Buildings, ships, tanks, missiles, the cockpit and the giant enemies**
- **Menus, briefing films and credits**, enlarged to suit modern screens

They keep the original art: most pictures are the game's own, enlarged 4 times with an AI upscaler, with their colors matched to the originals. Nothing was redrawn into another style.

**Three ways to get them,** all in the launcher under **HD textures**:

| Way | Good to know |
|---|---|
| **Download** (recommended) | One click. 4.4 GB, needs 9.7 GB of free space while installing. You can stop and go on later. |
| **Install from ZIP** | For a texture pack that is already on your PC |
| **Make from my disc** | Makes them on your own PC. About an hour on a fast graphics card, longer on a slow one. Doesn't include the surface maps (shine, metal, rivets). |

The textures have their own page: **[Living Lethal Skies HD Textures](https://github.com/itzfor/Living-Lethal-Skies-HD-Textures)**.

<details>
<summary><b>Downloading them by hand from GitHub</b></summary>

The launcher does all of this for you. If you prefer to do it yourself:

1. Download the three files `textures.zip.part1`, `textures.zip.part2` and `textures.zip.part3` from the [textures release](https://github.com/itzfor/Living-Lethal-Skies-HD-Textures/releases/tag/textures-1.0) into one folder.
2. Open that folder, click the address bar, type `cmd` and press Enter.
3. Paste this line and press Enter. It joins the three parts into one ZIP:

   ```
   copy /b textures.zip.part1+textures.zip.part2+textures.zip.part3 textures.zip
   ```

4. In the launcher, press **HD textures**, then **Install from ZIP**, and choose `textures.zip`.
5. When it says **Installed**, you can delete the ZIP and the three parts.

</details>

You can also download them inside the game: **Living Lethal Skies Options > Display > HD Textures**. **Check for updates** tells you if there is a newer version.

---

## What's new

<img width="1920" height="1080" alt="2 sunset" src="https://github.com/user-attachments/assets/4e905e23-541e-41a0-afb4-b41da4265290" />

<img width="1920" height="1080" alt="3 clouds and city" src="https://github.com/user-attachments/assets/3abdb893-797a-4a9a-9e56-f96f54ec9c6f" />

<img width="1920" height="1080" alt="4 cockpit" src="https://github.com/user-attachments/assets/ea236588-aede-419f-981e-59c0d262da73" />

### Living Skies: a new look for all 20 missions
The rule was: respect each mission. It should feel like the same mission, but modern.

- 3D clouds you can fly through. They drift, change shape and throw shadows on the land.
- New skies, haze and sunlight, matched to each mission's weather and time of day
- Night missions with stars, northern lights and lightning where they fit
- New water with waves and shallow coasts
- Reflections and better light on the planes
- Added detail on the ground: rocks, trees, villages, ruins, airfields, parked planes and vehicles
- More detailed bases, ships and targets

### Explosions, fire and smoke
- New simulated flames and dark smoke columns over burning targets
- Planes break up into burning, smoking wreckage
- A real crash scene when you go down, on land or in the water
- White vapor over the wings and lines from the wing tips in hard turns
- Steam, sparks and glowing lamps on bases and giant enemies

### Arcade flight mode (you can switch back to the original)
- Tight high-G turns: hold LB + RB and pull (AC Controls), or brake + throttle in the other layouts
- Target camera: hold the target button to keep looking at your target
- Smarter target choice, with the enemies in front of you first, and faster missile lock
- An X marks targets that your weapon can't hit
- Big ships take damage wherever you hit them (adjustable: F10 > Arcade flight)
- Less engine heat and fuel use, and fairer enemy guns (adjustable in the same place)
- You hear enemy jets fly past

### Controls
- Controller, or keyboard and mouse, with Xbox, PlayStation or keyboard signs on the screen
- Three layouts: Original, AC Controls (like modern Ace Combat games), Mouse & Keyboard
- All keyboard and mouse keys can be changed in the game

### Picture and performance

<img width="1920" height="1080" alt="5 options" src="https://github.com/user-attachments/assets/f9155c52-cd7e-47b3-b3a9-02b91d82e8b4" />
- Draws on your graphics card, up to 6 times the original resolution
- 16:9 widescreen in flight and in the menus, or the original 4:3
- Up to 8x MSAA anti-aliasing, FXAA and sharp texture filtering
- A sharp, redrawn HUD
- Windowed, borderless or full screen, VSync and an FPS counter
- Four presets: PS2 Original, PC Enhanced, Cinematic, Retro CRT
- Brightness, contrast, colors, sharpening, bloom, vignette and scanlines

### Sound
- Closer to the real PS2 sound chip: reverb, sound smoothing and the correct enemy lock alarm

### Made for PC
- A simple launcher that sets the game up from your ISO
- An options menu inside the game, also in the pause menu
- Quit Game in the title and pause menus
- The game pauses by itself when you switch to another program
- Saved games in one simple folder, `Saves`

---

## How it started

| First days of the port | Version 1.0 |
|---|---|
| ![First days of the port](https://github.com/itzfor/Living-Lethal-Skies/raw/main/pictures/first-days.jpg) | ![Version 1.0](https://github.com/itzfor/Living-Lethal-Skies/raw/main/pictures/version-1.0.jpg) |

The left picture is our own early, broken PC version. The original game on the PS2 never looked like that.

---

## Controls

### Controller (AC Controls, the default in flight)

| Button | Action |
|---|---|
| Left stick | Steer |
| Right stick | Look around (press: look back) |
| RT / LT | Faster / slower |
| LB / RB | Yaw left / right |
| LB + RB + left stick | Tight turn (arcade flight) |
| A | Gun |
| B | Missile |
| X | Change weapon |
| Y | Next target (hold: look at the target, arcade flight) |
| D-pad down | Change view |
| D-pad up, left, right | Radar |
| Start | Pause |

### Mouse & Keyboard (choose it in the options under Controls)

| Key | Action |
|---|---|
| Mouse or arrow keys | Steer |
| W / S | Faster / slower |
| A / D | Yaw left / right |
| W + S + steer | Tight turn (arcade flight) |
| Left click or Space | Gun |
| Right click or F | Missile |
| Middle click or E | Next target |
| Q | Change weapon |
| V | Change view |
| C | Look back |
| I J K L | Look around |
| 1 to 4 | Radar |
| P or Enter | Pause |

Chaff and flares go off by themselves.

---

## What you need

- 64-bit Windows and a graphics card with DirectX 11
- Your own copy of *Lethal Skies: Elite Pilot - Team SW*, US version, as an ISO file
- About 2 GB of space for the game, and about 5 GB more for the HD textures (9.7 GB free while they install)

It was developed on an RTX 3080 with a Ryzen 7 5800X, where it holds 60 FPS at 2560x1440. Slower computers have not been tested.

**If it runs slowly:** the game needs 60 FPS, or it plays in slow motion. Open the options, then **Graphics**, and lower **Resolution** first, then **Anti-Aliasing**. You don't need to turn off the HD textures.

---

## Good to know

- Only the US version works.
- The opening film and other video films stay in 4:3.
- The new PC messages are in English only.
- Versus mode has had very little testing.

Found a bug? Open an issue with the mission number, a screenshot, and what you were doing.

---

## Source code and licenses

PS2Recomp and our changes to it, the launcher and the tools are free software under the GNU GPL v3. If you share a changed version, keep the credits, say that it is changed, and give it a name of its own (see `NOTICE.txt`). The source code is included directly in this repository (and also available on the releases page as `Living Lethal Skies 1.0 source.zip`). The license texts are in the folder `licences`.

The license covers our work, not the original game. To build the game from source, you generate the translated game code from your own copy; [BUILDING.md](BUILDING.md) explains how.

---

## Credits

- **Created and directed by [itzfor](https://github.com/itzfor)**
- The original game, *Lethal Skies: Elite Pilot - Team SW*, by Asmik Ace and Sammy
- [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j, the base of this PC version (GPL v3)
- [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN), used to enlarge the textures
- [raylib](https://github.com/raysan5/raylib), [FFmpeg](https://ffmpeg.org) and [miniz](https://github.com/richgel999/miniz)
- New models, fire and smoke made with [Blender](https://www.blender.org)
- Developed by itzfor with the help of Claude Code

This is an unofficial, fan-made preservation project, to keep a great PS2 game playable on modern PCs. It is free, and it is not connected with or approved by the owners of the game. All names and trademarks belong to their owners. No ISO and no disc files are included, so please don't ask for them.
