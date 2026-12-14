     ____                 _
    / ___| ___  __ _ _ __| |_ _____      ___ __  ___
   | |  _ / _ \/ _` | '__| __/ _ \ \ /\ / / '_ \/ __|
   | |_| |  __/ (_| | |  | || (_) \ V  V /| | | \__ \
    \____|\___|\__,_|_|   \__\___/ \_/\_/ |_| |_|___/

-----------------------------------------------------
Instructions and tips at:
https://github.com/drhelius/Geartowns
-----------------------------------------------------
Geartowns is a cross-platform Fujitsu FM Towns emulator with an embedded MCP server for debugging and tooling.
Created by Nacho Sánchez. Follow me on X: https://x.com/drhelius
-----------------------------------------------------
Features:
    - Very accurate 80386 core that passes test386 and SingleStepTests/80386.
    - CD-ROM support for CUE/BIN, ISO, CHD, M3U and ZIP formats, plus physical discs on Windows, macOS and Linux.
    - Two floppy drives with D77, D88, HDM, XDF, IMG and MFM images, M3U playlists, write protection and optional persistence.
    - Save states with preview and rewind, and run-ahead.
    - In-game keyboard mapper to bind host keys to the FM Towns keyboard per game.
    - Video recording to AVI, VGM recording and screenshots.
    - Full debugger with disassembly, breakpoints, call stack, symbols, memory editor, trace logger, profiler, i386 descriptor and paging inspectors, and CRTC, sprite, YM3438, RF5C68, CD-ROM and floppy tools.
    - MCP server for AI-assisted debugging and hardware inspection.
    - Standalone builds for Windows, Linux, BSD and macOS, plus libretro support.
    - Portable mode, programmable shader chains, command-line loading, drag and drop, and modern controller support.
-----------------------------------------------------
Licensing:
    - Geartowns code — Copyright 2026 Nacho Sánchez — GPL-3.0+

Third-party software and assets
-------------------------------

Emulation, audio and media
    - Berkeley SoftFloat 3e (Bochs version) — 2011–2018 The Regents of the University of California (John R. Hauser) — BSD-3-Clause
    - Bochs x87 extensions — Stanislav Shwartsman, based on John R. Hauser’s SoftFloat 2b — SoftFloat 2b notice
    - Bochs x87 header (fpu_trans.h) — 2003–2018 Stanislav Shwartsman — LGPL-2.0+
    - GNU lightning — 2012–2023 Free Software Foundation, Inc. — LGPL-3.0+
    - Nuked OPN2 (YM3438 reference) — 2017–2022 Alexey Khokholov (Nuke.YKT) — LGPL-2.1+
    - Munt (libmt32emu) — 2003–2026 Dean Beeler, Jerome Fisher and Sergey V. Mikayev — LGPL-2.1+
    - SHA-1 in Munt — 2011 Micael Hildenborg — BSD-3-Clause
    - FluidSynth — 2003 Peter Hanappe, Markus Nentwig and contributors, 1999–2001 Josh Green — LGPL-2.1+
    - GLib hash and list code in FluidSynth — 1995–1997 Peter Mattis, Spencer Kimball and Josh MacDonald — LGPL-2.1+
    - Freeverb in FluidSynth — Jezar at Dreampoint and Peter Hanappe — Public domain
    - minivorbis (libogg and libvorbis) — 2002–2020 Xiph.org Foundation and 2020 Eduardo Bart — BSD-3-Clause
    - libchdr and MAME CHD code — Romain Tisserand, Aaron Giles and contributors — BSD-3-Clause
    - dr_flac — 2023 David Reid — Public domain or MIT-0
    - LZMA SDK — Igor Pavlov — Public domain
    - miniz — Rich Geldreich, Tenacious Software LLC, RAD Game Tools, Valve Software and Martin Raiber — MIT and Unlicense
    - Zstandard (including FSE and xxHash) — Yann Collet, Meta Platforms, Inc. and affiliates — BSD-3-Clause or GPL-2.0

Desktop and libretro
    - libretro API header — 2010–2024 The RetroArch team — MIT
    - SDL3 — 1997–2026 Sam Lantinga and contributors — zlib
    - SDL Game Controller DB — 1997–2025 Sam Lantinga and contributors — zlib
    - ALSA lib (Linux MIDI) — Jaroslav Kysela, Abramo Bagnara, Takashi Iwai and ALSA contributors — LGPL-2.1+
    - Dear ImGui — 2014–2026 Omar Cornut — MIT
    - UTF-8 decoder in Dear ImGui — Christopher Wellons — Public domain
    - Kanji lists in Dear ImGui — Agency for Cultural Affairs and Ministry of Justice, Japan — CC BY 4.0
    - ImPlot — 2020–2024 Evan Pezent and 2025–2026 Breno Cunha Queiroz — MIT
    - glad OpenGL loader — David Herberth, glad contributors and The Khronos Group — (WTFPL or CC0-1.0) and Apache-2.0
    - ImGui OpenGL loader (gl3w) — gl3w contributors and The Khronos Group — Public domain and MIT
    - stb_image_write and ImGui stb headers — Sean Barrett and contributors — MIT or public domain
    - mINI — 2018 Danijel Durakovic — MIT
    - nlohmann/json — 2013–2025 Niels Lohmann, 2008–2009 Björn Hoehrmann and 2009 Florian Loitsch — MIT
    - Hedley in nlohmann/json — 2016–2021 Evan Nemerson — CC0-1.0
    - Abseil in nlohmann/json — 2018 The Abseil Authors — Apache-2.0

Fonts and shaders
    - Roboto Medium and Material Icons — 2011 and 2018 Google Inc. — Apache-2.0
    - IconFontCppHeaders — 2017 Juliette Foucaut and Doug Binks — zlib
    - BIZ UDGothic — 2022 The BIZ UDGothic Project Authors — SIL OFL 1.1
    - ProggyClean and ProggyForever — Tristan Grimmer and Disco Hello — MIT
    - VGA and X11 5×7 fonts — Joseph Gil’s fntcol16 via SeaBIOS and X.Org misc-fixed — Public domain
    - CRT Guest Advanced, Grade and NTSC — guest(r), Dogway (Jose Linares), Jed Smith and Themaister, with preset values by Sonkun — GPL-2.0+
    - CRT Guest noise function — Adapted from ChuckNorris — Public domain
    - CRT Consumer and zfast CRT — DariusG, libretro contributors and Greg Hogan (SoltanGris42) — GPL-2.0+
    - MMPX (via mGBA) and MMPX Enhanced — 2020 Morgan McGuire and Mara Gagiu, with adaptations by hunterk and CrashGG — MIT
    - SGENPT-MIX — 2011–2024 Hyllian — MIT
    - CRT Lottes and Sharp Bilinear — Timothy Lottes, rsn8887 and TheMaister — Public domain

A plus sign after a license version means “or later.” For source files and license notices, see
https://github.com/drhelius/Geartowns/blob/main/THIRD_PARTY.md
