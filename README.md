# Geartowns

[![GitHub Workflow Status](https://img.shields.io/github/actions/workflow/status/drhelius/Geartowns/geartowns.yml)](https://github.com/drhelius/Geartowns/actions/workflows/geartowns.yml)
[![GitHub Releases)](https://img.shields.io/github/v/tag/drhelius/Geartowns?label=version)](https://github.com/drhelius/Geartowns/releases)
[![commits)](https://img.shields.io/github/commit-activity/t/drhelius/Geartowns)](https://github.com/drhelius/Geartowns/commits/main)
[![GitHub contributors](https://img.shields.io/github/contributors/drhelius/Geartowns)](https://github.com/drhelius/Geartowns/graphs/contributors)
[![GitHub Sponsors](https://img.shields.io/github/sponsors/drhelius)](https://github.com/sponsors/drhelius)
[![License](https://img.shields.io/github/license/drhelius/Geartowns)](https://github.com/drhelius/Geartowns/blob/main/LICENSE)
[![Twitter Follow](https://img.shields.io/twitter/follow/drhelius)](https://x.com/drhelius)

Geartowns is a very accurate, cross-platform Fujitsu FM Towns emulator written in C++ that runs on Windows, macOS, Linux, BSD and RetroArch, with an embedded MCP server for AI debugging and development.

Read the [Geartowns Wiki](https://github.com/drhelius/Geartowns/wiki) for the full documentation.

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
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.12/Geartowns-1.0.12-desktop-windows-x64.zip">Geartowns-1.0.12-desktop-windows-x64.zip</a></td>
    </tr>
    <tr>
      <td>Desktop ARM64</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.12/Geartowns-1.0.12-desktop-windows-arm64.zip">Geartowns-1.0.12-desktop-windows-arm64.zip</a></td>
    </tr>
    <tr>
      <td rowspan="3"><strong>macOS</strong></td>
      <td>Homebrew</td>
      <td><code>brew install --cask drhelius/geardome/geartowns</code></td>
    </tr>
    <tr>
      <td>Desktop Apple Silicon</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.12/Geartowns-1.0.12-desktop-macos-arm64.zip">Geartowns-1.0.12-desktop-macos-arm64.zip</a></td>
    </tr>
    <tr>
      <td>Desktop Intel</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.12/Geartowns-1.0.12-desktop-macos-intel.zip">Geartowns-1.0.12-desktop-macos-intel.zip</a></td>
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
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.12/Geartowns-1.0.12-desktop-ubuntu26.04-x64.zip">Geartowns-1.0.12-desktop-ubuntu26.04-x64.zip</a></td>
    </tr>
    <tr>
      <td>Desktop Ubuntu 26.04 ARM64</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.12/Geartowns-1.0.12-desktop-ubuntu26.04-arm64.zip">Geartowns-1.0.12-desktop-ubuntu26.04-arm64.zip</a></td>
    </tr>
    <tr>
      <td>Desktop Ubuntu 24.04 x64</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.12/Geartowns-1.0.12-desktop-ubuntu24.04-x64.zip">Geartowns-1.0.12-desktop-ubuntu24.04-x64.zip</a></td>
    </tr>
    <tr>
      <td>Desktop Ubuntu 24.04 ARM64</td>
      <td><a href="https://github.com/drhelius/Geartowns/releases/download/1.0.12/Geartowns-1.0.12-desktop-ubuntu24.04-arm64.zip">Geartowns-1.0.12-desktop-ubuntu24.04-arm64.zip</a></td>
    </tr>
    <tr>
      <td><strong>MCPB</strong></td>
      <td>All platforms</td>
      <td><a href="MCP_README.md">MCP Readme</a></td>
    </tr>
    <tr>
      <td><strong>RetroArch</strong></td>
      <td>All platforms</td>
      <td><a href="https://docs.libretro.com/library/geartowns/">Libretro core documentation</a></td>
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
- Floppy disk emulation with two drives supporting `d77`, `d88`, `hdm`, `xdf`, `img` and HxC `mfm` images, `m3u` playlists, write protection and optional persistence of disk changes.
- SCSI hard disks on IDs 0-6 with raw and `chd` images, blank disk creation and Towns OS installation.
- IC memory card slot with raw card images, the JEIDA 4 banked windows, blank card creation and booting from the card.
- Save states with 5 slots and rewind support.
- Run-ahead support to reduce input latency.
- In-game keyboard mapper to bind host keys to the FM Towns keyboard per game.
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

## Tips

### Basic Usage
- **Firmware**: Geartowns requires the FM Towns system ROMs to run. Use **Emulator → Firmware...** to choose the folder that holds them, with one subfolder or MAME zip per set. See [BIOS_README.md](BIOS_README.md) for the sets each model needs, where to put them and their checksums.
- **Machine**: **Emulator → Machine → Model**, **CPU Speed** and **Main RAM** default to **Auto**, which picks:
  - The model, CPU speed and RAM that the game database names for the game.
  - The FM Towns II HG for 1.44 MB floppy disks.
  - The FM Towns (Model 1/2) for other content.
- **CD-ROM Images**: Geartowns supports `chd`, zipped and unzipped `cue/bin` and `iso` images, and `m3u` playlists for multi-disc games. CUE audio tracks can be raw BIN, WAV and FLAC (44100 Hz, 16-bit, stereo) or Ogg Vorbis.
- **Floppy Images**: Insert floppy disks from **Drives → Floppies**, or load them from the command line. Supported images are `d77`, `d88`, `hdm`, `xdf`, `img` and `mfm`, also inside `zip` files, and `m3u` playlists.
- **Remember Drives**: turn it on in the **Drives** menu to put back, at the next start, the hard disks, floppies, IC memory card and CD-ROM image that were in the drives when Geartowns closed. Disks given on the command line win for their drive and aren't remembered.
- **Portable Mode**: Run with `--portable`, or create an empty file named `portable.ini` in the same directory as the application binary. On macOS, place the file next to the `.app` bundle.

### Per-Game Settings
With a game inserted, the settings you change are saved for that game only, and win over the game database:

- **Saved**: **Emulator → Machine** (model, CPU speed, RAM, FPU, speed mode and MIDI card), **Input → FM Towns Ports**, the CD-ROM **Read Speed**, **Fast Disk Timing** and **Audio → MIDI Out → Game Music**. The menus show them in orange.
- **General settings**: with nothing inserted, the same menus change the settings used by every game without its own. Choosing the general value again for a game removes its change.
- **Disks**: **Keep with This Game**, in the menu of each floppy drive, hard disk and the IC memory card, puts the disk in that drive back each time the game is opened. A hard disk that goes in while the machine is on resets it.
- **Forget**: **Emulator → Machine → Forget This Game's Changes** removes the changes and the kept disks.
- **Multi-disc games**: use an `m3u` playlist, so every disc shares the first one's settings. A disc inserted on its own while the machine is on keeps the current settings until the next reset, unless it has its own or is in the game database.

They are stored in `games.ini`, next to `config.ini`. CDs are recognized by their contents, so renaming or converting an image keeps its settings. Floppies and hard disks are recognized by file name.

### Keyboard

Keys type on the FM Towns keyboard while the window has focus. Geartowns keeps only its hotkeys, which use `Ctrl+Shift` or `Ctrl` with an F-key; on macOS, `Cmd` replaces `Ctrl` and `Option` replaces `Alt` in all of them.

A mouse plugged into a port follows the pointer while it's over the screen. **Capture Mouse** (`Ctrl+F11`) locks it in the window instead, and every hotkey keeps working, so save states and rewind stay at hand; going fullscreen with `Alt+Enter` captures it too.

**Game Focus** (`Ctrl+F10`) is for software that needs the `Ctrl+Shift` and `Ctrl`+F-key combinations: the mouse is locked and every hotkey is off except `Ctrl+F10`, `Alt+Enter`, `Ctrl+F1` and `Ctrl+F2`. Pressing `Ctrl+F10` again leaves it, back to the captured mouse in fullscreen. The window title shows either state. Switching to another window, opening a menu and leaving fullscreen release both.

| Hotkey | Does |
|---|---|
| `Ctrl+F11` | Capture Mouse on and off |
| `Ctrl+F10` | Game Focus on and off |
| `Alt+Enter` | Fullscreen |
| `Ctrl+F1`, `Ctrl+F2` | Keyboard mapper, key changes off and on |
| `Ctrl+F9` | Quit (`Cmd+Q` on macOS) |
| `Ctrl+Shift+S`, `Ctrl+Shift+L` | Save state, load state |
| `Ctrl+Shift+R`, `Ctrl+Shift+P` | Reset, pause |

Every hotkey can be changed in **Emulator → Hotkeys**, and its **Reset to Defaults** brings these back.

**Input → Keyboard → Layout** picks how letter, digit and symbol keys type:

- **Host Layout**, the default: each key types what it shows on your keyboard, in any layout. When the Towns has that character on the other shift, Geartowns presses or lifts the Towns SHIFT for that key, so on a US keyboard `Shift+2` types `@` and `'` types `'`. On a Japanese keyboard it's the same as Japanese Positions, but its `]` key types `]`. AltGr (Option on macOS) types what the layout has there, such as `@`, `#`, `[` and `]` on Spanish, German or French keyboards. On those layouts AltGr still reaches かな漢字: tapped alone, or held with a key it has no character for, it sends かな漢字 (left Option sends ALT the same way on macOS). A character the Towns doesn't have, such as `ñ`, `ç` or `´`, types the Towns key in the same place. `` ` `` stays ESC, so `` ` `` and `~` can't be typed on a US keyboard.
- **Japanese Positions**: each key types the Towns key in the same place on a Japanese (JIS) keyboard, for kana typing by position. `=`, `[`, `]`, `\` and `'` type `^`, `@`, `[`, `¥` and `:`, and `\ (ISO)`, left of Z, types `_`. The Towns `]` can't be typed this way.

The Towns keys a PC keyboard doesn't have are on these host keys, on desktop and libretro:

| Host key | FM Towns key |
|---|---|
| F1-F12 / F13-F20 | PF1-PF12 / PF13-PF20 |
| Escape / Pause | BREAK |
| `` ` `` | ESC |
| Print Screen | COPY |
| Page Up / Page Down | 前行 / 次行 |
| Menu | ひらがな |
| Left Win / Right Win (Cmd on macOS) | 無変換 / 変換 |
| Right Alt (Option on macOS) | かな漢字 |

On a Japanese keyboard, its own カタカナ/ひらがな, 変換, 無変換, `¥` and `_` keys drive the Towns ones.

#### Keyboard Mapper

Press `Ctrl+F1` (`Cmd+F1` on macOS), or use **Input → Keyboard → Keyboard Mapper...**, to stop the Towns and show its keyboard:

- Click a Towns key, then press the host key that should drive it, on its own. It stays selected for more host keys; click it again to deselect it.
- Each Towns key lists the host keys that drive it, built-in ones first. With Host Layout, keys that type it are tagged *(layout)* and show the Shift or AltGr they need, such as `2` and `Shift+'` under the Towns `2` on a US keyboard. Click the **x** on one to remove it. Removing a host key's last user binding gives it back its default mapping, while removing a built-in or layout one leaves the host key unbound (a layout key then types nothing at any level). Right click the Towns key to remove all but the built-in ones.
- With no Towns key selected, pressing a host key shows what it types right now, Shift and AltGr included. Host keys are named after what they show on your keyboard.
- Red keys are ones no host key reaches, such as 実行, 取消 and the dictionary keys.
- **This Game** and **All Games**, at the bottom, choose where the changes go. The mapper opens on **This Game**, for the game you're running. **All Games** is for fixes to your own keyboard: they apply to every game, and a game's own change to the same key wins over them. With nothing loaded, only All Games is available.
- **Reset All**, clicked twice, drops the changes of the side shown.
- Press the same hotkey again, or click **Close**, to go back to the game.

`Ctrl+F2` (`Cmd+F2` on macOS), or **Input → Keyboard → Key Mapping**, turns the game's changes off and on, for instance to type a name in a game whose letter keys were moved. All Games changes stay on. Every game starts with them on. Both hotkeys can be changed in **Emulator → Hotkeys**, and the mapper can also have a gamepad shortcut.

#### Key Files

A game's changes are kept in a `.keys` file named after it, the CD, floppy or hard disk it started from, and All Games changes in `FM Towns.keys` (`geartowns.keys` in libretro), both in the `Save Files` folder and written when the mapper closes. A disc inserted while the game runs keeps the game's file. The file can be edited by hand. Host keys without a line keep their usual job:

```ini
[keys]
up = kp_8
f13 = ctrl + pf1
grave = none
```

- **Host keys**: `a`-`z`, `0`-`9`, `f1`-`f24`, `return`, `escape`, `backspace`, `tab`, `space`, `minus`, `equals`, `left_bracket`, `right_bracket`, `backslash`, `non_us_hash`, `semicolon`, `apostrophe`, `grave`, `comma`, `period`, `slash`, `non_us_backslash`, `caps_lock`, `print_screen`, `scroll_lock`, `pause`, `insert`, `home`, `page_up`, `delete`, `end`, `page_down`, `up`, `down`, `left`, `right`, `num_lock`, `kp_0`-`kp_9`, `kp_00`, `kp_000`, `kp_divide`, `kp_multiply`, `kp_minus`, `kp_plus`, `kp_enter`, `kp_period`, `kp_equals`, `kp_comma`, `menu`, `help`, `sysreq`, `international1`-`international5`, `lang1`-`lang5`, `left_ctrl`, `left_shift`, `left_alt`, `left_gui`, `right_ctrl`, `right_shift`, `right_alt`, `right_gui`.
- **FM Towns keys**: `a`-`z`, `0`-`9`, `pf1`-`pf20`, `escape`, `minus`, `caret`, `yen`, `backspace`, `tab`, `at`, `left_bracket`, `return`, `semicolon`, `colon`, `right_bracket`, `comma`, `period`, `slash`, `underscore`, `space`, `kp_0`-`kp_9`, `kp_000`, `kp_multiply`, `kp_divide`, `kp_plus`, `kp_minus`, `kp_equals`, `kp_enter`, `kp_period`, `insert`, `delete`, `home`, `up`, `down`, `left`, `right`, `ctrl`, `shift`, `caps`, `alt`, `hiragana`, `katakana`, `kana_kanji`, `convert`, `no_convert`, `half_full`, `kanji_dictionary`, `delete_word`, `add_word`, `previous`, `next`, `cancel`, `execute`, `break`, `copy`.
- A host key takes up to four Towns keys joined with `+`, pressed in that order, such as `ctrl + pf1`, or `none` to do nothing.
- With Host Layout, a line for a letter, digit or symbol key replaces what it types at every Shift and AltGr level.

#### Libretro

The **Keyboard Layout** core option has the same two modes. RetroArch reports keys by their place on the keyboard, so its Host Layout, **Host (US)**, types what a US keyboard shows, without AltGr.

The mapper hotkeys work in libretro too. RetroArch keeps F1 and F2 for itself, so turn on RetroArch's Game Focus (Scroll Lock by default) first; Geartowns reminds you when a game loads. Click keys with the mouse or a touch screen. The `.keys` files go to the save directory.

### Hard Disks

Up to seven SCSI hard disks can be attached, on IDs 0-6:

- **1F/2F and later**: built-in SCSI interface.
- **FM Towns (Model 1/2)**: a SCSI card is fitted while a disk is attached.
- **FM Towns Marty**: no SCSI.

#### Image Formats
- **Raw images** (`hdd`, `h0`-`h6`, and `hdm` over 8 MB): 512-byte sectors. Smaller `hdm` images are floppies.
- **MAME hard disk `chd`**: read-only. At the first write, Geartowns makes a raw working copy in the `Save Files` folder and uses it from then on.

#### Attaching Disks
- **Desktop**: use **Drives → Hard Disks**, drag & drop or the command line. With drag & drop and the command line, the extension picks the ID:
  - `h0`-`h6`: that SCSI ID.
  - `hdd` and `hdm` over 8 MB: the first free ID.
- **Libretro**: load the image as content, alone or in an `m3u` playlist with the CD. Changes go to a working copy in the save directory and the original is never written.
- **Running machine**: attaching or detaching a disk takes effect at the next reset.

#### Disk Writes and Save States
- Writes are saved a few seconds after the machine stops writing.
- Save states, rewind and run-ahead hold no disk data. Loading one undoes the disk writes made since then (the last 32 MB of them per disk), and warns when it can't. A state saved at the end of a session also loads silently at the next launch, as long as the disk wasn't changed in between.

#### Installing Games
With **Formatted** checked, **New Blank Disk...** makes a disk partitioned and formatted like Towns OS does, with one empty drive per 127 MB (up to ten). Games booted from their CD can install to it. It holds no system and doesn't boot.

#### Installing Towns OS
1. Create a disk with **New Blank Disk...** and **Formatted** unchecked.
2. Boot the Towns OS V2.1 CD and run **HD Install** from the **Tools** folder of TownsMENU V2.1.
3. Eject the CD and reset.

Towns OS V2.1 needs 4 MB of RAM to start from a hard disk. **Main RAM** on Auto gives at least that while a disk is attached.

#### Booting From the Hard Disk
- A bootable CD boots before the disk.
- To boot the disk with a CD inserted, pick it in **Geartowns → Reset and Boot From**. This holds the system ROM's boot keys (H and the SCSI ID) through the reset.
- The Model 1/2 and Marty ROMs don't read these keys.

#### Fast Disk Timing
Hard disks run at the real machine's pace by default. **Fast Disk Timing** (**Drives → Hard Disks**, **Fast Hard Disk Timing** in libretro) shortens the SCSI bus phases and transfers, so the machine waits about a quarter of the time for the disk when it loads, saves or installs. It takes effect at once. Programs that time the disk can tell. Turn it off if one misbehaves.

#### Drive Letters
Towns OS keeps hard disk drive letters in the model's CMOS, not on the disk, and only uses the partitions that have one.

- **Assign Drive Letters** on (**Drives → Hard Disks**, the default): each reset gives the free letters from D: to the partitions of an attached disk that have none. Letters already set are kept. This lets a disk installed on another model or emulator boot.
- **Assign Drive Letters** off: assign the letters yourself in Towns OS:
  1. Boot the Towns OS V2.1 CD.
  2. Open **Settings → Drive Configuration**.
  3. Click the disk's SCSI ID, then **Add Drive** and **Execute**.
  4. Eject the CD and reset.

### IC Memory Card

Every model has one slot for a battery-backed SRAM card. Towns OS uses the card as a drive.

#### Images
- **Raw images** (`icm`): the card's bytes, a whole number of KB up to 64 MB. The file is the card: writes are saved a few seconds after the machine stops writing, and when the card is ejected.
- **Desktop**: use **Drives → IC Memory Card** to insert a card, create a blank one, eject it or write protect it. Drag & drop and `--card` insert one too.
- **Libretro**: set **IC Memory Card** to **Per Game** (a card named after the content) or **Shared** (one card for all content). The card is kept in the save directory and created blank with **IC Memory Card Size** when missing.

#### Using the Card in Towns OS
1. Add `DEVICE=\SYS\TICM.SYS /U0` to `CONFIG.SYS`. At boot the driver shows the card's drive letter, for example E:.
2. Format the card with `TICMFMT E: /S1024`, the size in KB.

Towns OS V2.1's `TICM.SYS` uses at most 8 MB of a card. On the UX and the Marty it also misplaces transfers that cross from the second 1 MB bank of a card into the third, so keep cards there to 2 MB. The UG reaches 1 MB.

#### Booting From the Card
- A card that starts with an `IPL4` boot sector boots before the CD, on every model.
- **Geartowns → Reset and Boot From → IC Memory Card** holds I, C and M through the reset, which the UX and HR system ROMs read to boot the card before any device they remember.

#### Save States
Save states, rewind and run-ahead hold no card data. Loading one undoes the card writes made since then, and warns when it can't. A state loads only with a card of the same size in the slot, or with the slot empty if it was empty.

### MIDI Music
A few games and music tools play their music through a MIDI card, on a Roland MT-32 or a General MIDI (GS) module.

- **The card**: **Emulator → Machine → MIDI Card** fits an FMT-402, and a reset applies it. **Auto** fits it only for the software that needs it. Other games with MIDI music offer it in their own options once a card is fitted. The Marty has no slot for one. With a card fitted, many games take their music tempo from it, even without MIDI music.
- **MT-32**: the built-in synth needs the control and PCM ROMs of an MT-32 or CM-32L, dumped from your own unit. Put them in the `mt32` folder next to `config.ini`, or choose a folder in **Audio → Built-in Synths → MT-32 → ROMs**. They are recognized by their contents.
- **General MIDI**: the built-in synth needs a sound bank (a SoundFont file, `.sf2` or `.sf3`). Put one in the `soundfonts` folder next to `config.ini`, in the system's usual place, or choose a file in **Audio → Built-in Synths → General MIDI → Sound Bank**.
- **Outputs**: **Audio → MIDI Out** sends each kind of music to its built-in synth, to an external port, or nowhere. An external port can be a software synth or a real module.
- **Game Music**: **Auto** takes the kind of music from the game database, or from what the game sends. Choose **MT-32** or **General MIDI** for a game it gets wrong.

In the libretro core these are core options. MT-32 ROMs go in `<system>/geartowns/mt32` and sound banks in `<system>/geartowns/soundfonts`, and **External Port** uses the frontend's MIDI output.

### Debugging Features
- **Docking Windows**: In debug mode, you can dock windows together by pressing SHIFT and dragging a window onto another.
- **Multi-viewport**: In Windows or macOS, you can enable "multi-viewport" in the debug menu. You must restart the emulator for the change to take effect. Once enabled, you can drag debugger windows outside the main window.
- **Single Instance**: You can enable "Single Instance" in the `Emulator` menu. When enabled, opening a file while another instance is running will send it to the running instance instead of starting a new one.
- **Debug Symbols**: The emulator automatically tries to load a symbol file when loading a CD-ROM or floppy image. For example, for `path_to_image.cue` it tries to load `path_to_image.sym`. You can also load symbol files using the GUI or the CLI.
  - Each line defines one symbol as `address name`, `name = address`, `name EQU address` or `address type name`. The last one is GNU `nm` output, for example `nm -n program.elf > program.sym`.
  - Addresses can be linear or `selector:offset`.
  - Comments start with `;` or `#`.
  - GNU ld and NASM map files can be loaded too.

### Command Line Usage
```
geartowns [options] [media_file] [symbol_file]

Arguments:
  media_file                CD-ROM (.cue .chd .iso), floppy (.d77 .d88 .hdm
                            .xdf .img .mfm), .m3u playlist, .zip, hard disk
                            (.hdd .h0-.h6, hard disk .chd, .hdm over 8 MB), or
                            IC memory card (.icm)
  symbol_file               Symbol file for debugging

Media:
      --cd FILE             CD-ROM image or .m3u playlist
      --fd1 FILE            Floppy image in drive 1
      --fd2 FILE            Floppy image in drive 2
      --hd0 FILE            Hard disk image at SCSI ID 0, up to --hd6
      --card FILE           IC memory card image
      --load-state SLOT     Load save state slot 1-5, or a state file, once the
                            media is loaded

Machine (for this run only, over the saved and per-game settings):
      --model MODEL         auto, model1_2, 1f_2f, 10f_20f, cx, ux, ug, hg, hr,
                            ur, me, ma, mx, mf_fresh, ea, fresh_e, hc,
                            fresh_fs, marty
      --cpu-mhz MHZ         auto, 16, 20, 25, 33, 40, 50, 66, 100
      --ram MB              auto, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18,
                            20, 22, 24, 26, 28, 30, 32, 34, 36, 38, 40, 42, 44,
                            46, 48, 50, 52, 54, 56, 60, 64, 66, 68, 70, 72, 76,
                            80, 84, 88, 96, 100, 104
      --fpu FPU             auto, none, 80387 (a 487SX on the 486 models)
      --speed-mode MODE     auto, compatible, high
      --midi-card CARD      auto, none, fitted
      --boot-device DEVICE  auto, cdrom, floppy1, floppy2, hard_disk0, up to
                            hard_disk4, memory_card

Options:
  -f, --fullscreen          Start in fullscreen mode
  -w, --windowed            Start in windowed mode with menu visible
      --mcp-stdio           Auto-start MCP server with stdio transport
      --mcp-http            Auto-start MCP server with HTTP transport
      --mcp-router          Enable compact MCP tool routing
      --mcp-pretty          Indent MCP tool results as readable JSON
      --mcp-http-address A  HTTP bind address (default: 127.0.0.1)
      --mcp-http-port N     HTTP port for MCP server (default: 7777)
      --headless            Run without GUI (requires MCP)
      --portable            Store configuration and user data beside the
                            application
  -v, --version             Display version information
  -h, --help                Display this help message
```

### MCP Server

Geartowns includes a [Model Context Protocol](https://modelcontextprotocol.io/introduction) (MCP) server that enables AI-assisted debugging through AI agents like Claude Code, Codex and similar. The server provides tools for execution control, memory inspection, breakpoints, disassembly, hardware status, rewind and more. STDIO and HTTP transports are supported, with STDIO preferred.

For complete setup instructions and tool documentation, see [MCP_README.md](MCP_README.md).

### Agent Skills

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

Geartowns is licensed under the GNU General Public License v3.0 License, see [LICENSE](LICENSE) for more information.
