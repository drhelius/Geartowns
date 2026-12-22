# Geartowns

[![GitHub Workflow Status](https://img.shields.io/github/actions/workflow/status/drhelius/Geartowns/geartowns.yml)](https://github.com/drhelius/Geartowns/actions/workflows/geartowns.yml)
[![GitHub Releases)](https://img.shields.io/github/v/tag/drhelius/Geartowns?label=version)](https://github.com/drhelius/Geartowns/releases)
[![commits)](https://img.shields.io/github/commit-activity/t/drhelius/Geartowns)](https://github.com/drhelius/Geartowns/commits/main)
[![GitHub contributors](https://img.shields.io/github/contributors/drhelius/Geartowns)](https://github.com/drhelius/Geartowns/graphs/contributors)
[![GitHub Sponsors](https://img.shields.io/github/sponsors/drhelius)](https://github.com/sponsors/drhelius)
[![License](https://img.shields.io/github/license/drhelius/Geartowns)](https://github.com/drhelius/Geartowns/blob/main/LICENSE)
[![Twitter Follow](https://img.shields.io/twitter/follow/drhelius)](https://x.com/drhelius)

Geartowns is a very accurate, cross-platform Fujitsu FM Towns emulator written in C++ that runs on Windows, macOS, Linux, BSD and RetroArch, with an embedded MCP server for AI debugging and development.

This is an open source project with its ongoing development made possible thanks to the support by these awesome [backers](backers.md). If you find it useful, please consider [sponsoring](https://github.com/sponsors/drhelius).

Don't hesitate to report bugs or ask for new features by [opening an issue](https://github.com/drhelius/Geartowns/issues).

<img src="https://github.com/user-attachments/assets/f785ec53-4d6b-4135-890b-4c9abbd8e61d" />

## Downloads

<table>
  <thead>
    <tr>
      <th>Platform</th>
      <th>Architecture</th>
      <th>Download Link</th>
    </tr>
  </thead>
  <tbody>
    <tr>
      <td rowspan="2"><strong>Windows</strong></td>
      <td>Desktop x64</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.15/Geartowns-1.0.15-desktop-windows-x64.zip">Geartowns-1.0.15-desktop-windows-x64.zip</a></td>
    </tr>
    <tr>
      <td>Desktop ARM64</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.15/Geartowns-1.0.15-desktop-windows-arm64.zip">Geartowns-1.0.15-desktop-windows-arm64.zip</a></td>
    </tr>
    <tr>
      <td rowspan="3"><strong>macOS</strong></td>
      <td>Homebrew</td>
      <td><code>brew install --cask drhelius/geardome/geartowns</code></td>
    </tr>
    <tr>
      <td>Desktop Apple Silicon</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.15/Geartowns-1.0.15-desktop-macos-arm64.zip">Geartowns-1.0.15-desktop-macos-arm64.zip</a></td>
    </tr>
    <tr>
      <td>Desktop Intel</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.15/Geartowns-1.0.15-desktop-macos-intel.zip">Geartowns-1.0.15-desktop-macos-intel.zip</a></td>
    </tr>
    <tr>
      <td rowspan="6"><strong>Linux</strong></td>
      <td>Ubuntu PPA</td>
      <td><a href="https://github.com/drhelius/ppa-geardome">drhelius/ppa-geardome</a></td>
    </tr>
    <tr>
      <td>Fedora RPM</td>
      <td><a href="https://github.com/drhelius/rpm-geardome">drhelius/rpm-geardome</a></td>
    </tr>
    <tr>
      <td>Desktop Ubuntu 26.04 x64</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.15/Geartowns-1.0.15-desktop-ubuntu26.04-x64.zip">Geartowns-1.0.15-desktop-ubuntu26.04-x64.zip</a></td>
    </tr>
    <tr>
      <td>Desktop Ubuntu 26.04 ARM64</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.15/Geartowns-1.0.15-desktop-ubuntu26.04-arm64.zip">Geartowns-1.0.15-desktop-ubuntu26.04-arm64.zip</a></td>
    </tr>
    <tr>
      <td>Desktop Ubuntu 24.04 x64</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.15/Geartowns-1.0.15-desktop-ubuntu24.04-x64.zip">Geartowns-1.0.15-desktop-ubuntu24.04-x64.zip</a></td>
    </tr>
    <tr>
      <td>Desktop Ubuntu 24.04 ARM64</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.15/Geartowns-1.0.15-desktop-ubuntu24.04-arm64.zip">Geartowns-1.0.15-desktop-ubuntu24.04-arm64.zip</a></td>
    </tr>
    <tr>
      <td><strong>MCPB</strong></td>
      <td>All platforms</td>
      <td><a href="MCP_README.md">MCP Readme</a></td>
    </tr>
    <tr>
      <td><strong>RetroArch</strong></td>
      <td>All platforms</td>
      <td><a href="https://github.com/drhelius/Geartowns/wiki/Libretro-Core">Libretro core documentation</a></td>
    </tr>
    <tr>
      <td><strong>Dev Builds</strong></td>
      <td>All platforms</td>
      <td><a href="https://github.com/drhelius/Geartowns/actions/workflows/geartowns.yml">GitHub Actions</a></td>
    </tr>
  </tbody>
</table>

**Notes:**
- **Windows**: May need [Visual C++ Redistributable](https://go.microsoft.com/fwlink/?LinkId=746572) and [OpenGL Compatibility Pack](https://apps.microsoft.com/detail/9nqpsl29bfff)
- **Homebrew**: If Homebrew asks you to trust the third-party tap, run `brew trust --tap drhelius/geardome`
- **Linux**: May need `libsdl3`

## Features

- Very accurate 386, 486 and Pentium core that passes [test386](https://github.com/barotto/test386.asm) and [SingleStepTests/80386](https://github.com/singlesteptests/80386).
- FM Towns (Model 1/2), 1F/2F, 10F/20F, FM Towns II CX, UX, UG, HG, HR, UR, ME, MA, MX, MF/Fresh, EA, Fresh E, HC and Fresh FS, and FM Towns Marty emulation.
- CD-ROM drive emulation with `cue/bin`, `iso` and `chd` images, `m3u` disc playlists and disc swapping, with optional compressed images (`zip`).
- Physical CD-ROM discs on Windows, macOS and Linux.
- Floppy disk emulation with two drives supporting `d77`, `d88`, `hdm`, `xdf`, `img` and HxC `mfm` images, `m3u` playlists, write protection, optional persistence of disk changes and disks made from host files and folders.
- SCSI hard disks on IDs 0-6 with raw and `chd` images, blank disk creation and Towns OS installation.
- IC memory card slot with raw card images, the JEIDA 4 banked windows, blank card creation and booting from the card.
- Save states with 5 slots and rewind support.
- Run-ahead support to reduce input latency.
- In-game keyboard mapper to bind host keys to the FM Towns keyboard per game.
- [Virtual keyboard](https://github.com/drhelius/Geartowns/wiki/Keyboard#virtual-keyboard) with gamepad, mouse and touchscreen support, adjustable position and transparency.
- Video recording to AVI and screenshots.
- VGM recorder for the YM3438 and RF5C68 sound chips.
- FMT-402 MIDI card with built-in MT-32 and General MIDI synths, or any MIDI port on the computer.
- Internal database for automatic media detection and hardware selection if `Auto` options are selected.
- Supported platforms (standalone): Windows, Linux, BSD and macOS.
- Supported platforms (libretro): Windows, Linux, macOS, Raspberry Pi, Android, iOS, tvOS, webOS, PlayStation 3, Nintendo GameCube, Nintendo WiiU, Nintendo Switch, Nintendo Switch 2, Emscripten, Classic Mini systems (NES, SNES, C64, ...), OpenDingux, RetroFW and QNX.
- Full debugger:
  - Just-in-time disassembler, code navigation, call stack, debug symbols and automatic labels.
  - Execute, data, I/O and interrupt breakpoints.
  - Memory editor, trace logger and profiler.
  - i386 registers, descriptor tables and paging inspectors.
  - Viewers for CRTC, palettes, framebuffers, sprites, YM3438, RF5C68, CD-ROM, floppy controller and disks, SCSI controller and disks, interrupts, timers, DMA, RTC, keyboard and game ports.
- MCP server for AI-assisted debugging with Claude Code, Codex and similar, exposing tools for execution control, memory inspection, hardware status, rewind and more.
- Windows, Linux and macOS *Portable Mode*.
- [Programmable Shader Chain](platforms/shared/desktop/shaders/README.md).
- Media loading from the command line by adding the CD-ROM, floppy, hard disk or IC memory card image path as an argument.
- Media loading using drag & drop.
- Support for modern game controllers through [gamecontrollerdb.txt](https://github.com/mdqinc/SDL_GameControllerDB) file located in the same directory as the application binary.

## Documentation

Read the [Geartowns Wiki](https://github.com/drhelius/Geartowns/wiki) for the full documentation.

- [Quick Start](https://github.com/drhelius/Geartowns/wiki/Quick-Start)
- [Firmware](https://github.com/drhelius/Geartowns/wiki/Firmware)
- [Supported Models](https://github.com/drhelius/Geartowns/wiki/Supported-Models)
- [Game Database](https://github.com/drhelius/Geartowns/wiki/Game-Database)
- [Troubleshooting and FAQ](https://github.com/drhelius/Geartowns/wiki/Troubleshooting-and-FAQ)

## MCP Server

Geartowns includes a [Model Context Protocol](https://modelcontextprotocol.io/introduction) (MCP) server that enables AI-assisted debugging through AI agents like Claude Code, Codex and similar. The server provides tools for execution control, memory inspection, breakpoints, disassembly, hardware status, rewind and more. STDIO and HTTP transports are supported, with STDIO preferred.

For complete setup instructions and tool documentation, see [MCP_README.md](MCP_README.md).

## Agent Skills

Geartowns provides [Agent Skills](https://agentskills.io/) that teach AI assistants how to effectively use the emulator for specific tasks:

- **[geartowns-debugging](skills/geartowns-debugging/SKILL.md)** — Game debugging, code tracing, breakpoint management, hardware inspection, and reverse engineering.
- **[geartowns-romhacking](skills/geartowns-romhacking/SKILL.md)** — Cheat creation, memory searching, data modification, text translation, and game patching.

Install with `npx skills add drhelius/geartowns`. See the [skills README](skills/README.md) for details.

To install the skills together with the MCP server in Claude Code, Codex or GitHub Copilot CLI, use the [Geartowns plugin](MCP_README.md#plugin).

## Hardware Accuracy

Geartowns is being developed based on the results of the [FM Towns Hardware Tests](https://github.com/drhelius/fmtowns-tests).

<img width="400" src="https://github.com/user-attachments/assets/0e295f32-7df9-4f71-ae65-a69321159bae" />
<img width="400" src="https://github.com/user-attachments/assets/0f7ad0ac-13eb-4c86-b476-efd4e040757b" />
<img width="400" src="https://github.com/user-attachments/assets/727a61f3-7596-4867-8685-e443cbcdc17b" />
<img width="400" src="https://github.com/user-attachments/assets/092a80ad-49ca-4874-94a6-114578828182" />

## Build Instructions

### Windows

- Install Microsoft Visual Studio Community 2026 or later.
- Download the latest SDL3 VC development libraries from [SDL3 Releases](https://github.com/libsdl-org/SDL/releases) (the file named `SDL3-devel-x.y.z-VC.zip`).
- Extract the archive and rename the resulting folder (e.g. `SDL3-x.y.z`) to `SDL3`.
- Place the `SDL3` folder inside `platforms/windows/dependencies/` so that the include path is `platforms/windows/dependencies/SDL3/include/SDL3/`.
- Open the Geartowns Visual Studio solution `platforms/windows/Geartowns.sln` and build.

### macOS

- Install Xcode and run `xcode-select --install` in the terminal for the compiler to be available on the command line.
- Run these commands to generate a Mac *app* bundle:

``` shell
brew install sdl3
cd platforms/macos
make dist
```

### Linux

- Ubuntu / Debian / Raspberry Pi (Raspbian):

If you are using Ubuntu 26.04, you can install SDL3 directly. Use the following commands to build:

``` shell
sudo apt install build-essential pkg-config libsdl3-dev libgl-dev libasound2-dev
cd platforms/linux
make
```

For Ubuntu 24.04, you need to build SDL3 from source first. Use the following commands to build both SDL3 and Geartowns:

``` shell
sudo apt install build-essential cmake git curl jq pkg-config \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev \
  libxi-dev libxss-dev libxkbcommon-dev libwayland-dev libdecor-0-dev \
  libdrm-dev libgbm-dev libgl1-mesa-dev libegl1-mesa-dev libdbus-1-dev libudev-dev libxtst-dev
SDL3_TAG=$(curl -s https://api.github.com/repos/libsdl-org/SDL/releases/latest | jq -r '.tag_name')
git clone --depth 1 --branch "$SDL3_TAG" https://github.com/libsdl-org/SDL.git /tmp/SDL3
cmake -S /tmp/SDL3 -B /tmp/SDL3/build -DCMAKE_INSTALL_PREFIX=/usr -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
cmake --build /tmp/SDL3/build -j$(nproc)
sudo cmake --install /tmp/SDL3/build
cd platforms/linux
make
```

- Fedora:

``` shell
sudo dnf install @development-tools gcc-c++ SDL3-devel alsa-lib-devel
cd platforms/linux
make
```

- Arch Linux:

``` shell
sudo pacman -S base-devel sdl3 alsa-lib
cd platforms/linux
make
```

### BSD

- FreeBSD:

``` shell
su root -c "pkg install -y git gmake pkgconf sdl3"
cd platforms/bsd
USE_CLANG=1 gmake
```

- NetBSD:

``` shell
su root -c "pkgin install gmake pkgconf SDL3"
cd platforms/bsd
gmake
```

- OpenBSD

``` shell
doas pkg_add gmake sdl3
cd platforms/bsd
LDFLAGS=-L/usr/X11R6/lib/ USE_CLANG=1 gmake
```

### Libretro

- Ubuntu / Debian / Raspberry Pi (Raspbian):

``` shell
sudo apt install build-essential
cd platforms/libretro
make
```

- Fedora:

``` shell
sudo dnf install @development-tools gcc-c++
cd platforms/libretro
make
```

## Contributors

Thank you to all the people who have already contributed to Geartowns!

[![Contributors](https://contrib.rocks/image?repo=drhelius/geartowns)](https://github.com/drhelius/geartowns/graphs/contributors)

## License

Geartowns is licensed under the [GNU General Public License, version 3 or later](LICENSE).

See [Third-party software and assets](THIRD_PARTY.md) for copyright and license information.
