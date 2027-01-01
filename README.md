# OpenNeutron: Jimmy Neutron PC ports

OpenNeutron turns the Jimmy Neutron GameCube games into native PC games for Windows: *Jimmy Neutron: Boy Genius* and
*Jimmy Neutron: Attack of the Twonkies*, in widescreen 4K, at 120 frames per second, with upscaled textures and modern
controllers. The game's own machine code is translated to C and compiled for the PC (static recompilation); no emulator is
involved.

You need your own disc image. This repository holds no game files and no code made from them: the launcher makes the PC
version on your computer, from your disc. The logos and artwork it shows also come from your disc.

| Game | Disc | State |
| --- | --- | --- |
| Jimmy Neutron: Boy Genius | GJNE78 (USA) | In progress: movies, menus, Jimmy's lab and the demo level run |
| Jimmy Neutron: Attack of the Twonkies | GJYE78 (USA) | In progress: movies, menus and all levels start and run |

## Use

Needed: Windows 10 or 11 (64-bit), a processor with AVX2, a graphics card with Direct3D 12, and Visual Studio 2022 or 2026
(the free Community edition is enough) with "Desktop development with C++" and "C++ Clang tools for Windows".

1. Install OpenNeutron with the setup program of a release, or unpack its portable zip. From a copy of this repository,
   run `scripts\build-launcher.ps1` instead; Git is then needed too.
2. Start OpenNeutron, choose your disc image (ISO, RVZ, GCM, CISO or WBFS) and press Build. It takes several minutes, once.
3. Press Play.

Xbox (XInput) and PlayStation (DualShock 4, DualSense) controllers work, as do keyboard and mouse. The buttons shown in the
game follow what you play with.

| Keyboard and mouse | GameCube |
| --- | --- |
| W A S D | Stick |
| Mouse, or I J K L | C stick (camera) |
| Space / F or left click | A / B |
| Shift / Tab / R | L / R / Z |
| Arrow keys / Enter or Esc | D-pad / Start |

X and Y differ per game; Settings lists every key.

Discs, built games, saves and settings are in `%USERPROFILE%\OpenNeutron` (about 2.5 GB for a game).

Settings > Textures > Upscaled makes sharper textures from your own disc and switches them on; Original switches them off.
Settings > Movies > Upscaled to 4K does the same for the movies. It takes an hour or so per game, once.
It downloads the free upscaler Real-ESRGAN (43 MB) the first time, needs a graphics card with Vulkan, and takes a few minutes.
Settings > Frame rate draws 120 or 240 pictures a second on displays that fast; the game keeps its normal speed.
Settings > Shape picks 16:9, which shows more to the sides, or the original 4:3. At 4K, 16:9 is drawn at the full 3840 x 2160.
Settings > Movement eases the characters from pose to pose, where the games move them in straight lines.
Settings > Tutorials > Off skips the lessons about the controls in Attack of the Twonkies.
All of these can be changed during play too: press F1, or the View / Create button of a controller. The camera can be
inverted there, left and right as well as up and down.
Settings > Jimmy swaps in the more detailed Jimmy from Attack of the Twonkies, once you have added that disc too.
Settings > View outside shows the real 3D neighborhood from that game through the windows of Jimmy's house. Enhanced adds
sunlight and shadows, blades of grass, leaves on bushes and trees, bark, asphalt, raised sidewalks, and depth in siding, windows,
doors and fences. Bricks, roof tiles, siding, sidewalks, gravel and stepping stones are raised with tessellation; real clouds drift by
and cast shadows, wind moves the trees and grass, and a few birds circle above. Its colors and layout are the original's. F2 switches it on and off during play, to compare.

See [known limitations](docs/LIMITATIONS.md).

## Layout

| Path | Contents |
| --- | --- |
| `launcher/` | The launcher and its list of games |
| `src/cpu_host.c`, `recomp_cpu.h` | Runs the recompiled code; fast arithmetic and memory access |
| `src/hw.c`, `exi.c`, `disc.c`, `dsp.c` | The console hardware that the game's own system code talks to |
| `src/gx*.c`, `gx_d3d12.cpp` | Graphics: command parsing, geometry, Direct3D 12 |
| `src/boot.cpp` | The boot animation, as in OpenToon: covers the window until the game shows a picture |
| `src/menu.cpp` | The settings during play |
| `src/hints.c` | Skips the lessons about the controls |
| `src/movie.cpp` | Movies: makes 4K versions with the game's own decoder, Real-ESRGAN and Windows' H.264 encoder, and plays them |
| `src/gx_texture.c`, `extract.c` | Textures: decoding, sharper replacements, reading them all from the disc |
| `src/gx_thread.c`, `gx_scan.c` | Drawing on a thread of its own, and what the game must be told at once |
| `src/motion.c` | Smoother body movement |
| `src/buttons.c` | Button pictures for keyboard, Xbox and PlayStation |
| `src/gx_smooth.c` | Extra pictures between the game's own, for 120 and 240 fps |
| `src/jimmy.c` | Moving mouths, and the newer Jimmy, posed with the original's bones |
| `src/outside.c` | The neighborhood outside the windows of Jimmy's house, read from the Attack of the Twonkies disc, and what the enhanced look adds |
| `src/outside_shader.h` | The enhanced look: light, shadows and surfaces |
| `src/room_shader.h` | Soft shadows in the rooms |
| `src/speech.c` | Which character is talking and how loudly |
| `launcher/Textures.cs`, `Movies.cs` | Make the upscaled textures and movies |
| `src/ax.c`, `audio.c` | Sound mixing and output |
| `src/input.c`, `hidpad.c` | Keyboard and controllers |
| `games/<game>/game.h` | What is specific to one game |
| `patches/` | Changes to DolRecomp |
| `scripts/build.ps1` | Disc to finished game, used by the launcher |
| `scripts/test.ps1` | Tests that need no game |
| `scripts/release.ps1`, `installer/`, `.github/` | GitHub builds the setup program and the portable zip; a tag like `v0.1.0` makes a release |

## Built on

[DolRecomp](https://github.com/ExpansionPak/DolRecomp) (GPL-3.0) translates the game's program. One change is applied to it:
`patches/dolrecomp-cache-ops.patch` lets cache maintenance instructions, which do nothing on a PC, continue instead of
returning to the dispatcher. [nodtool](https://github.com/encounter/nod) (MIT or Apache-2.0) reads disc images.
[Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) (BSD) enlarges textures and movies; it is downloaded only if you choose that.

This project is GPL-3.0, see `LICENSE`. A built game contains code translated from your disc, so do not share it.

Not affiliated with Nickelodeon, THQ, BigSky Interactive or Nintendo.
