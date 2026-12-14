# Third-party software and assets

Component names link to source files or license notices. A plus sign after a license version means “or later.”

## Emulation, audio and media

| Component | Copyright holders and contributors | License |
| --- | --- | --- |
| [Berkeley SoftFloat 3e (Bochs version)](platforms/shared/dependencies/bochs_fpu/COPYING.txt) | 2011–2018 The Regents of the University of California (John R. Hauser) | BSD-3-Clause |
| [Bochs x87 extensions](platforms/shared/dependencies/bochs_fpu) | Stanislav Shwartsman, based on John R. Hauser’s SoftFloat 2b | SoftFloat 2b notice |
| [Bochs x87 header (fpu_trans.h)](platforms/shared/dependencies/bochs_fpu/bochs_fpu.h) | 2003–2018 Stanislav Shwartsman | LGPL-2.0+ |
| [GNU lightning](platforms/shared/dependencies/lightning) | 2012–2023 Free Software Foundation, Inc. | LGPL-3.0+ |
| [Nuked OPN2 (YM3438 reference)](https://github.com/nukeykt/Nuked-OPN2/blob/master/ym3438.c) | 2017–2022 Alexey Khokholov (Nuke.YKT) | LGPL-2.1+ |
| [Munt (libmt32emu)](platforms/shared/dependencies/mt32emu) | 2003–2026 Dean Beeler, Jerome Fisher and Sergey V. Mikayev | LGPL-2.1+ |
| [SHA-1 in Munt](platforms/shared/dependencies/mt32emu/src/sha1) | 2011 Micael Hildenborg | BSD-3-Clause |
| [FluidSynth](platforms/shared/dependencies/fluidsynth) | 2003 Peter Hanappe, Markus Nentwig and contributors, 1999–2001 Josh Green | LGPL-2.1+ |
| [GLib hash and list code in FluidSynth](platforms/shared/dependencies/fluidsynth/src/utils) | 1995–1997 Peter Mattis, Spencer Kimball and Josh MacDonald | LGPL-2.1+ |
| [Freeverb in FluidSynth](platforms/shared/dependencies/fluidsynth/src/rvoice/fluid_rev_freeverb.cpp) | Jezar at Dreampoint and Peter Hanappe | Public domain |
| [minivorbis (libogg and libvorbis)](platforms/shared/dependencies/minivorbis/LICENSE.txt) | 2002–2020 Xiph.org Foundation and 2020 Eduardo Bart | BSD-3-Clause |
| [libchdr and MAME CHD code](platforms/shared/dependencies/libchdr) | Romain Tisserand, Aaron Giles and contributors | BSD-3-Clause |
| [dr_flac](platforms/shared/dependencies/libchdr/include/dr_libs/dr_flac.h) | 2023 David Reid | Public domain or MIT-0 |
| [LZMA SDK](platforms/shared/dependencies/lzma/LICENSE) | Igor Pavlov | Public domain |
| [miniz](platforms/shared/dependencies/miniz) | Rich Geldreich, Tenacious Software LLC, RAD Game Tools, Valve Software and Martin Raiber | MIT and Unlicense |
| [Zstandard (including FSE and xxHash)](platforms/shared/dependencies/zstd/LICENSE) | Yann Collet, Meta Platforms, Inc. and affiliates | BSD-3-Clause or GPL-2.0 |

## Desktop and libretro

| Component | Copyright holders and contributors | License |
| --- | --- | --- |
| [libretro API header](platforms/libretro/libretro.h) | 2010–2024 The RetroArch team | MIT |
| [SDL3](https://github.com/libsdl-org/SDL/blob/main/LICENSE.txt) | 1997–2026 Sam Lantinga and contributors | zlib |
| [SDL Game Controller DB](https://github.com/mdqinc/SDL_GameControllerDB/blob/master/LICENSE) | 1997–2025 Sam Lantinga and contributors | zlib |
| [ALSA lib (Linux MIDI)](https://github.com/alsa-project/alsa-lib/blob/master/src/seq/seq.c) | Jaroslav Kysela, Abramo Bagnara, Takashi Iwai and ALSA contributors | LGPL-2.1+ |
| [Dear ImGui](platforms/shared/dependencies/imgui/LICENSE.txt) | 2014–2026 Omar Cornut | MIT |
| [UTF-8 decoder in Dear ImGui](https://github.com/skeeto/branchless-utf8/blob/master/utf8.h) | Christopher Wellons | Public domain |
| [Kanji lists in Dear ImGui](platforms/shared/dependencies/imgui/imgui_draw.cpp) | Agency for Cultural Affairs and Ministry of Justice, Japan | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| [ImPlot](platforms/shared/dependencies/imgui/implot.h) | 2020–2024 Evan Pezent and 2025–2026 Breno Cunha Queiroz | MIT |
| [glad OpenGL loader](platforms/shared/dependencies/glad/glad.h) | David Herberth, glad contributors and The Khronos Group | (WTFPL or CC0-1.0) and [Apache-2.0](platforms/shared/dependencies/glad/LICENSE-APACHE-2.0) |
| [ImGui OpenGL loader (gl3w)](platforms/shared/dependencies/imgui/imgui_impl_opengl3_loader.h) | gl3w contributors and The Khronos Group | Public domain and MIT |
| [stb_image_write and ImGui stb headers](platforms/shared/dependencies/stb/stb_image_write.h) | Sean Barrett and contributors | MIT or public domain |
| [mINI](platforms/shared/dependencies/mINI/ini.h) | 2018 Danijel Durakovic | MIT |
| [nlohmann/json](platforms/shared/dependencies/json/LICENSE.MIT) | 2013–2025 Niels Lohmann, 2008–2009 Björn Hoehrmann and 2009 Florian Loitsch | MIT |
| [Hedley in nlohmann/json](platforms/shared/dependencies/json/json.hpp) | 2016–2021 Evan Nemerson | CC0-1.0 |
| [Abseil in nlohmann/json](platforms/shared/dependencies/json/json.hpp) | 2018 The Abseil Authors | [Apache-2.0](platforms/shared/dependencies/json/LICENSE-APACHE-2.0) |

## Fonts and shaders

| Component | Copyright holders and contributors | License |
| --- | --- | --- |
| [Roboto Medium and Material Icons](platforms/shared/dependencies/imgui/fonts) | 2011 and 2018 Google Inc. | [Apache-2.0](platforms/shared/dependencies/imgui/fonts/LICENSE-APACHE-2.0) |
| [IconFontCppHeaders](https://github.com/juliettef/IconFontCppHeaders/blob/main/licence.txt) | 2017 Juliette Foucaut and Doug Binks | zlib |
| [BIZ UDGothic](platforms/shared/dependencies/imgui/fonts/BIZUDGothic-OFL.txt) | 2022 The BIZ UDGothic Project Authors | SIL OFL 1.1 |
| [ProggyClean and ProggyForever](platforms/shared/dependencies/imgui/imgui_draw.cpp) | Tristan Grimmer and Disco Hello | MIT |
| [VGA and X11 5×7 fonts](src/osd/osd_font.h) | Joseph Gil’s fntcol16 via SeaBIOS and X.Org misc-fixed | Public domain |
| [CRT Guest Advanced, Grade and NTSC](platforms/shared/desktop/shaders/crt_guest_sonkun_composite.gshader) | guest(r), Dogway (Jose Linares), Jed Smith and Themaister, with preset values by Sonkun | GPL-2.0+ |
| [CRT Guest noise function](platforms/shared/desktop/shaders/crt_guest_deconvergence.glsl) | Adapted from ChuckNorris | Public domain |
| [CRT Consumer and zfast CRT](platforms/shared/desktop/shaders/) | DariusG, libretro contributors and Greg Hogan (SoltanGris42) | GPL-2.0+ |
| [MMPX (via mGBA) and MMPX Enhanced](platforms/shared/desktop/shaders/mmpx_enhanced.glsl) | 2020 Morgan McGuire and Mara Gagiu, with adaptations by hunterk and CrashGG | MIT |
| [SGENPT-MIX](platforms/shared/desktop/shaders/sgenpt_mix.glsl) | 2011–2024 Hyllian | MIT |
| [CRT Lottes and Sharp Bilinear](platforms/shared/desktop/shaders/) | Timothy Lottes, rsn8887 and TheMaister | Public domain |
