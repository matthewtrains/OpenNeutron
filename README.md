# OpenNeutron

Plays the Jimmy Neutron GameCube games as native Windows programs. The game's own machine code is translated to C and
compiled for the PC (static recompilation); no emulator is involved.

You need your own disc image. This repository holds no game files and no code made from them: the launcher makes the PC
version on your computer, from your disc. The logos and artwork it shows also come from your disc.

| Game | Disc | State |
| --- | --- | --- |
| Jimmy Neutron: Boy Genius | GJNE78 (USA) | In progress: movies, menus, Jimmy's lab and the demo level run |
| Jimmy Neutron: Attack of the Twonkies | GJYE78 (USA) | Planned |

## Use

Needed: Windows 10 or 11 (64-bit), a processor with AVX2, a graphics card with Direct3D 12, and Visual Studio 2022
(the free Community edition is enough) with "Desktop development with C++" and "C++ Clang tools for Windows".

1. Install OpenNeutron with the setup program of a release, or unpack its portable zip. From a copy of this repository,
   run `scripts\build-launcher.ps1` instead; Git is then needed too.
2. Start OpenNeutron, choose your disc image (ISO, RVZ, GCM, CISO or WBFS) and press Build. It takes several minutes, once.
3. Press Play.

Xbox (XInput) and PlayStation (DualShock 4, DualSense) controllers work, as does the keyboard; the keys are listed under Settings.
Discs, built games, saves and settings are in `%USERPROFILE%\OpenNeutron` (about 2.5 GB for a game).

Settings > Textures > Upscaled makes sharper textures from your own disc and switches them on; Original switches them off.
It downloads the free upscaler Real-ESRGAN (43 MB) the first time, needs a graphics card with Vulkan, and takes a few minutes.

See [known limitations](docs/LIMITATIONS.md).

## Layout

| Path | Contents |
| --- | --- |
| `launcher/` | The launcher and its list of games |
| `src/cpu_host.c`, `recomp_cpu.h` | Runs the recompiled code; fast arithmetic and memory access |
| `src/hw.c`, `exi.c`, `disc.c`, `dsp.c` | The console hardware that the game's own system code talks to |
| `src/gx*.c`, `gx_d3d12.cpp` | Graphics: command parsing, geometry, Direct3D 12 |
| `src/gx_texture.c`, `extract.c` | Textures: decoding, sharper replacements, reading them all from the disc |
| `launcher/Textures.cs` | Makes the upscaled textures |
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
[Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) (BSD) enlarges textures; it is downloaded only if you choose that.

This project is GPL-3.0, see `LICENSE`. A built game contains code translated from your disc, so do not share it.

Not affiliated with Nickelodeon, THQ, BigSky Interactive or Nintendo.
