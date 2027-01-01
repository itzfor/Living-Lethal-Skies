# LIVING SKIES

The system that gives a mission a new sky, air, light and signs of life. Name given 23 Dec 2026.
**Version 1:** the desert of mission 2. Git tag `living-skies-v1` in both repositories.
**Version 2:** the same with solid rocks on the whole map, and everything there from the first picture. Git tag `living-skies-v2` in both.
**Version 3:** the whole air base of missions 5 and 19. Git tag `living-skies-v3` in both.
**Version 4:** glow and film look laid on before the HUD (5 and 19), stronger reflections and rim on the F-14, steady small target picture (all missions). Git tag `living-skies-v4` in both.
**Version 5:** light, picture and reflections in all 20 missions. Git tag `living-skies-v5` in both.
**Version 6 (27 Dec 2026):** new fires, smoke, steam and lamps everywhere, all planes and giants in the user's pictures, 60 pictures a second at 4x with 4x MSAA. Git tag `living-skies-v6` in both. **Start from this one:** see the last chapter.

When the user says "Living Skies", this is what is meant. "Bring Living Skies to mission N" = follow "Another mission" below.

It runs in the PC renderer only, needs no picture files for the sky, clouds and dust (all are computed at start), and leaves the
game's own rules alone: collisions, enemies and radar don't know about it.

## The first rule: respect the mission

Set by the user, 23 Dec 2026: **Living Skies respects each mission's atmosphere and environment and enhances from there. Consider how
the game meant the mission to be, and modernize that.** The user's example: no rainy clouds over dusty land.

- The original decides: time of day, weather, colours, mood, how far one sees. We make the same place richer; we don't invent another one.
- Everything must fit together: clouds, air, light, ground and signs of life belong to the same climate and the same hour.
- A clear mission stays clear, a gloomy one stays gloomy. Not every mission needs every effect; leaving one out is a choice too.
- What the mission's story and play need stays: if haze, darkness or storm is part of the challenge, keep it about as strong; targets stay as visible.
- Test: original and new side by side. One should say "the same mission, but modern", not "another mission".
- Already learnt in mission 2: storm clouds over the desert looked wrong to the user; white desert clouds and dust were right.

## What it is made of

| Part | What one sees | Slider (graphics.ini) | Default | User's v1 |
|---|---|---|---|---|
| Ground detail | stones, bumps, bushes, patches of colour | `groundDetail` 0..2 | 1.4 | 1.4 |
| Air | dust, thick low down and thin higher up; land, planes and clouds fade into it | `haze` 0..2 | 1.4 | 1.91 |
| Sunlight | lit slopes, mountain shadows, warmer planes, explosions light the ground | `groundLight` 0..1 | 1 | 1 |
| Cloud shadows | the real clouds' shadows drift over the land | `cloudShadows` 0..1 | 1 | 1 |
| Sky | blue overhead, dusty horizon, glow at the sun, ice clouds at 10 km, dust sheets | `skyLight` 0..1 | 1 | 1 |
| Clouds | 3D clouds one can fly through | `clouds` 0..1 | 0.2 | 0.5 |
| Wind | clouds drift and change shape | `cloudWind` 0..3 | 1 | 2.04 |
| Signs of life | light beams, wisps, blowing sand, dust devils | `airLife` 0..2 | 1 | 1 |

F10 > HUD and textures has all of them. Everything at 0 = the original look; the presets "PS2 Original" and "Retro CRT" do that.
The user's values: `user_settings_v1.ini`, newest `user_settings_v6.ini`. Also part of it: the small window at the bottom right shows the same sky, air and light.

## Where it is in the code

All under `recomp/PS2Recomp/ps2xRuntime/`. Search for the names; line numbers move.

| File | What is there |
|---|---|
| `src/lib/gs/gs_hw_clouds.inl` | `kCloudShape` (shared by both shaders: `cloudSkin`, `dustAlong`, `skyColour`); `kCloudShader`: `psMarch` (clouds, dust sheets, ice clouds), `beams`, `devils`, `wisps`, `psBlend` (smoothing), `psSky`, `psPut` / `psPutNear`; `makeCloudBodies(stormy)`, `makeCloudNoise`, `makeCloudFolds` |
| `src/lib/gs/gs_hw_renderer.inl` | main shader: `groundLight`, `groundDetail`, `blowingSand`, fading into the air, light on planes. C++: `sceneryOn` (which mission), `takeLand` (sun direction), `bakeLand` (light map), `makeDetail`, `placeCamera`, `drawClouds`, `skyBefore`, `clouds` (when to draw), `devils` (where they stand), `exchangeViews` / `windowClouds` (small window) |
| `src/lib/ps2_arcade_flight.inl` | what is read from the game: `noteLand` (heights), the camera, `hookEyeMatrix` (small window's camera), explosions |
| `src/lib/gs/gs_texture_pack.cpp` | `groundPlace`: which tile of which map a ground texture is |
| `include/ps2_graphics_settings.h`, `src/lib/ps2_present.inl`, `ps2_dev_menu.inl`, `ps2_graphics_menu.inl` | settings, their file, sliders, presets |

## Solid things from Blender (trial after v1, 23 Dec 2026)

**Checklist for everything new from Blender (the user found each of these once):**
- solid from the first version, and only while it is drawn;
- `centroid` for normal and baked shade, else black dots flicker on the edges;
- finer shapes take over while the two differ by about a pixel (`levels.py`), blended, by distance, else it jitters on a low fast approach;
- not in the small window: the game draws simpler, shorter land there and things hang in the air;
- there from the flight's first picture: load it when the game starts (as `rocksReady`) and let `firstPicture()` wait for it;
- judge pictures in a row, low and fast (`PS2X_SHOT_BURST`), and look at the small window too; "0.00 pixels off" there only means not measured.

Rocks on all of mission 2: 4814 outcrops up to 73 m high, 4992 boulders. The first 729, in the trial area around the first targets, must stay where they are (the user
liked them); the rest stand in groups on the ridges and along the foot of the mountains, 220 m clear of all seven groups of targets. Slider file `rocks` 0/1, F10 "3D rocks".
**Solid while they are drawn** (`hookGround`, ps2_arcade_flight.inl): the game asks one function for the height of the ground (0x164560); it now gets the
rock's top there, from a 2 m grid made of the same shapes (`rockHeights`). Counts for crashes, missiles, the pilots' look ahead and the camera; not for tanks
(they would climb) and the shadows on the ground. A column is solid from its top down, also under an overhang.

1. **Shapes:** `models/make_rocks.py`, run by Blender without its window: 8 kinds, three levels of detail each, shading in the cracks baked by Cycles.
2. **Places:** `models/place_rocks.py`: rock only where the mission's own ground picture shows rock, boulders at its feet, in that place's colours;
   150 m clear around targets, 45 m along the road. Also makes the shadows on the ground. Writes `textures/remaster/models/mission2.bin` (17 MB, 25 s; ready in the game after 1.2 s).
   Shadows: 10240 x 10240 points of 2 m as BC5 blocks, empty ones left out. Heights for collisions: only the 64 m squares that have rock.
3. **Drawing:** `gs_hw_rocks.inl` (shader, loading), `drawRocks` in gs_hw_renderer.inl: right after the ground, before smoke and glass, with the game's own
   depth, the same sun, cloud shadows and dust; not in the small window. Ground shadows: `gRockShade` in `groundLight`.

To make them again (land heights come from the game with `PS2X_LAND_DUMP=<file>`), in `living_skies/models`:
```
"C:\Program Files\Blender Foundation\Blender 5.3\blender.exe" -b --factory-startup -P make_rocks.py -- rocks.npz rocks.png
python place_rocks.py rocks.npz land.bin placed.png
```
Learnt: values handed from corner to pixel need `centroid` with MSAA, else thin edges get black dots that change every picture. Shapes of different detail
take over from each other sample by sample (`samplesOf`), by distance and not by depth, so that turning the view changes nothing. They must do so while they
differ by about a pixel (`tests/levels.py` measures it: 36 and 80 pixels wide); later the outlines crawl as one flies at them, which looks like jitter. At this speed only big things count; the first rocks (9-34 m wide halves, far apart) could hardly be seen. Cost: none measurable
(77 % with, 78 % without, renderScale 5, 8x MSAA). The sun's direction is a third time in `place_rocks.py` (`SUN`).

## Detailed targets (first one: radar dish, 23 Dec 2026)

The game's own object stays in charge (place, lock, damage, crash, score); only what is drawn changes. `buildings` = 0 / 1 in graphics.ini, F10 "Detailed targets (mission 2)".

- **The game's objects:** table at `*(gp - 0x5C28)`, 0x130 bytes each: +4 parent, +8 next piece, +0xC model (0 = not drawn), +0x20 place, +0x70 minus the pivot,
  +0x80 matrix counted from the camera, +0xCC first model number, +0xCE pieces, +0xDA wreck (-1 = none: it falls apart). Corners of all pieces are in the whole object's axes.
- **Mission 2:** dishes 67-70 (18 pieces, one model for four sites, done); bigger bases 64-66 (20 pieces, one model for three sites, done); guard tanks 100-119 (9 pieces, 5 with a shape, one model for all twenty, done).
- **Hooks (ps2_arcade_flight.inl):** `hookObjectPut` 0x107BF8 = whole objects: empties the models, lets the game go on, sends the matrices. `putPiece` 0x107F78 and
  0x127CF0 (with pivot) = pieces flying after a hit, recognised by their model. The small window keeps the game's own model.
- **A new model must keep the game's split into pieces**, else it does not fall apart. Pieces go to the list that is noted with the next camera (`s_modelsNext`).
- **Drawing:** `gs_hw_models.inl`, `drawModels`; ground shadow: `gDish` in `groundLight` (gs_hw_renderer.inl), only for this dish's shape.
- **Make it again** (in `living_skies/models`): memory copy with `PS2X_RAM_DUMP=<file>`, `objects.py`, `read_model.py` -> npz, `make_dish.py` in Blender, `pack_model.py` -> `textures/remaster/models/dish_b.bin`.
- **Tests:** `PS2X_TEST_KILL=<object>,<steps>` destroys it as the game does; `PS2X_FLIGHT_TEST_WEAPON=10` with `camera-attack` locks it (small window); crash test
  `CRASH=1 near.sh c1 -1360,-4600 58`, beside it `-1240,-4600` must fly on (lower down the hill in front is hit instead); `pair.py` = old and new side by side.

**Round the four bases (objects 67-70): fence, two bunkers, sandbags, cabins, generator, mast, some with tents or a fuel store.** For all seven bases: pieces 38-44 of `dish_b.bin` (file version 4; 0-17 small dish, 18-37 big dish).

- **The sites look alike but are not the same** (the user's warning): tanks at other places and headings, land flat or sloping, the dish deeper or higher in it. Each has its own plan
  in `SITES` (make_yard.py). Read every site from a memory copy first; the script stops when something is too near a tank, on something else, outside the fence, or on a rock.
  `models/plan.py` draws the plans from above. Each dish counts as two targets (ids 67-70, and the same + 1024 for its second part): not a second object.

- **The guard tanks are enemies (the user's words).** Rules, checked in `make_yard.py`: nothing within 25 m of a tank but sandbags 1.5 m high, open behind (guns are 4-5 m up).
  Mission 2's tanks never drive (speed 0, no route); look at `+0x170` of the 0x180 table and `+0xD0` of the record before doing this in another mission.
- **Solid for the player's plane only** (`hookGround`, return address 0x17A0C4). Missiles (0x1421C4) and bullets (0x142B24) ask for the ground's height too:
  solid for them, the bags would swallow the shots at the tanks. So shots fly through bunkers and fence.
- Always drawn, not only when the game has the dish in view. Own shadow pictures `gYardShade` (one per base), 0.5 m a point.
- **Wire mesh:** a flat sheet; strands close by, farther off an even veil through the samples of a pixel: does not flicker (0.33, bare ground 0.38).
- **Make it again:** after `make_dish.py` and `make_big.py` (dishA.npz -> big.npz, 1 min; `QUICK=1` = only a picture, 20 s): `bash make_yards.sh` (all seven side by side, 40 s, and packs the file; `ONLY=65` = one base).
- **Tests:** into the bunker `CRASH=1 near.sh c1 -1450,-4330 14`, control `buildings=0`; the others: `-6246,1140 13.6`, `3442,655 15.5`, `4368,-5214 18.8`; a tank: `PS2X_TEST_KILL=117,95`; `tests/shots.py`, `tests/bursts.py` = pictures of runs on one sheet.

**Are two targets the same? Ask first, build once.** `models/duplicates.py <ram copy> <land> <object> ...` compares every piece (model, turn, place, pivot), then what stands
within 400 m and the land. Build once only what it calls the same; everything it does not gets its own plan. Mission 2:

| Objects | The same everywhere (built once) | Different (own plan each) |
|---|---|---|
| 64, 65, 66 big dish and buildings | all 20 pieces, no difference | tanks up to 15 m apart, land 1.2 to 3.6 m under the floor |
| 67-70 small dish | all 18 pieces, no difference | tanks, headings, land |
| 100-119 guard tanks | all 9 pieces, no difference (turret and guns turned: they aim) | place and heading |

**The big dish (64-66), `make_big.py`:** bowl 100 m across, axis 35 degrees up, vertex (0.3, 52.02, 13.15), fitted to the game's corners. The game's floor hangs in the air there; ours has
foundations down to 7 m. Its bowl's shadow is worked out in `groundLight` (`gDish[d].z` = 1), that of tower and buildings is in `gYardShade`, which the paved floor reads too.
Paved things (material 0.5) count as a little nearer from far, so the road does not flicker with the ground. Tests: from the front `near.sh a64 -1310,2050 110` with
`PS2X_FLIGHT_TEST_LOOK=-12,0`, from behind `a65 560,250 90` with `-15,180`; crash `-1366,2398 16.5`, `498,-210 16`, `1626,-4026 17.6`, control `buildings=0`;
`PS2X_TEST_KILL=64,55`. A shader text longer than 16 KB must be split (`)HLSL" R"HLSL(`), else error C2026.

**The guard tank (100-119), `make_tank.py`:** a Gepard, twice as big as a real one, as in the game. Pieces 45-53 of `dish_b.bin` (version 5): 1 hull, 2 fenders and skirts, 4 running
gear, 5 turret with radars, 6 guns; the game turns 5 and 6, so it aims as before. Known in the shader by `look.w` = -1: army paint there, not in the model. The game's own shadow stays.
Levels take over at 9 and 2.6 pixels a metre (`tests/levels_piece.py`: they differ by 0.11 and 0.36 m). Again: `read_model.py <ram> 100 tankA.npz`, `make_tank.py` in Blender (12 s), `make_yards.sh` packs.
Tests: `near.sh tn0 -1313,-4430 34` with `PS2X_FLIGHT_TEST_LOOK=-6,0` (front), `-1313,-4170 38` with `-9,180` (from behind); `PS2X_TEST_KILL=117,48`. Picture: `pictures/12_guard_tank_before_after.jpg`.

## Real planes, parked (24 Dec 2026)

- `models/planes.py` reads the game's own planes (F16C, F15E, F14D, FA18E, C130) and puts them parked: wheels down, F-14 wings swept, F/A-18 folded. Near = the H shape, far = the L shape. `OUT` = pieces left out (flames, doubles). The C-130 has wheels and still propellers of our own.
- Paint: `python models/pack_skins.py` -> `skins.bin` (56 MB, NOT in git: made from the game's art; make it again after a fresh copy). Material number 16 + layer (0 F16C, 1 F15E, 2 F14D, 3 FA18E, 4 C130); the corner colour then holds the place in the paint. A new plane: add it to `SKINS`, `planes.py` and use the next number. The C-130's blue grey is toned down, it looked lilac at dawn.
- Shadows on flat floors: `floors.py` -> `floor<mission>.bin` (made by `wild.sh` for 5/19, by `deck_floor.py` for the carriers after `targets.sh carrier`). Read in `gs_hw_renderer.inl` (`floorShadow`). Soft in 19 on purpose: cloudy dawn.
- Solid for the player's plane only, as everything of ours.
- Fast flight: the game looks at the ground only at each step (5 to 20 m apart). `sweepRocks` (`ps2_arcade_flight.inl`) looks along the whole way since the last step, only for the player's plane. `PS2X_NO_ROCK_SWEEP=1` turns it off to compare. Test: `tests/lone_rock.py` finds a lone rock, `tests/rock_passes.sh` passes over it many times. Measured: a small rock 5 -> 8 of 8 touching passes, the parked planes 9 -> 15 of 15.
- A test that starts very low must wait until the plane is level (`PS2X_FLIGHT_TEST_SPEED`): just after take-off its tail hangs down and hits the ground.
- `night =` fourth number: how much the open sky lights up with the lightning.
- The small picture draws our things only where all is open sea (`water = -1`): over land the game's simpler ground would leave them hanging.

## Our things and the game's fog (24 Dec 2026)

- The user saw it: rocks and houses stayed clear at any distance. The land fades by two things, our haze AND the game's own fog that closes the view at 8 to 9 km; ours faded by the haze only.
- The game's fog depends only on how far ahead a place is. `fog =` in each look file: how much is left every 300 m (32 numbers; mission 2's stand in `gs_hw_look.inl`). `gameFog()` in the shaders of rocks and models. Anything new we draw must use it too.
- Measured with `PS2X_FOG_LOG=1` (missions 4 and 12: `=2`) and `looks/fog.py`. A new mission needs its own line, or it gets mission 2's.
- Things are now drawn up to where that fog has closed (up to 9300 m), not cut at 7800 m.
- Compare: `tests/fog_compare.sh` (left without, right with). `tests/fog_spots.py <mission> ...` gives places with many things 3 to 7 km ahead. All 20 missions compared.
- The runway lights of 5 and 19 are the game's own sprites, without fog: they shine through at 8 km. Not changed (asked the user).

## Fire and smoke

The user on the game's look (and on my first try, a new film alone): "odd and cartoony". Cause: every puff in ONE orange, laid on by adding, burns out to flat yellow with a black rim.
- **Fireballs** (tanks, flying pieces): texture 3a70, 64x32, laid on darkening (white, blend 42), then glowing (80,40,00, blend 48). `Draw` leaves out the first and gathers the second; `drawPuffs` draws them
  the farthest first; `fireball()` colours them from `puffs.bin` (a burst simulated in Blender, 48 pictures of 128): pale core, orange folds, soot, brown smoke. It cools from the outside in.
- **Flicker trap:** each flying piece draws a string of up to 15 puffs, one new in front each step, turned and sized at random. With detail that flickers. Shape, size and turn belong to the PLACE in the string.
- **Big explosion** (bases): film `sw21exp.png`, made of many of the same bursts. **Flames** `sw21fire.png`: simulated, one tall fire (26 Dec 2026). These two are pictures, so they change in ALL missions; the rest only in mission 2.
- **Behind clouds, at the ground** (`fireSeen`): fire is drawn after our clouds; its cover is multiplied by what the clouds in front let through, and fades by height over the ground instead of ending in a line.
- **Fires that go on after an explosion** (all missions, 26 Dec 2026): table of 128 (`firebakuha_set`, `fire_set`): in use 5B5B90+k*18h, place and size 5B6790+k*20h, steps left 5B7990+k*4 (-1 = for ever), whose 5B8590+k*4 (-1 = a chimney: no smoke).
  The smoke column uses texture 3a70 with green = 6 as its mark; the picture holds two puffs side by side. `smoke_anim` runs by itself only in missions 5, 7, 15, 18, 19; in the others we call it.
- **Make the flames again:** `FLAME=.16,2.0,11.0,1.0,.45` Blender `make_films.py -- flame <folder> 88 256 24` (about 10 min), then `pack_flames.py <folder>/flame.npz <folder for the sheet>`; do NOT use the flame part of pack_films.py after it. Quick tries of other settings: `tests/flametry.sh`.
- Make again (in `living_skies/`): `make_films.py -- blast <folder> 88 256 64` in Blender (2 min; leaves a `waveletNoiseTile.bin` in the folder it is started from), `pack_puffs.py blast.npz puffs.npz puffs.bin`,
  `pack_films.py puffs.bin <old sheets> <new sheets>`. Old sheets: `textures/make_objects.py sw21exp sw21fire` (it overwrites the new ones: run pack_films.py after it) or `tests/runs/films/old`.
- Try a look without the game: `try_fireball.py` on the log of `PS2X_FIRE_LOG=2`. Tests: `tests/fireball.sh` (pictures in a row), `PS2X_TEST_OLD_FIRE=1` = as before. Picture: `pictures/13_fireball_before_after.jpg`.

## How one picture is made

1. **Before the flight:** cloud shapes, shaders, detail pattern and rocks are made in the background when the game starts (they take over a second).
   When the mission sets up its map (`hookMapInit`, 0x161A90, works for every mission) `noteLand` copies the 321 x 321 heights and the mission number, and the
   light map 1280 x 1280 is made. `firstPicture()` waits for what is missing while the picture is still black (0.1 s; 4 s at most). Only if that was not
   enough does the new sky fade in over a second.
2. **Small window** first: same steps with its own camera.
3. **Sky:** right after the game's sky (`skyBefore`), before planes, glass and smoke. Later would wipe out everything see-through. The game's sky is known by leaving the depth alone; ours is tested against the depth, so it never covers land.
4. **Ground and planes:** the main shader adds detail, light, cloud shadows and sand, then fades them into `skyColour`.
5. **Camera:** `placeCamera` finds which of the last 6 game steps the picture belongs to, by comparing ground corners. The right one fits to 0.05 PS2 pixels, so one corner is enough.
   With under 25 corners, places where the ground is cut by the picture's edge count too; with none, or none that fits: the step after the picture before (every picture is one step on).
6. **Clouds and life:** before the game's first cloud, or before the HUD if there is none. `skyBefore` is called once more just before, for views with no
   ground. Marched at 1280 x 720, smoothed, laid over by depth. The game's own clouds are left out.
7. **Sun and lens flare:** drawn by the game, dimmed by our clouds.

**Axes:** 1 unit = 1 m. Map = 40 x 40 tiles of 512 m. For clouds: x and z in metres over the map, y up. The game's own y points down.

## What belongs to mission 2 only

This is the list to go through for another mission. In v1 these are fixed numbers in the code.

| What | Where | v1 |
|---|---|---|
| Which mission | `sceneryOn` | `m_mission == 2` (counted from 1; the F10 warp number is one less) |
| Which map's ground | every `m_srvGroundMap == 2` / `!= 2` in gs_hw_renderer.inl (ground effects, camera corners) | map 2: forget these and there is no light and no camera |
| Sun direction | `kSun` in `takeLand` | (0.4866, -0.6444, -0.5900), game's axes |
| **The same sun again**, for cloud shadows | `groundLight`, `float2(0.755, 0.9156)` | sun x / height, sun z / height: must be changed together |
| Sun and shade colours | `groundLight`, "gSky.w" part of the main shader, `lit` in `psMarch` | warm morning |
| Sky colours | `skyColour`: `top`, `low`, `sand` | blue over sand |
| Height of the dust | `kDustScale` | 1100 m |
| Thickness of the air | `kHazePerUnit` | 1/13500 per metre |
| Kind of clouds | `makeCloudBodies(false)` in `cloudsReady` | few white desert clouds; `true` = towers and storm clouds, already made and not in use |
| Light on clouds from below | `sky += float3(0.27, 0.205, 0.135)` in `psMarch` | bright sand |
| Wind direction | 0.919, 0.394 (four places in the clouds' file, one in `blowingSand`), 36 and 15 in `drawClouds` | the same direction everywhere |
| Rock or sand | `groundDetail`: `sand`, bushes | from the photograph's own colours |
| Blowing sand, dust devils | `blowingSand`, `devils` | desert only |
| Dust sheets from above | end of `psMarch` | desert only |
| End of the beams | `kLast` in `beams` | 9000 m: must be nearer than where the game's land ends |
| Rocks: the file | `loadRocks`, gs_hw_rocks.inl | `mission2.bin` by name, loaded once when the game starts. A second mission needs its own file, chosen by mission number: as it is, mission 2's rocks would be drawn there |
| Rocks: solid | `hookGround`, ps2_arcade_flight.inl | `aMissionNo != 2` |
| Detailed targets | `hookObjectPut`, `loadModels` | object numbers 64-70 and `dish_b.bin` by name; the shadow uses the sun direction once more |
| Rocks: where, and which places stay clear | `place_rocks.py`: targets, roads, `SUN`, the ground picture | mission 2's; heights from `PS2X_LAND_DUMP` |
| Textures of the game's clouds and sun | 0x1ea0, 0x1a80, 0x3a40 | may differ in another mission |

## All twenty missions (24 Dec 2026)

**A look per mission:** `textures/remaster/looks/mission<NN>.txt` (values and defaults: `gs_hw_look.inl`; mission 2 has no file: the defaults are mission 2).
First written by `looks/make_looks.py` from a few colours each; `FORCE=1 python make_looks.py 11` writes one again. Values worth knowing:

| Value | Meaning |
|---|---|
| `ground = kind . . lift` | kind 2 grass, 3 snow, 4 burnt earth; lift 0..1 brings up land that is nearly black in places |
| `sunLight = r g b knee` | from this brightness (0..1) whites of planes and buildings are bent, not burnt; 1 = as the console |
| `night = stars northernLights lightning .` | |
| `water`, `sea`, `seaShallow`, `waves` | map of water (`looks/water.py`; a painted river: `river()`), colours, waves |
| `things = <mission>` | objects of the same world: 17 = 3, 19 = 5, 20 = 1, 16 = 7 |

The mission's true number is at 0x498780 (0x315270 is the number of the MAP: 17 gives 3, 19 gives 5, 20 gives 1).

**New things on the land:** `worlds/wild.py` (woods as groves, hamlets, ruins in streets, ice, rocks), `worlds/airfield.py` (jets, transports, trucks), `worlds/world<NN>.py`;
`bash models/wild.sh <world> <missions> [sun]` makes the file.
Climate `canyon` (missions 4 and 12): the land heights are real there too, only the picture of the map is missing. One flies along the bottom, so things go only to the foot of the walls (4: `river=50.`, the bottom is all water, only the rim)
and to the rim (`near_way`), never on the walls (`steep < 1.1`) nor into the river of 4 (`shore`). `worlds/world11.py`: wind farm, gas platforms, ships and yachts round the sea city; the way
of the take-off (x 10840 +- 420, z 8800 to 15600) and the ring of bridges stay free.
A round hull has no level deck for `dress`: see `worlds/targets/sub13.py`, which lays things along the hull's own slope (`lie`).
Heights for `attack.sh` count from the ground, not from the sea (on a rim of 570 m "690" means 1260).

**Better targets and buildings:** the game keeps the thing itself (place, lock, damage); we fasten Blender parts to its pieces. A piece that is shot off takes its parts along.
- `models/same_targets.py` finds every kind of object in all missions and which are the same, corner by corner. `worlds/targets/<plan>.py`: `MARK` (from that list) and `build(t)`.
  `bash models/targets.sh <plan> ...` builds and packs all into `textures/remaster/models/targets.bin`. After a change of the shape reader the marks change: look for `AssertionError` in packing.
- `worlds/targets/auto.py`: `dress(t, piece, style)` finds the level tops, their edges and free room. Styles army, plant, castle, ruin, town, worn (ruined city).
  `gap` = distance between things, `rail` = share of edges with rails, `low` = nothing below this height, `COPIES = True` with `t.once()` = pieces of the same shape are built once.
- Watch the size: rails along kilometres of deck cost most. Print the triangles of each `.npz` before packing.
- Cities (7, 11, 16) are drawn by way of `ChangeObjectParam` (0x1779E0), others straight from the flight; the hook knows both. `PS2X_PUT_LOG=1` tells who draws what.
- The game numbers its models by what was loaded before: `noteModelShift`.

**Looking at it:** in `tests/`, one running game: `game.sh start g 5`, then `view.sh g sheet.jpg 7:7762,10330,150,-20 5:grove,150` (mission:x,z,height over ground,pitch).
`attack.sh <mission> <object> <height>` = pass with Y held, nose up, rolling, firing, 200 pictures and a blink check; `attacks.sh` = many. `chain.sh` = many missions one after the other.

**Things on a floor vanish?** On the maps of missions 5, 19, 7 and 16 the game draws everything but the land at 0.9 of its distance (`PS2X_DEPTH_LOG=1` tells),
so that the air base and the city win over the land under them. What we fasten to them or stand on them must do the same: target parts do it by themselves
(`p.middle[3]`), things of a world when their name is in `ON_FLOOR` (pack_world.py). Rocks and trees on the land must not.

**Grain on floors and walls** (`plainGrain`, gs_hw_renderer.inl): where the game's picture has dots of 0.2 m and more, it gets concrete's grain, in real metres. Only with a knee
below 1 in `sunLight` (not mission 2). Buildings with painted-on light (all corners 0x80) are known by being solid and in the fog.

**The black screen at the start of a flight** (sound driver): see NEXT_STEPS.md. `catch.sh`, `iopdis.py`, `iopheap.py` are the tools that found it.

## Another mission, step by step

0. **Once, before the second mission:** gather the list above into one table, a "look" per mission (sun, colours, dust, cloud kind, wind, which signs
   of life), sent to the shaders. Mission 2 must look exactly as before afterwards. Then every new mission is a table row, not new code.
1. **Get to know the original first.** Read its briefing, fly it with everything off, take pictures low, high and toward the sun. Write a short
   portrait: place, climate, hour, weather, colours of sky, fog and ground, mood, how far one sees. Show the user the portrait and the planned look
   before building.
2. **Measure the sun.** Find the game's sun picture on screen (`PS2X_CAM_TEST=1` logs `[sun]` with its place, once clouds are on), turn its place into a direction with the camera's axes. Don't use the light at 0x499BA0:
   in mission 2 it is 25 degrees off, and shadows must agree with the sun one sees.
3. Check the texture numbers of its clouds and sun, and where its land ends.
4. Let its number through in `sceneryOn` and check the camera: `PS2X_CAM_TEST=1` must log well under 1.5 pixels.
5. Choose the look **from the portrait**. This table only holds ideas per kind of place; the original always wins over it:

| Kind | Sky and air | Clouds | Signs of life (ideas, not made yet) |
|---|---|---|---|
| Desert | v1 | v1 | v1 |
| Sea | clean blue, white haze low over the water | heaps in rows | whitecaps, spray, sun glitter |
| Snow, mountains | pale and cold, little dust | flat banks, caps on the peaks | blowing snow, snow plumes on ridges |
| City | grey-brown haze | broken layers | smoke columns, lights at dusk |
| Storm (mission 12) | dark, low | `makeCloudBodies(true)` | rain, lightning; the game has real wind here, not connected yet |
| Dusk, night | red or dark, sun very low | lit from below at dusk | cloud shadows and beams need care with a low sun |

6. **Carry the fixes over.** Already work for any mission let through in `sceneryOn`: loading behind the black screen, restarts, the right camera step,
   smooth edges and smooth change of shapes. To be done for each mission: its own rock or building file and heights (table above), and loading them in time.
   With more than one such file, load the chosen mission's early (its number is known at `hookFlight`, but only 0.24 s before the map: too late for a file
   that takes 1.2 s; so load all when the game starts, or start in the briefing). Then check: `[start] first picture: all ready` in the log, also after a
   restart (`KEYS=restart`); the small window; a crash into something new; a low fast approach.
7. Put original and new side by side: still the same mission? Test as below, then let the user fly it. Their eye found every important fault so far.

**Not known yet:** missions over open sea. `placeCamera` needs at least 25 ground corners in view, and light and shadows need land heights.

## Tests

In `tests/`. They use the finished build, the current `graphics.ini` and a small window, and don't touch the user's saves.

- `bash views.sh 2 1800 name`: mission 2 at 1800 m, looking four ways. Extra lines, such as `airLife=0`, switch a part off: the quickest way to find a culprit.
- `bash near.sh name 2700,-6000 110`: mission 2, straight on from that place at 110 m, over the rocks.
- Flicker: `PS2X_SHOT_BURST=<ms>,<n>` keeps n pictures in a row; then `burst.py` (enlarged side by side), `dots.py` (dark dots), `shimmer.py` (rock against ground).
  `slide.py`: does a rock move against the ground beside it; `jumps.py`, `fit.py`: was the right camera step used (with `PS2X_ROCK_LOG=1`).
  `PS2X_ROCK_LOG=1`: camera and number of rocks for every picture, who asked for the ground's height on a rock.
- Crash into a rock: `CRASH=1 bash near.sh hit 3093,-4600 55` must end in "Mission failed", with `rocks=0` it must not. More such lines: `rockheights.py`.
- `bash user_flights.sh`: two pieces of the user's own flying; the old clouds must come back 0 times.
- `python sheet.py out.png name0:-2 name90:-2`: pictures side by side.
- Always look at: low (400 m), 1800 m, above the clouds (5000 m and more), steeply up, cockpit, explosions, the small window, and mission 5 (must stay unchanged).
- The `tests/testcards` folder (memory cards for tests) is on this computer only, not in git.
- Before deleting `tests/runs`: each run has a link to the real `textures/remaster`. Remove the links first (`cmd /c rmdir <link>`), or the real textures could go with it.
- Build command: see "Build" in PROGRESS.md.

**Cost** (RTX 3080, 2560 x 1440): at renderScale 3 the card was 47 % busy with sky, clouds and life off, 53 % without signs of life, 59 % with all.
At renderScale 5 and 8x MSAA: 74 % without signs of life, 83 % with all. As smooth in every case.

## Finding a flicker (any mission)

1. The user plays with `Find_Flicker.bat` and presses F8 while it flickers: 60 pictures in `flicker/`, `flicker_log.txt`, `flicker_input.txt`. Each start overwrites them: copy what matters.
2. Look at the pictures one after the other at full size, around the thing itself. What is wrong is often in ONE picture only (`fire.py` shows close-ups in a row; that is how the
   missing floor was seen). `blink.py` and `steady.py` help, but they also report the plane, the HUD and fast turns.
3. In the log, `[seen]`: `steps` and `step` that repeat or skip, `points 0` with ground in sight, `models <step> <own camera found 1/0> with <points> fits ...`; `stepcheck.py <run>` sums it up.
4. What the look says: flat things gone, tall ones there = drawn too deep (camera a step late in a dive). Everything gone = not drawn at all (`drawn 0`). Shifted sideways = wrong step in level flight.
5. Provoke it on purpose first (`PS2X_TEST_LATE`, `PS2X_TEST_BLIND`), then fix, then run the same test again.

Example: `pictures/11_flicker_of_the_base.jpg`; that recording: `tests/user_flicker_input.txt`, `tests/user_flicker_log.txt.gz`.
The fix is in the renderer, not in mission 2's data: it holds for every mission that gets models, rocks or clouds.

## Lessons, so they are not learnt twice

| What went wrong | Why | Now |
|---|---|---|
| The floor of a base was gone for single pictures in a dive | the small target picture threw away the ground points of the whole view; the camera was only counted, one step off | each view has its own points; check with `stepcheck.py` |
| Dishes, bases and rocks vanished for a moment when flying by with the target camera (Y) or looking back (R3) | looking up at them, fewer than 25 ground corners were in sight, and without those nothing of ours was drawn | few corners will do, or none (see "Camera"); test: `PS2X_MODEL_LOG=1` with `seen.py`, `flips.py`, `PS2X_FLIGHT_TEST_HOLD=4,20,25,20` (R3), `camera-over` with `PS2X_FLIGHT_TEST_TARGET=64` (Y) |
| Old and new clouds switched back and forth | past the map's edge the game repeats tiles with other heights; the camera seemed lost | such ground is ignored, the old clouds never come back |
| Boxy clouds, pillars | a flat map stretched upward | round puffs stored as distance to the skin |
| Edges smeared into steps | mixing in earlier pictures | not done any more; smoothing within one picture |
| Far clouds shook and streaked | the game's two buffers differ in height | fitted to the view, not to the buffer |
| Clouds ended at 24.6 km | empty sky has depth 0 | `metres` treats it as 60 km |
| Glass and smoke vanished before the sky | the sky was laid afterwards, by depth | sky first |
| Clouds vanished when looking up | with no ground in view the sky came after the clouds | sky is laid just before the clouds |
| Dust devils looked cut off | flat pictures | marched through, with a skirt of dust on the slope |
| Far hills cut out like paper | beams went on past the end of the land | they fade out between 4 and 9 km |
| Effects dropped out now and then | they depended on seeing ground | on by mission number for the whole flight |
| New things came a moment after the mission began | made only once flying, then a slow fade | made at game start and while loading; `firstPicture()` waits in the black |
| Black dots flickered on rock edges | MSAA: values read outside the shape | `centroid` |
| Rocks jittered on a low fast approach | simpler shapes changed too late, when they differed by several pixels; camera half a line off | change at about 1 pixel, blended (`kFiner`); no half line in `groundPoint` |
| Flew through rocks | the game knows only its own ground | `hookGround` |
| Rocks hung in the sky of the small window | most likely the game's land there is simpler and shorter | left out there |
| "Too shiny" | slopes toward the sun brighter than 1 | held back; keep light gentle, the user prefers it |

## Still open in v1

- The replay after a mission, and one mission from start to end checked on purpose.
- **Don't delete the HD ground (`textures/remaster/ground/*.bin`) as it is:** `groundPlace` reads the heads of those files. Save the heads to a small file first.
- Only `bakuha_set` explosions light the ground.
- Rocks: explosions don't light them; at over 1000 km/h small boulders can be passed between two pictures of the game.

## History

Runtime repository, branch `lethal-skies`: `4ef131f` ground and haze, `ebfc83d` light and shadows, `f52893d` first 3D clouds, `5d7649d` second version, `948e028` kinds of clouds
(stormy), `e25fb34` far clouds, `60ec65a` desert sky, `5c6231c` signs of life and small window, `74f057f` vanishing clouds and dust devils, `d6e98c3` far hills.
The full story with measurements is in PROGRESS.md, 23 Dec 2026. Pictures of each step: `pictures/`.

To look at v1 again later: `git checkout living-skies-v1` in `recomp/PS2Recomp`, then build.

## Runway lights (missions 5 and 19)
- `models/runway_lights.py [picture]` writes `textures/remaster/models/lights5.bin` and `lights19.bin` (1650 lamps); drawn by `gs_hw_runway.inl`, before the clouds. The game's 530 lamps (texture 15120, `TEST=0x5310d`) are left out only when ours are ready.
- Runways: middles x 9830.56 (80 m wide) and 10033.46 (50 m), thresholds z 7800.4 and 10800.4, height 19. The game's base model (307) in `houses.npz` lies (-606.3, -939.6) m off its real place.
- Each lamp has one look from the south and one from the north: green bar near, red bar far, PAPI white above / red below, blue taxiways.
- The look's numbers (`gameFog`, `dustAlong`) reach pixel shaders only; in a vertex shader they are all 0.
- Test: `tests/runway.sh <5|19> <out.jpg>`; pass: `tests/attack.sh 5 9831,10300 120 1200` (a jump near picture 177 is the test moving the plane).

## Stripes on the air base from high up (missions 5 and 19): fixed 24 Dec 2026
- The ground of the base is three sheets, drawn from the lowest up: grass (18 large triangles, `TEST=0x5310d`, blended), taxiways and apron (the first run after it), runways. Corners stand on 1/16 of a coarse pixel, which shifts the depth more than the 0.25 m between them: stripes, others in every picture.
- `floorSink()` in `gs_hw_renderer.inl` sinks the two lower sheets by that error: depth scale x 2/16 pixel / height of the camera. `PS2X_NO_SHEETS=1` turns it off to compare.
- `PS2X_FLOOR_LOG=2` + `tests/floor_layers.py <run>`: which sheets lie over a place, in what order. `tests/nod.sh` (on the spot, camera up and down) + `tests/stripes.py`; `tests/high.sh` (level flight high up).
- Found only by moving the camera while high up: still pictures and low passes do not show it.

- **Old lamps after F10 (user, 24 Dec 2026), fixed:** a flight begun in another mission had loaded that mission's (empty) lights file; nobody took it, and it blocked the loading for 5 and 19.
  `skinsReady()` now throws it away. **Rule:** whatever is loaded for each mission has to be tested by F10 from another mission too, not only by starting in it. Test: `living_skies/tests/lamps_warp.sh <name> 2 5 7 19 1 5`: "ready 1".
- **Old lamps still there?** (asked 24 Dec 2026) `PS2X_LAMP_LOG=1` lists every lamp of the game and whether ours replace it; `PS2X_OLD_LAMPS=1` shows the game's next to ours. In 5 and 19 none was left:
  the uncaught ones in 19 (test 70000) are snowflakes. The red ones at take-off are ours: four PAPI lamps left of the runway, red seen from low down, and the red bar at the far end.

### Sudden darkness and flicker of the air base (found with R3 held, climbing)

- **Seen:** the whole base (runways, apron, grass), not the land, up to a third darker from one picture to the next, and back.
- **Cause:** `plainGrain` (concrete grain on buildings and paving) reads `gDetail`, but `bindDetail()` ran only for ground and smoke. Rocks, models and clouds
  use the same slots and leave them empty; what was drawn after them read 0 in place of 0.5. The order depends on what is in sight.
- **Fix:** `m_detailOn` / `needsDetail()` in `gs_hw_renderer.inl`. Holds for buildings in every mission. **Rule:** a pass that empties picture slots must set `m_detailOn = false`.
- **Compare:** `PS2X_OLD_GRAIN=1` brings the fault back. Test: `living_skies/tests/still.sh <5|19> <name>`; the first number of each pair must not jump.
- **Confirmed** by the user, 24 Dec 2026.
- **How it was found, for the next one:** (1) hang still in the air: it jumped without moving, so not the height; (2) divide a picture by the one before: only the
  base changed, not the land; (3) switch settings off one by one: gone with `groundLight=0`; (4) log what the base is drawn with: the same in bright and dark, so the
  fault was in a picture or numbers the shader reads, not in the game's data. Other test scripts: `lift.sh` (rising, `YAW=180` = looking back as with R3), `climb.sh`, `bright.py`, `dark.sh`.

## New buildings in place of the game's (first: the air base of missions 5 and 19, 24 Dec 2026)
- Files: `worlds/buildings.py` (kit: walls with real windows, doors, roofs with machinery, numbers), `worlds/airbase.py` (5 different shelters, the control tower with offices). Made by `bash models/wild.sh 5 5,19 .62,.34,.71`.
- A kind whose name starts with `own_` stands in place of a building of the game's: `w.gone` holds the boxes (x, x, z, z, height, height) in which the game's triangles are left out -> `gone<mission>.txt`, `leftOut()` in gs_hw_renderer.inl. Only while ours are really there; the "buildings" switch brings the old ones back. Places of the old ones: `models/base_mesh.py` from a log with `PS2X_FLOOR_LOG=2`.
- Photographed materials (CC0, `materials/SOURCES.md`): `S('boards')` solid, `T('boards')` thin; `PANE` = window glass that mirrors the sky. Colours in the plan are the thing's mean colour. The shader gives them the tone of the land and, where the land is snowy, snow on top.
- Sun on `own_` things is baked for that sun (`w.sun`), 11 steps, with the openness in the normal's fourth number. Do not turn them or use them under another sun without building again.
- Lessons: the ground's shadow picture would darken a building with its own shadow (hence the baking). Corners hidden inside another part are black and darken the whole face: `finer()` + `unburied()`. Two faces in one place = black dashes. A shape may have 65,535 corners at most (thin things are not cut finer).
- Target's small picture: own buildings and what stands on their floor are drawn there too (`windowClouds`), the old ones left out.
- Reflections: look line `gloss = 1` (planes' skin and canopy, `skinSheen()`; 0 = none, only 5 and 19 have it), `sea`/`waves` for the lake (waves: the fourth number is the mirror).
- Tests: `base_view.sh` (8 views), `sheen.sh` (reflections), `speed.sh` (frame times). Crashing into things: `PS2X_FLIGHT_TEST_SPEED=200 crash.sh ...`, without the speed the plane blows up when it is put down.
- **How a building meets the ground (24 Dec 2026).** The user saw the first buildings float, and he was right. The base's ground is layers: land 17.65, grass 18.00 (see-through, with holes: one sees the land), taxiways and apron 18.25, runways 18.50. `models/floor_heights.py <log of PS2X_FLOOR_LOG=2>` measures them; `ground(x, z)` in airbase.py gives the height, `rooted(k)` draws everything that stands on the ground 0.8 m down into it. Measure the ground before placing anything new.
  - Rejected by the user as cheap and "bubbly": lumpy sand mounds as geometry, cloud-shaped concrete edges, dust masks made of soft noise. Not again. What works is built: a straight kerb (`footing()` in buildings.py), a yard of whole 5 m slabs square to the building with some of the outer ones gone (`around()` in floors.py), photographed concrete on it (`floorDust`), and as dirt the game's own ground colour, so that the edge matches by itself.
  - Look line `earth = r g b amount` (missions 5, 19): the colour of the land's dust on walls. Floor file LSF4: r sun shadow, g contact, joints and tone of the slabs, b dirt, a = 1 - yard. The yard goes off with the switch for the new buildings.
  - Baked shade: masts and rails cast none (a smudge metres wide on one corner), corners behind the kerb take the shade of the wall above.
  - Tests: `foot_view.sh`, `close.sh` (at full size: small pictures hide these faults).
  - The grass is drawn see-through, so it was left out of the floor's shadow and dirt until it was let in by its texture (`m_sheetTbp`, gs_hw_renderer.inl); the open land gets the dirt by its place on the map (`floorPlace`, light[3] = 3).
  - A plate under a ledge or behind a kerb needs corners of its own close to that edge (the slopes and the back wall in airbase.py), or the dark there runs metres wide as a triangle. A closing wall is a grid, never a fan from one corner. A floor slab must not end in the same plane as a wall.
  - Shades of own buildings are baked with 96 samples; 16 left blotches.
  - If the whole game suddenly looks like the PS2 one: a shader did not compile; look for "compile failed" in the log (once: a name used twice).
  - `crash.sh` takes the game's axes: x = map x - 10496, z = 10496 - map z (offices from the north: `crash.sh crT 5 -240,758 50 24`). With map numbers the jet only meets a hill.
  - To bring this to another base: measure its layers, make its apron map, set `earth` in the looks file, then build with `footing()` and `rooted()`.
- Reflections (look line `gloss`, only missions 5 and 19 so far): `skyMirror()` in gs_hw_clouds.inl = what a mirror sees: the sky with the clouds that really hang there, and the land. Used by the planes' paint (dull), canopy (clear), windows and metal of our buildings, and the water. In missions without `gloss` planes and water stay as they were.
- The F-14's canopy is drawn with a fixed blend (alpha 64h, FIX 5Ah, tfx 2), not by the picture's alpha: `pane`. Only the F-14's picture has see-through parts; other planes have painted canopies.
- The models have flat faces and send no directions: `roundCorners()` averages the faces that meet in a corner, each weighted by its size in the picture, so nothing jumps when one turns away. Without it the nose mirrored in twelve flat stripes.
- Paint must keep its colour (user, 24 Dec 2026: "with sunlight on the jet turns grayer"): what paint mirrors is multiplied into it; laid over it like a veil (first version, 14 to 50 %) a black tail turned violet-grey. Only at flat angles a little sky lies on top. `light_ab.sh <mission> [height]` takes the plane with each part of our light switched off alone (reflections, tint, bent whites); after `set groundLight` wait 14 steps, it acts late. Missions 1 and 8 need `SEC=100`.
- Tests: `skin.sh <open game>` + `skins.py <run>`. `game.sh start` now refuses a name that is still open (a forgotten second game kept the program file locked and the build failed; the test then showed the OLD version: look for "built").
- A box in `gone<mission>.txt` also names the textures of the old building: only those are left out. Without that the player's jet, missiles and smoke vanished inside the box. `PS2X_GONE_LOG=1` lists what is left out; `tests/over.sh` = the jet in and over each building, it must be whole. Look at the pictures blink.py flags, do not explain them away.

## Plane light (the F-14 in missions 5 and 19, on trial, 24 Dec 2026)
- **All numbers:** `textures/remaster/looks/plane.txt`, read again within a second when saved. `planeFinish = 0` puts the earlier light back.
- **Maps (user's clean gray set, `F14_textures/clean_3d_gray`):** `python -I textures/f14_skin.py gray` makes `world/plane_f14d_h_gray.png` (picture, with the
  game's see-through marks) and `surface/plane_f14d_h.png` (R, G normal x, y; B roughness; A metallic; linear). Neither is in git: run it again
  after changing the maps. `pbr` (the set before), `yours` and `before` put the older pictures back. The first map, guessed from the picture (make_surface.py), is gone (git has it).
- **Normal map:** OpenGL, +Y up (checked: its slopes only fit together that way). Our v runs down the picture, so the shader turns the second
  tangent round. The model has no tangents: they come from `ddx`/`ddy`, over the smooth normals of roundCorners().
- **Blocks moved in the game's copy** (`fitted()` in f14_skin.py): metal of the nozzles lay on the white paint before them too; the glass was on the
  dull black paint, while the canopy's real place in the picture is 2500..2930, 442..640 (of 4096 x 2048).
- **Colour:** the picture is turned from sRGB to light in the shader; planePaint = 1 1 leaves it as painted. The maps are linear.
- **Knobs:** normalStrength, roughnessScale, metallicScale, envReflectionStrength, rimStrength in plane.txt; also under a mission.
- **Shader:** `planeLight()` in `gs_hw_renderer.inl`: light from sky and ground, low sun, golden edge, mirrored sky, canopy glass, soft bend of highlights.
- **Another plane:** needs its own maps. **Another mission:** needs its own `[mission N]` part.
- **Limits:** no shadow of the plane on itself; the canopy is known by the way the game blends it, there is
  no mask; far planes, other planes and missiles keep the earlier light; the bend of highlights is on the plane only, as the finishing pass
  (bloom, contrast) also covers the HUD.
- **Teal patch on a wing (fixed):** a piece whose light was just 80h in red was taken for "not lit by the game" and lost the sun's colour for
  a moment. All three colours are looked at now. Such pieces are found with `PS2X_PRIM_LOG` and a point-in-triangle search.
- **Tests:** `target.sh <open game>` takes five views, t0 is the target picture's. Light on and off in one flight: same speed (16.7-16.8 ms).
## The whole air base of missions 5 and 19 (Living Skies v3, 24 Dec 2026)
- **Files (living_skies/worlds):** `airbase.py` shelters, tower, offices; `airbase2.py` four halls, five workshops, headquarters (three shapes), two small offices, radar;
  `airbase3.py` fuel farm, white tanks, repair canopy, two stores, power, water tower, floodlights, wall with a gate, wind socks, vehicles. Build: `bash wild.sh 5 5,19 .62,.34,.71`.
- **The builder remembers** finished own_ shapes (`tests/runs/world5/baked`): only what changed is baked again. `w.kind(..., turn=)`: an own_ thing may now stand at an angle, the sun baked into it is turned too;
  its slabs lie square to it. `own_bare_...`: gets no slabs round it (the wall).
- **What the game had there:** `models/base_list.py` lists its old buildings with places, sizes and textures. The game's own invisible walls of the old buildings are still solid; ours stand in the same places.
- **Ground heights:** `ground(x, z)`: runways 18.50, paving 18.25, grass 18.00, bare land 17.65. Where the grass ends: `sheet05.npy`. The game's land and grass are drawn a little farther away than they are,
  so what is buried in them SHOWS (pads looked 80 cm thick): `rooted(k, deep)` with .02 on bare land, .2 on grass, .8 on paving.
- **Paving:** `paving()` in gs_hw_renderer.inl turns the console's pale concrete (texture 8896: apron and taxiways, 8832: runways) into old asphalt, paint worn, sand or snow blown over it in patches.
  Only where our own base stands. Tone: `tar`; how much sand: `blown`.
- **Cracks, repairs, oil, tyre marks:** `worn()` in models/floors.py, drawn into the floor picture (green), so nothing lies on the ground and nothing can flicker. Ways of the tyres: `ways`. Cells are .35 m; the picture is 98 MB a mission.
- **Enemies on the base:** none on the ground in 5; in 19 tanks at (9704,8962) (10444,9142) (10120,9934) (10444,8942) (10212,9442) and the walker on the taxiway. Nothing of ours within 75 m of the tanks. Places come from
  `PS2X_RAM_DUMP=<file>` and `models/objects.py` (map x = x + 10496, map z = 10496 - z).
- **Tests:** `rest_view.sh`, `near_view.sh`, `ground_view.sh`, `life_view.sh` (open game, sheet); `LOOK=-25,180 bash attack.sh ...` looks back as R3 does; `CAP=80 PS2X_FLIGHT_TEST_SPEED=200 bash crash.sh ...`.
  In LOOK yaw 0 = toward smaller z, 90 = greater x. Close every test game: two or three at once fill the graphics card (10 GB) and the picture stands still, which looks like a bug.
- **Checked:** flicker (Y, nose up, rolling, firing, looking back) in 5 and 19; first pictures after F10; cockpit; replay with its map in 5; crash into a hall and a workshop; missions 1 and 2 after F10; speed (p50 16.7-17.1 ms, none over 50).
## The picture before the HUD (missions 5 and 19, 24 Dec 2026)
- **Numbers:** `textures/remaster/looks/picture.txt` (glow, threshold, film curve, exposure, white, black), read again when saved; `pictureOn = 1` under a mission switches it on there. The menu's Bloom and Contrast still work.
- **What:** glow, black level, contrast and a half-strength ACES curve are laid on the 3D view before the first HUD piece: `beforeHud()`, `finishPicture()` in gs_hw_renderer.inl, shader gs_hw_finish.inl.
  ps2_present.inl then leaves bloom and contrast out: the mark `finished` travels with each picture (target -> read slot -> window), so never twice.
- **Where the HUD begins:** the first thing at the nearest depth (>= FFFFF0h) in the big picture that is not the plain sheet over the whole view (that one fades the picture; the cockpit comes after it, still 3D).
  No HUD in a picture (crash, outside views, parts of the replay): the same look is laid on at the end. Menus, loading, the replay's map, other missions, a shader that fails: the old way.
- **Check:** `PS2X_HUD_LOG=1` prints before what it was done and "3D after the split" if anything solid came later (none seen: start, flight, cockpit, firing, crash, replay, pause, F10, no MSAA).
- **Still 8 bits:** highlights the game cut off do not come back. The HUD is added to what is behind it, so its numbers still turn white before a bright sky.
- **When comparing:** wait 20 steps after a `look` line, three are too few (old and new were taken for each other). Snow in 19 comes in gusts: it had not vanished.

## Fix: the small target picture flashed for one picture (24 Dec 2026)
- **Seen:** its sky turned pale for a single picture, mostly with the computer busy (two games at once), in mission 5.
- **Cause:** the game builds that camera's matrix in steps (0x128BC0) and the runtime can pause a function at any call. We read the matrix when our hook got control back, sometimes half built and upside down.
- **Fix:** `hookEyeMatrixResumed` (ps2_arcade_flight.inl) also stands at the function's resume addresses and takes the camera when it has really returned (`ctx->pc` is the return address).
- **Rule for every hook that reads what a game function made:** check `ctx->pc == ra` after the call; if not, it is only paused, and goes on later at a resume address, past the hook.
- **Check:** `PS2X_WINDOW_LOG=1` prints the small picture's camera and each pause; run two games at once, or it hardly happens.

## Light, picture and reflections in all 20 missions (Living Skies v5, 24 Dec 2026)
- **What:** the plane light, the finished picture before the HUD and the canopy/metal reflections of missions 5 and 19 now run in every mission. No new objects. The values of 5 and 19 are untouched.
- **Where:** `looks/plane.txt` and `looks/picture.txt`, one `[mission N]` part each; `gloss` in `looks/missionNN.txt` (mission 2 has a small file now, only so that the shared files are read there).
- **How a mission gets its values:** `living_skies/looks/plane_looks.py` makes the light from the mission's own sky, sun and land colours and its kind (clear, hazy, low, cloud, storm, night, ember). It only prints; paste by hand,
  or change single numbers with `living_skies/looks/set_look.py plane 4 planeFinish="1    0.62"`. Hand-set exposures live only in the two .txt files.
- **Planes without own maps** (all but the F-14) and missiles: even paint; dullness = third number of `planeShape`. **Giant enemies:** the fourth. 0 = the earlier light.
- **`mirrorLand`** (r g b on): what mirrors see below the horizon. Without it the colour of `stone` is used, desert brown by default: black tails turned brown over the sea.
- **Red and orange skies** (4, 10, 14, 16): strong glow washed the red out of the sky. They have pictureBloom .15, threshold .60, curve .35. Nights: curve .1-.35, black .001-.004, exposure 1.12-1.35, or they get too dark.
- **Giants stand in:** 7 land carrier (6538,13843), 10 walking tank (10980,9250), 15 huge helicopter (10245,225 up 550), 18 air carrier (10240,859 up 4000), 19 walking tank (10235,8235), 20 Leviathan (6240,6240). `tests/giants.py <ram.bin>`, pictures `tests/giants.sh`.
- **Tests:** `tone_all.sh` + `tone_all.py` + `tone_sheet.py` (before/now); other jets `PS2X_TEST_PLANES=3,4` (F-16C), 15,16 (F-22), 33,34 (Su-27), 39,40 (S-37), 9,10 (F/A-18). `PS2X_TEST_SLOT=1:<number>` flies the real plane with its own physics (hex: 0 F-14, 1 F-16C, 2 F-16S, 3 F/A-18, 4 F-15, 5 F-22, 6 F-25, 7 YF-23, 8 EF2000, 9 JAS39, a MiG-29, b Su-27, d S-37; c Su-35 has no file on the disc).
- **Checked:** all 20 before/now; flicker pass (looking back, rolling, nose up, firing) in 1-4, 6-18, 20; HUD split in all of these but 7 and 10; five other jets; six giants; cockpit; F10; crash in 4; speed (p50 16.7-17.2 ms).
- **Not flicker:** 7 has lightning (jumps up, fades slowly, also with the old light). In 6 and 18 the test jet flies through a hill: black shape = its shadow. Faint shapes in the cockpit glass are the game's own.
- **Not checked:** the replay after a won mission in the new missions; the hugehel1/2 close up; a missile close up.

## The user's upscaled planes (24 Dec 2026)
- In the game since 26 Dec 2026: all 51 pictures (planes near, far and enemy, missiles, cockpit, giants), see the last chapter.
- **New ones come in:** copy to `PLANE_textures/upscaled/<folder>/`, `check_upscaled.py <folder> sheet.jpg` (run with -I, PYLIBS = numpy's folder; layout same > .9 at (0, 0)), then `python -I textures/plane_set.py yours [names]`; back: `before`.
- Glass (`pane`) of every plane with maps gets the F-14's finish, whatever the maps say. Pictures: `tests/jets.sh f16:3,4 ...`.
- A map is read when its plane is first seen.

## Fixes: opening film without our look, lines behind the afterburner (24 Dec 2026)
- **Opening film** (carrier starts: missions 1, 11, 20; 17 has none): it uses the flight's own camera and world, but no plane is steered yet, so `hookPlnCtl` never took the camera and everything of ours stayed off.
  Now `hookSetDisplayList` takes it at each picture (`flightCamera`, `s_film` in ps2_arcade_flight.inl), once the game's `CameraCtl` (0x1B54A0) has run twice, so the last flight's camera cannot slip in. "Mission failed, continue?" stays off (`s_film = -1`).
- **Lines behind the afterburner:** the flame is 12 squares, each one quarter of a 64x64 picture. The edge is snapped to whole PS2 pixels, and with HD pictures the clamp let it read up to a texel of the neighbour. World sprites now stay inside their own part, by the mip level used (`within`, GS_PRIM_SPRITE in gs_hw_renderer.inl). The HUD's are as before.
- **Tests:** `PS2X_FILM_LOG=1` (camera at every picture), `run.sh op1 1 - 45` without a flight test for the film, `PS2X_PRIM_LOG=1500` (what a thing is drawn with), `fade.py`.

## Fix: stars through the clouds and the moon (missions 8, 13, 20; 24 Dec 2026)
- **Clouds:** far clouds fade into the haze by turning see-through (`seen = lerp(1, seen, fade)` in psMarch), so stars and northern lights showed through. Where the look has stars (`night` x > 0) they now take the sky's colour and stay as thick as they are. Day missions are as before.
- **Moon** (missions 8 and 20): the game adds it to the picture after our clouds: texture 3aa0 the disc, 3a90 its halo. The disc now covers what is behind it (`gSky.x` = -1, kBlendPre), and clouds pass in front of both (-2 = halo). `blendKey` is made before that, so it has to be set again with `blendMode`.
- A dark bite in the moon is a cloud in front of it, not a hole.
- **See it:** mission 8 HOVER=0,1500,0 LOOK=40,240; mission 20 LOOK=30,240; clouds LOOK=40,120.

## Fix: the jet too blue in blue missions (25 Dec 2026)
- **Cause:** in `looks/plane.txt` the light from sky, sea and horizon was about twice as blue as red, and the skin mirrored the blue sky and sea on top.
- **Now:** in missions 1, 2, 3, 6, 8, 9, 11, 13, 17 and 20 those lights are nearer to grey at the same brightness, warm sunlight untouched. New number `mirrorColour` (plane.txt, for all or under a mission): how much of the colour of sky and sea the paint mirrors; 1 = all, 0 = only light and dark. The canopy keeps more of it.
- The user looked at it and called the slightly yellow, slightly hazy one perfect: keep a grey jet neutral to warm, not blue.
- **Test:** `tests/blue.sh <game> <older plane.txt> <mission>...`, then `python blue.py measure <game> <mission>...`: before and after side by side. Its number is only good where the background stays out of it: look at the sheet too.

## White vapour in the high-G turn (all missions, arcade mode, 25 Dec 2026)
- Mist over the wings and beside the cockpit while L1 + R1 pull. A small volume of its own (`gs_hw_vapour.inl`, `ps2_vapour.inl`), in the light of the mission's clouds, so a new look of the clouds changes it too. All details: PROGRESS.md, "White vapour over the wings".
- **Lessons for anything else fastened to a plane:** draw it after the planes, just before the HUD (its first flat textured picture; in 5 and 19 a full-screen haze at the nearest depth comes earlier). Planes stand at 0.98 of their distance, 0.9 in 5, 19, 7, 16. At night planes are lit more than the clouds: white things need a least brightness, or they look like brown smoke. Look first at what the game draws itself (the wing tip lines).
- **Test:** `tests/vapour.sh <name> <mission> turn`.

## Canopy and clouds
- The canopy leaves no depth, so anything of ours laid by depth covers it where the sky is behind it. Glass close by is therefore drawn after the clouds (`drawPanes`). Test: `tests/glass.sh`.

## The land's shape
- The game swaps far land for a rougher shape; that is switched off (`fineLand`), so the land in sight always has the heights our things stand on. Test: `tests/landshape.sh`.

## Living Skies v6: fires, smoke, lamps, planes, speed (26 and 27 Dec 2026)
All of it runs in every mission that has the thing. Causes and measurements: PROGRESS.md, same dates.

| Part | Now | Where | Test |
|---|---|---|---|
| Flames | one tall simulated fire with a soft edge and a glow; chimneys 1.8 times as big | `sw21fire.png`, `stepFires` | `burn.sh`, `steam8.sh` |
| Smoke over burning targets | dark column, orange from below, lit by the scene (dark at night), faded by the game's fog | `ps2_dogfight.inl`: `hookBlend`, `putSmokes` | `burn.sh`, `smokecloud.sh` |
| Smoke's own picture | from 3x up smoke is drawn at about twice the game's own size, without MSAA, and laid over once | `gs_hw_smoke.inl` | `cityfps.sh`, `firefps.sh` |
| Damaged, not destroyed targets | small flames and thin smoke on them (the guns of the fortress in 20) | `hookFires` | `cannons.sh` |
| Steam and sparks (8, 15) | plumes over vents and chimneys; round sparks that cool | `hookSteam`, `hookVents`, `hookSprites` | `steam15.sh`, `sparks.sh` |
| Lamps on towers, the fortress, giants | small bright lamp with a glow, dimmed by the haze | `lamp` in `Draw`, `drawGiantLamps` | `lamps20.sh`, `walker.sh` |
| Burning city of 10 | fires of different size, foot on the ground, with smoke | `stepFires` | `cityfires.sh` |
| Planes, missiles, cockpit, giants | the user's upscaled pictures; giants keep the game's own light, shaped by their maps (`giantLight`) | `textures/plane_set.py` | `jetsheet.sh`, `giantlook.sh` |
| Light on the skin | remembered in the plane's own axes, no more flicker | `steadySkin`, `steadyCorner` | `steady.sh`, `alljets.sh` |
| City of 1 | walls drawn again, wet feet and foam at the water | `make_walls.py`, `seaFoot` | `city.sh`, `city2.sh` |
| Frames round pause map, target, radar | the HUD's own line and colour | `hudFrame` | `frames.sh` |

**Rules learnt. For anything new, in any mission:**
- **60 a second at the user's settings** (2560x1440, 4x, 4x MSAA), measured alone, before saying done. The game steps once a picture: fewer pictures = slow motion and a slower plane. Checking at 2x hid 37 ms over the city of 10. 5x with 8x MSAA and 6x are at the graphics card's limit even without fires.
- **Every puff, flame and lamp needs the haze** (`gameFog`), or it hangs in an empty sky in front of a base that is gone in the haze itself.
- **Behind clouds** dozens of puffs add up to a smudge, each let through a little: `fireSeen` counts the cloud more than once.
- **At night** white things take the light of the scene; what the game lights itself (cockpit, fortress) must not get our blue on top (`night.x > 0` in psMain).
- **Depth:** what stands on the ground is drawn at 1/0.98 (`middle[3]`), except in 1, 11 and 20, where the ground has that depth itself; 0.9 in 5, 19, 7, 16 as before. Wrong = parked jets cut in half.
- **Cuts at the water** use the camera of the picture being drawn (`cutCamera`), not the newest one. Level flight does not show the mistake: test climbing and diving.
- **Past the map's edge** the land is a mirror: the camera fit mirrors its corners (`seenFrom`), or everything floats. Test: `edge.sh`.
- **A picture that is never used:** the game loads some in halves or quarters, and the list must name each. `PS2X_PICTURE_LOG=1` says NOT REMASTERED.
- **Things in rivers and in the air:** give the water's height (`river=`) and use the lowest ground under the whole thing (`low`).
- **Land without ground pictures (missions 4, 12):** the camera is fitted by the 64 m grid (`landCorner`), shade at feet by `openLand`. Check with `tests/corners.sh`: "drawn with a wrong camera" must be 0. Test with the storm wind on, not only with a still camera.
- **Rocks on slopes:** use `crag_on` and `drawn` (wild.py), the ground as the game draws it and the rock's whole foot; check with `tests/hang.py <world>` (must be 0). Rocks beside the game's own cliffs wear the cliff's own picture (`canyon()` in pack_materials.py), or they look like black paper in dim light.
- **Widescreen HUD:** a picture cut to a box goes where the box goes, not where its own middle is.
- After `make_objects.py` run `plane_set.py yours` again; after new F-22 or YF-23 pictures also `clean_fins.py`.
- The user finds things best by flying: pictures in `Screenshots/`, `Find_Flicker.bat` with F8, `freeze_log.txt` after a freeze.

**The user's opinion:** "I think we made a masterpiece" (26 Dec 2026, next to the original in an emulator). Keep these looks as the reference.

**Still open:** planes parked on the ground (`skins.bin`) wear the earlier pictures; the replay after the giant of 19 is destroyed and burning ships at close range not seen.
