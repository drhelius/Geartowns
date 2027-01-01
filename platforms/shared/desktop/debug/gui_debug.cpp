/*
 * Geartowns - FM Towns Emulator
 * Copyright (C) 2026  Ignacio Sanchez

 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see http://www.gnu.org/licenses/
 *
 */

#define GUI_DEBUG_IMPORT
#include "gui_debug.h"

#include <fstream>
#include <string>
#include <vector>
#include "../config.h"
#include "../emu.h"
#include "video/video.h"
#include "../emu_floppy.h"
#include "media/media_file.h"
#include "gui_debug_audio.h"
#include "gui_debug_cdrom.h"
#include "gui_debug_disassembler.h"
#include "gui_debug_framebuffers.h"
#include "gui_debug_floppy.h"
#include "gui_debug_i386.h"
#include "gui_debug_x87.h"
#include "gui_debug_i386_tables.h"
#include "gui_debug_input.h"
#include "gui_debug_memory.h"
#include "gui_debug_profiler.h"
#include "gui_debug_rewind.h"
#include "gui_debug_scsi.h"
#include "gui_debug_system.h"
#include "gui_debug_trace_logger.h"
#include "gui_debug_video.h"

static const char* GTDEBUG_MAGIC = "GTDEBUG1";
static const int GTDEBUG_MAGIC_SIZE = 8;

static std::string get_auto_debug_settings_path(void);
static void write_settings_string(std::ostream& stream, const std::string& text);
static bool read_settings_string(std::istream& stream, std::string& text);
static void save_symbols(std::ostream& stream);
static bool load_symbols(std::istream& stream);

void gui_debug_init(void)
{
    gui_debug_trace_logger_init();
    gui_debug_audio_init();
    gui_debug_disassembler_init();
    gui_debug_memory_init();
}

void gui_debug_destroy(void)
{
    gui_debug_trace_logger_shutdown();
    gui_debug_audio_destroy();
    gui_debug_disassembler_destroy();
    gui_debug_memory_destroy();
}

void gui_debug_reset(void)
{
    gui_debug_clear_disassembler();
    gui_debug_disassembler_reset();
    gui_debug_memory_reset();
    gui_debug_profiler_reset();
    gui_debug_reset_breakpoints();
    gui_debug_reset_symbols();
    gui_debug_reset_disassembler_bookmarks();
}

void gui_debug_update(void)
{
    gui_debug_trace_logger_update();
    gui_debug_memory_update();
    gui_debug_update_symbols();
}

void gui_debug_windows(void)
{
    gui_debug_update();
    gui_debug_profiler_update();

    if (config_debug.debug)
    {
        if (config_debug.show_trace_logger)
            gui_debug_window_trace_logger();

        if (config_debug.show_profiler)
            gui_debug_window_profiler();

        if (config_debug.show_processor)
            gui_debug_window_i386();

        if (config_debug.show_processor_details)
            gui_debug_window_i386_details();

        if (config_debug.show_x87)
            gui_debug_window_x87();

        if (config_debug.show_memory)
            gui_debug_window_memory();

        if (config_debug.show_disassembler)
            gui_debug_window_disassembler();

        if (config_debug.show_i386_descriptors)
            gui_debug_window_descriptor_tables();

        if (config_debug.show_i386_paging)
            gui_debug_window_paging();

        if (config_debug.show_call_stack)
            gui_debug_window_call_stack();

        if (config_debug.show_breakpoints)
            gui_debug_window_breakpoints();

        if (config_debug.show_symbols)
            gui_debug_window_symbols();

        if (config_debug.show_rewind)
            gui_debug_window_rewind();

        if (config_debug.show_pic)
            gui_debug_window_pic();

        if (config_debug.show_pit)
            gui_debug_window_pit();

        if (config_debug.show_dma)
            gui_debug_window_dma();

        if (config_debug.show_rtc)
            gui_debug_window_rtc();

        if (config_debug.show_system_control)
            gui_debug_window_system_control();

        if (config_debug.show_keyboard)
            gui_debug_window_keyboard();

        if (config_debug.show_game_ports)
            gui_debug_window_game_ports();

        if (config_debug.show_crtc)
            gui_debug_window_crtc();

        if (config_debug.show_crtc_registers)
            gui_debug_window_crtc_registers();

        if (config_debug.show_hires_crtc)
            gui_debug_window_hires_crtc();

        if (config_debug.show_video_output)
            gui_debug_window_video_output();

        if (config_debug.show_palettes)
            gui_debug_window_palettes();

        if (config_debug.show_framebuffers)
            gui_debug_window_framebuffers();

        if (config_debug.show_sprites)
            gui_debug_window_sprites();

        if (config_debug.show_ym3438)
            gui_debug_window_ym3438();

        if (config_debug.show_ym3438_registers)
            gui_debug_window_ym3438_registers();

        if (config_debug.show_rf5c68)
            gui_debug_window_rf5c68();

        if (config_debug.show_pcm16)
            gui_debug_window_pcm16();

        if (config_debug.show_midi)
            gui_debug_window_midi();

        if (config_debug.show_sound_control)
            gui_debug_window_sound_control();

        if (config_debug.show_cdrom)
            gui_debug_window_cdrom();

        if (config_debug.show_cdrom_toc)
            gui_debug_window_cdrom_toc();

        if (config_debug.show_cdrom_audio)
            gui_debug_window_cdrom_audio();

        if (config_debug.show_fdc)
            gui_debug_window_fdc();

        if (config_debug.show_floppy_drives)
            gui_debug_window_floppy_drives();

        if (config_debug.show_disk_viewer)
            gui_debug_window_disk_viewer();

        if (config_debug.show_scsi)
            gui_debug_window_scsi();

        if (config_debug.show_scsi_disks)
            gui_debug_window_scsi_disks();

        if (config_debug.show_serial_port)
            gui_debug_window_serial_port();

        gui_debug_memory_auxiliary_windows();
    }
}

bool gui_debug_save_settings(const char* file_path)
{
    if (!IsValidPointer(file_path))
        return false;

    std::ofstream file;
    open_ofstream_utf8(file, file_path, std::ios::binary);

    if (!file.is_open())
        return false;

    file.write(GTDEBUG_MAGIC, GTDEBUG_MAGIC_SIZE);

    std::vector<I386_Breakpoint>* breakpoints = emu_get_core()->GetI386()->GetBreakpoints();
    int breakpoint_count = (int)breakpoints->size();
    gui_debug_write_settings_count(file, breakpoint_count);

    for (int i = 0; i < breakpoint_count; i++)
    {
        const I386_Breakpoint& breakpoint = (*breakpoints)[i];
        gui_debug_write_settings_data(file, &breakpoint, sizeof(breakpoint));
    }

    std::vector<I386_Interrupt_Breakpoint>* interrupts = emu_get_core()->GetI386()->GetInterruptBreakpoints();
    int interrupt_count = (int)interrupts->size();
    gui_debug_write_settings_count(file, interrupt_count);

    for (int i = 0; i < interrupt_count; i++)
    {
        const I386_Interrupt_Breakpoint& breakpoint = (*interrupts)[i];
        gui_debug_write_settings_data(file, &breakpoint, sizeof(breakpoint));
    }

    u16 irq_breakpoints = emu_get_core()->GetI386()->GetIRQBreakpoints();
    u16 irq_breakpoints_disabled = emu_get_core()->GetI386()->GetDisabledIRQBreakpoints();
    gui_debug_write_settings_data(file, &irq_breakpoints, sizeof(irq_breakpoints));
    gui_debug_write_settings_data(file, &irq_breakpoints_disabled, sizeof(irq_breakpoints_disabled));

    std::vector<DisassemblerBookmark>* bookmarks = gui_debug_get_disassembler_bookmarks();
    int bookmark_count = (int)bookmarks->size();
    gui_debug_write_settings_count(file, bookmark_count);

    for (int i = 0; i < bookmark_count; i++)
    {
        const DisassemblerBookmark& bookmark = (*bookmarks)[i];
        gui_debug_write_settings_data(file, &bookmark, sizeof(bookmark));
    }

    gui_debug_memory_save_settings(file);
    save_symbols(file);
    file.close();
    return !file.fail();
}

bool gui_debug_load_settings(const char* file_path)
{
    if (!IsValidPointer(file_path))
        return false;

    std::ifstream file;
    open_ifstream_utf8(file, file_path, std::ios::binary);

    if (!file.is_open())
        return false;

    char magic[GTDEBUG_MAGIC_SIZE];
    int breakpoint_count = 0;
    int interrupt_count = 0;
    int bookmark_count = 0;
    u16 irq_breakpoints = 0;
    u16 irq_breakpoints_disabled = 0;
    std::vector<I386_Breakpoint> breakpoints;
    std::vector<I386_Interrupt_Breakpoint> interrupts;
    std::vector<DisassemblerBookmark> bookmarks;
    bool valid = gui_debug_read_settings_data(file, magic, sizeof(magic)) &&
        memcmp(magic, GTDEBUG_MAGIC, sizeof(magic)) == 0 &&
        gui_debug_read_settings_count(file, breakpoint_count, sizeof(I386_Breakpoint));

    if (valid)
    {
        breakpoints.resize(breakpoint_count);

        for (int i = 0; valid && i < breakpoint_count; i++)
        {
            valid = gui_debug_read_settings_data(file, &breakpoints[i], sizeof(breakpoints[i])) &&
                breakpoints[i].type != 0 &&
                (breakpoints[i].type & ~(I386_BREAKPOINT_EXECUTE | I386_BREAKPOINT_READ | I386_BREAKPOINT_WRITE)) == 0 &&
                breakpoints[i].space < I386_BREAKPOINT_SPACE_COUNT;
        }
    }

    valid = valid && gui_debug_read_settings_count(file, interrupt_count, sizeof(I386_Interrupt_Breakpoint));

    if (valid)
    {
        interrupts.resize(interrupt_count);

        for (int i = 0; valid && i < interrupt_count; i++)
        {
            valid = gui_debug_read_settings_data(file, &interrupts[i], sizeof(interrupts[i])) &&
                interrupts[i].source < I386_INTERRUPT_SOURCE_COUNT;
        }
    }

    valid = valid && gui_debug_read_settings_data(file, &irq_breakpoints, sizeof(irq_breakpoints)) &&
        gui_debug_read_settings_data(file, &irq_breakpoints_disabled, sizeof(irq_breakpoints_disabled));

    valid = valid && gui_debug_read_settings_count(file, bookmark_count, sizeof(DisassemblerBookmark));

    if (valid)
    {
        bookmarks.resize(bookmark_count);

        for (int i = 0; valid && i < bookmark_count; i++)
        {
            valid = gui_debug_read_settings_data(file, &bookmarks[i], sizeof(bookmarks[i]));
            bookmarks[i].name[sizeof(bookmarks[i].name) - 1] = 0;
        }
    }

    if (!valid || !gui_debug_memory_load_settings(file) || !load_symbols(file))
    {
        Log("Invalid debug settings file: %s", file_path);
        file.close();
        return false;
    }

    file.close();

    emu_get_core()->GetI386()->SetBreakpoints(breakpoints, interrupts);
    emu_get_core()->GetI386()->SetIRQBreakpoints(irq_breakpoints, irq_breakpoints_disabled);
    *gui_debug_get_disassembler_bookmarks() = bookmarks;

    Log("Debug settings loaded from: %s", file_path);
    return true;
}

void gui_debug_auto_save_settings(void)
{
    if (!config_debug.auto_debug_settings)
        return;

    std::string path = get_auto_debug_settings_path();

    if (!path.empty())
        gui_debug_save_settings(path.c_str());
}

void gui_debug_auto_load_settings(void)
{
    if (!config_debug.auto_debug_settings)
        return;

    std::string path = get_auto_debug_settings_path();

    if (path.empty())
        return;

    if (!MediaFile::Exists(path.c_str()))
        return;

    gui_debug_load_settings(path.c_str());
}

static void write_settings_string(std::ostream& stream, const std::string& text)
{
    u8 length = (u8)MIN(text.size(), (size_t)255);
    gui_debug_write_settings_data(stream, &length, sizeof(length));
    stream.write(text.c_str(), length);
}

static bool read_settings_string(std::istream& stream, std::string& text)
{
    u8 length = 0;
    char buffer[256];

    if (!gui_debug_read_settings_data(stream, &length, sizeof(length)) ||
        !gui_debug_read_settings_data(stream, buffer, length))
        return false;

    text.assign(buffer, length);
    return true;
}

static void save_symbols(std::ostream& stream)
{
    const std::map<u32, std::string>& users = gui_debug_get_user_symbols();
    const std::vector<LogicalSymbol>& logical = gui_debug_get_logical_symbols();
    std::vector<u32> addresses;
    std::map<u32, std::string>::const_iterator user;

    for (user = users.begin(); user != users.end(); user++)
    {
        bool skip = gui_debug_is_file_symbol(user->first);

        for (size_t i = 0; i < logical.size() && !skip; i++)
            skip = logical[i].resolved && logical[i].linear == user->first && logical[i].name == user->second;

        if (!skip)
            addresses.push_back(user->first);
    }

    int count = (int)addresses.size();
    gui_debug_write_settings_count(stream, count);

    for (int i = 0; i < count; i++)
    {
        gui_debug_write_settings_data(stream, &addresses[i], sizeof(addresses[i]));
        write_settings_string(stream, users.find(addresses[i])->second);
    }

    int logical_count = 0;

    for (size_t i = 0; i < logical.size(); i++)
    {
        if (!logical[i].file)
            logical_count++;
    }

    gui_debug_write_settings_count(stream, logical_count);

    for (size_t i = 0; i < logical.size(); i++)
    {
        if (logical[i].file)
            continue;

        gui_debug_write_settings_data(stream, &logical[i].selector, sizeof(logical[i].selector));
        gui_debug_write_settings_data(stream, &logical[i].offset, sizeof(logical[i].offset));
        write_settings_string(stream, logical[i].name);
    }
}

static bool load_symbols(std::istream& stream)
{
    if (stream.peek() == std::char_traits<char>::eof())
    {
        stream.clear();
        return true;
    }

    int count = 0;
    int logical_count = 0;
    std::vector<u32> addresses;
    std::vector<std::string> names;
    std::vector<u16> selectors;
    std::vector<u32> offsets;
    std::vector<std::string> logical_names;

    if (!gui_debug_read_settings_count(stream, count, sizeof(u32) + 1))
        return false;

    addresses.resize(count);
    names.resize(count);

    for (int i = 0; i < count; i++)
    {
        if (!gui_debug_read_settings_data(stream, &addresses[i], sizeof(addresses[i])) ||
            !read_settings_string(stream, names[i]))
            return false;
    }

    if (!gui_debug_read_settings_count(stream, logical_count, sizeof(u16) + sizeof(u32) + 1))
        return false;

    selectors.resize(logical_count);
    offsets.resize(logical_count);
    logical_names.resize(logical_count);

    for (int i = 0; i < logical_count; i++)
    {
        if (!gui_debug_read_settings_data(stream, &selectors[i], sizeof(selectors[i])) ||
            !gui_debug_read_settings_data(stream, &offsets[i], sizeof(offsets[i])) ||
            !read_settings_string(stream, logical_names[i]))
            return false;
    }

    for (int i = 0; i < count; i++)
        gui_debug_add_user_symbol(addresses[i], names[i].c_str());

    for (int i = 0; i < logical_count; i++)
        gui_debug_add_logical_symbol(selectors[i], offsets[i], logical_names[i].c_str());

    gui_debug_resolve_symbols();
    return true;
}

bool gui_debug_read_settings_data(std::istream& stream, void* data, size_t size)
{
    stream.read((char*)data, (std::streamsize)size);
    return !stream.fail() && stream.gcount() == (std::streamsize)size;
}

bool gui_debug_read_settings_count(std::istream& stream, int& count, size_t record_size)
{
    if (!gui_debug_read_settings_data(stream, &count, sizeof(count)) || count < 0 || count > 0x10000 || record_size == 0)
        return false;

    std::streampos position = stream.tellg();

    if (position == std::streampos(-1))
        return false;

    stream.seekg(0, std::ios::end);
    std::streampos end = stream.tellg();
    stream.seekg(position);

    if (stream.fail() || end < position)
        return false;

    return (u64)count <= (u64)(end - position) / record_size;
}

void gui_debug_write_settings_data(std::ostream& stream, const void* data, size_t size)
{
    stream.write((const char*)data, (std::streamsize)size);
}

void gui_debug_write_settings_count(std::ostream& stream, int count)
{
    stream.write((const char*)&count, sizeof(count));
}

static std::string get_auto_debug_settings_path(void)
{
    GeartownsCore* core = emu_get_core();

    if (!IsValidPointer(core) || !IsValidPointer(core->GetMedia()))
        return "";

    bool cdrom = core->GetMedia()->IsReady();
    std::string filename;

    if (cdrom)
        filename = core->GetMedia()->GetFileName();
    else
        filename = path_filename(emu_floppy_get_content_path());

    if (filename.empty())
        return "";

    filename = path_strip_extension(filename);

    if (cdrom && core->GetMedia()->GetCRC() != 0)
    {
        char crc[16];
        snprintf(crc, sizeof(crc), "_%08X", core->GetMedia()->GetCRC());
        filename += crc;
    }

    filename += ".gtdebug";

    std::string path = config_root_path;
    append_path_component(path, filename.c_str());
    return path;
}
