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

#include <algorithm>
#include <ctype.h>
#include <functional>
#include <math.h>
#include <iomanip>
#include <sstream>
#include <stdlib.h>
#include "mcp_debug_adapter.h"
#include "common/log.h"
#include "drive/floppy_disk.h"
#include "drive/hard_disk_image.h"
#include "drive/memory_card.h"
#include "input/keyboard.h"
#include "media/media.h"
#include "media/media_file.h"
#include "system/msm58321.h"
#include "system/pic.h"
#include "system/pit.h"
#include "system/scheduler.h"
#include "system/system_control.h"
#include "system/upd71071.h"
#include "system/io.h"
#include "audio/audio.h"
#include "cdrom/cdrom.h"
#include "cdrom/cdrom_audio.h"
#include "cdrom/cdrom_media.h"
#include "drive/fdc.h"
#include "drive/floppy_image.h"
#include "drive/mb8877.h"
#include "drive/scsi_controller.h"
#include "video/hires_crtc.h"
#include "video/sprite.h"
#include "video/video.h"
#include "../config.h"
#include "../emu.h"
#include "../gui.h"
#include "../gui_actions.h"
#include "../gui_floppy.h"
#include "../emu_hard_disk.h"
#include "../emu_memory_card.h"
#include "../emu_midi.h"
#include "../emu_serial.h"
#include "../serial_queue.h"
#include "system/serial_port.h"
#include "../midi_queue.h"
#include "../rewind.h"
#include "../debug/gui_debug_cdrom.h"
#include "../debug/gui_debug_constants.h"
#include "../debug/gui_debug_floppy.h"
#include "../debug/gui_debug_disassembler.h"
#include "../debug/gui_debug_i386_tables.h"
#include "../debug/gui_debug_x87.h"
#include "../debug/gui_debug_scsi.h"
#include "../debug/gui_debug_profiler.h"
#include "../debug/gui_debug_rewind.h"
#include "../debug/gui_debug_system.h"
#include "../debug/gui_debug_trace_logger.h"
#include "../debug/trace_logger_formatter.h"
#include "../emu_floppy.h"
#include "../emu_game.h"
#include "../utils.h"
#include "../video_recorder.h"

struct McpFlagName
{
    const char* name;
    u32 mask;
};

static const McpFlagName k_mcp_eflags[] =
{
    { "cf", I386_FLAG_CF }, { "pf", I386_FLAG_PF }, { "af", I386_FLAG_AF }, { "zf", I386_FLAG_ZF },
    { "sf", I386_FLAG_SF }, { "tf", I386_FLAG_TF }, { "if", I386_FLAG_IF }, { "df", I386_FLAG_DF },
    { "of", I386_FLAG_OF }, { "nt", I386_FLAG_NT }, { "rf", I386_FLAG_RF }, { "vm", I386_FLAG_VM }
};

static const McpFlagName k_mcp_cr0_flags[] =
{
    { "pe", 0x00000001 }, { "mp", 0x00000002 }, { "em", 0x00000004 }, { "ts", 0x00000008 }, { "et", 0x00000010 },
    { "pg", 0x80000000 }
};

static const McpFlagName k_mcp_cr0_486_flags[] =
{
    { "ne", 0x00000020 }, { "wp", 0x00010000 }, { "am", 0x00040000 }, { "nw", 0x20000000 }, { "cd", 0x40000000 }
};

static const int k_mcp_segment_order[I386_SEGMENT_COUNT] =
{
    I386_SEGMENT_CS, I386_SEGMENT_DS, I386_SEGMENT_ES, I386_SEGMENT_SS, I386_SEGMENT_FS, I386_SEGMENT_GS
};

static const char* k_mcp_area_flags[] =
{
    "readable", "writable", "executable", "rom", "mapped", "mmio", "video", "audio", "overlay"
};

static const int k_mcp_max_read_size = 0x10000;
static const int k_mcp_max_disassembly_lines = 1000;
static const int k_mcp_max_symbols = 1000;

static bool parse_hex_text(const std::string& text, u32& value)
{
    return parse_hex_with_prefix(trim_chars(text, " \t"), &value);
}

static std::string trim_text(const char* text)
{
    std::string result = text;
    size_t end = result.find_last_not_of(' ');
    return end == std::string::npos ? std::string() : result.substr(0, end + 1);
}

static std::string hex_text(u32 value, int digits)
{
    char text[16];
    snprintf(text, sizeof(text), "%0*X", digits, value);
    return text;
}

DebugAdapter::DebugAdapter(GeartownsCore* core)
{
    m_core = core;
    memset(m_buttons, 0, sizeof(m_buttons));
    memset(m_keys, 0, sizeof(m_keys));

    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        m_mouse_pointers[i].valid = false;
        m_mouse_pointers[i].generation = 0;
        m_mouse_pointers[i].estimated = false;
    }
}

void DebugAdapter::Pause()
{
    config_debug.debug = true;
    emu_debug_break();
}

void DebugAdapter::Resume()
{
    if (config_debug.debug)
        emu_debug_continue();
    else
        emu_resume();
}

json DebugAdapter::PauseEmulation(const json& paused)
{
    if (emu_is_empty())
        return {{"error", "Emulator is powered off"}};

    bool resume = paused.is_boolean() && !paused.get<bool>();

    if (resume)
        emu_resume();
    else if (paused.is_boolean())
        emu_pause();

    json result = {{"paused", emu_is_debug_idle() || emu_is_paused()}};

    if (resume && emu_is_debug_idle())
        result["note"] = "Stopped in the debugger, use debug_continue";

    return result;
}

void DebugAdapter::StepInto()
{
    config_debug.debug = true;
    emu_debug_step_into();
}

void DebugAdapter::StepOver()
{
    config_debug.debug = true;
    emu_debug_step_over();
}

bool DebugAdapter::StepOut()
{
    config_debug.debug = true;
    return emu_debug_step_out();
}

void DebugAdapter::StepFrames(int frames)
{
    config_debug.debug = true;
    emu_debug_step_frames(frames);
}

json DebugAdapter::Reset(const std::string& boot, const json& stop_at_start)
{
    GT_Boot_Device device = GT_BOOT_DEVICE_AUTO;

    if (!boot.empty())
    {
        if (!emu_parse_boot_device(boot.c_str(), &device) || (device == GT_BOOT_DEVICE_AUTO))
            return {{"error", "Unknown boot device"}};

        m_core->SetBootDevice(device);
    }

    OverrideStart(stop_at_start);
    emu_resume();
    emu_reset();

    if (emu_get_start_paused() && !config_debug.debug)
        emu_pause();

    ClearControllerState();

    json result = {{"success", true}};
    FinishStart(result);
    return result;
}

void DebugAdapter::OverrideStart(const json& stop_at_start)
{
    if (!stop_at_start.is_boolean())
        return;

    emu_debug_override_start(stop_at_start.get<bool>());
}

void DebugAdapter::FinishStart(json& result)
{
    emu_debug_clear_start_override();

    if (result.contains("error"))
        return;

    result["paused"] = emu_is_debug_idle() || emu_is_paused();
}

json DebugAdapter::GetDebugStatus()
{
    json result;

    if (!m_core)
    {
        result["error"] = "Core not initialized";
        return result;
    }

    I386* cpu = m_core->GetI386();
    I386_State* state = cpu->GetState();
    const I386_Segment& cs = state->segments[I386_SEGMENT_CS];
    u32 breakpoint_address = 0;
    bool at_breakpoint = cpu->GetBreakpointHitAddress(breakpoint_address);
    bool code32 = (cs.attributes & I386_SEGMENT_DEFAULT_32) != 0;

    result["paused"] = emu_is_debug_idle() || emu_is_paused();
    result["at_breakpoint"] = at_breakpoint;
    result["pc"] = Hex32(cpu->GetCurrentLinearPC());
    result["logical_pc"] = Hex(cs.selector, 4) + ":" + Hex(state->eip, code32 ? 8 : 4);
    result["mode"] = to_lower_ascii(gui_debug_execution_mode_name(state->execution_mode));
    result["halted"] = state->halted;

    if (at_breakpoint)
        result["breakpoint"] = GetBreakpointHit();
    else if (cpu->RunToBreakpointHit())
        result["breakpoint"] = {{"kind", "run_to"}, {"space", "linear"}, {"address", Hex32(cpu->GetCurrentLinearPC())}};

    result["media_loading"] = emu_is_media_loading();
    result["media_ready"] = m_core->GetMedia()->IsReady();
    result["powered_on"] = m_core->IsPoweredOn();
    result["frame"] = emu_frame_counter;
    return result;
}

json DebugAdapter::RunToAddress(const McpAddress& address)
{
    json result;

    if (emu_is_empty())
    {
        result["error"] = "Emulator is powered off";
        return result;
    }

    config_debug.debug = true;
    gui_debug_runto_address(address.linear);

    result["success"] = true;
    result["address"] = Hex32(address.linear);
    return result;
}

json DebugAdapter::SetFastForwardSpeed(int speed)
{
    json result;

    if (speed < 0 || speed > 4)
    {
        result["error"] = "Invalid speed (must be 0-4: 0=1.5x, 1=2x, 2=2.5x, 3=3x, 4=Unlimited)";
        Log("[MCP] SetFastForwardSpeed failed: Invalid speed %d", speed);
        return result;
    }

    config_emulator.ffwd_speed = speed;

    result["success"] = true;
    result["speed"] = speed;

    const char* speed_names[] = {"1.5x", "2x", "2.5x", "3x", "Unlimited"};
    result["speed_name"] = speed_names[speed];

    return result;
}

json DebugAdapter::ToggleFastForward(bool enabled)
{
    json result;

    config_emulator.ffwd = enabled;
    gui_action_ffwd();

    result["success"] = true;
    result["enabled"] = enabled;
    result["speed"] = config_emulator.ffwd_speed;

    return result;
}

bool DebugAdapter::ParseAddress(const std::string& text, McpAddress& address, std::string& error)
{
    memset(&address, 0, sizeof(address));
    address.segment_register = -1;

    GT_Debug_Memory_Address parsed;
    GuiDebugAddressError result = gui_debug_parse_address(text.c_str(), false, parsed);

    if (result == GuiDebugAddressError_Value)
    {
        error = "Invalid address '" + text + "'. Use a linear hex address, SR:offset or SSSS:offset";
        return false;
    }

    if (result == GuiDebugAddressError_Offset)
    {
        error = "Invalid offset in '" + text + "'";
        return false;
    }

    if (result == GuiDebugAddressError_Prefix)
    {
        error = "Invalid segment in '" + text + "'";
        return false;
    }

    if (parsed.space == GT_DEBUG_MEMORY_LINEAR)
    {
        address.linear = parsed.address;
        return true;
    }

    address.logical = true;
    address.offset = parsed.address;
    address.segment = parsed.segment;

    if (parsed.segment_register >= 0)
    {
        address.segment_register = parsed.segment_register;
        address.linear = m_core->GetI386()->GetState()->segments[parsed.segment_register].base + parsed.address;
        return true;
    }

    u32 base = 0;
    u32 limit = 0;
    char reason[GT_DEBUG_MEMORY_REASON_SIZE];

    if (!gui_debug_i386_selector_base(parsed.segment, base, limit, reason, sizeof(reason)))
    {
        error = reason;
        return false;
    }

    UNUSED(limit);
    address.linear = base + parsed.address;
    return true;
}

u32 DebugAdapter::GetCurrentLinearPC()
{
    return m_core->GetI386()->GetCurrentLinearPC();
}

static const char* const k_mcp_breakpoint_spaces[I386_BREAKPOINT_SPACE_COUNT] = { "linear", "physical", "io" };
static const char* const k_mcp_machine_sources[] = { "user", "model", "default", "database", "floppy", "hard_disk" };
static const char* const k_mcp_firmware_sources[] = { "none", "model_folder", "own_set", "compatible_set", "unknown",
    "other_set" };

static const char* breakpoint_type_name(u8 type)
{
    if (type == I386_BREAKPOINT_EXECUTE)
        return "execute";

    if (type == (I386_BREAKPOINT_READ | I386_BREAKPOINT_WRITE))
        return "access";

    return type == I386_BREAKPOINT_WRITE ? "write" : "read";
}

static std::string breakpoint_address_text(u32 address, u8 space)
{
    return space == I386_BREAKPOINT_IO ? hex_text(address, 4) : hex_text(address, 8);
}

static int parse_interrupt_source(const std::string& source);

json DebugAdapter::SetBreakpoint(u32 address, u32 end_address, bool range, u8 type, u8 space)
{
    if (!m_core->GetI386()->AddBreakpoint(address, range ? end_address : address, type, space))
        return {{"error", "Invalid breakpoint: execute breakpoints are linear or physical and I/O ports end at FFFF"}};

    emu_debug_enable();

    json result = {
        {"success", true},
        {"type", breakpoint_type_name(type)},
        {"space", k_mcp_breakpoint_spaces[space]},
        {"address", breakpoint_address_text(address, space)}
    };

    if (range)
        result["end_address"] = breakpoint_address_text(end_address, space);

    return result;
}

json DebugAdapter::RemoveBreakpoint(u32 address, u32 end_address, bool range, u8 type, u8 space)
{
    bool removed = m_core->GetI386()->RemoveBreakpoint(address, range ? end_address : address, type, space);
    json result = {
        {"success", true},
        {"removed", removed},
        {"type", breakpoint_type_name(type)},
        {"space", k_mcp_breakpoint_spaces[space]},
        {"address", breakpoint_address_text(address, space)}
    };

    if (range)
        result["end_address"] = breakpoint_address_text(end_address, space);

    return result;
}

json DebugAdapter::ListBreakpoints()
{
    json breakpoints = json::array();
    std::vector<I386_Breakpoint>* items = m_core->GetI386()->GetBreakpoints();

    for (size_t i = 0; i < items->size(); i++)
    {
        const I386_Breakpoint& item = (*items)[i];
        u8 space = item.space % I386_BREAKPOINT_SPACE_COUNT;
        json breakpoint = {
            {"enabled", item.enabled},
            {"type", breakpoint_type_name(item.type)},
            {"space", k_mcp_breakpoint_spaces[space]},
            {"address", breakpoint_address_text(item.address1, space)},
            {"range", item.range}
        };

        if (item.range)
            breakpoint["end_address"] = breakpoint_address_text(item.address2, space);
        else if (space == I386_BREAKPOINT_IO && IsValidPointer(gui_debug_port_label((u16)item.address1)))
            breakpoint["port_name"] = gui_debug_port_label((u16)item.address1);
        else if (space == I386_BREAKPOINT_LINEAR && IsValidPointer(GetSymbolAt(item.address1)))
            breakpoint["symbol"] = GetSymbolAt(item.address1);

        breakpoints.push_back(breakpoint);
    }

    return {{"breakpoints", breakpoints}, {"count", breakpoints.size()}, {"all_disabled", emu_debug_disable_breakpoints}};
}

json DebugAdapter::EnableBreakpoint(u32 address, u32 end_address, bool range, u8 type, u8 space, bool enabled)
{
    std::vector<I386_Breakpoint>* items = m_core->GetI386()->GetBreakpoints();
    u32 end = range ? end_address : address;
    bool found = false;

    for (size_t i = 0; i < items->size(); i++)
    {
        I386_Breakpoint& item = (*items)[i];

        if (item.address1 == address && item.address2 == end && item.type == type && item.space == space)
        {
            item.enabled = enabled;
            found = true;
        }
    }

    json result = {
        {"success", true},
        {"found", found},
        {"enabled", enabled},
        {"type", breakpoint_type_name(type)},
        {"space", k_mcp_breakpoint_spaces[space]},
        {"address", breakpoint_address_text(address, space)}
    };

    if (range)
        result["end_address"] = breakpoint_address_text(end_address, space);

    return result;
}

json DebugAdapter::EnableInterruptBreakpoint(int vector, const std::string& source, bool enabled)
{
    int index = parse_interrupt_source(source);

    if (vector < 0 || vector > 0xFF || index < 0)
        return {{"error", "vector must be 0-255 and source any, exception, hardware or software"}};

    std::vector<I386_Interrupt_Breakpoint>* items = m_core->GetI386()->GetInterruptBreakpoints();
    bool found = false;

    for (size_t i = 0; i < items->size(); i++)
    {
        if ((*items)[i].vector == vector && (*items)[i].source == index)
        {
            (*items)[i].enabled = enabled;
            found = true;
        }
    }

    return {{"success", true}, {"found", found}, {"enabled", enabled}, {"vector", hex_text(vector, 2)},
        {"source", source}};
}

json DebugAdapter::EnableIRQBreakpoint(int irq, bool enabled)
{
    if (irq < 0 || irq > 15)
        return {{"error", "irq must be 0-15"}};

    bool found = m_core->GetI386()->IsIRQBreakpoint(irq);
    m_core->GetI386()->EnableIRQBreakpoint(irq, enabled);
    return {{"success", true}, {"found", found}, {"enabled", enabled}, {"irq", irq}};
}

// Like Disable All in the debugger, every breakpoint keeps its own enabled state
json DebugAdapter::SetBreakpointsActive(bool active)
{
    emu_debug_disable_breakpoints = !active;

    if (active)
        emu_debug_enable();

    return {{"success", true}, {"active", active}};
}

static int parse_interrupt_source(const std::string& source)
{
    for (int i = 0; i < I386_INTERRUPT_SOURCE_COUNT; i++)
    {
        if (source == to_lower_ascii(k_debug_interrupt_sources[i]))
            return i;
    }

    return -1;
}

json DebugAdapter::SetInterruptBreakpoint(int vector, const std::string& source)
{
    int index = parse_interrupt_source(source);

    if (vector < 0 || vector > 0xFF || index < 0)
        return {{"error", "vector must be 0-255 and source any, exception, hardware or software"}};

    m_core->GetI386()->AddInterruptBreakpoint((u8)vector, (u8)index);
    emu_debug_enable();
    char name[16];
    char description[64];
    gui_debug_i386_vector_name((u8)vector, name, sizeof(name), description, sizeof(description));

    return {{"success", true}, {"vector", hex_text(vector, 2)}, {"vector_name", name},
        {"vector_description", description}, {"source", source}};
}

json DebugAdapter::ClearInterruptBreakpoint(int vector, const std::string& source)
{
    int index = parse_interrupt_source(source);

    if (vector < 0 || vector > 0xFF || index < 0)
        return {{"error", "vector must be 0-255 and source any, exception, hardware or software"}};

    bool removed = m_core->GetI386()->RemoveInterruptBreakpoint((u8)vector, (u8)index);
    return {{"success", true}, {"removed", removed}, {"vector", hex_text(vector, 2)}, {"source", source}};
}

json DebugAdapter::ListInterruptBreakpoints()
{
    json list = json::array();
    std::vector<I386_Interrupt_Breakpoint>* items = m_core->GetI386()->GetInterruptBreakpoints();

    for (size_t i = 0; i < items->size(); i++)
    {
        const I386_Interrupt_Breakpoint& item = (*items)[i];
        char name[16];
        char description[64];
        gui_debug_i386_vector_name(item.vector, name, sizeof(name), description, sizeof(description));
        list.push_back({{"enabled", item.enabled}, {"vector", hex_text(item.vector, 2)}, {"vector_name", name},
            {"vector_description", description},
            {"source", to_lower_ascii(k_debug_interrupt_sources[item.source % I386_INTERRUPT_SOURCE_COUNT])}});
    }

    return {{"interrupt_breakpoints", list}, {"count", list.size()}};
}

json DebugAdapter::SetIRQBreakpoint(int irq)
{
    if (irq < 0 || irq > 15)
        return {{"error", "irq must be 0-15"}};

    m_core->GetI386()->SetIRQBreakpoint(irq, true);
    emu_debug_enable();
    return {{"success", true}, {"irq", irq}, {"irq_name", k_debug_irq_sources[irq]}};
}

json DebugAdapter::ClearIRQBreakpoint(int irq)
{
    if (irq < 0 || irq > 15)
        return {{"error", "irq must be 0-15"}};

    bool removed = m_core->GetI386()->IsIRQBreakpoint(irq);
    m_core->GetI386()->SetIRQBreakpoint(irq, false);
    return {{"success", true}, {"removed", removed}, {"irq", irq}};
}

json DebugAdapter::ListIRQBreakpoints()
{
    json list = json::array();

    for (int i = 0; i < 16; i++)
    {
        if (m_core->GetI386()->IsIRQBreakpoint(i))
            list.push_back({{"irq", i}, {"irq_name", k_debug_irq_sources[i]},
                {"enabled", m_core->GetI386()->IsIRQBreakpointEnabled(i)}});
    }

    return {{"irq_breakpoints", list}, {"count", list.size()}};
}

json DebugAdapter::GetBreakpointHit()
{
    I386_Breakpoint_Hit hit;

    if (!m_core->GetI386()->GetBreakpointHit(hit))
        return json();

    if (hit.interrupt)
    {
        char name[16];
        char description[64];
        gui_debug_i386_vector_name(hit.vector, name, sizeof(name), description, sizeof(description));
        json result = {{"kind", "interrupt"}, {"vector", hex_text(hit.vector, 2)}, {"vector_name", name},
            {"vector_description", description},
            {"source", to_lower_ascii(k_debug_interrupt_sources[hit.source % I386_INTERRUPT_SOURCE_COUNT])}};

        if (hit.line < 16)
        {
            result["irq"] = hit.line;
            result["irq_name"] = k_debug_irq_sources[hit.line];
        }

        const char* function = hit.source == I386_INTERRUPT_SOFTWARE ?
            gui_debug_i386_interrupt_function(hit.vector, hit.ax) : NULL;

        if (IsValidPointer(function))
            result["function"] = function;

        return result;
    }

    u8 space = hit.space % I386_BREAKPOINT_SPACE_COUNT;
    json result = {
        {"kind", breakpoint_type_name(hit.type)},
        {"space", k_mcp_breakpoint_spaces[space]},
        {"address", breakpoint_address_text(hit.address, space)}
    };

    if (hit.type != I386_BREAKPOINT_EXECUTE)
        result["size"] = hit.size;

    if (hit.dma)
        result["dma"] = true;

    if (space == I386_BREAKPOINT_IO && IsValidPointer(gui_debug_port_label((u16)hit.address)))
        result["port_name"] = gui_debug_port_label((u16)hit.address);

    return result;
}

json DebugAdapter::ListMemoryAreas()
{
    json areas = json::array();
    int count = gui_debug_memory_get_area_count();

    for (int i = 0; i < count; i++)
    {
        GuiDebugMemoryArea area;

        if (!gui_debug_memory_get_area_at(i, area) || area.size == 0)
            continue;

        json flags = json::array();

        for (int f = 0; f < (int)(sizeof(k_mcp_area_flags) / sizeof(k_mcp_area_flags[0])); f++)
        {
            if (IS_SET_BIT(area.flags, f))
                flags.push_back(k_mcp_area_flags[f]);
        }

        json item = {
            {"id", area.id},
            {"name", area.name},
            {"size", area.size},
            {"unit_size", 1},
            {"flags", flags}
        };

        if ((area.flags & (GT_DEBUG_REGION_MAPPED | GT_DEBUG_REGION_OVERLAY)) != 0)
            item["physical_base"] = Hex32(area.physical_base);

        if (area.source.space == GT_DEBUG_MEMORY_REGION)
        {
            const char* group = gui_debug_memory_region_group(area.source.region);
            const char* description = gui_debug_memory_region_description(area.source.region);

            if (IsValidPointer(group))
                item["group"] = group;

            if (IsValidPointer(description))
                item["description"] = description;
        }
        else
            item["group"] = "address_space";

        areas.push_back(item);
    }

    return {{"areas", areas}, {"count", areas.size()}};
}

bool DebugAdapter::GetMemoryArea(int area, GuiDebugMemoryArea& info, std::string& error)
{
    if (!gui_debug_memory_get_area(area, info))
    {
        error = "Invalid memory area " + std::to_string(area) + ", use list_memory_areas";
        return false;
    }

    return true;
}

json DebugAdapter::ReadMemory(int area, const std::string& offset_text, size_t size)
{
    GuiDebugMemoryArea info;
    std::string error;
    u32 offset = 0;

    if (!GetMemoryArea(area, info, error) || !ParseAreaOffset(info, offset_text, offset, error))
        return {{"error", error}};

    if (size == 0 || size > (size_t)k_mcp_max_read_size)
        return {{"error", "size must be 1-65536 bytes"}};

    if ((u64)offset >= info.size)
        return {{"error", "offset is outside the memory area"}};

    if ((u64)offset + size > info.size)
        size = (size_t)(info.size - offset);

    std::vector<u8> data(size);
    std::vector<GT_Debug_Memory_Status> status(size);
    GT_Debug_Memory_Address address = info.source;
    address.address = offset;
    gui_debug_memory_read(address, &data[0], &status[0], (u32)size);

    std::ostringstream hex;
    int unavailable = 0;

    for (size_t i = 0; i < size; i++)
    {
        if (i > 0)
            hex << " ";

        if (status[i] == GT_DEBUG_MEMORY_VALID || status[i] == GT_DEBUG_MEMORY_READ_ONLY)
            hex << std::hex << std::uppercase << std::setfill('0') << std::setw(2) << (int)data[i];
        else
        {
            hex << "??";
            unavailable++;
        }
    }

    json result = {
        {"area", area},
        {"offset", FormatAreaOffset(info, offset)},
        {"size", size},
        {"data", hex.str()}
    };

    if (unavailable > 0)
    {
        result["unavailable_bytes"] = unavailable;
        result["note"] = "?? marks unmapped bytes or bytes that cannot be read without side effects";
    }

    return result;
}

json DebugAdapter::WriteMemory(int area, const std::string& offset_text, const std::vector<u8>& data)
{
    GuiDebugMemoryArea info;
    std::string error;
    u32 offset = 0;

    if (!GetMemoryArea(area, info, error) || !ParseAreaOffset(info, offset_text, offset, error))
        return {{"error", error}};

    if (info.source.space == GT_DEBUG_MEMORY_IO)
        return {{"error", "The I/O PORTS area is read-only, writes would have side effects"}};

    if (data.empty())
        return {{"error", "bytes is empty"}};

    if ((u64)offset + data.size() > info.size)
        return {{"error", "write goes past the end of the memory area"}};

    GT_Debug_Memory_Address address = info.source;
    address.address = offset;

    if (!gui_debug_memory_write(address, &data[0], (u32)data.size()))
        return {{"error", "Write rejected: the range is read-only, unmapped or unavailable"}};

    return {{"success", true}, {"area", area}, {"offset", FormatAreaOffset(info, offset)},
        {"bytes_written", data.size()}};
}

json DebugAdapter::WriteIOPort(u32 port, u32 value, int size)
{
    if (emu_is_empty())
        return {{"error", "Emulator is powered off"}};

    if ((size != 8) && (size != 16) && (size != 32))
        return {{"error", "size must be 8, 16 or 32"}};

    if (port + (u32)(size / 8) > 0x10000)
        return {{"error", "port must be 0-FFFF and the write must end by FFFF"}};

    if ((size < 32) && ((value >> size) != 0))
        return {{"error", "value must fit in " + std::to_string(size) + " bits"}};

    m_core->DebugWritePort((u16)port, value, size);

    return {{"success", true}, {"port", Hex(port, 4)}, {"value", Hex(value, size / 4)}, {"size", size}};
}

json DebugAdapter::TranslateAddress(const std::string& text)
{
    McpAddress address;
    std::string error;

    if (!ParseAddress(text, address, error))
        return {{"error", error}};

    I386* cpu = m_core->GetI386();
    GT_Debug_Memory_Translation translation;
    memset(&translation, 0, sizeof(translation));
    bool translated = cpu->DebugTranslateLinear(address.linear, translation);
    json result;

    if (address.logical)
    {
        result["logical"] = Hex(address.segment, 4) + ":" + Hex32(address.offset);

        if (address.segment_register >= 0)
            result["segment_register"] = k_i386_sreg_names[address.segment_register];
    }

    result["linear"] = Hex32(address.linear);
    result["paging"] = (cpu->GetState()->cr0 & 0x80000000U) != 0;

    if (result["paging"].get<bool>())
    {
        result["pde_index"] = address.linear >> 22;
        result["pte_index"] = (address.linear >> 12) & 0x3FF;

        if (translation.page_directory_entry != 0)
        {
            u32 value = 0;
            u8 bytes[4];
            GT_Debug_Memory_Status status[4];
            GT_Debug_Memory_Address physical = debug_memory_address(GT_DEBUG_MEMORY_PHYSICAL, translation.page_directory_entry);
            gui_debug_memory_read(physical, bytes, status, 4);
            value = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | ((u32)bytes[3] << 24);
            result["pde_address"] = Hex32(translation.page_directory_entry);
            result["pde"] = Hex32(value);

            if (translation.page_table_entry != 0)
            {
                physical.address = translation.page_table_entry;
                gui_debug_memory_read(physical, bytes, status, 4);
                value = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | ((u32)bytes[3] << 24);
                result["pte_address"] = Hex32(translation.page_table_entry);
                result["pte"] = Hex32(value);
            }
        }

        if (translated)
        {
            u32 pte = translation.page_flags >> 12;
            u32 pde = translation.page_flags & 0xFFF;
            result["flags"] = {
                {"present", true},
                {"user", (pde & pte & 0x04) != 0},
                {"writable", (pde & pte & 0x02) != 0},
                {"accessed", (pte & 0x20) != 0},
                {"dirty", (pte & 0x40) != 0}
            };
        }
    }

    if (!translated)
    {
        result["success"] = false;
        result["reason"] = translation.reason;
        return result;
    }

    result["success"] = true;
    result["physical"] = Hex32(translation.physical);

    if (translation.bus_valid)
        result["bus"] = Hex32(translation.bus);

    if (translation.region_valid)
    {
        result["region"] = translation.region_name;
        result["region_offset"] = Hex32(translation.region_offset);
    }

    return result;
}

json DebugAdapter::SelectMemoryRange(int area, u32 start_address, u32 end_address)
{
    GuiDebugMemoryArea info;
    std::string error;

    if (!GetMemoryArea(area, info, error))
        return {{"error", error}};

    if (start_address > end_address)
        std::swap(start_address, end_address);

    if ((u64)end_address >= info.size)
        return {{"error", "Selection range outside memory area"}};

    if (!gui_debug_memory_select_range(info.source, start_address, end_address))
        return {{"error", "Unable to apply memory selection"}};

    return {
        {"success", true},
        {"area", area},
        {"start_address", FormatAreaOffset(info, start_address)},
        {"end_address", FormatAreaOffset(info, end_address)}
    };
}

json DebugAdapter::GetMemorySelection(int area)
{
    GuiDebugMemoryArea info;
    std::string error;

    if (!GetMemoryArea(area, info, error))
        return {{"error", error}};

    u32 start = 0;
    u32 end = 0;
    json result = {{"area", area}};

    if (gui_debug_memory_get_selection(info.source, start, end))
    {
        result["selected"] = true;
        result["start"] = FormatAreaOffset(info, start);
        result["end"] = FormatAreaOffset(info, end);
        result["size"] = (u64)end - start + 1;
    }
    else
    {
        result["selected"] = false;
        result["size"] = 0;
    }

    return result;
}

json DebugAdapter::AddMemoryBookmark(int area, u32 address, const std::string& name)
{
    GuiDebugMemoryArea info;
    std::string error;

    if (!GetMemoryArea(area, info, error))
        return {{"error", error}};

    if ((u64)address >= info.size)
        return {{"error", "Bookmark address outside memory area"}};

    GT_Debug_Memory_Address bookmark = info.source;
    bookmark.address = address;
    gui_debug_memory_add_bookmark(bookmark, address, name.c_str());

    std::vector<GuiDebugMemoryBookmark> bookmarks;
    gui_debug_memory_get_bookmarks(info.source, bookmarks);
    std::string stored = name;

    for (size_t i = 0; i < bookmarks.size(); i++)
    {
        if (bookmarks[i].address.address == address)
            stored = bookmarks[i].name;
    }

    return {{"success", true}, {"area", area}, {"address", FormatAreaOffset(info, address)}, {"name", stored}};
}

json DebugAdapter::RemoveMemoryBookmark(int area, u32 address)
{
    GuiDebugMemoryArea info;
    std::string error;

    if (!GetMemoryArea(area, info, error))
        return {{"error", error}};

    GT_Debug_Memory_Address bookmark = info.source;
    bookmark.address = address;
    bool removed = gui_debug_memory_remove_bookmark(bookmark);

    return {{"success", true}, {"removed", removed}, {"area", area}, {"address", FormatAreaOffset(info, address)}};
}

json DebugAdapter::ListMemoryBookmarks(int area)
{
    GuiDebugMemoryArea info;
    std::string error;

    if (!GetMemoryArea(area, info, error))
        return {{"error", error}};

    std::vector<GuiDebugMemoryBookmark> bookmarks;
    gui_debug_memory_get_bookmarks(info.source, bookmarks);
    json items = json::array();

    for (size_t i = 0; i < bookmarks.size(); i++)
    {
        items.push_back({
            {"address", FormatAreaOffset(info, bookmarks[i].address.address)},
            {"name", bookmarks[i].name}
        });
    }

    return {{"area", area}, {"bookmarks", items}, {"count", items.size()}};
}

json DebugAdapter::AddMemoryWatch(int area, u32 address, const std::string& notes, int size, bool freeze)
{
    GuiDebugMemoryArea info;
    std::string error;

    if (!GetMemoryArea(area, info, error))
        return {{"error", error}};

    if ((u64)address >= info.size)
        return {{"error", "Watch address outside memory area"}};

    GT_Debug_Memory_Address watch = info.source;
    watch.address = address;

    if (!gui_debug_memory_add_watch(watch, notes.c_str(), size / 8, freeze))
        return {{"error", "Unable to add memory watch, size must be 8, 16, 32 or 64"}};

    if (freeze)
        emu_debug_enable();

    std::vector<GuiDebugMemoryWatch> watches;
    gui_debug_memory_get_watches(info.source, watches);
    std::string stored = notes;

    for (size_t i = 0; i < watches.size(); i++)
    {
        if (watches[i].address.address == address)
            stored = watches[i].name;
    }

    return {{"success", true}, {"area", area}, {"address", FormatAreaOffset(info, address)}, {"notes", stored},
        {"size", size}, {"frozen", freeze}};
}

json DebugAdapter::RemoveMemoryWatch(int area, u32 address)
{
    GuiDebugMemoryArea info;
    std::string error;

    if (!GetMemoryArea(area, info, error))
        return {{"error", error}};

    GT_Debug_Memory_Address watch = info.source;
    watch.address = address;
    bool removed = gui_debug_memory_remove_watch(watch);

    return {{"success", true}, {"removed", removed}, {"area", area}, {"address", FormatAreaOffset(info, address)}};
}

json DebugAdapter::ListMemoryWatches(int area)
{
    GuiDebugMemoryArea info;
    std::string error;

    if (!GetMemoryArea(area, info, error))
        return {{"error", error}};

    std::vector<GuiDebugMemoryWatch> watches;
    gui_debug_memory_get_watches(info.source, watches);
    json items = json::array();

    for (size_t i = 0; i < watches.size(); i++)
    {
        json item = {
            {"address", FormatAreaOffset(info, watches[i].address.address)},
            {"notes", watches[i].name},
            {"size", watches[i].size * 8},
            {"frozen", watches[i].freeze}
        };

        if (watches[i].valid)
        {
            std::ostringstream value;
            value << std::hex << std::uppercase << std::setfill('0') << std::setw(watches[i].size * 2) <<
                (unsigned long long)watches[i].value;
            item["value"] = value.str();
        }
        else
            item["value"] = json();

        items.push_back(item);
    }

    return {{"area", area}, {"watches", items}, {"count", items.size()}};
}

json DebugAdapter::MemorySearchCapture(int area, const json& arguments)
{
    GuiDebugMemoryArea info;
    std::string error;
    u32 start = 0;
    u32 size = 0;

    if (!GetMemoryArea(area, info, error) || !GetAreaRange(info, arguments, start, size, error))
        return {{"error", error}};

    int width = arguments.value("width", 8);

    if (width != 8 && width != 16 && width != 32)
        return {{"error", "width must be 8, 16 or 32"}};

    if (!gui_debug_memory_search_capture(info.source, start, size, width / 8))
        return {{"error", "Unable to capture the memory range"}};

    return {{"success", true}, {"area", area}, {"start", FormatAreaOffset(info, start)}, {"size", size},
        {"width", width}};
}

json DebugAdapter::MemorySearch(int area, const std::string& op, const std::string& compare_type, u64 compare_value,
    const std::string& data_type)
{
    GuiDebugMemoryArea info;
    std::string error;

    if (!GetMemoryArea(area, info, error))
        return {{"error", error}};

    int op_index = 0;

    if (op == "<") op_index = 0;
    else if (op == ">") op_index = 1;
    else if (op == "==") op_index = 2;
    else if (op == "!=") op_index = 3;
    else if (op == "<=") op_index = 4;
    else if (op == ">=") op_index = 5;
    else
        return {{"error", "Invalid operator"}};

    bool previous = compare_type == "previous";

    if (compare_type == "address")
    {
        if (compare_value >= info.size)
            return {{"error", "Compare address outside memory area"}};

        u8 bytes[4] = { };
        GT_Debug_Memory_Status status[4];
        GT_Debug_Memory_Address address = info.source;
        address.address = (u32)compare_value;
        gui_debug_memory_read(address, bytes, status, 4);
        compare_value = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | ((u64)bytes[3] << 24);
    }
    else if (!previous && compare_type != "value")
        return {{"error", "Invalid compare_type"}};

    std::vector<GuiDebugMemorySearchResult> results;
    int count = gui_debug_memory_search(info.source, op_index, previous, compare_value, data_type == "signed",
        results);

    if (count < 0)
        return {{"error", "No search captured in this area, call memory_search_capture first"}};

    json items = json::array();
    int max_results = MIN((int)results.size(), 1000);

    for (int i = 0; i < max_results; i++)
    {
        json item = json::array();
        item.push_back(FormatAreaOffset(info, results[i].address));

        if (data_type == "hex")
        {
            item.push_back(Hex((u32)results[i].current, 2));
            item.push_back(Hex((u32)results[i].previous, 2));
        }
        else
        {
            item.push_back(results[i].current);
            item.push_back(results[i].previous);
        }

        items.push_back(item);
    }

    json result = {{"area", area}, {"count", count}, {"fields", json::array({"address", "value", "previous"})},
        {"results", items}};

    if (count > max_results)
        result["total_matches"] = count;

    return result;
}

json DebugAdapter::MemoryFind(int area, const std::string& value, bool text, bool case_sensitive,
    const json& arguments)
{
    GuiDebugMemoryArea info;
    std::string error;
    u32 start = 0;
    u32 size = 0;

    if (!GetMemoryArea(area, info, error) || !GetAreaRange(info, arguments, start, size, error))
        return {{"error", error}};

    if (value.empty())
        return {{"error", text ? "text is empty" : "hex_bytes is empty"}};

    std::vector<u8> pattern;

    if (text)
    {
        if (value.size() > 512)
            return {{"error", "text must not exceed 512 bytes"}};

        pattern.assign(value.begin(), value.end());
    }
    else
    {
        if (!parse_hex_bytes(value.c_str(), value.size(), &pattern, " \t\n\v\f\r") || pattern.empty())
            return {{"error", "hex_bytes must contain valid hex byte pairs"}};

        case_sensitive = true;
    }

    std::vector<u32> addresses;
    int count = gui_debug_memory_find(info.source, start, size, pattern, case_sensitive, addresses, 100);

    if (count < 0)
        return {{"error", "Pattern does not fit in the searched range"}};

    json items = json::array();

    for (size_t i = 0; i < addresses.size(); i++)
        items.push_back(FormatAreaOffset(info, addresses[i]));

    json result = {{"area", area}, {"count", count}, {"addresses", items}};

    if (count > 100)
        result["total_matches"] = count;

    return result;
}

json DebugAdapter::GetI386Status()
{
    I386* cpu = m_core->GetI386();
    I386_State state;
    cpu->CopyState(state);

    const I386_Segment& cs = state.segments[I386_SEGMENT_CS];
    const I386_Segment& ss = state.segments[I386_SEGMENT_SS];
    bool code32 = (cs.attributes & I386_SEGMENT_DEFAULT_32) != 0;
    bool stack32 = (ss.attributes & I386_SEGMENT_DEFAULT_32) != 0;
    json status;

    for (int i = 0; i < I386_REG_COUNT; i++)
        status[to_lower_ascii(k_i386_reg32_names[i])] = Hex32(state.registers[i].value);

    status["eip"] = Hex32(state.eip);
    status["eflags"] = Hex32(state.eflags);

    json flags;

    for (size_t i = 0; i < sizeof(k_mcp_eflags) / sizeof(k_mcp_eflags[0]); i++)
        flags[k_mcp_eflags[i].name] = (state.eflags & k_mcp_eflags[i].mask) != 0;

    // On a 386 these bits don't exist, and the 386DX reads CR0 bits 5-30 as 1
    if (cpu->IsI486())
        flags["ac"] = (state.eflags & I386_FLAG_AC) != 0;

    status["flags"] = flags;
    status["cs_eip"] = Hex(cs.selector, 4) + ":" + Hex(state.eip, code32 ? 8 : 4);
    status["ss_esp"] = Hex(ss.selector, 4) + ":" + Hex(state.registers[I386_REG_ESP].value, stack32 ? 8 : 4);

    GT_Debug_Memory_Translation pc;
    memset(&pc, 0, sizeof(pc));
    cpu->DebugTranslateLogical(I386_SEGMENT_CS, state.eip, pc);
    status["linear_pc"] = pc.linear_valid ? json(Hex32(pc.linear)) : json(NULL);
    status["physical_pc"] = pc.physical_valid ? json(Hex32(pc.physical)) : json(NULL);

    status["cr0"] = Hex32(state.cr0);
    status["cr2"] = Hex32(state.cr2);
    status["cr3"] = Hex32(state.cr3);

    if (cpu->IsI586())
    {
        u64 tsc = cpu->GetTimeStamp();
        status["cr4"] = Hex32(state.cr4);
        status["tsc"] = Hex32((u32)(tsc >> 32)) + Hex32((u32)tsc);
    }

    json cr0_flags;

    for (size_t i = 0; i < sizeof(k_mcp_cr0_flags) / sizeof(k_mcp_cr0_flags[0]); i++)
        cr0_flags[k_mcp_cr0_flags[i].name] = (state.cr0 & k_mcp_cr0_flags[i].mask) != 0;

    for (size_t i = 0; cpu->IsI486() && (i < sizeof(k_mcp_cr0_486_flags) / sizeof(k_mcp_cr0_486_flags[0])); i++)
        cr0_flags[k_mcp_cr0_486_flags[i].name] = (state.cr0 & k_mcp_cr0_486_flags[i].mask) != 0;

    status["cr0_flags"] = cr0_flags;
    status["mode"] = to_lower_ascii(gui_debug_execution_mode_name(state.execution_mode));
    status["cpl"] = state.current_privilege_level;
    status["iopl"] = (state.eflags & I386_FLAG_IOPL) >> 12;
    status["code_size"] = code32 ? 32 : 16;
    status["stack_size"] = stack32 ? 32 : 16;

    // Only exceptions the CPU raised, interrupts and INT n don't replace it
    const I386_Exception_Info& exception = cpu->GetLastException();

    if (!exception.valid)
        status["last_exception"] = json();
    else
    {
        char name[16];
        char description[64];
        gui_debug_i386_vector_name(exception.vector, name, sizeof(name), description, sizeof(description));
        status["last_exception"] = {
            {"vector", Hex(exception.vector, 2)},
            {"name", name},
            {"description", description},
            {"return_address", Hex(exception.cs, 4) + ":" + Hex32(exception.eip)}
        };

        if (exception.has_error_code)
            status["last_exception"]["error_code"] = Hex(exception.error_code, 4);
    }

    status["halted"] = state.halted;
    status["shutdown"] = state.shutdown;

    json segments = json::array();

    for (int i = 0; i < I386_SEGMENT_COUNT; i++)
    {
        int index = k_mcp_segment_order[i];
        const I386_Segment& segment = state.segments[index];
        segments.push_back({
            {"name", k_i386_sreg_names[index]},
            {"selector", Hex(segment.selector, 4)},
            {"base", Hex32(segment.base)},
            {"limit", Hex32(segment.limit)},
            {"access", Hex(segment.attributes, 4)},
            {"dpl", segment.dpl},
            {"present", (segment.attributes & I386_SEGMENT_PRESENT) != 0},
            {"size", (segment.attributes & I386_SEGMENT_DEFAULT_32) != 0 ? 32 : 16}
        });
    }

    status["segments"] = segments;
    status["gdtr"] = {{"base", Hex32(state.gdtr.base)}, {"limit", Hex(state.gdtr.limit, 4)}};
    status["idtr"] = {{"base", Hex32(state.idtr.base)}, {"limit", Hex(state.idtr.limit, 4)}};
    status["ldtr"] = {{"selector", Hex(state.ldtr.selector, 4)}, {"base", Hex32(state.ldtr.base)},
        {"limit", Hex32(state.ldtr.limit)}, {"access", Hex(state.ldtr.attributes, 4)}, {"dpl", state.ldtr.dpl}};
    status["tr"] = {{"selector", Hex(state.task_register.selector, 4)}, {"base", Hex32(state.task_register.base)},
        {"limit", Hex32(state.task_register.limit)}, {"access", Hex(state.task_register.attributes, 4)},
        {"dpl", state.task_register.dpl}};
    status["debug_registers"] = {
        {"dr0", Hex32(state.debug_registers[0])}, {"dr1", Hex32(state.debug_registers[1])},
        {"dr2", Hex32(state.debug_registers[2])}, {"dr3", Hex32(state.debug_registers[3])},
        {"dr6", Hex32(state.debug_registers[6])}, {"dr7", Hex32(state.debug_registers[7])}
    };
    status["test_registers"] = {{"tr6", Hex32(state.test_registers[0])}, {"tr7", Hex32(state.test_registers[1])}};

    if (cpu->IsI486() && !cpu->IsI586())
    {
        const u32* cache = cpu->GetCacheTestRegisters();
        status["test_registers"]["tr3"] = Hex32(cache[0]);
        status["test_registers"]["tr4"] = Hex32(cache[1]);
        status["test_registers"]["tr5"] = Hex32(cache[2]);
    }

    if (cpu->IsI586())
    {
        status["test_registers"] = json();
        json msrs = json::object();

        for (u32 i = 0; i < I386_MSR_COUNT; i++)
        {
            u64 value = 0;

            if (cpu->PeekMSR(i, value))
                msrs[Hex(i, 2)] = Hex32((u32)(value >> 32)) + Hex32((u32)value);
        }

        status["msrs"] = msrs;
    }
    status["fpu"] = m_core->GetMachineConfig().fpu ? GetX87Status() : json();

    return status;
}

json DebugAdapter::GetX87Status()
{
    X87* fpu = m_core->GetX87();
    X87::X87_State* state = fpu->GetState();
    u16 tags = fpu->GetTagWord();
    int top = (state->status >> 11) & 7;
    json stack = json::array();

    for (int i = 0; i < X87_REGISTER_COUNT; i++)
    {
        int physical = (top + i) & 7;
        int tag = (tags >> (physical * 2)) & 3;
        const X87::X87_Register& value = state->registers[physical];
        char text[64];
        gui_debug_x87_format_value(value.sign_exponent, value.significand, text, sizeof(text));
        stack.push_back({
            {"st", i},
            {"register", physical},
            {"tag", to_lower_ascii(gui_debug_x87_tag_name(tag))},
            {"raw", Hex(value.sign_exponent, 4) + Hex((u32)(value.significand >> 32), 8) + Hex((u32)value.significand, 8)},
            {"value", tag == 3 ? json() : json(text)}
        });
    }

    u16 control = state->control;
    u16 status = state->status;

    return {
        {"control", Hex(control, 4)},
        {"masks", {{"im", (control & 0x01) != 0}, {"dm", (control & 0x02) != 0}, {"zm", (control & 0x04) != 0},
            {"om", (control & 0x08) != 0}, {"um", (control & 0x10) != 0}, {"pm", (control & 0x20) != 0}}},
        {"precision", to_lower_ascii(gui_debug_x87_precision_name(control))},
        {"rounding", to_lower_ascii(gui_debug_x87_rounding_name(control))},
        {"status", Hex(status, 4)},
        {"top", top},
        {"conditions", {{"c0", (status & 0x0100) != 0}, {"c1", (status & 0x0200) != 0},
            {"c2", (status & 0x0400) != 0}, {"c3", (status & 0x4000) != 0}}},
        {"exceptions", {{"ie", (status & 0x01) != 0}, {"de", (status & 0x02) != 0}, {"ze", (status & 0x04) != 0},
            {"oe", (status & 0x08) != 0}, {"ue", (status & 0x10) != 0}, {"pe", (status & 0x20) != 0},
            {"sf", (status & 0x40) != 0}, {"es", (status & 0x80) != 0}, {"busy", (status & 0x8000) != 0}}},
        {"tag", Hex(tags, 4)},
        {"stack", stack},
        {"last_instruction", Hex(state->instruction_selector, 4) + ":" + Hex32(state->instruction_offset)},
        {"last_opcode", Hex(0xD8 | ((state->opcode >> 8) & 7), 2) + " " + Hex(state->opcode & 0xFF, 2)},
        {"last_operand", Hex(state->operand_selector, 4) + ":" + Hex32(state->operand_offset)}
    };
}

json DebugAdapter::WriteI386Register(const std::string& name, u32 value)
{
    struct Named_Register
    {
        const char* name;
        u16 id;
    };

    static const Named_Register k_registers[] =
    {
        { "EIP", I386RegId_EIP }, { "EFLAGS", I386RegId_EFLAGS }, { "CR0", I386RegId_CR0 }, { "CR2", I386RegId_CR2 },
        { "CR3", I386RegId_CR3 }, { "CR4", I386RegId_CR4 }, { "DR0", I386RegId_DR0 }, { "DR1", I386RegId_DR1 },
        { "DR2", I386RegId_DR2 }, { "DR3", I386RegId_DR3 }, { "DR4", I386RegId_DR4 }, { "DR5", I386RegId_DR5 },
        { "DR6", I386RegId_DR6 }, { "DR7", I386RegId_DR7 }, { "TR3", I386RegId_TR3 }, { "TR4", I386RegId_TR4 },
        { "TR5", I386RegId_TR5 }, { "TR6", I386RegId_TR6 }, { "TR7", I386RegId_TR7 }, { "GDTR_BASE", I386RegId_GDTRBase },
        { "GDTR_LIMIT", I386RegId_GDTRLimit }, { "IDTR_BASE", I386RegId_IDTRBase },
        { "IDTR_LIMIT", I386RegId_IDTRLimit }, { "LDTR", I386RegId_LDTRSelector }, { "TR", I386RegId_TRSelector }
    };

    I386* cpu = m_core->GetI386();
    std::string reg = to_upper_ascii(name);
    int id = -1;

    for (int i = 0; i < I386_REG_COUNT; i++)
    {
        if (reg == k_i386_reg32_names[i])
            id = I386RegId_EAX + i;
    }

    for (int i = 0; i < I386_SEGMENT_COUNT; i++)
    {
        if (reg == k_i386_sreg_names[i])
            id = I386RegId_SegmentSelectorBase + i;
    }

    for (size_t i = 0; i < sizeof(k_registers) / sizeof(k_registers[0]); i++)
    {
        if (reg == k_registers[i].name)
            id = k_registers[i].id;
    }

    bool limit = (id == I386RegId_GDTRLimit) || (id == I386RegId_IDTRLimit);
    bool cache_test = (id == I386RegId_TR3) || (id == I386RegId_TR4) || (id == I386RegId_TR5);

    if ((id < 0) || ((id == I386RegId_CR4) && !cpu->IsI586()) || (cache_test && !cpu->IsI486()) || (limit && (value > 0xFFFF)))
        return {{"error", "Invalid register name or value, use EAX-EDI, EIP, EFLAGS, CR0, CR2, CR3, CR4 (Pentium), DR0-DR7, "
            "TR3-TR5 (486), TR6, TR7, CS-GS, LDTR, TR, GDTR_BASE, GDTR_LIMIT, IDTR_BASE or IDTR_LIMIT (limits are 16-bit)"}};

    char error[GT_DEBUG_MEMORY_REASON_SIZE];

    if (!gui_debug_i386_write_register((u16)id, value, error, sizeof(error)))
        return {{"error", error}};

    return {{"success", true}, {"register", reg}, {"value", Hex32(value)}};
}

static void flat_code_segment(I386_Segment& code)
{
    code.selector = 0;
    code.base = 0;
    code.limit = 0xFFFFFFFF;
    code.attributes = (code.attributes & I386_SEGMENT_DEFAULT_32) | I386_SEGMENT_PRESENT | I386_SEGMENT_READABLE |
        I386_SEGMENT_EXECUTABLE;
}

static bool block_code_segment(u32 linear, I386_Segment& code)
{
    if (linear > 0x10FFEF)
        return false;

    code.selector = linear > 0xFFFFF ? 0xFFFF : (u16)((linear >> 4) & 0xF000);
    code.base = (u32)code.selector << 4;
    code.limit = 0xFFFF;
    return true;
}

json DebugAdapter::GetDisassembly(const McpAddress& start, u32 end_address, int count, int code_size,
    bool resolve_symbols, bool detailed)
{
    I386* cpu = m_core->GetI386();
    I386_State* state = cpu->GetState();
    I386_Segment code = state->segments[I386_SEGMENT_CS];
    u32 start_address = start.linear;
    bool block_segments = false;
    bool flat = false;
    bool past_end = false;

    if (start.logical)
    {
        char error[128];

        if (start.segment_register >= 0)
            code = state->segments[start.segment_register];
        else if (!gui_debug_i386_load_segment(*state, I386_SEGMENT_CS, start.segment, code, error, sizeof(error)))
            return {{"error", error}};

        if ((code.attributes & (I386_SEGMENT_EXPAND_DOWN | I386_SEGMENT_EXECUTABLE)) == I386_SEGMENT_EXPAND_DOWN)
            return {{"error", "An expand-down segment holds no code; give a code segment or a linear address"}};
    }
    else if (start_address - code.base > code.limit)
    {
        block_segments = state->execution_mode != I386_MODE_PROTECTED && block_code_segment(start_address, code);
        flat = !block_segments;
    }

    if (flat)
        flat_code_segment(code);

    if (code_size == 16)
        code.attributes &= ~I386_SEGMENT_DEFAULT_32;
    else if (code_size == 32)
        code.attributes |= I386_SEGMENT_DEFAULT_32;

    u32 address = start_address;
    json lines = json::array();

    // A passive decode, so the GUI disassembler and its labels don't change
    while ((count > 0 ? (int)lines.size() < count : address <= end_address) &&
        (int)lines.size() < k_mcp_max_disassembly_lines)
    {
        if (block_segments && !flat && !block_code_segment(address, code))
        {
            flat = true;
            flat_code_segment(code);
        }

        u32 eip = address - code.base;
        I386_Disassembler_Record decoded;
        I386_Disassembler_Record* record = eip <= code.limit && cpu->DisassemblePassive(code, eip, decoded) ?
            &decoded : NULL;

        if (!IsValidPointer(record) || record->name[0] == 0 || record->size <= 0)
        {
            u8 value = 0;
            bool readable = cpu->TryPeekLinear(address, value);
            json unknown = {{"linear", Hex32(address)}, {"bytes", readable ? Hex(value, 2) : ""}, {"mnemonic", "??"},
                {"operands", ""}, {"length", 1}};

            if (!flat && eip <= code.limit)
                unknown["logical"] = Hex(code.selector, 4) + ":" +
                    Hex(eip, (code.attributes & I386_SEGMENT_DEFAULT_32) != 0 ? 8 : 4);

            lines.push_back(unknown);

            if (address == 0xFFFFFFFFU)
                break;

            address++;
            continue;
        }

        if (count <= 0 && (u64)address + (u32)record->size - 1 > end_address)
        {
            past_end = true;
            break;
        }

        char prefixes[128];
        char mnemonic[128];
        char operands[128];
        gui_debug_split_instruction(record->name, prefixes, sizeof(prefixes), mnemonic, sizeof(mnemonic), operands,
            sizeof(operands));

        json line = {
            {"linear", Hex32(record->linear)},
            {"bytes", record->bytes},
            {"mnemonic", mnemonic},
            {"operands", operands},
            {"length", record->size}
        };

        if (prefixes[0] != 0)
            line["prefixes"] = prefixes;

        if (!flat)
            line["logical"] = Hex(record->cs, 4) + ":" + Hex(record->eip, record->default32 ? 8 : 4);

        if (resolve_symbols && IsValidPointer(GetSymbolAt(record->linear)))
            line["symbol"] = GetSymbolAt(record->linear);

        if (detailed && !record->invalid)
        {
            int index = I386OpcodeIndex(record);
            u8 opcode = index < record->size ? record->opcodes[index] : 0;
            const char* flow = NULL;

            if (opcode == 0xCF)
                flow = "iret";
            else if (record->returns)
                flow = "return";
            else if (opcode == 0xCC || opcode == 0xCD || opcode == 0xCE || opcode == 0xF1)
                flow = "int";
            else if (record->subroutine)
                flow = "call";
            else if (record->jump)
                flow = record->unconditional ? "jump" : "conditional";

            if (IsValidPointer(flow))
                line["flow"] = flow;

            if (record->jump && record->jump_target_known)
            {
                json target = {{"linear", Hex32(record->jump_linear)}};

                if (IsValidPointer(GetSymbolAt(record->jump_linear)))
                    target["symbol"] = GetSymbolAt(record->jump_linear);

                line["target"] = target;
            }

            bool immediate_port = false;
            int port_operand = I386PortOperand(record, immediate_port);

            if (immediate_port && (port_operand >= 0))
            {
                u16 port = (u16)port_operand;
                const char* label = gui_debug_port_label(port);
                line["port"] = Hex(port, 4);

                if (IsValidPointer(label))
                    line["port_name"] = label;
            }

            int interrupt = I386InterruptVector(record);

            if (interrupt >= 0)
            {
                u8 vector = (u8)interrupt;
                char name[16];
                char description[64];
                gui_debug_i386_vector_name(vector, name, sizeof(name), description, sizeof(description));
                line["vector"] = Hex(vector, 2);
                line["vector_name"] = name;
                line["vector_description"] = description;

                // AX only names the function for the instruction about to run
                if (record->linear == m_core->GetI386()->GetCurrentLinearPC())
                {
                    I386_Debug_State state;
                    m_core->GetI386()->CopyDebugState(state);
                    const char* function = gui_debug_i386_interrupt_function(vector, state.eax);

                    if (IsValidPointer(function))
                        line["function"] = function;
                }
            }
        }

        lines.push_back(line);

        u32 next = address + (u32)record->size;

        if (next <= address)
            break;

        address = next;
    }

    json result = {
        {"start_address", Hex32(start_address)},
        {"code_size", (code.attributes & I386_SEGMENT_DEFAULT_32) != 0 ? 32 : 16},
        {"lines", lines},
        {"count", lines.size()}
    };

    if (count <= 0)
        result["end_address"] = Hex32(end_address);

    if (past_end)
        result["past_end"] = Hex32(address);

    if (block_segments)
        result["note"] = "The range is outside CS, decoded in the real-mode segment of its 64 KB block";
    else if (flat)
        result["note"] = "The range is outside CS, decoded as flat code with the selected size";

    return result;
}

json DebugAdapter::ListCallStack()
{
    I386* cpu = m_core->GetI386();
    const std::vector<I386_CallStackEntry>& entries = cpu->GetDisassemblerCallStack();
    static const char* kind_names[] = { "call", "interrupt", "interrupt", "exception" };
    json stack = json::array();

    for (int i = (int)entries.size() - 1; i >= 0; i--)
    {
        const I386_CallStackEntry& entry = entries[i];
        json item = {
            {"kind", kind_names[entry.type & 3]},
            {"from", {{"logical", FormatLogical(entry.src_cs, entry.src, entry.src_code32)},
                {"linear", Hex32(entry.src_linear)}}},
            {"to", {{"logical", FormatLogical(entry.dest_cs, entry.dest, entry.dest_code32)},
                {"linear", Hex32(entry.dest_linear)}}},
            {"return", {{"logical", FormatLogical(entry.back_cs, entry.back, entry.src_code32)},
                {"linear", Hex32(entry.back_linear)}}}
        };

        if (entry.type != I386_CALL)
        {
            item["vector"] = Hex(entry.vector, 2);
            item["source"] = entry.type == I386_CALL_SOFTWARE_INTERRUPT ? "software" :
                entry.type == I386_CALL_HARDWARE_INTERRUPT ? "hardware" : "exception";

            char name[16];
            char description[64];
            gui_debug_i386_vector_name(entry.vector, name, sizeof(name), description, sizeof(description));
            item["vector_name"] = name;
            item["vector_description"] = description;
        }

        if (IsValidPointer(GetSymbolAt(entry.dest_linear)))
            item["symbol"] = GetSymbolAt(entry.dest_linear);

        stack.push_back(item);
    }

    return {{"stack", stack}, {"depth", stack.size()}};
}

json DebugAdapter::AddDisassemblerBookmark(u32 address, const std::string& name)
{
    gui_debug_add_disassembler_bookmark(address, name.c_str());

    std::vector<DisassemblerBookmark>* bookmarks = gui_debug_get_disassembler_bookmarks();
    std::string stored = name;

    for (size_t i = 0; i < bookmarks->size(); i++)
    {
        if ((*bookmarks)[i].address == address)
            stored = (*bookmarks)[i].name;
    }

    return {{"success", true}, {"address", Hex32(address)}, {"name", stored}};
}

json DebugAdapter::RemoveDisassemblerBookmark(u32 address)
{
    bool removed = gui_debug_remove_disassembler_bookmark(address);
    return {{"success", true}, {"removed", removed}, {"address", Hex32(address)}};
}

json DebugAdapter::ListDisassemblerBookmarks()
{
    std::vector<DisassemblerBookmark>* bookmarks = gui_debug_get_disassembler_bookmarks();
    json items = json::array();

    for (size_t i = 0; i < bookmarks->size(); i++)
        items.push_back({{"address", Hex32((*bookmarks)[i].address)}, {"name", (*bookmarks)[i].name}});

    return {{"bookmarks", items}, {"count", items.size()}};
}

// Pages through user symbols, then automatic labels, an address with a user symbol doesn't list its label
json DebugAdapter::ListSymbols(const std::string& filter, int start, int count)
{
    json symbols = json::array();
    std::string needle = to_lower_ascii(filter);
    const std::map<u32, std::string>& users = gui_debug_get_user_symbols();
    std::map<u32, std::string>::const_iterator user;
    int total = 0;

    start = MAX(start, 0);
    count = CLAMP(count, 1, k_mcp_max_symbols);

    for (user = users.begin(); user != users.end(); user++)
    {
        if (!needle.empty() && to_lower_ascii(user->second).find(needle) == std::string::npos)
            continue;

        if (total >= start && (int)symbols.size() < count)
            symbols.push_back({{"address", Hex32(user->first)}, {"name", user->second}, {"type", "user"}});

        total++;
    }

    const std::map<u32, I386_Disassembler_Record>& records = m_core->GetI386()->GetDisassemblerRecords();
    std::map<u32, I386_Disassembler_Record>::const_iterator record;

    for (record = records.begin(); record != records.end(); record++)
    {
        if (record->second.auto_symbol[0] == 0 || users.find(record->first) != users.end())
            continue;

        if (!needle.empty() && to_lower_ascii(record->second.auto_symbol).find(needle) == std::string::npos)
            continue;

        if (total >= start && (int)symbols.size() < count)
        {
            symbols.push_back({
                {"address", Hex32(record->first)},
                {"name", record->second.auto_symbol},
                {"type", "automatic"}
            });
        }

        total++;
    }

    return {{"symbols", symbols}, {"count", symbols.size()}, {"start", start}, {"total", total},
        {"has_more", start + (int)symbols.size() < total}};
}

json DebugAdapter::AddSymbol(u32 address, const std::string& name)
{
    if (!gui_debug_add_user_symbol(address, name.c_str()))
        return {{"error", "Invalid symbol name: letters, digits, _ . @ ? $, not starting with a digit, up to 63 characters"}};

    return {{"success", true}, {"address", Hex32(address)}, {"name", name}};
}

json DebugAdapter::RemoveSymbol(u32 address)
{
    return {{"success", true}, {"removed", gui_debug_remove_user_symbol(address)}, {"address", Hex32(address)}};
}

json DebugAdapter::LoadSymbols(const std::string& file_path)
{
    int skipped = 0;
    int count = gui_debug_load_symbols(file_path.c_str(), &skipped);

    if (count < 0)
        return {{"error", "Unable to read " + file_path}};

    return {{"success", true}, {"file_path", file_path}, {"loaded", count}, {"skipped", skipped}};
}

// Exact names, or with partial a case-insensitive substring
json DebugAdapter::LookupSymbolByName(const std::string& name, bool partial)
{
    json matches = json::array();
    std::string needle = to_lower_ascii(name);
    const std::map<u32, std::string>& users = gui_debug_get_user_symbols();
    std::map<u32, std::string>::const_iterator user;

    for (user = users.begin(); user != users.end() && (int)matches.size() < k_mcp_max_symbols; user++)
    {
        bool match = partial ? to_lower_ascii(user->second).find(needle) != std::string::npos : name == user->second;

        if (match)
            matches.push_back({{"address", Hex32(user->first)}, {"name", user->second}, {"type", "user"}});
    }

    const std::map<u32, I386_Disassembler_Record>& records = m_core->GetI386()->GetDisassemblerRecords();
    std::map<u32, I386_Disassembler_Record>::const_iterator record;

    for (record = records.begin(); record != records.end() && (int)matches.size() < k_mcp_max_symbols; record++)
    {
        if (record->second.auto_symbol[0] == 0)
            continue;

        bool match = partial ? to_lower_ascii(record->second.auto_symbol).find(needle) != std::string::npos :
            name == record->second.auto_symbol;

        if (match)
        {
            matches.push_back({
                {"address", Hex32(record->first)},
                {"name", record->second.auto_symbol},
                {"type", "automatic"}
            });
        }
    }

    return {{"matches", matches}, {"count", matches.size()}};
}

json DebugAdapter::LookupSymbolAtAddress(u32 address)
{
    I386_Disassembler_Record* record = m_core->GetI386()->GetDisassemblerRecord(address);
    json result = {{"address", Hex32(address)}, {"found", false}};
    const char* user = gui_debug_get_user_symbol(address);

    if (IsValidPointer(user))
    {
        result["found"] = true;
        result["name"] = user;
        result["type"] = "user";
    }
    else if (IsValidPointer(record) && record->auto_symbol[0] != 0)
    {
        result["found"] = true;
        result["name"] = record->auto_symbol;
        result["type"] = "automatic";
    }

    return result;
}

json DebugAdapter::GetI386Descriptors(const std::string& table, int start, int count)
{
    GuiDebugDescriptorTable id = table == "gdt" ? GuiDebugDescriptorTable_GDT : table == "ldt" ? GuiDebugDescriptorTable_LDT :
        GuiDebugDescriptorTable_IDT;

    if (table != "gdt" && table != "ldt" && table != "idt")
        return {{"error", "table must be gdt, ldt or idt"}};

    I386_State* state = m_core->GetI386()->GetState();
    u32 total = gui_debug_i386_table_entry_count(id);
    bool ivt = id == GuiDebugDescriptorTable_IDT && gui_debug_i386_idt_is_ivt();
    count = CLAMP(count, 1, 256);
    json entries = json::array();

    for (u32 i = (u32)MAX(start, 0); i < total && (int)entries.size() < count; i++)
    {
        GuiDebugDescriptor descriptor;
        bool readable = gui_debug_i386_read_table_entry(id, i, descriptor);
        json entry = {{"index", i}};

        if (id != GuiDebugDescriptorTable_IDT)
            entry["selector"] = hex_text((i << 3) | (id == GuiDebugDescriptorTable_LDT ? 4 : 0), 4);
        else
        {
            char name[16];
            char description[64];
            gui_debug_i386_vector_name((u8)i, name, sizeof(name), description, sizeof(description));
            entry["vector_name"] = name;
            entry["vector_description"] = description;
        }

        if (!readable)
        {
            entry["available"] = false;
            entries.push_back(entry);
            continue;
        }

        if (ivt)
        {
            entry["target"] = hex_text(descriptor.gate_selector, 4) + ":" + hex_text(descriptor.gate_offset, 4);
            entry["linear"] = Hex32(descriptor.base);
            entries.push_back(entry);
            continue;
        }

        char type[16];
        char flags[16];
        gui_debug_i386_descriptor_type(descriptor, type, sizeof(type));
        gui_debug_i386_descriptor_flags(descriptor, flags, sizeof(flags));
        entry["raw"] = Hex32(descriptor.high) + Hex32(descriptor.low);
        entry["type"] = (descriptor.low | descriptor.high) == 0 ? "NULL" : type;
        entry["dpl"] = descriptor.dpl;
        entry["present"] = descriptor.present;
        entry["flags"] = flags;

        if (descriptor.gate)
        {
            u32 base = 0;
            u32 limit = 0;
            char reason[GT_DEBUG_MEMORY_REASON_SIZE];
            entry["target"] = hex_text(descriptor.gate_selector, 4) + ":" + Hex32(descriptor.gate_offset);

            if (descriptor.type != 0x05 &&
                gui_debug_i386_descriptor_base(descriptor.gate_selector, base, limit, reason, sizeof(reason)))
            {
                entry["target_linear"] = Hex32(base + descriptor.gate_offset);

                if (IsValidPointer(GetSymbolAt(base + descriptor.gate_offset)))
                    entry["symbol"] = GetSymbolAt(base + descriptor.gate_offset);
            }
        }
        else
        {
            entry["base"] = Hex32(descriptor.base);
            entry["limit"] = Hex32(descriptor.limit);
        }

        entries.push_back(entry);
    }

    u32 base = id == GuiDebugDescriptorTable_GDT ? state->gdtr.base : id == GuiDebugDescriptorTable_LDT ? state->ldtr.base :
        state->idtr.base;
    u32 limit = id == GuiDebugDescriptorTable_GDT ? state->gdtr.limit : id == GuiDebugDescriptorTable_LDT ?
        state->ldtr.limit : state->idtr.limit;

    return {
        {"table", table},
        {"format", ivt ? "real_mode_ivt" : "descriptors"},
        {"base", Hex32(base)},
        {"limit", Hex32(limit)},
        {"entry_count", total},
        {"entries", entries}
    };
}

static std::vector<std::pair<u32, u32> > present_page_entries(u32 table)
{
    std::vector<std::pair<u32, u32> > present;

    for (u32 i = 0; i < 1024; i++)
    {
        u32 entry = 0;

        if (gui_debug_i386_read_page_entry(table, i, entry) && ((entry & 1) != 0))
            present.push_back(std::make_pair(i, entry));
    }

    return present;
}

json DebugAdapter::GetPageDirectory(int index)
{
    I386_State* state = m_core->GetI386()->GetState();

    if ((state->cr0 & 0x80000000U) == 0)
        return {{"paging", false}, {"cr3", Hex32(state->cr3)}, {"note", "Paging is off: linear addresses are physical"}};

    u32 directory = state->cr3 & 0xFFFFF000U;
    json entries = json::array();
    char flags[16];

    if (index < 0)
    {
        std::vector<std::pair<u32, u32> > present = present_page_entries(directory);

        for (size_t p = 0; p < present.size(); p++)
        {
            u32 i = present[p].first;
            u32 entry = present[p].second;
            gui_debug_i386_page_flags(entry, flags, sizeof(flags));
            entries.push_back({{"index", hex_text(i, 3)}, {"linear_start", Hex32(i << 22)}, {"pde", Hex32(entry)},
                {"table", Hex32(entry & 0xFFFFF000U)}, {"flags", flags}});
        }

        return {{"paging", true}, {"cr3", Hex32(state->cr3)}, {"cr2", Hex32(state->cr2)}, {"present_entries", entries}};
    }

    if (index > 1023)
        return {{"error", "index must be 0-1023 (3FF)"}};

    u32 directory_entry = 0;

    if (!gui_debug_i386_read_page_entry(directory, (u32)index, directory_entry) || (directory_entry & 1) == 0)
        return {{"error", "Page-directory entry " + hex_text(index, 3) + " is not present"}};

    std::vector<std::pair<u32, u32> > present = present_page_entries(directory_entry);

    for (size_t p = 0; p < present.size(); p++)
    {
        u32 i = present[p].first;
        u32 entry = present[p].second;
        gui_debug_i386_page_flags(entry, flags, sizeof(flags));
        entries.push_back({{"index", hex_text(i, 3)}, {"linear", Hex32(((u32)index << 22) | (i << 12))},
            {"physical", Hex32(entry & 0xFFFFF000U)}, {"flags", flags}});
    }

    gui_debug_i386_page_flags(directory_entry, flags, sizeof(flags));
    return {
        {"paging", true},
        {"index", hex_text(index, 3)},
        {"pde", Hex32(directory_entry)},
        {"table", Hex32(directory_entry & 0xFFFFF000U)},
        {"pde_flags", flags},
        {"present_pages", entries}
    };
}

json DebugAdapter::GetPICStatus()
{
    PIC* pic = m_core->GetPIC();
    I8259::I8259_State* chips[2] = { pic->GetMaster()->GetState(), pic->GetSlave()->GetState() };
    json irqs = json::array();

    for (int irq = 0; irq < 16; irq++)
    {
        const I8259::I8259_State* chip = chips[irq >> 3];
        u8 bit = (u8)(1 << (irq & 7));
        u8 vector = (u8)((chip->icw2 & 0xF8) | (irq & 7));

        irqs.push_back({
            {"irq", irq},
            {"source", k_debug_irq_sources[irq]},
            {"level", (chip->input_levels & bit) != 0},
            {"requested", (chip->irr & bit) != 0},
            {"in_service", (chip->isr & bit) != 0},
            {"masked", (chip->imr & bit) != 0},
            {"vector", Hex(vector, 2)}
        });
    }

    json controllers = json::array();

    for (int i = 0; i < 2; i++)
    {
        const I8259::I8259_State* chip = chips[i];
        json item = {
            {"name", i == 0 ? "master" : "slave"},
            {"icw1", Hex(chip->icw1, 2)},
            {"icw2", Hex(chip->icw2, 2)},
            {"icw3", Hex(chip->icw3, 2)},
            {"icw4", Hex(chip->icw4, 2)},
            {"trigger", (chip->icw1 & k_i8259_icw1_ltim) ? "level" : "edge"},
            {"cascade", (chip->icw1 & k_i8259_icw1_sngl) == 0},
            {"vector_base", Hex(chip->icw2 & 0xF8, 2)},
            {"upm_8086", (chip->icw4 & k_i8259_icw4_upm) != 0},
            {"auto_eoi", (chip->icw4 & k_i8259_icw4_aeoi) != 0},
            {"buffered", (chip->icw4 & 0x08) != 0},
            {"special_fully_nested", (chip->icw4 & k_i8259_icw4_sfnm) != 0},
            {"init", chip->init_step == I8259::I8259_INIT_READY ? "ready" :
                std::string("waiting ") + to_lower_ascii(k_debug_pic_init_names[chip->init_step & 3])},
            {"read_register", chip->read_isr ? "isr" : "irr"},
            {"special_mask", chip->special_mask},
            {"poll_armed", chip->poll_pending},
            {"highest_priority_line", (chip->lowest_priority + 1) & 7},
            {"rotate_on_aeoi", chip->rotate_on_aeoi},
            {"int_output", chip->int_output},
            {"irr", Hex(chip->irr, 2)},
            {"isr", Hex(chip->isr, 2)},
            {"imr", Hex(chip->imr, 2)}
        };

        if (i == 0)
            item["slave_lines"] = Hex(chip->icw3, 2);
        else
            item["slave_id"] = chip->icw3 & 0x07;

        controllers.push_back(item);
    }

    return {{"irqs", irqs}, {"master", controllers[0]}, {"slave", controllers[1]}};
}

json DebugAdapter::GetPITStatus()
{
    PIT* pit = m_core->GetPIT();
    PIT::PIT_State* state = pit->GetState();
    u64 clocks = m_core->GetScheduler()->GetClocks();
    u8 board = pit->Peek(0x0060, clocks);
    json counters = json::array();

    for (int channel = 0; channel < 6; channel++)
    {
        I8253* chip = pit->GetPIT(channel / 3);
        const I8253::I8253_Counter& counter = chip->GetState()->counters[channel % 3];
        u64 tick = pit->GetTick(channel, clocks);
        double rate = channel == k_pit_serial_channel ? 1228800.0 : 307200.0;
        json item = {
            {"channel", channel},
            {"port", Hex((channel < 3 ? 0x0040 : 0x0050) + (channel % 3) * 2, 4)},
            {"use", to_lower_ascii(k_debug_pit_uses[channel])},
            {"clock_hz", rate},
            {"programmed", counter.programmed}
        };

        if (counter.programmed)
        {
            u32 count = counter.bcd ? ((counter.reload >> 12) & 0x0F) * 1000 + ((counter.reload >> 8) & 0x0F) * 100 +
                ((counter.reload >> 4) & 0x0F) * 10 + (counter.reload & 0x0F) : counter.reload;

            if (count == 0)
                count = counter.bcd ? 10000 : 0x10000;

            item["mode"] = counter.mode;
            item["mode_name"] = to_lower_ascii(k_debug_pit_mode_names[counter.mode % 6]);
            item["access"] = to_lower_ascii(k_debug_pit_access_names[counter.access & 3]);
            item["bcd"] = counter.bcd;
            item["reload"] = Hex(counter.reload, 4);
            item["count"] = Hex(chip->PeekCount(channel % 3, tick), 4);
            item["out"] = chip->PeekOutput(channel % 3, tick);
            item["counting"] = counter.counting;

            if (counter.counting && (counter.mode == 2 || counter.mode == 3))
                item["frequency_hz"] = rate / count;
            else if (counter.counting && (counter.mode == 0 || counter.mode == 4))
                item["period_ms"] = (count * 1000.0) / rate;
        }

        counters.push_back(item);
    }

    u8 timer2 = 0;
    u8 period_low = 0;
    u8 period_high = 0;
    u8 free_low = 0;
    u8 free_high = 0;
    bool has_timer2 = m_core->GetIO()->Peek(0x0068, clocks, timer2);
    bool has_free_run = m_core->GetIO()->Peek(0x0026, clocks, free_low) &&
        m_core->GetIO()->Peek(0x0027, clocks, free_high);
    m_core->GetIO()->Peek(0x006A, clocks, period_low);
    m_core->GetIO()->Peek(0x006B, clocks, period_high);
    bool timer2_irq = has_timer2 && ((timer2 & (k_pit_timer2_disable | k_pit_timer2_pending)) == k_pit_timer2_pending);

    json result = {
        {"board", {
            {"timer0_enable", (state->timer_enable & 0x01) != 0},
            {"timer1_enable", (state->timer_enable & 0x02) != 0},
            {"sound", state->sound},
            {"memory_buzzer", state->sound_memory},
            {"latch0", (board & 0x01) != 0},
            {"latch1", (board & 0x02) != 0},
            {"irq0", ((board & state->timer_enable & 0x03) != 0) || timer2_irq},
            {"value", Hex(board, 2)}
        }},
        {"counters", counters}
    };

    if (has_timer2)
    {
        u32 period = (u32)((period_high << 8) | period_low);
        result["interval_timer2"] = {
            {"status", Hex(timer2, 2)},
            {"enabled", (timer2 & k_pit_timer2_disable) == 0},
            {"pending", (timer2 & k_pit_timer2_pending) != 0},
            {"overrun", (timer2 & k_pit_timer2_overrun) != 0},
            {"period", Hex(period, 4)},
            {"interval_us", period == 0 ? 65536 : period}
        };
    }

    if (has_free_run)
        result["free_running_timer"] = {{"count", Hex((free_high << 8) | free_low, 4)}};

    return result;
}

json DebugAdapter::GetDMAStatus()
{
    UPD71071::UPD71071_State* state = m_core->GetDMA()->GetState();
    json control = json::array();

    for (int i = 0; i < 10; i++)
    {
        if (IS_SET_BIT(state->device_control, i))
            control.push_back(k_debug_dma_control_names[i]);
    }

    json channels = json::array();

    for (int channel = 0; channel < 4; channel++)
    {
        const UPD71071::UPD71071_Channel& item = state->channels[channel];
        u8 bit = (u8)(1 << channel);
        u8 mode = item.mode;

        channels.push_back({
            {"channel", channel},
            {"device", k_debug_dma_devices[channel]},
            {"mode", Hex(mode, 2)},
            {"direction", k_debug_dma_direction_names[(mode >> 2) & 3]},
            {"unit", (mode & 0x01) ? "word" : "byte"},
            {"service", to_lower_ascii(k_debug_dma_service_names[(mode >> 6) & 3])},
            {"auto_initialize", (mode & 0x10) != 0},
            {"decrement", (mode & 0x20) != 0},
            {"current_address", Hex32(((u32)item.high_address << 24) | item.current_address)},
            {"base_address", Hex32(((u32)item.high_address << 24) | item.base_address)},
            {"current_count", Hex(item.current_count, 4)},
            {"base_count", Hex(item.base_count, 4)},
            {"masked", (state->mask & bit) != 0},
            {"request", ((state->request_levels | state->software_requests) & bit) != 0},
            {"terminal_count", (state->status_tc & bit) != 0}
        });
    }

    return {
        {"device_control", Hex(state->device_control, 4)},
        {"device_control_bits", control},
        {"dma_disabled", (state->device_control & k_upd71071_ddma) != 0},
        {"bus_16bit", state->bus_16bit},
        {"mask", Hex(state->mask & 0x0F, 1)},
        {"software_requests", Hex(state->software_requests & 0x0F, 1)},
        {"request_levels", Hex(state->request_levels & 0x0F, 1)},
        {"terminal_count", Hex(state->status_tc & 0x0F, 1)},
        {"selected_channel", state->selected_channel & 3},
        {"selected_register", state->base_access ? "base" : "current"},
        {"channels", channels}
    };
}

json DebugAdapter::GetRTCStatus()
{
    MSM58321 rtc(*m_core->GetRTC());
    rtc.Synchronize(m_core->GetScheduler()->GetClocks());
    MSM58321::MSM58321_State* state = rtc.GetState();
    const u8* r = state->registers;
    bool hour24 = (r[5] & k_msm58321_24_hour) != 0;
    char date[24];
    char time[24];
    json registers = json::array();

    snprintf(date, sizeof(date), "%d%d-%d%d-%d%d", r[12], r[11], r[10] & 0x01, r[9], r[8] & 0x03, r[7]);
    snprintf(time, sizeof(time), "%d%d:%d%d:%d%d", r[5] & 0x03, r[4], r[3] & 0x07, r[2], r[1] & 0x07, r[0]);

    for (int i = 0; i < 16; i++)
        registers.push_back({{"index", i}, {"name", k_debug_rtc_register_names[i]},
            {"value", Hex(i == k_msm58321_divider_reset ? 0 : r[i] & 0x0F, 1)}});

    return {
        {"date", date},
        {"time", time},
        {"weekday", k_debug_weekday_names[r[6] % 7]},
        {"hour_24", hour24},
        {"pm", !hour24 && (r[5] & k_msm58321_pm) != 0},
        {"leap_phase", (r[8] >> 2) & 0x03},
        {"note", "The MSM58321 keeps a two-digit year"},
        {"interface", {
            {"address", Hex(state->address & 0x0F, 1)},
            {"data", Hex(state->data & 0x0F, 1)},
            {"command", Hex(state->command, 2)},
            {"cs", (state->command & 0x80) != 0},
            {"read", (state->command & 0x04) != 0},
            {"write", (state->command & 0x02) != 0},
            {"address_write", (state->command & 0x01) != 0}
        }},
        {"registers", registers}
    };
}

json DebugAdapter::GetSystemStatus()
{
    char serial_rom[32];
    gui_debug_system_serial_rom_text(serial_rom, sizeof(serial_rom));
    const GT_Machine_Config& machine = m_core->GetMachineConfig();
    const GT_Machine_Report& report = m_core->GetMachineReport();
    const GT_Machine_Settings& settings = m_core->GetMachineSettings();
    const GT_Machine_Profile& profile = k_machine_profiles[machine.model];
    SystemControl::SystemControl_State* control = m_core->GetSystemControl()->GetState();
    Memory::Memory_State* memory = m_core->GetMemory()->GetState();
    json model_setting = settings.model < 0 ? json("auto") : json(k_machine_profiles[settings.model].key);
    json cpu_setting = settings.cpu_mhz <= 0 ? json("auto") : json(settings.cpu_mhz);
    json ram_setting = settings.ram_mb <= 0 ? json("auto") : json(settings.ram_mb);
    json fpu_setting = settings.fpu < 0 ? json("auto") : settings.fpu == 0 ? json("none") : json("80387");
    json speed_mode_setting = settings.speed_mode < 0 ? json("auto") : settings.speed_mode == 0 ?
        json("compatible") : json("high");
    json midi_card_setting = settings.midi_card < 0 ? json("auto") : settings.midi_card == 0 ? json("none") : json("fitted");
    json warnings = json::array();
    json registers = json::object();
    u64 clocks = m_core->GetScheduler()->GetClocks();
    u8 value = 0;
    u8 value_2 = 0;

    for (int i = 0; i < report.warning_count; i++)
        warnings.push_back(report.warnings[i]);

    if (m_core->GetIO()->Peek(0x05E8, clocks, value))
        registers["ram_size_mb"] = value;

    if (m_core->GetIO()->Peek(0x0028, clocks, value))
        registers["nmi_masked"] = (value & 0x01) != 0;

    if ((profile.features & GT_MACHINE_FEATURE_LSPEED) != 0)
        registers["low_speed"] = control->low_speed;

    if (m_core->GetIO()->Peek(0x05EC, clocks, value))
        registers["high_speed"] = (value & 0x01) != 0;

    if (m_core->GetIO()->Peek(0x0024, clocks, value))
        registers["cpu_misc3"] = Hex(value, 2);

    if (m_core->GetIO()->Peek(0x05ED, clocks, value))
        registers["maximum_clock_mhz"] = value & 0x7F;

    if ((profile.features & GT_MACHINE_FEATURE_CRT_POWER_OFF) != 0)
        registers["crt_power_off"] = m_core->GetVideo()->GetState()->crt_power_off;

    if (m_core->GetIO()->Peek(0xFDA4, clocks, value))
        registers["crt_readback"] = (value & 0x01) != 0;

    if (m_core->GetIO()->Peek(0x05E2, clocks, value) && m_core->GetIO()->Peek(0x05E6, clocks, value_2))
        registers["memory_wait"] = {{"05e2", Hex(value, 2)}, {"05e6", Hex(value_2, 2)}};

    if (m_core->GetIO()->Peek(0x0490, clocks, value) && m_core->GetIO()->Peek(0x0491, clocks, value_2))
        registers["memory_card"] = {{"bank", value}, {"attribute_space", (value_2 & 0x01) != 0}};

    if (m_core->GetIO()->Peek(0x00C0, clocks, value) && m_core->GetIO()->Peek(0x00C2, clocks, value_2))
        registers["cache_control"] = {{"cmen", (value & 0x01) != 0}, {"rpinh", (value & 0x02) != 0},
            {"sdmod", (value_2 & 0x08) != 0}};

    if (m_core->GetIO()->Peek(0x05EE, clocks, value))
        registers["vram_cache"] = (value & 0x01) != 0;

    if (m_core->GetIO()->Peek(0x04C8, clocks, value))
        registers["cd_cache"] = (value & 0x01) != 0;

    return {
        {"machine", {
            {"model", profile.name},
            {"key", profile.key},
            {"cpu", k_machine_cpus[machine.cpu].name},
            {"cpu_clock_hz", machine.cpu_clock_rate},
            {"ram_kb", machine.ram_size / 1024},
            {"fpu", machine.fpu ? json(get_machine_fpu_name(machine.cpu)) : json()},
            {"midi_card", machine.midi_card},
            {"prefetch_queue", machine.prefetch},
            {"floppy_drives", machine.floppy_drives},
            {"machine_id", Hex(gui_debug_system_machine_id(), 4)},
            {"memory_map", k_machine_maps[profile.map].name},
            {"firmware_set", IsValidPointer(profile.firmware_set) ? profile.firmware_set : ""},
            {"settings", {{"model", model_setting}, {"cpu_speed_mhz", cpu_setting}, {"ram_mb", ram_setting},
                {"fpu", fpu_setting}, {"speed_mode", speed_mode_setting}, {"midi_card", midi_card_setting},
                {"prefetch_queue", settings.prefetch > 0}}},
            {"source", {{"model", k_mcp_machine_sources[report.model]},
                {"cpu_clock", k_mcp_machine_sources[report.cpu_clock]}, {"ram", k_mcp_machine_sources[report.ram]},
                {"fpu", k_mcp_machine_sources[report.fpu]}, {"speed_mode", k_mcp_machine_sources[report.speed_mode]},
                {"midi_card", k_mcp_machine_sources[report.midi_card]}}},
            {"game_database", IsValidPointer(report.title) ? json(report.title) : json()},
            {"warnings", warnings},
            {"reset_pending", m_core->IsMachineConfigPending()}
        }},
        {"reset", {
            {"cause", Hex(control->reset_cause, 2)},
            {"soft", (control->reset_cause & k_system_control_reset_soft) != 0},
            {"shutdown", (control->reset_cause & k_system_control_reset_shutdown) != 0},
            {"pending", control->reset_pending},
            {"power_off_requested", control->power_off}
        }},
        {"memory_map", {
            {"low_window", memory->main_memory ? "main_ram" : "fmr_devices"},
            {"boot_window", memory->boot_ram ? "ram" : "boot_rom"},
            {"dictionary_window", memory->dictionary},
            {"dictionary_bank", memory->dictionary_bank & 0x0F},
            {"nmi_vector_write_protect", control->write_protect},
            {"expansion_nmi_enabled", control->expansion_nmi},
            {"port_05e0", Hex(control->port_05e0, 2)}
        }},
        {"model_registers", registers},
        {"serial_rom", {
            {"control", Hex(control->serial_rom_control, 2)},
            {"reset", (control->serial_rom_control & 0x80) != 0},
            {"clock", (control->serial_rom_control & 0x40) != 0},
            {"chip_select", (control->serial_rom_control & 0x20) == 0},
            {"bit", control->serial_rom_bit},
            {"data", m_core->GetSystemControl()->Peek(0x0032, m_core->GetScheduler()->GetClocks()) & 0x01},
            {"contents", serial_rom}
        }}
    };
}

json DebugAdapter::GetKeyboardStatus()
{
    Keyboard* keyboard = m_core->GetKeyboard();
    Keyboard::Keyboard_State* state = keyboard->GetState();
    json queue = json::array();
    json pressed = json::array();

    for (int i = 0; i < state->fifo_count; i++)
    {
        u8 value = state->fifo[(state->fifo_read + i) & (KEYBOARD_FIFO_SIZE - 1)];
        json item = {{"value", Hex(value, 2)}};

        if ((value & 0x80) != 0)
            item["event"] = std::string((value & 0xF0) == 0xF0 ? "typematic" : (value & 0x10) ? "break" : "make") +
                ((value & 0x08) ? " ctrl" : "") + ((value & 0x04) ? " shift" : "");
        else if (IsValidPointer(gui_debug_key_name(value)))
            item["key"] = gui_debug_key_name(value);

        queue.push_back(item);
    }

    for (int key = GT_KEY_NONE + 1; key < GT_KEY_COUNT; key++)
    {
        if (state->keys[key] && IsValidPointer(gui_debug_key_name(key)))
            pressed.push_back({{"code", Hex(key, 2)}, {"key", gui_debug_key_name(key)}});
    }

    return {
        {"data", Hex(keyboard->Peek(0x0600), 2)},
        {"status", Hex(keyboard->Peek(0x0602), 2)},
        {"irq_enabled", state->irq_enabled},
        {"kbint", state->kbint},
        {"last_command", Hex(state->last_command, 2)},
        {"queue", queue},
        {"queue_size", KEYBOARD_FIFO_SIZE},
        {"pressed", pressed}
    };
}

static const char* const k_mcp_layer_formats[5] = { "off", "16_colors", "256_colors", "32k_colors", "16m_colors" };
static const char* const k_mcp_framebuffers[Emu_Debug_Buffer_Count] =
{
    "layer0", "layer1", "sprite_display", "sprite_draw", "custom"
};

static json layer_json(Video* video, int layer)
{
    const u16* crtc = video->GetState()->crtc;
    Emu_Debug_Buffer_Info info;
    emu_debug_get_buffer_info(layer, NULL, info);
    u32 zoom = (u32)crtc[k_video_crtc_zoom] >> (layer * 8);
    u32 hds = crtc[k_video_crtc_hds0 + layer * 2];
    u32 hde = crtc[k_video_crtc_hde0 + layer * 2];
    u32 vds = crtc[k_video_crtc_vds0 + layer * 2];
    u32 vde = crtc[k_video_crtc_vde0 + layer * 2];
    json result = {
        {"layer", layer},
        {"active", layer == 0 || video->IsTwoPage()},
        {"format", k_mcp_layer_formats[info.format & 3]},
        {"h_window", {{"start", hds}, {"end", hde}, {"dots", hde > hds ? hde - hds : 0}}},
        {"v_window", {{"start", vds}, {"end", vde}, {"lines", vde > vds ? (vde - vds) / 2 : 0}}},
        {"vram_start", hex_text(info.page_base + info.start, 5)},
        {"fa", hex_text(crtc[k_video_crtc_fa0 + layer * 4], 4)},
        {"stride_bytes", info.stride},
        {"haj", crtc[k_video_crtc_haj0 + layer * 4]},
        {"field_offset", hex_text(crtc[k_video_crtc_fo0 + layer * 4], 4)},
        {"zoom_x", (zoom & 0x0F) + 1},
        {"zoom_y", ((zoom >> 4) & 0x0F) + 1}
    };

    if (info.window)
        result["visible_size"] = {{"width", info.window_width}, {"height", info.window_height}};
    else
        result["visible_size"] = json();

    return result;
}

json DebugAdapter::GetCRTCStatus()
{
    Video* video = m_core->GetVideo();
    Video::Video_State* state = video->GetState();
    const u16* crtc = state->crtc;
    double clock = k_debug_crtc_clocks[crtc[k_video_crtc_cr1] & 0x03] * 1000000.0;
    u32 line_clocks = (u32)crtc[k_video_crtc_hst] + 1;
    u32 half_lines = (u32)crtc[k_video_crtc_vst] + 1;
    u64 clocks = m_core->GetScheduler()->GetClocks();
    json raster;

    if (state->running)
    {
        u8 status = video->GetSyncStatus(clocks);
        raster = {
            {"line", video->GetBeamHalfLine(clocks) / 2},
            {"dot", video->GetBeamClock(clocks)},
            {"field", (status & 0x08) ? 1 : 0},
            {"h_state", (status & 0x02) ? "sync" : (status & 0x30) ? "display" : "blank"},
            {"v_state", (status & 0x04) ? "sync" : (status & 0xC0) ? "display" : "blank"}
        };
    }

    raster["running"] = state->running;
    raster["vsync_irq_pending"] = state->vsync_irq;

    return {
        {"display", {
            {"dot_clock_hz", (u32)clock},
            {"line_dots", line_clocks},
            {"line_rate_khz", state->running ? json(clock / line_clocks / 1000.0) : json(NULL)},
            {"frame_half_lines", half_lines},
            {"refresh_hz", state->running ? json(clock * 2.0 / ((double)half_lines * line_clocks)) : json(NULL)},
            {"interlaced", (half_lines & 1) != 0},
            {"hsw1", crtc[0x00]},
            {"hsw2", crtc[0x01]},
            {"vst1", crtc[k_video_crtc_vst1]},
            {"vst2", crtc[k_video_crtc_vst2]},
            {"eet", crtc[0x07]}
        }},
        {"raster", raster},
        {"layers", json::array({layer_json(video, 0), layer_json(video, 1)})}
    };
}

json DebugAdapter::GetCRTCRegisters()
{
    Video::Video_State* state = m_core->GetVideo()->GetState();
    json registers = json::array();

    for (int i = 0; i < 32; i++)
        registers.push_back({{"index", Hex(i, 2)}, {"name", k_debug_crtc_register_names[i]}, {"value", Hex(state->crtc[i], 4)}});

    return {{"index", Hex(state->crtc_index, 2)}, {"registers", registers}};
}

json DebugAdapter::WriteCRTCRegister(int reg, u16 value)
{
    if (reg < 0 || reg > 31)
        return {{"error", "Register must be 0-31"}};

    Video* video = m_core->GetVideo();
    u64 clocks = m_core->GetScheduler()->GetClocks();
    u8 saved = video->GetState()->crtc_index;

    video->Write(0x0440, (u8)reg, clocks);
    video->Write(0x0442, (u8)value, clocks);
    video->Write(0x0443, (u8)(value >> 8), clocks);
    video->Write(0x0440, saved, clocks);

    return {
        {"success", true},
        {"register", Hex(reg, 2)},
        {"name", k_debug_crtc_register_names[reg]},
        {"value", Hex(video->GetState()->crtc[reg], 4)}
    };
}

static json hires_page_json(const u32* registers, bool shown)
{
    static const char* const k_formats[8] = { "off", "16_colors", "256_colors", "32k_colors", "16m_colors", "off", "off", "off" };
    u32 zoom = registers[9];

    return {
        {"shown", shown},
        {"format", k_formats[registers[8] & 0x07]},
        {"window", {{"x", registers[0] & 0xFFFF}, {"y", registers[2] & 0xFFFF}, {"width", registers[1] & 0xFFFF},
            {"height", registers[3] & 0xFFFF}}},
        {"vram_width", registers[4] & 0xFFFF},
        {"vram_height", registers[5] & 0xFFFF},
        {"display_start", {{"x", registers[6] & 0xFFFF}, {"y", registers[7] & 0xFFFF}}},
        {"zoom", {{"x", (zoom & 0xFF) + 1}, {"y", ((zoom >> 8) & 0xFF) + 1}}},
        {"key_mask", hex_text(registers[11], 8)},
        {"key", hex_text(registers[12], 8)}
    };
}

json DebugAdapter::GetHiresCRTCStatus()
{
    Video* video = m_core->GetVideo();

    if (!video->HasHiresCRTC())
        return {{"error", "This machine has no high-resolution CRTC, only the MA, MX and HC do"}};

    HiresCRTC* crtc = video->GetHiresCRTC();
    const HiresCRTC::HiresCRTC_State* state = crtc->GetState();
    const u32* registers = state->registers;
    u32 line_clocks = crtc->GetWord(k_hires_crtc_hst) + 1;
    u32 lines = crtc->GetWord(k_hires_crtc_vst) + 1;
    double clock = crtc->PeekClockRate();
    u32 priority = registers[k_hires_crtc_priority];
    bool two_page = crtc->IsTwoPage();
    u32 cursor_zoom = registers[k_hires_crtc_cursor_zoom];
    u64 clocks = m_core->GetScheduler()->GetClocks();
    json raster;

    if (video->IsHiresActive())
        raster = {{"line", video->GetBeamHalfLine(clocks) / 2}, {"dot", video->GetBeamClock(clocks)}};

    return {
        {"selected", (registers[k_hires_crtc_select] & 0x01) != 0},
        {"running", (registers[k_hires_crtc_control] & 0x01) != 0},
        {"active", video->IsHiresActive()},
        {"clock_hz", crtc->PeekClockRate()},
        {"line_clocks", line_clocks},
        {"frame_lines", lines},
        {"line_rate_hz", clock / line_clocks},
        {"refresh_hz", clock / ((double)line_clocks * lines)},
        {"hsync_clocks", crtc->GetWord(k_hires_crtc_hsw1)},
        {"vsync_lines", crtc->GetWord(k_hires_crtc_vsw1)},
        {"display", {{"h_start", crtc->GetWord(k_hires_crtc_hds)}, {"h_end", crtc->GetWord(k_hires_crtc_hde)},
            {"v_start", crtc->GetWord(k_hires_crtc_vds)}, {"v_end", crtc->GetWord(k_hires_crtc_vde)}}},
        {"raster", raster},
        {"layout", two_page ? "two_pages" : "one_page"},
        {"front_page", priority & 0x01},
        {"pack_mode", crtc->IsPackMode()},
        {"page0", hires_page_json(&registers[k_hires_crtc_page0], (priority & 0x100) != 0)},
        {"page1", hires_page_json(&registers[k_hires_crtc_page1], two_page && (priority & 0x200) != 0)},
        {"palette", {{"select", registers[k_hires_crtc_palette_select] & 0x03},
            {"index", registers[k_hires_crtc_palette_index] & 0xFF}}},
        {"cursor", {
            {"on", (registers[k_hires_crtc_cursor_on] & 0x01) != 0},
            {"x", crtc->GetWord(k_hires_crtc_cursor_x)},
            {"y", crtc->GetWord(k_hires_crtc_cursor_y)},
            {"hot_x", crtc->GetWord(k_hires_crtc_cursor_hot_x)},
            {"hot_y", crtc->GetWord(k_hires_crtc_cursor_hot_y)},
            {"zoom", {{"x", (cursor_zoom & 0xFF) + 1}, {"y", ((cursor_zoom >> 8) & 0xFF) + 1}}},
            {"back", Hex(registers[k_hires_crtc_cursor_back] & 0xFFFFFF, 6)},
            {"front", Hex(registers[k_hires_crtc_cursor_front] & 0xFFFFFF, 6)}
        }},
        {"address", Hex(state->address, 3)},
        {"gateway_address", Hex(state->gateway_address, 4)},
        {"gateway_register0", Hex(state->gateway_register0, 8)}
    };
}

json DebugAdapter::WriteHiresCRTCRegister(int reg, u32 value)
{
    Video* video = m_core->GetVideo();

    if (!video->HasHiresCRTC())
        return {{"error", "This machine has no high-resolution CRTC, only the MA, MX and HC do"}};

    if (reg < 0 || reg >= HIRES_CRTC_REGISTER_COUNT)
        return {{"error", "Register must be 0-2FF"}};

    HiresCRTC* crtc = video->GetHiresCRTC();
    u64 clocks = m_core->GetScheduler()->GetClocks();
    u16 saved = crtc->GetState()->address;

    video->Write(0x0472, (u8)reg, clocks);
    video->Write(0x0473, (u8)(reg >> 8), clocks);

    for (int i = 0; i < 4; i++)
        video->Write((u16)(0x0474 + i), (u8)(value >> (i * 8)), clocks);

    u32 stored = reg == k_hires_crtc_palette_data ? value & 0xFFFFFF : reg == k_hires_crtc_cursor_data ? value & 0xFF : 0;

    for (int i = 0; (i < 4) && (reg != k_hires_crtc_palette_data) && (reg != k_hires_crtc_cursor_data); i++)
        stored |= (u32)video->Peek((u16)(0x0474 + i), clocks) << (i * 8);

    video->Write(0x0472, (u8)saved, clocks);
    video->Write(0x0473, (u8)(saved >> 8), clocks);

    return {
        {"success", true},
        {"register", Hex(reg, 3)},
        {"value", Hex(stored, 8)}
    };
}

json DebugAdapter::GetVideoOutputStatus()
{
    Video* video = m_core->GetVideo();
    Video::Video_State* state = video->GetState();
    Sprite* sprite = video->GetSprite();
    Emu_Debug_Buffer_Info layer0;
    Emu_Debug_Buffer_Info layer1;
    emu_debug_get_buffer_info(Emu_Debug_Buffer_Layer0, NULL, layer0);
    emu_debug_get_buffer_info(Emu_Debug_Buffer_Layer1, NULL, layer1);
    bool two_page = video->IsTwoPage();
    int palette = (state->output[1] >> 4) & 0x03;
    json output_registers = json::array();
    json mask = json::array();

    for (int i = 0; i < 4; i++)
    {
        output_registers.push_back(Hex(state->output[i], 2));
        mask.push_back(Hex(state->mask[i], 2));
    }

    return {
        {"output_controller", {
            {"index", state->output_index & 3},
            {"registers", output_registers},
            {"mode", two_page ? "two_page" : "single_page"},
            {"layer0_format", k_mcp_layer_formats[layer0.format & 3]},
            {"layer1_format", k_mcp_layer_formats[layer1.format & 3]},
            {"front_layer", two_page ? state->output[1] & 0x01 : 0},
            {"palette_select", palette == 0 ? "layer0" : palette == 2 ? "layer1" : "256"}
        }},
        {"display", {
            {"fda0", Hex(state->display_enable, 2)},
            {"layer0", (state->display_enable & 0x0C) != 0},
            {"layer1", two_page && (state->display_enable & 0x03) != 0}
        }},
        {"status", {
            {"dpmd", state->digital_palette_modified},
            {"sprite_busy", sprite->IsBusy()},
            {"sprite_page", sprite->GetPage() ? 1 : 0}
        }},
        {"vram_write_mask", {{"index", state->mask_index & 1}, {"mask", mask}}},
        {"fmr", {
            {"low_window", m_core->GetMemory()->GetState()->main_memory ? "main_ram" : "fmr"},
            {"access_mask", Hex(state->fmr_mask, 2)},
            {"read_plane", (state->fmr_mask >> 6) & 3},
            {"write_planes", Hex(state->fmr_mask & 0x0F, 1)},
            {"display_planes", Hex(state->fmr_display_planes & 0x0F, 1)},
            {"display_page", state->fmr_display_page ? 1 : 0},
            {"access_page", state->fmr_page ? 1 : 0},
            {"ank", state->fmr_ank},
            {"kanji_jis", Hex(((u32)state->kanji_high << 8) | state->kanji_low, 4)},
            {"kanji_row", state->kanji_row},
            {"tvram_written", state->fmr_text_written}
        }}
    };
}

static json palette_entries(const u8 (*colors)[3], int count, bool nibbles)
{
    json entries = json::array();

    for (int i = 0; i < count; i++)
    {
        const u8* color = colors[i];
        u8 red = nibbles ? (u8)(color[1] | (color[1] >> 4)) : color[1];
        u8 green = nibbles ? (u8)(color[2] | (color[2] >> 4)) : color[2];
        u8 blue = nibbles ? (u8)(color[0] | (color[0] >> 4)) : color[0];
        char rgb[8];
        snprintf(rgb, sizeof(rgb), "#%02X%02X%02X", red, green, blue);

        if (nibbles)
            entries.push_back({{"index", i}, {"b", color[0] >> 4}, {"r", color[1] >> 4}, {"g", color[2] >> 4}, {"rgb", rgb}});
        else
            entries.push_back({{"index", i}, {"b", color[0]}, {"r", color[1]}, {"g", color[2]}, {"rgb", rgb}});
    }

    return entries;
}

json DebugAdapter::GetPalettes(const std::string& palette)
{
    Video* video = m_core->GetVideo();
    Video::Video_State* state = video->GetState();
    int selected = (state->output[1] >> 4) & 0x03;
    json result = {
        {"index", Hex(state->palette_index, 2)},
        {"selected", selected == 0 ? "layer0" : selected == 2 ? "layer1" : "256"},
        {"in_use", {
            {"layer0", video->GetLayerFormat(0) == Video::VIDEO_LAYER_4BPP},
            {"layer1", video->GetLayerFormat(1) == Video::VIDEO_LAYER_4BPP},
            {"256", video->GetLayerFormat(0) == Video::VIDEO_LAYER_8BPP}
        }}
    };
    bool all = palette.empty() || palette == "all";

    if (!all && palette != "layer0" && palette != "layer1" && palette != "256" && palette != "digital" &&
        palette != "hires")
        return {{"error", "palette must be layer0, layer1, 256, digital, hires or all"}};

    if (all || palette == "layer0")
        result["layer0"] = palette_entries(state->palette16[0], 16, true);

    if (all || palette == "layer1")
        result["layer1"] = palette_entries(state->palette16[1], 16, true);

    if (all || palette == "256")
        result["256"] = palette_entries(state->palette256, 256, false);

    if ((all || palette == "hires") && video->HasHiresCRTC())
    {
        const HiresCRTC::HiresCRTC_State* hires = video->GetHiresCRTC()->GetState();
        json banks = json::array();

        for (int bank = 0; bank < HIRES_CRTC_PALETTE_COUNT; bank++)
        {
            u8 colors[256][3];
            int count = bank < 2 ? 16 : 256;

            for (int i = 0; i < count; i++)
            {
                colors[i][0] = (u8)hires->palette[bank][i];
                colors[i][1] = (u8)(hires->palette[bank][i] >> 8);
                colors[i][2] = (u8)(hires->palette[bank][i] >> 16);
            }

            banks.push_back(palette_entries(colors, count, false));
        }

        result["hires"] = {{"page0_16", banks[0]}, {"page1_16", banks[1]}, {"page0_256", banks[2]}, {"page1_256", banks[3]}};
    }

    if (all || palette == "digital")
    {
        json digital = json::array();

        for (int i = 0; i < 8; i++)
        {
            u8 value = state->digital_palette[i] & 0x0F;
            digital.push_back({{"port", Hex(0xFD98 + i, 4)}, {"value", Hex(value, 1)}, {"intensity", (value >> 3) & 1},
                {"g", (value >> 2) & 1}, {"r", (value >> 1) & 1}, {"b", value & 1}});
        }

        result["digital"] = digital;
        result["dpmd"] = state->digital_palette_modified;
    }

    return result;
}

json DebugAdapter::GetFrameBuffer(const std::string& buffer, const json& arguments)
{
    if (emu_is_empty())
        return {{"error", "Emulator is powered off"}};

    int index = -1;

    for (int i = 0; i < Emu_Debug_Buffer_Count; i++)
    {
        if (buffer == k_mcp_framebuffers[i])
            index = i;
    }

    if (index < 0)
        return {{"error", "buffer must be layer0, layer1, sprite_display, sprite_draw or custom"}};

    Emu_Debug_Buffer_Request request;
    request.offset = 0;
    request.format = 1;
    request.width = 512;
    request.height = 256;
    request.palette = 0;

    if (index == Emu_Debug_Buffer_Custom)
    {
        u32 offset = 0;
        std::string format = arguments.value("format", "16_colors");
        std::string palette = arguments.value("palette", "layer0");

        if (arguments.contains("offset") && (!arguments["offset"].is_string() ||
            !parse_hex_with_prefix(arguments["offset"].get<std::string>(), &offset)))
            return {{"error", "Invalid offset format"}};

        if (offset >= m_core->GetVideo()->GetVRAMSize())
            return {{"error", m_core->GetVideo()->HasHiresCRTC() ? "offset must be below 100000" :
                "offset must be below 80000"}};

        request.offset = offset;
        request.format = format == "16_colors" ? 1 : format == "256_colors" ? 2 : format == "32k_colors" ? 3 :
            format == "16m_colors" && m_core->GetVideo()->HasHiresCRTC() ? 4 : 0;
        request.palette = palette == "layer0" ? 0 : palette == "layer1" ? 1 : palette == "256" ? 2 : -1;
        request.width = arguments.value("width", 512);
        request.height = arguments.value("height", 256);

        if (request.format == 0)
            return {{"error", "format must be 16_colors, 256_colors, 32k_colors, or 16m_colors on the MA, MX and HC"}};

        if (request.palette < 0)
            return {{"error", "palette must be layer0, layer1 or 256"}};

        if (request.width < 1 || request.width > EMU_DEBUG_FRAMEBUFFER_WIDTH || request.height < 1 ||
            request.height > EMU_DEBUG_FRAMEBUFFER_HEIGHT)
            return {{"error", "width must be 1-1024 and height 1-512"}};
    }

    Emu_Debug_Buffer_Info info;
    emu_debug_get_view_info(index, &request, info);

    if (info.width <= 0 || info.height <= 0)
        return {{"error", "The layer is off"}, {"format", k_mcp_layer_formats[info.format]}};

    unsigned char* png = NULL;
    int size = emu_get_debug_buffer_png(index, &request, arguments.value("checkerboard", false), &png);

    if (size <= 0 || !png)
        return {{"error", "Failed to encode the buffer"}};

    json result;
    result["__mcp_image"] = true;
    result["data"] = base64_encode(png, size);
    result["mimeType"] = "image/png";
    free(png);
    return result;
}

static json sprite_json(const Emu_Debug_Sprite& sprite, bool detailed)
{
    json result = {
        {"index", sprite.index},
        {"x", sprite.screen_x},
        {"y", sprite.screen_y},
        {"pattern", sprite.pattern},
        {"colors", sprite.table ? "16_table" : "32k"},
        {"drawn", sprite.drawn},
        {"visible", sprite.visible}
    };

    if (sprite.table)
        result["color_table"] = sprite.color_table;

    json flags = json::array();

    if (sprite.offset) flags.push_back("offset");
    if (sprite.swap) flags.push_back("rotate");
    if (sprite.flip_x) flags.push_back("flip_x");
    if (sprite.flip_y) flags.push_back("flip_y");
    if (sprite.half_x) flags.push_back("half_x");
    if (sprite.half_y) flags.push_back("half_y");
    if (sprite.through) flags.push_back("through");
    if (sprite.hide) flags.push_back("hide");

    result["flags"] = flags;

    if (!detailed)
        return result;

    result["sprite_ram_address"] = hex_text(sprite.address, 5);
    result["raw"] = {{"x", sprite.x}, {"y", sprite.y}};
    result["attributes"] = hex_text(sprite.attributes, 4);
    result["color"] = hex_text(sprite.color, 4);
    result["pattern_address"] = hex_text(sprite.pattern_address, 5);

    if (sprite.table)
        result["color_table_address"] = hex_text(sprite.color_table_address, 5);

    return result;
}

json DebugAdapter::ListSprites(int start, int count, const std::string& filter)
{
    if (filter != "all" && filter != "drawn" && filter != "visible")
        return {{"error", "filter must be all, drawn or visible"}};

    if (start < 0 || start >= (int)k_sprite_entries)
        return {{"error", "start must be 0-1023"}};

    count = CLAMP(count, 1, (int)k_sprite_entries);

    Sprite* sprite = m_core->GetVideo()->GetSprite();
    Sprite::Sprite_State* state = sprite->GetState();
    int first = ((state->registers[k_sprite_control1] & 0x03) << 8) | state->registers[k_sprite_control0];
    int offset_x = ((state->registers[k_sprite_offset_x + 1] & 0x01) << 8) | state->registers[k_sprite_offset_x];
    int offset_y = ((state->registers[k_sprite_offset_y + 1] & 0x01) << 8) | state->registers[k_sprite_offset_y];
    json sprites = json::array();
    int next = -1;

    for (int i = start; i < (int)k_sprite_entries; i++)
    {
        Emu_Debug_Sprite item;
        emu_debug_get_sprite(i, item);

        if ((filter == "drawn" && !item.drawn) || (filter == "visible" && !item.visible))
            continue;

        if ((int)sprites.size() == count)
        {
            next = i;
            break;
        }

        sprites.push_back(sprite_json(item, false));
    }

    json result = {
        {"enabled", sprite->IsEnabled()},
        {"busy", sprite->IsBusy()},
        {"first_drawn", first},
        {"drawn_count", (int)k_sprite_entries - first},
        {"offset_x", offset_x},
        {"offset_y", offset_y},
        {"display_page", sprite->GetDisplayOffset() != 0 ? 1 : 0},
        {"draw_page", sprite->GetPage() ? 1 : 0},
        {"filter", filter},
        {"sprites", sprites}
    };

    if (next >= 0)
        result["next_start"] = next;

    return result;
}

json DebugAdapter::GetSprite(int index, const std::string& format, bool checkerboard)
{
    if (index < 0 || index >= (int)k_sprite_entries)
        return {{"error", "index must be 0-1023"}};

    if (format != "image" && format != "info")
        return {{"error", "format must be image or info"}};

    if (format == "info")
    {
        Emu_Debug_Sprite sprite;
        emu_debug_get_sprite(index, sprite);
        return sprite_json(sprite, true);
    }

    unsigned char* png = NULL;
    int size = emu_get_sprite_png(index, 8, checkerboard, &png);

    if (size <= 0 || !png)
        return {{"error", "Failed to encode the sprite"}};

    json result;
    result["__mcp_image"] = true;
    result["data"] = base64_encode(png, size);
    result["mimeType"] = "image/png";
    free(png);
    return result;
}

static const double k_mcp_ym3438_sample_rate = (double)GT_SOUND_CLOCK_RATE / k_ym3438_native_sample_cycles;
static const double k_mcp_rf5c68_sample_rate = (double)GT_SOUND_CLOCK_RATE / k_rf5c68_cycles_per_sample;

static json fm_frequency_json(u16 f_number, u8 block)
{
    double hz = (double)f_number * (double)(1 << block) * k_mcp_ym3438_sample_rate / (double)(1 << 21);
    json result = {{"f_number", hex_text(f_number, 3)}, {"block", block}, {"hz", hz}};

    if (f_number != 0 && hz >= 8.0)
    {
        int midi = (int)floor(69.0 + 12.0 * log2(hz / 440.0) + 0.5);
        result["note"] = std::string(k_debug_note_names[((midi % 12) + 12) % 12]) + std::to_string(midi / 12 - 1);
    }

    return result;
}

static json fm_channel_json(YM3438* ym3438, int channel)
{
    YM3438::YM3438_State* state = ym3438->GetState();
    YM3438::YM3438_Channel& ch = state->channels[channel];
    json operators = json::array();

    for (int i = 0; i < YM3438_OPERATOR_COUNT; i++)
    {
        YM3438::YM3438_Operator& op = ch.operators[i];
        u32 attenuation = MIN((u32)ym3438->GetEnvelopeOutput(op) + ((u32)op.total_level << 3), (u32)k_ym3438_envelope_max);

        operators.push_back({
            {"operator", i + 1},
            {"dt", op.detune},
            {"mul", op.multiple},
            {"tl", op.total_level},
            {"ks", op.key_scale},
            {"ar", op.attack_rate},
            {"d1r", op.decay_rate},
            {"d2r", op.sustain_rate},
            {"d1l", op.sustain_level},
            {"rr", op.release_rate},
            {"am", op.amplitude_modulation_enabled != 0},
            {"ssg_eg", hex_text(op.ssg_envelope, 1)},
            {"key_on", op.key_on != 0},
            {"envelope_state", to_lower_ascii(trim_text(k_debug_ym3438_envelope_names[op.state & 3]))},
            {"envelope", hex_text(op.envelope, 3)},
            {"level_percent", (int)((k_ym3438_envelope_max - attenuation) * 100 / k_ym3438_envelope_max)}
        });
    }

    json result = {
        {"channel", channel + 1},
        {"muted", ym3438->IsChannelMuted(channel)},
        {"frequency", fm_frequency_json(ch.f_number, ch.block)},
        {"algorithm", ch.algorithm},
        {"feedback", ch.feedback},
        {"pan_left", ch.pan_left != 0},
        {"pan_right", ch.pan_right != 0},
        {"ams", ch.amplitude_modulation},
        {"pms", ch.phase_modulation},
        {"output", ch.output},
        {"operators", operators}
    };

    if (channel == 2)
    {
        json special = json::array();

        for (int i = 0; i < 3; i++)
        {
            json frequency = fm_frequency_json(ch.special_f_number[i], ch.special_block[i]);
            frequency["operator"] = i + 1;
            special.push_back(frequency);
        }

        result["ch3_special_active"] = state->channel_3_mode != 0;
        result["ch3_special_frequencies"] = special;
    }

    if (channel == 5)
        result["dac_replaces_output"] = state->dac_enabled != 0;

    return result;
}

json DebugAdapter::GetYM3438Status(int channel)
{
    if (channel != 0 && (channel < 1 || channel > YM3438_CHANNEL_COUNT))
        return {{"error", "channel must be 1-6"}};

    Audio* audio = m_core->GetAudio();
    YM3438* ym3438 = audio->GetYM3438();
    YM3438::YM3438_State* state = ym3438->GetState();
    double lfo_rate = k_mcp_ym3438_sample_rate / (128.0 * (k_debug_ym3438_lfo_cycles[state->lfo_frequency & 7] + 1));

    json result = {
        {"fm_muted", audio->IsSourceMuted(Audio::AUDIO_SOURCE_FM)},
        {"native_sample_rate_hz", k_mcp_ym3438_sample_rate},
        {"lfo", {{"enabled", state->lfo_enabled != 0}, {"frequency", state->lfo_frequency}, {"rate_hz", lfo_rate}}},
        {"ch3_mode", to_lower_ascii(trim_text(k_debug_ym3438_ch3_mode_names[state->channel_3_mode & 3]))},
        {"dac", {{"enabled", state->dac_enabled != 0}, {"data", hex_text((u8)((state->dac_data / 2) + 128), 2)}}},
        {"timer_a", {
            {"value", state->timer_a_register},
            {"period_ms", (1024 - state->timer_a_register) * 1000.0 / k_mcp_ym3438_sample_rate},
            {"load", state->timer_a_load != 0},
            {"enable", state->timer_a_enable != 0},
            {"flag", state->timer_a_flag != 0}
        }},
        {"timer_b", {
            {"value", state->timer_b_register},
            {"period_ms", (256 - state->timer_b_register) * 16 * 1000.0 / k_mcp_ym3438_sample_rate},
            {"load", state->timer_b_load != 0},
            {"enable", state->timer_b_enable != 0},
            {"flag", state->timer_b_flag != 0}
        }},
        {"status", hex_text(state->status, 2)},
        {"busy", state->busy_cycles != 0}
    };

    json channels = json::array();

    for (int i = 0; i < YM3438_CHANNEL_COUNT; i++)
    {
        if (channel == 0 || channel == i + 1)
            channels.push_back(fm_channel_json(ym3438, i));
    }

    result["channels"] = channels;
    return result;
}

json DebugAdapter::GetYM3438Registers(int part)
{
    if (part < 0 || part > 1)
        return {{"error", "part must be 0 or 1"}};

    YM3438* ym3438 = m_core->GetAudio()->GetYM3438();
    u16 latch = ym3438->GetSelectedAddress();
    json registers = json::array();

    for (int address = 0x20; address < 0x100; address++)
    {
        char name[64];

        if (!gui_debug_ym3438_register_name(part, (u8)address, name, sizeof(name)))
            continue;

        registers.push_back({{"address", hex_text(address, 2)}, {"name", name},
            {"value", hex_text(ym3438->GetRegister((u16)((part << 8) | address)), 2)}});
    }

    return {
        {"part", part},
        {"address_latch", {{"part", (latch >> 8) & 1}, {"address", hex_text(latch & 0xFF, 2)}}},
        {"registers", registers}
    };
}

json DebugAdapter::GetRF5C68Status()
{
    Audio* audio = m_core->GetAudio();
    RF5C68* rf5c68 = audio->GetRF5C68();
    RF5C68::RF5C68_State* state = rf5c68->GetState();
    json channels = json::array();

    for (int i = 0; i < RF5C68_CHANNEL_COUNT; i++)
    {
        RF5C68::RF5C68_Channel& ch = state->channels[i];

        channels.push_back({
            {"channel", i + 1},
            {"enabled", ch.enabled != 0},
            {"sounding", state->enabled && ch.enabled},
            {"muted", rf5c68->IsChannelMuted(i)},
            {"envelope", hex_text(ch.envelope, 2)},
            {"pan_left", ch.pan & 0x0F},
            {"pan_right", ch.pan >> 4},
            {"step", hex_text(ch.step, 4)},
            {"playback_rate_hz", k_mcp_rf5c68_sample_rate * ch.step / 2048.0},
            {"loop_start", hex_text(ch.loop_start, 4)},
            {"start", hex_text((u32)ch.start << 8, 4)},
            {"address", hex_text(ch.address >> k_rf5c68_address_fraction_bits, 4)}
        });
    }

    return {
        {"pcm_muted", audio->IsSourceMuted(Audio::AUDIO_SOURCE_PCM)},
        {"sound_enabled", state->enabled},
        {"channel_bank", state->channel_bank + 1},
        {"wave_bank", state->wave_bank},
        {"wave_bank_range", hex_text((u32)state->wave_bank << 12, 4) + "-" + hex_text(((u32)state->wave_bank << 12) | 0x0FFF, 4)},
        {"irq_mask", hex_text(state->irq_mask, 2)},
        {"irq_flags", hex_text(state->irq_flags, 2)},
        {"output_sample_rate_hz", k_mcp_rf5c68_sample_rate},
        {"channels", channels}
    };
}

json DebugAdapter::GetPCM16Status()
{
    static const char* const formats[5] = { "wav8_mono", "wav8_stereo", "wav16_mono", "wav16_stereo", "snd" };
    Audio* audio = m_core->GetAudio();
    PCM16* pcm16 = audio->GetPCM16();
    PCM16::PCM16_State* state = pcm16->GetState();
    u64 clocks = audio->GetState()->clocks;
    u8 transfer = audio->PeekPCM16(0x051C, clocks);
    u8 causes = pcm16->GetIRQCauses();
    int line = pcm16->GetIRQLine();
    json registers = json::object();

    for (u16 port = 0x0510; port <= 0x051F; port++)
        registers[hex_text(port, 4)] = hex_text(audio->PeekPCM16(port, clocks), 2);

    json volume = json::array();

    for (int channel = 2; channel < 4; channel++)
    {
        s32 gain = audio->GetVolumeGain(0, channel);
        volume.push_back(gain > 0 ? json(20.0 * log10((double)gain / 32768.0)) : json());
    }

    return {
        {"fitted", pcm16->IsFitted()},
        {"muted", audio->IsSourceMuted(Audio::AUDIO_SOURCE_PCM16)},
        {"direction", pcm16->IsRecording() ? "record" : "play"},
        {"format", formats[pcm16->GetFormat()]},
        {"conversion_lsb_bit", (state->mode & 0x07) + 1},
        {"sample_rate_hz", k_pcm16_rates[state->clock] / 2.0},
        {"transfer", (state->transfer_control & 0x01) != 0 ? "stopped" :
            (state->transfer_control & 0x02) != 0 ? "software" : "dma"},
        {"data_port", pcm16->IsSoftwareTransfer() ? "transfer" : "level_monitor"},
        {"ad_ready", (transfer & 0x80) == 0},
        {"da_ready", (transfer & 0x40) == 0},
        {"irq", line >= 0 ? json(line) : json()},
        {"causes", {{"dma_end", (causes & 0x10) != 0}, {"buffer_error", (causes & 0x20) != 0},
            {"input", (causes & 0x40) != 0}}},
        {"dma", {
            {"access", state->bank != 0 ? "base" : "current"},
            {"base_address", hex_text(state->base_address, 8)},
            {"current_address", hex_text(state->current_address, 8)},
            {"base_count", hex_text(state->base_count, 4)},
            {"current_count", hex_text(state->current_count, 4)},
            {"autoinit", (state->dma_control & 0x10) != 0},
            {"end_irq", (state->dma_control & 0x02) != 0},
            {"end", state->terminal_count}
        }},
        {"buffer", {
            {"stages", state->buffer_count},
            {"size", PCM16_BUFFER_SIZE},
            {"overrun", state->overrun},
            {"underrun", state->underrun},
            {"error_irq", (state->buffer_control & 0x80) != 0},
            {"dreq_mask", (state->transfer_control & 0x02) != 0},
            {"buffer_mask", (state->transfer_control & 0x01) != 0}
        }},
        {"monitors", {
            {"level_left", hex_text(state->level_left, 2)},
            {"level_right", hex_text(state->level_right, 2)},
            {"peak", hex_text(state->peak, 2)},
            {"trigger", hex_text(state->threshold, 2)},
            {"input_flag", state->input_flag},
            {"input_irq", (state->transfer_control & 0x20) != 0}
        }},
        {"volume_db", volume},
        {"registers", registers}
    };
}

json DebugAdapter::GetSerialStatus()
{
    static const char* const k_parities[] = { "none", "odd", "even", "mark", "space" };
    SerialPort* port = m_core->GetSerialPort();
    SerialPort::SerialPort_State* state = port->GetState();
    I8251* uart = port->GetUART();
    I8251::I8251_State* chip = uart->GetState();
    SerialCable::SerialCable_Format format = port->GetFormat();
    bool programmed = chip->step == I8251::I8251_STEP_COMMAND;
    const char* clock = (state->control & k_serial_port_external_tx) != 0 ? "external" :
        (uart->GetCharacterClocks() == 0 ? "stopped" : "internal");
    u8 status = uart->ReadStatus();
    u8 inputs = port->GetInputs();
    u8 outputs = port->GetOutputs();
    u8 causes = port->GetCauses();
    u8 fifo = port->GetFIFOStatus();
    Serial_Queue_Status queue;
    char status_text[160];
    json host;
    emu_serial_get_status_text(status_text, sizeof(status_text));

    if (emu_serial_get_device()[0] != 0)
        host = {{"device", emu_serial_get_device()}, {"state", status_text}};

    if (emu_serial_get_status(&queue))
    {
        host["sent"] = queue.sent;
        host["received"] = queue.received;
        host["output_waiting"] = queue.output_waiting;
        host["input_waiting"] = queue.input_waiting;
        host["output_dropped"] = queue.output_dropped;
        host["input_dropped"] = queue.input_dropped;
        host["format_refused"] = queue.format_refused;
        host["break"] = queue.break_active;
        host["lines"] = {{"dtr", (queue.outputs & k_serial_cable_dtr) != 0},
            {"rts", (queue.outputs & k_serial_cable_rts) != 0}, {"cts", (queue.inputs & k_serial_cable_cts) != 0},
            {"dsr", (queue.inputs & k_serial_cable_dsr) != 0}, {"ri", (queue.inputs & k_serial_cable_ri) != 0},
            {"dcd", (queue.inputs & k_serial_cable_dcd) != 0}};

        if (queue.applied.baud != 0)
            host["applied"] = {{"baud", queue.applied.baud}, {"data_bits", queue.applied.data_bits},
                {"parity", k_parities[queue.applied.parity % 5]}, {"stop_bits", queue.applied.stop_half_bits / 2.0}};
    }

    return {
        {"base", "0A00"},
        {"irq", k_serial_port_irq},
        {"irq_line", state->irq},
        {"attached", port->GetCable()->IsAttached() ? "host device" : "none"},
        {"clock", clock},
        {"baud", format.baud != 0 ? json(format.baud) : json()},
        {"mode", hex_text(chip->mode, 2)},
        {"command", hex_text(chip->command, 2)},
        {"status", hex_text(status, 2)},
        {"interrupt_control", hex_text(state->control, 2)},
        {"interrupt_causes", hex_text(causes, 2)},
        {"frame", {{"programmed", programmed}, {"synchronous", uart->IsSynchronous()}, {"data_bits", format.data_bits},
            {"parity", k_parities[format.parity]}, {"stop_bits", format.stop_half_bits / 2.0}}},
        {"command_bits", {{"transmit", (chip->command & k_i8251_command_transmit) != 0},
            {"receive", (chip->command & k_i8251_command_receive) != 0},
            {"break", (chip->command & k_i8251_command_break) != 0}}},
        {"status_bits", {{"tx_ready", (status & k_i8251_status_tx_ready) != 0},
            {"rx_ready", (status & k_i8251_status_rx_ready) != 0}, {"tx_empty", (status & k_i8251_status_tx_empty) != 0},
            {"parity_error", (status & k_i8251_status_parity) != 0}, {"overrun", (status & k_i8251_status_overrun) != 0},
            {"framing_error", (status & k_i8251_status_framing) != 0}, {"dsr", (status & k_i8251_status_dsr) != 0}}},
        {"modem_lines", {{"dtr", (outputs & k_serial_cable_dtr) != 0}, {"rts", (outputs & k_serial_cable_rts) != 0},
            {"cts", (inputs & k_serial_port_input_cts) != 0}, {"dsr", (inputs & k_serial_port_input_dsr) != 0},
            {"cd", (inputs & k_serial_port_input_cd) != 0}, {"ci", (inputs & k_serial_port_input_ci) != 0}}},
        {"interrupt_enable", {{"tx_ready", (state->control & k_serial_port_enable_tx) != 0},
            {"rx_ready", (state->control & k_serial_port_enable_rx) != 0},
            {"sync_detect", (state->control & k_serial_port_enable_sync) != 0},
            {"cts", (state->control & k_serial_port_enable_cts) != 0},
            {"ci", (state->control & k_serial_port_enable_ci) != 0}}},
        {"fifo", {{"present", port->HasFIFO()}, {"enabled", chip->fifo}, {"status", port->HasFIFO() ?
            json(hex_text(fifo, 2)) : json()}, {"rx_count", chip->rx_count}, {"tx_count", chip->tx_count},
            {"shift_register_full", chip->shift_full}}},
        {"host_device", host}
    };
}

json DebugAdapter::GetMIDIStatus()
{
    static const char* const captures[3] = { "off", "on", "silent" };
    static const char* const engines[GT_MIDI_ENGINE_COUNT] = { "none", "mt32", "soundfont" };
    Audio* audio = m_core->GetAudio();
    MidiCard* card = audio->GetMidiCard();
    MidiCard::MidiCard_State* state = card->GetState();
    MidiOut* midi = audio->GetMidiOut();
    const MidiOut::MidiOut_Stats* stats = midi->GetStats();
    const MidiOut::MidiOut_Synth& machine = midi->GetState()->machine;
    u64 clocks = m_core->GetScheduler()->GetClocks();
    u64 tick = clocks / k_midi_card_clock_divisor;
    bool fitted = card->IsFitted();
    int known = emu_midi_get_known_synth();
    json outputs = json::array();
    json counters = json::array();
    MidiSynth::MidiSynth_Status synth;
    audio->GetMidiSynth()->GetStatus(&synth);

    for (int i = 0; i < MIDI_CARD_OUTPUTS; i++)
    {
        I8251* uart = card->GetUART(i);
        outputs.push_back({{"output", i == 0 ? "A" : "B"}, {"mode", hex_text(uart->GetState()->mode, 2)},
            {"command", hex_text(uart->GetState()->command, 2)}, {"status", hex_text(uart->ReadStatus(), 2)},
            {"bytes", state->bytes[i]}});
    }

    for (int i = 0; i < I8253_COUNTER_COUNT; i++)
    {
        const I8253::I8253_Counter& counter = card->GetTimer()->GetState()->counters[i];
        counters.push_back({{"counter", i}, {"programmed", counter.programmed}, {"mode", counter.mode},
            {"reload", hex_text(counter.reload, 4)}, {"count", hex_text(card->GetTimer()->PeekCount(i, tick), 4)},
            {"output", card->GetTimer()->PeekOutput(i, tick)}});
    }

    return {
        {"card", {
            {"fitted", fitted},
            {"fifo_enabled", (state->fifo_control & k_midi_card_fifo_enable) != 0},
            {"output_mask", hex_text(state->output_mask, 2)},
            {"output_requests", hex_text(fitted ? card->GetOutputRequests() : 0, 2)},
            {"input_mask", hex_text(state->input_mask, 2)},
            {"timer_mask", hex_text(state->timer_mask, 2)},
            {"timer_requests", hex_text(fitted ? card->GetTimerRequests(clocks) : 0, 2)},
            {"outputs", outputs},
            {"timer", counters}
        }},
        {"midi_out", {
            {"capture", captures[midi->GetCapture()]},
            {"messages", stats->messages},
            {"bytes", stats->bytes},
            {"dropped", stats->dropped + midi_queue_get_dropped()},
            {"sysex_log", machine.log_size},
            {"sysex_log_full", machine.log_full},
            {"music", known >= 0 ? json(k_midi_synths[known].id) : json()},
            {"detected", midi->GetDetected() >= 0 ? json(k_midi_synths[midi->GetDetected()].id) : json()},
            {"port", emu_midi_get_port()},
            {"wanted_port", emu_midi_get_wanted_port()}
        }},
        {"synth", {
            {"engine", engines[synth.engine]},
            {"mt32_open", synth.mt32_open},
            {"soundfont_open", synth.soundfont_open},
            {"voices", synth.voices},
            {"max_voices", synth.max_voices},
            {"render_ms", synth.render_ms},
            {"muted", audio->IsSourceMuted(Audio::AUDIO_SOURCE_MIDI)}
        }}
    };
}

json DebugAdapter::GetSoundStatus()
{
    Audio* audio = m_core->GetAudio();
    Audio::Audio_State* state = audio->GetState();
    YM3438::YM3438_State* fm = audio->GetYM3438()->GetState();
    RF5C68::RF5C68_State* pcm = audio->GetRF5C68()->GetState();
    json volumes = json::array();

    for (int chip = 0; chip < AUDIO_VOLUME_CHIPS; chip++)
    {
        json channels = json::array();

        for (int channel = 0; channel < AUDIO_VOLUME_CHANNELS; channel++)
        {
            u8 control = state->volume_control[chip][channel];
            s32 gain = audio->GetVolumeGain(chip, channel);
            json entry = {
                {"channel", channel},
                {"data", hex_text(state->volume_data[chip][channel], 2)},
                {"enabled", (control & 0x04) != 0},
                {"fixed_0db", (control & 0x08) != 0},
                {"fixed_minus_32db", (control & 0x10) != 0}
            };

            if (gain > 0)
                entry["gain_db"] = 20.0 * log10((double)gain / 32768.0);
            else
                entry["gain_db"] = json();

            if (chip == 1 && channel < 2)
                entry["use"] = channel == 0 ? "cdda_left" : "cdda_right";
            else if (chip == 0 && channel >= 2 && audio->GetPCM16()->IsFitted())
                entry["use"] = channel == 2 ? "pcm16_left" : "pcm16_right";

            channels.push_back(entry);
        }

        volumes.push_back({{"chip", chip + 1}, {"port", hex_text(0x04E0 + chip * 2, 4)},
            {"selected_channel", state->volume_channel[chip]}, {"channels", channels}});
    }

    return {
        {"electronic_volume", volumes},
        {"output_gates", {
            {"mute_control", hex_text(state->mute_control, 2)},
            {"fm_enabled", (state->mute_control & 0x02) != 0},
            {"pcm_enabled", (state->mute_control & 0x01) != 0},
            {"output_control", hex_text(state->output_control, 2)},
            {"output_enabled", (state->output_control & 0x40) != 0},
            {"level_leds", (state->output_control & 0x80) == 0}
        }},
        {"interrupts", {
            {"cause_fm", fm->timer_a_flag || fm->timer_b_flag},
            {"cause_pcm", pcm->irq_flags != 0},
            {"fm_timer_a_flag", fm->timer_a_flag != 0},
            {"fm_timer_b_flag", fm->timer_b_flag != 0},
            {"pcm_mask", hex_text(pcm->irq_mask, 2)},
            {"pcm_flags", hex_text(pcm->irq_flags, 2)}
        }},
        {"debugger_mutes", {
            {"fm", audio->IsSourceMuted(Audio::AUDIO_SOURCE_FM)},
            {"pcm", audio->IsSourceMuted(Audio::AUDIO_SOURCE_PCM)},
            {"cdda", audio->IsSourceMuted(Audio::AUDIO_SOURCE_CDDA)},
            {"buzzer", audio->IsSourceMuted(Audio::AUDIO_SOURCE_BUZZER)},
            {"pcm16", audio->IsSourceMuted(Audio::AUDIO_SOURCE_PCM16)},
            {"midi", audio->IsSourceMuted(Audio::AUDIO_SOURCE_MIDI)}
        }}
    };
}

json DebugAdapter::SetAudioMute(const std::string& source, int channel, bool mute)
{
    Audio* audio = m_core->GetAudio();

    if (source == "fm")
    {
        if (channel == 0)
            audio->SetSourceMute(Audio::AUDIO_SOURCE_FM, mute);
        else if (channel >= 1 && channel <= YM3438_CHANNEL_COUNT)
            audio->GetYM3438()->SetChannelMute(channel - 1, mute);
        else
            return {{"error", "FM channel must be 1-6"}};
    }
    else if (source == "pcm")
    {
        if (channel == 0)
            audio->SetSourceMute(Audio::AUDIO_SOURCE_PCM, mute);
        else if (channel >= 1 && channel <= RF5C68_CHANNEL_COUNT)
            audio->GetRF5C68()->SetChannelMute(channel - 1, mute);
        else
            return {{"error", "PCM channel must be 1-8"}};
    }
    else if (source == "cdda")
    {
        if (channel != 0)
            return {{"error", "CD-DA has no channels"}};

        audio->SetSourceMute(Audio::AUDIO_SOURCE_CDDA, mute);
    }
    else if (source == "buzzer")
    {
        if (channel != 0)
            return {{"error", "Buzzer has no channels"}};

        audio->SetSourceMute(Audio::AUDIO_SOURCE_BUZZER, mute);
    }
    else if (source == "pcm16")
    {
        if (channel != 0)
            return {{"error", "16-bit PCM has no channels"}};

        audio->SetSourceMute(Audio::AUDIO_SOURCE_PCM16, mute);
    }
    else if (source == "midi")
    {
        if (channel != 0)
            return {{"error", "MIDI has no channels"}};

        audio->SetSourceMute(Audio::AUDIO_SOURCE_MIDI, mute);
    }
    else
        return {{"error", "source must be fm, pcm, cdda, buzzer, pcm16 or midi"}};

    json result = {{"success", true}, {"source", source}, {"muted", mute}};

    if (channel != 0)
        result["channel"] = channel;

    return result;
}

static std::string msf_text(u32 lba)
{
    GT_CdRomMSF msf;
    char text[16];
    LbaToMsf(lba, &msf);
    snprintf(text, sizeof(text), "%02u:%02u:%02u", msf.minutes, msf.seconds, msf.frames);
    return text;
}

json DebugAdapter::GetCDROMStatus()
{
    CdRom* cdrom = m_core->GetCDROM();
    CdRom::CdRom_State* state = cdrom->GetState();
    CdRomMedia* media = m_core->GetCDROMMedia();
    u8 master = cdrom->Peek(0x04C0);
    u8 command = state->command & k_cdrom_command_mask;
    bool reading = gui_debug_cdrom_reading();
    bool ready = media->IsReady();
    u32 head = gui_debug_cdrom_head();
    json params = json::array();
    json queue = json::array();
    static const char* transfer_names[4] = { "off", "ready", "dma", "cpu" };

    for (int i = 0; i < CDROM_PARAM_COUNT; i++)
        params.push_back(hex_text(state->active_params[i], 2));

    for (int i = 0; i < MIN((int)state->status_count, 4); i++)
        queue.push_back(hex_text(state->status[(state->status_head + i) % CDROM_STATUS_QUEUE_SIZE], 2));

    json drive = {{"state", to_lower_ascii(gui_debug_cdrom_drive_state())}};

    if (ready)
    {
        s32 track = media->FindTrackFromLBA(head, true);
        drive["head_lba"] = head;
        drive["head_msf"] = msf_text(head + 150);

        if (track >= 0)
            drive["head_track"] = track + 1;
    }

    if (reading)
    {
        drive["read_start_lba"] = state->read_lba;
        drive["read_end_lba"] = state->read_end_lba;
        drive["sectors_left"] = state->read_lba <= state->read_end_lba ? state->read_end_lba - state->read_lba + 1 : 0;
    }

    json media_json = {{"ready", ready}, {"disc_changed", state->disc_changed}};

    if (ready)
    {
        GT_CdRomMSF length = media->GetCdRomLength();
        char text[16];
        snprintf(text, sizeof(text), "%02u:%02u:%02u", length.minutes, length.seconds, length.frames);
        media_json["type"] = media->GetFileExtension();
        media_json["tracks"] = media->GetTrackCount();
        media_json["length"] = text;
        media_json["sectors"] = media->GetSectorCount();
    }

    return {
        {"ports", {
            {"master_status", hex_text(master, 2)},
            {"sirq", (master & 0x80) != 0},
            {"dei", (master & 0x40) != 0},
            {"cpu_transfer", (master & 0x20) != 0},
            {"dma_transfer", (master & 0x10) != 0},
            {"status_available", (master & 0x02) != 0},
            {"command_ready", (master & 0x01) != 0},
            {"command", hex_text(state->command, 2)},
            {"command_name", gui_debug_cdrom_command_name(command)},
            {"command_irq", (state->command & k_cdrom_flag_irq) != 0},
            {"command_status", (state->command & k_cdrom_flag_status) != 0},
            {"parameters", params},
            {"pending_parameters", state->param_count},
            {"status_queue_count", state->status_count},
            {"status_queue_next", queue},
            {"transfer", transfer_names[state->transfer & 3]}
        }},
        {"interrupts", {
            {"sirq_enabled", state->enable_sirq},
            {"sirq_pending", state->sirq},
            {"dei_enabled", state->enable_dei},
            {"dei_pending", state->dei},
            {"irq9", (state->sirq && state->sirq_irq && state->enable_sirq) || (state->dei && state->enable_dei)}
        }},
        {"drive", drive},
        {"media", media_json}
    };
}

json DebugAdapter::ListCDROMTracks()
{
    CdRomMedia* media = m_core->GetCDROMMedia();

    if (!media->IsReady())
        return {{"error", "No CD-ROM inserted"}};

    const std::vector<CdRomImage::Track>& tracks = media->GetTracks();
    s32 current = media->FindTrackFromLBA(gui_debug_cdrom_head(), true);
    json list = json::array();

    for (size_t i = 0; i < tracks.size(); i++)
    {
        const CdRomImage::Track& track = tracks[i];
        json entry = {
            {"track", (int)i + 1},
            {"type", track.type == GT_CDROM_AUDIO_TRACK ? "audio" : "data"},
            {"format", TrackTypeName(track.type)},
            {"start_msf", msf_text(track.start_lba + 150)},
            {"end_msf", msf_text(track.end_lba + 150)},
            {"length", msf_text(track.sector_count)},
            {"start_lba", track.start_lba},
            {"end_lba", track.end_lba},
            {"sectors", track.sector_count},
            {"current", (s32)i == current}
        };

        if (track.has_lead_in)
            entry["pregap_sectors"] = track.start_lba - track.lead_in_lba;

        list.push_back(entry);
    }

    GT_CdRomMSF length = media->GetCdRomLength();
    char text[16];
    snprintf(text, sizeof(text), "%02u:%02u:%02u", length.minutes, length.seconds, length.frames);

    return {
        {"file_name", media->GetFileName()},
        {"length", text},
        {"sectors", media->GetSectorCount()},
        {"note", "MSF values are absolute (LBA + 150), as the drive reports them"},
        {"tracks", list}
    };
}

json DebugAdapter::GetCDROMAudioStatus()
{
    Audio* audio = m_core->GetAudio();
    CdRomAudio::CdRomAudio_State* state = m_core->GetCDROMAudio()->GetState();
    CdRomMedia* media = m_core->GetCDROMMedia();
    bool active = state->play_state != CdRomAudio::CDROM_AUDIO_IDLE;
    json result = {
        {"state", to_lower_ascii(k_debug_cdda_play_states[state->play_state % 3])},
        {"cdda_muted", audio->IsSourceMuted(Audio::AUDIO_SOURCE_CDDA)}
    };

    if (active)
    {
        s32 track = media->IsReady() ? media->FindTrackFromLBA(state->current_lba, true) : -1;
        result["end"] = state->repeat ? "repeat" : "stop";
        result["start_lba"] = state->start_lba;
        result["start_msf"] = msf_text(state->start_lba + 150);
        result["stop_lba"] = state->end_lba;
        result["stop_msf"] = msf_text(state->end_lba + 150);
        result["current_lba"] = state->current_lba;
        result["current_msf"] = msf_text(state->current_lba + 150);

        if (track >= 0)
        {
            u32 position = state->current_lba - MIN(state->current_lba, media->GetTracks()[track].start_lba);
            result["track"] = track + 1;
            result["track_position_lba"] = position;
            result["track_position"] = msf_text(position);
        }
    }

    json volume = json::object();

    for (int channel = 0; channel < 2; channel++)
    {
        s32 gain = audio->GetVolumeGain(1, channel);
        volume[channel == 0 ? "left_db" : "right_db"] = gain > 0 ? json(20.0 * log10((double)gain / 32768.0)) : json();
    }

    result["volume"] = volume;
    return result;
}

// A failed read on a physical drive would mark the disc as failed for the game too
json DebugAdapter::ReadCDROMSector(u32 lba, const std::string& mode)
{
    CdRomMedia* media = m_core->GetCDROMMedia();

    if (!media->IsReady())
        return {{"error", "No CD-ROM inserted"}};

    if (m_core->GetMedia()->IsPhysicalCdRom())
        return {{"error", "Not available for physical CD drives: a failed read would stop the drive for the game"}};

    if (lba >= media->GetSectorCount())
        return {{"error", "lba must be below " + std::to_string(media->GetSectorCount())}};

    if (mode != "user" && mode != "raw")
        return {{"error", "mode must be user or raw"}};

    s32 track = media->FindTrackFromLBA(lba);
    bool audio = media->IsAudioSector(lba);

    if (mode == "user" && audio)
        return {{"error", "Audio sectors have no user data; use mode raw"}};

    u8 buffer[2352];
    u32 head = media->GetCurrentSector();
    bool ok = mode == "raw" ? media->ReadRawSector2352(lba, buffer) : media->ReadSector(lba, buffer);
    media->SetCurrentSector(head);

    if (!ok)
        return {{"error", "Failed to read the sector"}};

    u32 size = mode == "raw" ? 2352 : 2048;
    json result = {
        {"lba", lba},
        {"msf", msf_text(lba + 150)},
        {"mode", mode},
        {"type", audio ? "audio" : "data"},
        {"size", size},
        {"data", hex_string(buffer, size, true, ' ')}
    };

    if (track >= 0)
        result["track"] = track + 1;

    return result;
}

json DebugAdapter::GetFDCStatus()
{
    FDC* fdc = m_core->GetFDC();
    FDC::FDC_State* state = fdc->GetState();
    MB8877::MB8877_State* mb8877 = fdc->GetMB8877()->GetState();
    u64 clocks = m_core->GetScheduler()->GetClocks();
    u8 status = fdc->Peek(0x0200, clocks);
    u8 drive_status = fdc->Peek(0x0208, clocks);
    char command[48];
    json bits = json::array();

    gui_debug_mb8877_command(mb8877->command, command, sizeof(command));

    for (int bit = 7; bit >= 0; bit--)
    {
        if (IS_SET_BIT(status, bit))
            bits.push_back(mb8877->type1 ? k_debug_mb8877_type1_status[bit] : k_debug_mb8877_type2_status[bit]);
    }

    int selected = fdc->GetSelectedDrive();
    json select = {
        {"value", hex_text(state->drive_select, 2)},
        {"rpm", fdc->GetRPM()}
    };

    if (selected >= 0)
        select["selected_drive"] = selected;
    else
        select["selected_drive"] = json();

    return {
        {"registers", {
            {"status", hex_text(status, 2)},
            {"status_type", mb8877->type1 ? "type_1" : "type_2_3"},
            {"status_bits", bits},
            {"command", hex_text(mb8877->command, 2)},
            {"command_decoded", command},
            {"track", hex_text(mb8877->track, 2)},
            {"sector", hex_text(mb8877->sector, 2)},
            {"data", hex_text(mb8877->data, 2)}
        }},
        {"signals", {
            {"busy", (status & 0x01) != 0},
            {"drq", mb8877->drq},
            {"intrq", mb8877->intrq},
            {"irq6", mb8877->intrq && (state->drive_control & k_fdc_irq_enable) != 0}
        }},
        {"drive_control", {
            {"value", hex_text(state->drive_control, 2)},
            {"irq_enable", (state->drive_control & k_fdc_irq_enable) != 0},
            {"density", (state->drive_control & k_fdc_double_density) ? "mfm" : "fm"},
            {"side", (state->drive_control & k_fdc_side) ? 1 : 0},
            {"motor", (state->drive_control & k_fdc_motor) != 0},
            {"slow_clock", (state->drive_control & k_fdc_slow_clock) != 0}
        }},
        {"drive_status", {{"value", hex_text(drive_status, 2)}, {"ready", (drive_status & 0x02) != 0}}},
        {"drive_select", select},
        {"drive_switch", hex_text(state->drive_switch, 2)}
    };
}

json DebugAdapter::ListFloppyDrives()
{
    FDC* fdc = m_core->GetFDC();
    int present = m_core->GetMachineConfig().floppy_drives;
    int selected = fdc->GetSelectedDrive();
    u64 clocks = m_core->GetScheduler()->GetClocks();
    json drives = json::array();

    for (int drive = 0; drive < FDC_DRIVES; drive++)
    {
        FloppyDisk* disk = fdc->GetDisk(drive);
        json entry = {{"drive", drive}, {"present", drive < present}, {"inserted", disk->IsInserted()}};

        if (drive < present)
        {
            entry["head_cylinder"] = fdc->GetState()->cylinders[drive];
            entry["selected"] = selected == drive;
            entry["motor"] = selected == drive && fdc->IsSpinning();
            entry["ready"] = selected == drive && fdc->IsReady(clocks);
        }

        if (disk->IsInserted())
        {
            Emu_FloppyInfo info;
            int cylinders = 0;
            int heads = 0;
            int sectors = 0;
            int sector_size = 0;
            u32 total_size = 0;
            bool mixed = false;

            char name[64] = { };
            gui_debug_floppy_disk_name(disk, name, sizeof(name));
            entry["header_name"] = name;

            if (emu_floppy_get_info(drive, &info))
            {
                entry["file_path"] = info.path;
                entry["disk_name"] = emu_floppy_get_disk_name(drive, info.disk_index);
                entry["disk_index"] = info.disk_index;
                entry["disk_count"] = info.disk_count;
            }

            entry["media"] = k_debug_floppy_media_names[disk->GetMedia() % 3];
            entry["rpm"] = disk->GetRPM();
            entry["write_protected"] = disk->IsWriteProtected();
            entry["modified"] = disk->IsDirty();

            if (gui_debug_floppy_geometry(disk, cylinders, heads, sectors, sector_size, total_size, mixed))
                entry["geometry"] = {{"cylinders", cylinders}, {"heads", heads}, {"sectors", sectors},
                    {"sector_size", sector_size}, {"total_size", total_size}, {"mixed", mixed}};
        }

        drives.push_back(entry);
    }

    return {{"drives", drives}};
}

static bool has_floppy_drive(GeartownsCore* core, int drive)
{
    return (drive >= 0) && (drive < MIN(FDC_DRIVES, core->GetMachineConfig().floppy_drives));
}

static std::string no_floppy_drive_text(int drive)
{
    return "This machine has no drive " + std::to_string(drive);
}

static FloppyDisk* get_floppy_disk(GeartownsCore* core, int drive, std::string& error)
{
    if (!has_floppy_drive(core, drive))
    {
        error = no_floppy_drive_text(drive);
        return NULL;
    }

    FloppyDisk* disk = core->GetFDC()->GetDisk(drive);

    if (!disk->IsInserted())
    {
        error = "No disk in drive " + std::to_string(drive);
        return NULL;
    }

    return disk;
}

json DebugAdapter::ListFloppySectors(int drive, int cylinder, int head)
{
    std::string error;
    FloppyDisk* disk = get_floppy_disk(m_core, drive, error);

    if (!IsValidPointer(disk))
        return {{"error", error}};

    if (cylinder < 0 || cylinder >= k_floppy_tracks / 2 || head < 0 || head > 1)
        return {{"error", "cylinder must be 0-81 and head 0-1"}};

    FloppyDisk_Sector sectors[k_floppy_max_sectors];
    int count = disk->GetSectors(cylinder * 2 + head, sectors);
    json list = json::array();

    for (int i = 0; i < count; i++)
    {
        const FloppyDisk_Sector& sector = sectors[i];
        list.push_back({
            {"index", i},
            {"c", hex_text(sector.id[0], 2)},
            {"h", hex_text(sector.id[1], 2)},
            {"r", hex_text(sector.id[2], 2)},
            {"n", hex_text(sector.id[3], 2)},
            {"size", sector.size},
            {"density", sector.fm ? "fm" : "mfm"},
            {"deleted", sector.deleted},
            {"status", to_lower_ascii(gui_debug_floppy_status_name(sector.status))},
            {"image_offset", hex_text(sector.header + k_floppy_sector_header_size, 6)}
        });
    }

    return {{"drive", drive}, {"cylinder", cylinder}, {"head", head}, {"formatted", count > 0}, {"sectors", list}};
}

json DebugAdapter::ReadFloppySector(int drive, int cylinder, int head, int sector)
{
    std::string error;
    FloppyDisk* disk = get_floppy_disk(m_core, drive, error);

    if (!IsValidPointer(disk))
        return {{"error", error}};

    if (cylinder < 0 || cylinder >= k_floppy_tracks / 2 || head < 0 || head > 1 || sector < 0 || sector > 255)
        return {{"error", "cylinder must be 0-81, head 0-1 and sector 0-255"}};

    FloppyDisk_Sector sectors[k_floppy_max_sectors];
    int count = disk->GetSectors(cylinder * 2 + head, sectors);

    for (int i = 0; i < count; i++)
    {
        const FloppyDisk_Sector& entry = sectors[i];

        if (entry.id[2] != sector)
            continue;

        u32 offset = entry.header + k_floppy_sector_header_size;
        u32 size = MIN((u32)entry.size, disk->GetImageSize() > offset ? disk->GetImageSize() - offset : 0);

        return {
            {"drive", drive},
            {"cylinder", cylinder},
            {"head", head},
            {"id", {{"c", hex_text(entry.id[0], 2)}, {"h", hex_text(entry.id[1], 2)}, {"r", hex_text(entry.id[2], 2)},
                {"n", hex_text(entry.id[3], 2)}}},
            {"density", entry.fm ? "fm" : "mfm"},
            {"deleted", entry.deleted},
            {"status", to_lower_ascii(gui_debug_floppy_status_name(entry.status))},
            {"image_offset", hex_text(offset, 6)},
            {"size", size},
            {"data", hex_string(disk->GetImage() + offset, size, true, ' ')}
        };
    }

    return {{"error", "Sector " + std::to_string(sector) + " (R=0x" + hex_text(sector, 2) + ") not found on that track"}};
}

json DebugAdapter::InsertFloppy(int drive, const std::string& file_path, const json& write_protected)
{
    if (!has_floppy_drive(m_core, drive))
        return {{"error", no_floppy_drive_text(drive)}};

    if (write_protected.is_boolean() && !write_protected.get<bool>() &&
        (config_emulator.floppy_changes == config_FloppyChanges_Off))
        return {{"error", "Cannot insert a writable floppy while Remember Changes is off."}};

    if (!emu_floppy_insert(drive, file_path.c_str(), false))
        return {{"error", "Failed to insert the floppy image"}};

    if (write_protected.is_boolean())
    {
        bool drive_setting = config_emulator.floppy_write_protected[drive];
        bool changed = emu_floppy_set_write_protected(drive, write_protected.get<bool>());
        config_emulator.floppy_write_protected[drive] = drive_setting;

        if (!changed)
            return {{"error", "Unable to change the write protection of the inserted floppy."}};
    }

    return {{"success", true}, {"drive", drive}, {"file_path", file_path},
        {"write_protected", m_core->GetFDC()->GetDisk(drive)->IsWriteProtected()}};
}

static const char* const k_blank_floppy_types[FLOPPY_BLANK_COUNT] = { "2hd_1232kb", "2dd_640kb", "2dd_720kb", "2hd_1440kb" };

json DebugAdapter::CreateBlankFloppy(int drive, const std::string& file_path, const std::string& type, bool formatted)
{
    if (!has_floppy_drive(m_core, drive))
        return {{"error", no_floppy_drive_text(drive)}};

    const char* path = file_path.c_str();
    bool d77 = ends_with_no_case(path, ".d77");

    if (!is_absolute_path(path))
        return {{"error", "file_path must be an absolute path"}};

    if (!d77 && !ends_with_no_case(path, ".hdm") && !ends_with_no_case(path, ".img") && !ends_with_no_case(path, ".xdf"))
        return {{"error", "file_path must end in .d77, .hdm, .img or .xdf"}};

    if (!formatted && !d77)
        return {{"error", "An unformatted disk can only be saved as .d77"}};

    if (path_exists(path))
        return {{"error", "A file already exists at " + file_path}};

    int blank = -1;

    for (int i = 0; i < FLOPPY_BLANK_COUNT; i++)
    {
        if (type == k_blank_floppy_types[i])
            blank = i;
    }

    if (blank < 0)
        return {{"error", "Unknown disk type: " + type}};

    if (!emu_floppy_create_blank(drive, path, blank, formatted, false))
        return {{"error", "Failed to create the blank disk"}};

    return {{"success", true}, {"drive", drive}, {"file_path", file_path}, {"type", type}, {"formatted", formatted},
        {"write_protected", m_core->GetFDC()->GetDisk(drive)->IsWriteProtected()}};
}

json DebugAdapter::EjectFloppy(int drive, bool discard_changes)
{
    if (!has_floppy_drive(m_core, drive))
        return {{"error", no_floppy_drive_text(drive)}};

    if (!m_core->GetFDC()->GetDisk(drive)->IsInserted())
        return {{"error", "No disk in drive " + std::to_string(drive)}};

    if (!emu_floppy_eject(drive, discard_changes))
        return {{"error", "Failed to keep the disk changes; the disk stays inserted"}};

    return {{"success", true}, {"drive", drive}};
}

static json hard_disk_json(int id)
{
    Emu_HardDiskInfo info;
    emu_hard_disk_get_info(id, &info);
    json disk = {{"id", id}, {"attached", info.attached}};

    if (info.attached)
    {
        disk["file_path"] = info.path;
        disk["blocks"] = info.blocks;
        disk["size_mb"] = (double)info.blocks / 2048.0;
        disk["write_protected"] = info.write_protected;
        disk["unwritten_blocks"] = info.unflushed;
    }

    if (info.pending)
        disk["at_next_reset"] = {{"attached", info.pending_attached}, {"file_path", info.pending_path},
            {"write_protected", info.pending_write_protected}};

    return disk;
}

json DebugAdapter::GetSCSIStatus()
{
    static const char* const control_names[8] = { "rst", "dmae", "sel", "w_b", "atn", NULL, "imsk", "wen" };
    static const char* const status_names[8] = { NULL, "int", NULL, "busy", "c_d", "msg", "i_o", "req" };
    static const char* const phase_names[SCSI_PHASE_COUNT] = { "bus_free", "selection", "command", "data_in",
        "data_out", "status", "message_in", "message_out" };

    ScsiController* scsi = m_core->GetSCSI();
    ScsiController::ScsiController_State* state = scsi->GetState();
    std::string interface = to_lower_ascii(gui_debug_scsi_interface());
    std::replace(interface.begin(), interface.end(), ' ', '_');

    if (!scsi->IsFitted())
        return {{"interface", interface}};

    u8 status = scsi->Peek(0x0C32);
    json control_bits = json::array();
    json status_bits = json::array();
    json disks = json::array();

    for (int bit = 7; bit >= 0; bit--)
    {
        if (IsValidPointer(control_names[bit]) && IS_SET_BIT(state->control, bit))
            control_bits.push_back(control_names[bit]);

        if (IsValidPointer(status_names[bit]) && IS_SET_BIT(status, bit))
            status_bits.push_back(status_names[bit]);
    }

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        ScsiDisk* disk = scsi->GetDisk(i);

        if (!disk->IsAttached())
            continue;

        ScsiDisk::ScsiDisk_State* disk_state = disk->GetState();
        disks.push_back({
            {"id", i},
            {"sense_key", hex_text(disk_state->sense_key, 1)},
            {"sense_key_name", k_debug_scsi_sense_keys[disk_state->sense_key & 0x0F]},
            {"sense_code", hex_text(disk_state->sense_code, 2)},
            {"sense_code_name", gui_debug_scsi_sense_code_name(disk_state->sense_code)}
        });
    }

    json result = {
        {"interface", interface},
        {"fast_timing", m_core->IsFastHardDiskTimingEnabled()},
        {"registers", {
            {"control", hex_text(state->control, 2)},
            {"control_bits", control_bits},
            {"status", hex_text(status, 2)},
            {"status_bits", status_bits},
            {"data", hex_text(state->data, 2)},
            {"word_dma_flag", scsi->Decodes(0x0C34) ? json(hex_text(scsi->Peek(0x0C34), 2)) : json()}
        }},
        {"bus", {
            {"phase", phase_names[state->phase % SCSI_PHASE_COUNT]},
            {"target", state->target >= 0 ? json(state->target) : json()},
            {"lun", state->lun},
            {"message", hex_text(state->message, 2)},
            {"message_name", gui_debug_scsi_message_name(state->message)}
        }},
        {"signals", {
            {"drq", state->drq},
            {"irq8", state->interrupt && ((state->control & k_scsi_control_imsk) != 0)},
            {"word_dma", ((k_machine_profiles[m_core->GetMachineConfig().model].features &
                GT_MACHINE_FEATURE_SCSI_WORD_DMA) != 0) && ((state->control & k_scsi_control_wb) != 0)}
        }},
        {"command", json()},
        {"disks", disks}
    };

    if ((state->target >= 0) && (state->command_count != 0))
    {
        ScsiDisk::ScsiDisk_State* disk_state = scsi->GetDisk(state->target)->GetState();
        char decoded[64];
        std::string cdb;
        gui_debug_scsi_received_command(state->command, state->command_count, decoded, sizeof(decoded));

        for (int i = 0; i < state->command_count; i++)
            cdb += (i == 0 ? "" : " ") + hex_text(state->command[i], 2);

        result["command"] = {
            {"cdb", cdb},
            {"decoded", decoded},
            {"status", hex_text(disk_state->status, 2)},
            {"status_name", gui_debug_scsi_status_name(disk_state->status)},
            {"transferred_bytes", disk_state->position},
            {"length_bytes", disk_state->length}
        };
    }

    return result;
}

json DebugAdapter::ListHardDisks()
{
    GT_Machine_Model model = emu_is_empty() ? m_core->GetPendingMachineConfig().model : m_core->GetMachineConfig().model;
    const char* interface = (k_machine_profiles[model].features & GT_MACHINE_FEATURE_SCSI) != 0 ? "built_in" :
        (model == GT_MACHINE_MODEL1_2) ? "card" : "none";
    json disks = json::array();

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
        disks.push_back(hard_disk_json(i));

    return {{"interface", interface}, {"interface_fitted", m_core->GetMachineConfig().scsi}, {"disks", disks}};
}

json DebugAdapter::AttachHardDisk(int id, const std::string& file_path, const json& write_protected,
    const json& create_size_mb, bool formatted)
{
    if ((id < 0) || (id >= GT_MAX_HARD_DISKS))
        return {{"error", "id must be 0-6"}};

    const char* path = file_path.c_str();
    bool protect = write_protected.is_boolean() ? write_protected.get<bool>() :
        config_emulator.hard_disk_write_protected[id] != 0;

    if (!is_absolute_path(path))
        return {{"error", "file_path must be an absolute path"}};

    if (create_size_mb.is_number_integer())
    {
        int size_mb = create_size_mb.get<int>();

        if ((size_mb < 1) || (size_mb > 2047))
            return {{"error", "create_size_mb must be 1-2047"}};

        if (path_exists(path))
            return {{"error", "A file already exists at " + file_path}};

        if (!emu_hard_disk_create(id, path, size_mb, formatted, protect))
            return {{"error", "Failed to create the hard disk image"}};
    }
    else if (!emu_hard_disk_attach(id, path, protect))
        return {{"error", "Failed to attach the hard disk image"}};

    json result = hard_disk_json(id);
    result["success"] = true;
    return result;
}

json DebugAdapter::DetachHardDisk(int id)
{
    if ((id < 0) || (id >= GT_MAX_HARD_DISKS))
        return {{"error", "id must be 0-6"}};

    if (!emu_hard_disk_detach(id))
        return {{"error", "Unable to write the hard disk changes, the disk stays attached"}};

    json result = hard_disk_json(id);
    result["success"] = true;
    return result;
}

json DebugAdapter::FlushHardDisks()
{
    if (!emu_hard_disk_flush())
        return {{"error", "Unable to write the hard disk changes, they stay in memory"}};

    return {{"success", true}};
}

json DebugAdapter::ReadHardDiskSector(int id, s64 lba)
{
    if ((id < 0) || (id >= GT_MAX_HARD_DISKS))
        return {{"error", "id must be 0-6"}};

    HardDiskImage* image = m_core->GetHardDisk(id);

    if (!image->IsOpen())
        return {{"error", "No hard disk on ID " + std::to_string(id)}};

    if ((lba < 0) || (lba >= (s64)image->GetBlocks()))
        return {{"error", "lba must be 0-" + std::to_string(image->GetBlocks() - 1)}};

    u8 buffer[k_hard_disk_block_size];

    if (!image->ReadBlock((u32)lba, buffer))
        return {{"error", "Unable to read the image file"}};

    return {{"id", id}, {"lba", lba}, {"data", hex_string(buffer, k_hard_disk_block_size, true, ' ')}};
}

json DebugAdapter::SwapFloppies()
{
    if (m_core->GetMachineConfig().floppy_drives < 2)
        return {{"error", "This machine has a single drive"}};

    emu_floppy_swap();
    return {{"success", true}};
}

json DebugAdapter::SetFloppyWriteProtect(int drive, bool write_protected)
{
    std::string error;
    FloppyDisk* disk = get_floppy_disk(m_core, drive, error);

    if (!IsValidPointer(disk))
        return {{"error", error}};

    if (!emu_floppy_set_write_protected(drive, write_protected))
        return {{"error", "This floppy has no save destination. Use Save As before clearing write protection."}};

    return {{"success", true}, {"drive", drive}, {"write_protected", disk->IsWriteProtected()}};
}

static json memory_card_json(GeartownsCore* core)
{
    Emu_MemoryCardInfo info;
    emu_memory_card_get_info(&info);
    MemoryCard* card = core->GetMemoryCard();
    const GT_Machine_Profile& profile = k_machine_profiles[core->GetMachineConfig().model];
    const GT_Machine_Memory_Map& map = k_machine_maps[profile.map];
    bool jeida4 = (profile.features & GT_MACHINE_FEATURE_JEIDA4) != 0;
    json result = {
        {"inserted", info.inserted},
        {"status", hex_text(card->Peek(0x048A), 2)},
        {"jeida4", jeida4},
        {"window", hex_text(map.memory_card, 8)},
        {"window_size_kb", map.memory_card_size / 1024}
    };

    if (jeida4)
    {
        result["bank"] = card->GetState()->bank;
        result["attribute"] = card->GetState()->attribute;
        result["window_card_offset"] = hex_text(card->GetWindowBase(0), 8);

        if (map.memory_card_bank != 0)
        {
            result["bank_window"] = hex_text(map.memory_card_bank, 8);
            result["bank_window_card_offset"] = hex_text(card->GetWindowBase(1), 8);
        }
    }

    if (info.inserted)
    {
        result["file_path"] = info.path;
        result["size_kb"] = info.size / 1024;
        result["write_protected"] = info.write_protected;
        result["modified"] = info.dirty;
    }

    return result;
}

json DebugAdapter::InsertMemoryCard(const std::string& file_path, const json& write_protected,
    const json& create_size_kb)
{
    const char* path = file_path.c_str();
    bool protect = write_protected.is_boolean() ? write_protected.get<bool>() :
        config_emulator.memory_card_write_protected;

    if (!is_absolute_path(path))
        return {{"error", "file_path must be an absolute path"}};

    if (create_size_kb.is_number_integer())
    {
        int size_kb = create_size_kb.get<int>();

        if ((size_kb < 1) || (size_kb > 65536))
            return {{"error", "create_size_kb must be 1-65536"}};

        if (path_exists(path))
            return {{"error", "A file already exists at " + file_path}};

        if (!emu_memory_card_create(path, (u32)size_kb * 1024, protect))
            return {{"error", "Failed to create the IC memory card image"}};
    }
    else if (!emu_memory_card_insert(path, protect))
        return {{"error", "Failed to insert the IC memory card image (whole KB up to 64 MB); "
            "the current card stays inserted"}};

    json result = memory_card_json(m_core);
    result["success"] = true;
    return result;
}

json DebugAdapter::EjectMemoryCard(bool discard_changes)
{
    if (!m_core->GetMemoryCard()->IsInserted())
        return {{"error", "No IC memory card inserted"}};

    if (!emu_memory_card_eject(discard_changes))
        return {{"error", "Unable to write the card changes; the card stays inserted"}};

    json result = memory_card_json(m_core);
    result["success"] = true;
    return result;
}

bool DebugAdapter::SetTraceCaptureFilters(const std::string& code, const std::string& ports, const std::string& interrupts)
{
    GT_Trace_Filters filters;

    if (!trace_log_parse_filters(code.c_str(), ports.c_str(), interrupts.c_str(), filters))
        return false;

    config_debug.trace_filter_code = code;
    config_debug.trace_filter_ports = ports;
    config_debug.trace_filter_interrupts = interrupts;
    return gui_debug_trace_logger_apply_filters();
}

void DebugAdapter::SetTraceKeepAcrossResets(bool keep)
{
    config_debug.trace_keep_across_resets = keep;
}

json DebugAdapter::GetTraceLog(s64 start, int count, u32 types, const std::string& contains, u32 pc_first, u32 pc_last,
    bool compact)
{
    json result;
    const char* stop_reason = gui_debug_trace_logger_get_stop_reason();
    result["enabled"] = gui_debug_trace_logger_is_enabled();

    if (IsValidPointer(stop_reason))
        result["stopped_by"] = stop_reason;

    TraceLogger* tl = m_core->GetTraceLogger();
    u32 retained = tl->GetCount();
    u64 total = tl->GetSequence();
    u64 oldest = total - retained;

    if (count < 1)
        count = 100;

    if (count > 1000)
        count = 1000;

    u64 actual_start;
    bool overrun = false;

    if (start < 0)
    {
        u64 tail = (u64)(-(start + 1)) + 1;
        actual_start = (total - oldest > tail) ? (total - tail) : oldest;
    }
    else
    {
        actual_start = (u64)start;

        if (actual_start < oldest)
        {
            actual_start = oldest;
            overrun = true;
        }
    }

    if (actual_start >= total)
    {
        result["total_entries"] = retained;
        result["total_logged"] = total;
        result["oldest_sequence"] = oldest;
        result["start"] = actual_start;
        result["next_sequence"] = actual_start;
        result["count"] = 0;
        result["overrun"] = overrun;
        result["lines"] = json::array();
        return result;
    }

    bool filtered = types != 0 || !contains.empty() || pc_first != 0 || pc_last != 0xFFFFFFFFU;
    u64 scan_limit = filtered ? 500000 : (u64)count;
    u64 sequence = actual_start;
    u64 scanned = 0;
    json lines = json::array();
    json sequences = json::array();

    for (; sequence < total && lines.size() < (size_t)count && scanned < scan_limit; sequence++, scanned++)
    {
        u32 index = (u32)(sequence - oldest);
        const GT_Trace_Entry& entry = tl->GetEntry(index);

        if ((types != 0 && !IS_SET_BIT(types, entry.type)) || entry.pc < pc_first || entry.pc > pc_last)
            continue;

        char buf[GT_TRACE_FORMAT_BUFFER_SIZE];
        GT_Trace_Format_Options options = {};
        options.linear = !compact;
        options.registers = !compact;
        options.segments = !compact;
        options.flags = !compact;
        options.bytes = !compact;
        options.cycles = true;
        options.previous_cycle_valid = index > 0;
        options.previous_cycle = options.previous_cycle_valid ? tl->GetEntry(index - 1).cycle : 0;
        trace_logger_format_entry(entry, options, buf, sizeof(buf));

        if (!contains.empty() && strstr(buf, contains.c_str()) == NULL)
            continue;

        lines.push_back(buf);

        if (filtered)
            sequences.push_back(sequence);
    }

    result["total_entries"] = retained;
    result["total_logged"] = total;
    result["oldest_sequence"] = oldest;
    result["overwritten"] = tl->GetOverwritten();
    result["start"] = actual_start;
    result["next_sequence"] = sequence;
    result["count"] = lines.size();
    result["overrun"] = overrun;
    result["lines"] = lines;

    if (filtered)
    {
        result["scanned"] = scanned;
        result["sequences"] = sequences;
    }

    return result;
}

json DebugAdapter::SetTraceLog(bool enabled, u32 flags, const std::string& output, const std::string& memory_size,
    const std::string& disk_size, const std::string& output_path, const u32* event_filters,
    const std::string& vblank_watch_address, const std::string& vblank_watch_operation)
{
    static const char* const k_vblank_watch_operations[] = { "read", "write", "read_write" };
    json result;
    TraceLogger* tl = m_core->GetTraceLogger();

    if (!enabled)
    {
        if (!gui_debug_trace_logger_stop())
        {
            result["error"] = "Unable to stop trace logger cleanly";
            return result;
        }

        tl->SetEnabledFlags(0);
        result["status"] = "stopped";
        result["total_entries"] = tl->GetCount();
        return result;
    }

    bool was_enabled = gui_debug_trace_logger_is_enabled();
    int output_value;

    if (output.empty())
        output_value = was_enabled ? config_debug.trace_output : gui_TraceOutput_Memory;
    else if (output == "memory")
        output_value = gui_TraceOutput_Memory;
    else if (output == "disk")
        output_value = gui_TraceOutput_Disk;
    else
    {
        result["error"] = "Invalid trace output";
        return result;
    }

    int memory_size_value = config_debug.trace_capacity;

    if (!memory_size.empty())
    {
        memory_size_value = gui_debug_trace_logger_memory_size_index(memory_size.c_str());

        if (memory_size_value < 0)
        {
            result["error"] = "Invalid trace memory size";
            return result;
        }
    }

    int disk_size_value = config_debug.trace_disk_size;

    if (!disk_size.empty())
    {
        disk_size_value = gui_debug_trace_logger_disk_size_index(disk_size.c_str());

        if (disk_size_value < 0)
        {
            result["error"] = "Invalid trace disk size";
            return result;
        }
    }

    int vblank_watch_address_value = config_debug.trace_vblank_watch_address;

    if (!vblank_watch_address.empty())
    {
        u32 address = 0;

        if (!parse_hex_with_prefix(vblank_watch_address, &address))
        {
            result["error"] = "Invalid vblank watch address";
            return result;
        }

        vblank_watch_address_value = (int)address;
    }

    int vblank_watch_operation_value = config_debug.trace_vblank_watch_operation;

    if (!vblank_watch_operation.empty())
    {
        vblank_watch_operation_value = -1;

        for (int i = 0; i < 3; i++)
        {
            if (vblank_watch_operation == k_vblank_watch_operations[i])
                vblank_watch_operation_value = i;
        }

        if (vblank_watch_operation_value < 0)
        {
            result["error"] = "Invalid vblank watch operation";
            return result;
        }
    }

    bool configuration_changed = output_value != config_debug.trace_output;

    if (output_value == gui_TraceOutput_Memory)
        configuration_changed = configuration_changed || memory_size_value != config_debug.trace_capacity;
    else
    {
        configuration_changed = configuration_changed || disk_size_value != config_debug.trace_disk_size;

        if (!output_path.empty())
            configuration_changed = configuration_changed ||
                config_debug.trace_disk_dir_option != Directory_Location_Custom ||
                output_path != config_debug.trace_disk_path;
    }

    if (was_enabled && configuration_changed && !gui_debug_trace_logger_stop())
    {
        result["error"] = "Unable to stop trace logger cleanly";
        return result;
    }

    if (!gui_debug_trace_logger_is_enabled() &&
        !gui_debug_trace_logger_configure(output_value, memory_size_value, disk_size_value, output_path.c_str()))
    {
        result["error"] = "Unable to configure trace logger";
        return result;
    }

    gui_debug_trace_logger_set_event_filters(event_filters);
    config_debug.trace_vblank_watch_address = vblank_watch_address_value;
    config_debug.trace_vblank_watch_operation = vblank_watch_operation_value;

    if (!gui_debug_trace_logger_start(flags))
    {
        result["error"] = "Unable to start trace logger";
        return result;
    }

    // Only the debugger run records, so starting a trace turns it on, like the profiler
    emu_debug_enable();

    result["status"] = "started";
    result["output"] = config_debug.trace_output == gui_TraceOutput_Disk ? "disk" : "memory";
    result["memory_size"] = gui_debug_trace_logger_memory_size_name(config_debug.trace_capacity);
    result["disk_size"] = gui_debug_trace_logger_disk_size_name(config_debug.trace_disk_size);

    if (config_debug.trace_output == gui_TraceOutput_Disk)
        result["output_path"] = gui_debug_trace_logger_get_output_path();

    u32 enabled_flags = tl->GetEnabledFlags();
    json event_filter_list = json::array();

    for (int i = 0; i < k_mcp_trace_filter_count; i++)
    {
        const McpTraceFilter& filter = k_mcp_trace_filters[i];
        u32 events = tl->GetEventFilter(filter.type);

        if (IS_SET_BIT(enabled_flags, filter.type) && (events & filter.mask) == filter.mask)
            event_filter_list.push_back(filter.name);
    }

    result["filters"] = event_filter_list;

    if ((enabled_flags & TRACE_FLAG_VIDEO) != 0 &&
        (tl->GetEventFilter(TRACE_VIDEO) & TRACE_VIDEO_EVENT_MISSED_VBLANK) != 0)
    {
        char address[16];
        snprintf(address, sizeof(address), "%08X", (u32)config_debug.trace_vblank_watch_address);
        result["vblank_watch_address"] = address;
        result["vblank_watch_operation"] = k_vblank_watch_operations[config_debug.trace_vblank_watch_operation];
    }

    result["total_entries"] = tl->GetCount();
    return result;
}

struct ProfilerEntry
{
    u32 index;
    u64 key;
    std::string name;
    const char* symbol;
};

static const char* const k_profiler_type_names[] = { "root", "call", "interrupt" };

static bool profiler_entry_compare(const ProfilerEntry& a, const ProfilerEntry& b)
{
    if (a.key != b.key)
        return a.key > b.key;

    return a.index < b.index;
}

static double profiler_round(double value)
{
    return floor((value * 100.0) + 0.5) / 100.0;
}

json DebugAdapter::SetProfiler(const std::string& action)
{
    json result;

    Profiler* profiler = m_core->GetProfiler();

    if (!IsValidPointer(profiler))
    {
        result["error"] = "Profiler not available";
        return result;
    }

    if (action == "start")
    {
        emu_debug_enable();
        gui_debug_profiler_show(true);
    }
    else if (action == "stop")
        gui_debug_profiler_show(false);
    else if (action == "reset")
    {
        profiler->Reset();
        gui_debug_profiler_reset();
    }
    else
    {
        result["error"] = "Invalid profiler action";
        return result;
    }

    result["success"] = true;
    result["action"] = action;
    result["window_open"] = config_debug.show_profiler;
    return result;
}

json DebugAdapter::GetProfilerData(const std::string& sort, int count, const std::string& filter)
{
    json result;

    Profiler* profiler = m_core->GetProfiler();

    if (!IsValidPointer(profiler) || !IsValidPointer(profiler->GetFunctions()))
    {
        result["error"] = "Profiler not available";
        return result;
    }

    if (count < 1)
        count = 50;

    if (count > 1000)
        count = 1000;

    profiler->Sync();

    const GT_Profiler_Function* functions = profiler->GetFunctions();
    u32 function_count = profiler->GetFunctionCount();
    u64 total = profiler->GetTotalCycles();
    u32 frames = profiler->GetFrames();

    std::string filter_upper = to_upper_ascii(filter);

    std::vector<ProfilerEntry> entries;

    for (u32 i = 0; i < function_count; i++)
    {
        const GT_Profiler_Function& function = functions[i];
        bool pseudo = (function.type == PROFILER_FUNCTION_ROOT);

        ProfilerEntry entry;
        entry.index = i;
        entry.key = 0;
        entry.symbol = "none";

        if (function.type == PROFILER_FUNCTION_ROOT)
            entry.name = "[Root]";
        else
        {
            bool is_manual = false;
            const char* name = gui_debug_get_symbol_name(function.address, &is_manual);

            if (IsValidPointer(name))
            {
                entry.name = name;
                entry.symbol = is_manual ? "manual" : "auto";
            }
        }

        if (!filter_upper.empty())
        {
            std::string name_upper = to_upper_ascii(entry.name);

            char address[16];
            snprintf(address, sizeof(address), "%08X", function.address);

            bool name_match = (name_upper.find(filter_upper) != std::string::npos);
            bool address_match = !pseudo && (std::string(address).find(filter_upper) != std::string::npos);

            if (!name_match && !address_match)
                continue;
        }

        if (sort == "exclusive")
            entry.key = function.exclusive_cycles;
        else if (sort == "calls")
            entry.key = function.calls;
        else if (sort == "average")
            entry.key = (function.completed > 0) ? function.inclusive_cycles / function.completed : 0;
        else if (sort == "max")
            entry.key = (function.completed > 0) ? function.max_cycles : 0;
        else
            entry.key = function.inclusive_cycles;

        entries.push_back(entry);
    }

    std::sort(entries.begin(), entries.end(), profiler_entry_compare);

    json functions_array = json::array();

    for (size_t i = 0; (i < entries.size()) && (i < (size_t)count); i++)
    {
        const GT_Profiler_Function& function = functions[entries[i].index];
        bool root = (function.type == PROFILER_FUNCTION_ROOT);
        json item;
        char text[16];

        item["name"] = entries[i].name;
        item["type"] = k_profiler_type_names[function.type];

        if (!root)
        {
            item["symbol"] = entries[i].symbol;
            snprintf(text, sizeof(text), "%08X", function.address);
            item["address"] = text;
        }

        if (function.type == PROFILER_FUNCTION_INTERRUPT)
        {
            char name[16];
            char description[64];
            gui_debug_i386_vector_name(function.vector, name, sizeof(name), description, sizeof(description));
            snprintf(text, sizeof(text), "%02X", function.vector);
            item["vector"] = text;
            item["vector_name"] = name;
            item["vector_description"] = description;
        }

        if (!root)
        {
            item["calls"] = function.calls;
            item["calls_per_frame"] = (frames > 0) ? profiler_round((double)function.calls / (double)frames) : 0.0;
            item["inclusive_cycles"] = function.inclusive_cycles;
            item["inclusive_percent"] = (total > 0) ?
                profiler_round(((double)function.inclusive_cycles * 100.0) / (double)total) : 0.0;
        }

        item["exclusive_cycles"] = function.exclusive_cycles;
        item["exclusive_percent"] = (total > 0) ?
            profiler_round(((double)function.exclusive_cycles * 100.0) / (double)total) : 0.0;

        if (!root && (function.completed > 0))
        {
            item["average_cycles"] = function.inclusive_cycles / function.completed;
            item["min_cycles"] = function.min_cycles;
            item["max_cycles"] = function.max_cycles;
        }

        functions_array.push_back(item);
    }

    result["collecting"] = profiler->IsEnabled();
    result["window_open"] = config_debug.show_profiler;
    result["total_cycles"] = total;
    result["frames"] = frames;
    result["function_count"] = function_count - 1;
    result["sort"] = sort;
    result["count"] = functions_array.size();
    result["functions"] = functions_array;

    return result;
}

json DebugAdapter::GetScreenshot()
{
    json result;

    if (!m_core || emu_is_empty())
    {
        result["error"] = "Emulator is powered off";
        return result;
    }

    if (emu_frame_stale)
    {
        result["error"] = "No frame since the state load: the state has no saved frame or the screen size changed. "
            "Run a frame first (debug_step_frame)";
        return result;
    }

    GT_Runtime_Info runtime;
    emu_get_runtime(runtime);

    unsigned char* png_buffer = NULL;
    int png_size = emu_get_screenshot_png(&png_buffer);

    if (png_size <= 0 || !png_buffer)
    {
        result["error"] = "Failed to capture screenshot";
        return result;
    }

    std::string base64_png = base64_encode(png_buffer, png_size);
    free(png_buffer);

    result["__mcp_image"] = true;
    result["data"] = base64_png;
    result["mimeType"] = "image/png";
    result["width"] = runtime.screen_width;
    result["height"] = runtime.screen_height;
    return result;
}

static const char* const k_video_recording_ratios[] = { "screen", "square", "4:3", "16:9", "16:10" };
static const char* const k_video_recording_qualities[] = { "low", "medium", "high", "lossless", "lossless_compressed" };
static const int k_video_recording_ratio_count =
    sizeof(k_video_recording_ratios) / sizeof(k_video_recording_ratios[0]);
static const int k_video_recording_quality_count =
    sizeof(k_video_recording_qualities) / sizeof(k_video_recording_qualities[0]);

static int find_video_recording_option(const std::string& value, const char* const* options, int count)
{
    for (int i = 0; i < count; i++)
    {
        if (value == options[i])
            return i;
    }
    return -1;
}

json DebugAdapter::StartVideoRecording(const std::string& file_path, int scale, const std::string& aspect_ratio,
    const std::string& quality)
{
    json result;

    if (!m_core || emu_is_empty())
    {
        result["error"] = "Emulator is powered off";
        Log("[MCP] StartVideoRecording failed: Emulator is powered off");
        return result;
    }

    if (emu_is_video_recording())
    {
        result["error"] = "Video recording is already active";
        return result;
    }

    if (!file_path.empty() && !is_absolute_path(file_path.c_str()))
    {
        result["error"] = "file_path must be an absolute path";
        return result;
    }

    int ratio = aspect_ratio.empty() ? config_video.recording_ratio :
        find_video_recording_option(aspect_ratio, k_video_recording_ratios, k_video_recording_ratio_count);
    int quality_index = quality.empty() ? config_video.recording_quality :
        find_video_recording_option(quality, k_video_recording_qualities, k_video_recording_quality_count);

    if ((scale != 0) && ((scale < 1) || (scale > 20)))
    {
        result["error"] = "Invalid scale";
        return result;
    }

    if ((ratio < 0) || (quality_index < 0))
    {
        result["error"] = "Invalid aspect ratio or quality";
        return result;
    }

    if (scale != 0)
        config_video.recording_scale = scale;
    config_video.recording_ratio = ratio;
    config_video.recording_quality = quality_index;

    if (!gui_action_start_video_recording(file_path.empty() ? NULL : file_path.c_str()))
    {
        result["error"] = "Failed to start video recording";
        Log("[MCP] StartVideoRecording failed: %s", file_path.c_str());
        return result;
    }

    result["success"] = true;
    result["file_path"] = video_recorder_get_file_path();
    result["scale"] = config_video.recording_scale;
    result["aspect_ratio"] = k_video_recording_ratios[config_video.recording_ratio];
    result["quality"] = k_video_recording_qualities[config_video.recording_quality];

    return result;
}

json DebugAdapter::StopVideoRecording()
{
    json result;

    if (!gui_action_stop_video_recording())
    {
        const char* error = video_recorder_get_error();
        result["error"] = error ? error : "Video recording is not active";
        return result;
    }

    result["success"] = true;
    result["file_path"] = video_recorder_get_file_path();
    result["frames"] = video_recorder_get_frame_count();

    return result;
}

json DebugAdapter::GetMediaInfo()
{
    Media* media = m_core->GetMedia();
    Firmware* firmware = m_core->GetFirmware();
    json result = {
        {"emulator", GT_TITLE},
        {"emulator_version", GT_VERSION},
        {"ready", media->IsReady()},
        {"bios_ready", firmware->IsReady()},
        {"firmware_ready", firmware->IsReady()},
        {"firmware_directory", firmware->GetDirectory()},
        {"file_path", media->GetFilePath()},
        {"file_name", media->GetFileName()},
        {"file_directory", media->GetFileDirectory()},
        {"file_extension", media->GetFileExtension()},
        {"size", media->GetSize()},
        {"crc", media->GetCRC()}
    };

    if (media->GetMediaInfo().folder)
    {
        result["folder"] = true;
        u32 left_out = m_core->GetCDROMMedia()->GetFolderLeftOut();

        if (left_out > 0)
            result["left_out"] = left_out;
    }

    result["firmware"] = json::array();

    for (int i = 0; i < GT_FIRMWARE_COUNT; i++)
    {
        GT_Firmware_Type type = (GT_Firmware_Type)i;
        const GT_Firmware_Info& info = firmware->GetInfo(type);
        result["firmware"].push_back({
            {"type", Firmware::GetComponentName(type)},
            {"file_name", Firmware::GetFileName(type)},
            {"path", info.path},
            {"size", info.size},
            {"crc", info.crc},
            {"required", Firmware::IsRequired(type)},
            {"loaded", info.loaded},
            {"recognized", info.recognized},
            {"synthetic", info.synthetic},
            {"database_name", info.database_name}
        });
    }

    json sources = json::array();

    for (int i = 0; i < GT_MACHINE_RELEASE_ORDER_COUNT; i++)
    {
        GT_Machine_Model model = k_machine_release_order[i];
        const GT_Firmware_Source& source = m_core->GetFirmwareSource(model);
        sources.push_back({
            {"model", k_machine_profiles[model].key},
            {"source", k_mcp_firmware_sources[source.type]},
            {"path", source.path},
            {"zip", source.zip},
            {"set", source.set >= 0 ? k_firmware_sets[source.set].name : ""},
            {"system_crc", Hex(source.crc, 8)}
        });
    }

    result["firmware_folder"] = config_emulator.bios_path;
    result["firmware_sources"] = sources;

    json hard_disks = ListHardDisks();
    result["floppy_drives"] = ListFloppyDrives()["drives"];
    result["scsi_interface"] = hard_disks["interface"];
    result["scsi_interface_fitted"] = hard_disks["interface_fitted"];
    result["hard_disks"] = hard_disks["disks"];
    result["memory_card"] = memory_card_json(m_core);
    return result;
}

json DebugAdapter::ListRecentMedia()
{
    json result;
    json recent_media = json::array();

    for (int index = 0; index < config_max_recent_roms; index++)
    {
        const std::string& path = config_emulator.recent_roms[index];

        if (path.empty())
            continue;

        json entry;
        entry["index"] = index;
        entry["file_path"] = path;
        entry["file_name"] = get_filename(path.c_str());
        recent_media.push_back(entry);
    }

    json recent_floppies = json::array();

    for (int index = 0; index < config_max_recent_floppies; index++)
    {
        const std::string& path = config_emulator.recent_floppies[index];

        if (path.empty())
            continue;

        recent_floppies.push_back({
            {"index", index},
            {"file_path", path},
            {"file_name", get_filename(path.c_str())}
        });
    }

    json recent_hard_disks = json::array();

    for (int index = 0; index < config_max_recent_hard_disks; index++)
    {
        const std::string& path = config_emulator.recent_hard_disks[index];

        if (path.empty())
            continue;

        recent_hard_disks.push_back({
            {"index", index},
            {"file_path", path},
            {"file_name", get_filename(path.c_str())}
        });
    }

    json recent_memory_cards = json::array();

    for (int index = 0; index < config_max_recent_memory_cards; index++)
    {
        const std::string& path = config_emulator.recent_memory_cards[index];

        if (path.empty())
            continue;

        recent_memory_cards.push_back({
            {"index", index},
            {"file_path", path},
            {"file_name", get_filename(path.c_str())}
        });
    }

    result["count"] = recent_media.size();
    result["recent_media"] = recent_media;
    result["recent_floppies"] = recent_floppies;
    result["recent_hard_disks"] = recent_hard_disks;
    result["recent_memory_cards"] = recent_memory_cards;

    return result;
}

json DebugAdapter::LoadBios(const std::string& directory_path)
{
    if (directory_path.empty())
        return {{"error", "Firmware directory path is required"}};

    if (!emu_load_bios(directory_path.c_str()))
        return {{"error", "Failed to load FM Towns firmware directory"}};

    if (emu_is_empty())
        emu_power_on();

    if (config_debug.debug)
        emu_debug_break();
    else
        emu_pause();

    return {
        {"success", true},
        {"directory_path", directory_path},
        {"firmware_ready", m_core->GetFirmware()->IsReady()}
    };
}

json DebugAdapter::EjectCdrom()
{
    if (gui_is_rom_loading() || emu_is_media_loading())
        return {{"error", "Another media load is in progress"}};

    if (!m_core->GetMedia()->IsReady())
        return {{"error", "No CD in the drive"}};

    gui_action_eject_media();

    if (m_core->GetMedia()->IsReady())
        return {{"error", "Unable to eject the CD"}};

    return {{"success", true}};
}

json DebugAdapter::ListCdromPlaylist()
{
    json discs = json::array();
    int count = emu_cdrom_playlist_get_count();
    int current = emu_cdrom_playlist_get_index();

    for (int i = 0; i < count; i++)
    {
        discs.push_back({
            {"index", i},
            {"name", emu_cdrom_playlist_get_name(i)},
            {"file_path", emu_cdrom_playlist_get_path(i)},
            {"current", i == current}
        });
    }

    return {{"discs", discs}, {"drive_empty", !m_core->GetMedia()->IsReady()}};
}

json DebugAdapter::StartInsertPlaylistDisc(int index)
{
    if (index < 0)
        return {{"error", "insert needs index, a disc of the get_cdrom_status playlist"}};

    if (index >= emu_cdrom_playlist_get_count())
        return {{"error", "No disc " + std::to_string(index) + " in the playlist"}};

    if (gui_is_rom_loading() || emu_is_media_loading())
        return {{"error", "Another media load is already in progress"}};

    if (!gui_load_playlist_disc(index))
        return {{"error", "Failed to load the playlist disc"}};

    return {{"file_path", emu_cdrom_playlist_get_path(index)}};
}

json DebugAdapter::StartLoadMedia(const std::string& file_path)
{
    if (file_path.empty())
        return {{"error", "File path is required"}};

    if (!IsCdRomUri(file_path.c_str()))
    {
        if (!is_absolute_path(file_path.c_str()))
            return {{"error", "file_path must be an absolute path"}};

        if (!path_exists(file_path.c_str()))
            return {{"error", "File not found: " + file_path}};

        if (!MediaFile::IsDirectory(file_path.c_str()) &&
            !Media::IsCdRomName(file_path.c_str()) && !ends_with_no_case(file_path, ".zip") &&
            !ends_with_no_case(file_path, ".m3u") && !emu_hard_disk_is_image(file_path.c_str()) &&
            !emu_memory_card_is_image(file_path.c_str()) && !emu_floppy_is_image(file_path.c_str()))
            return {{"error", "Not supported media: " + path_filename(file_path) + " is not a folder, CD image, "
                "floppy or hard disk image, IC memory card, ZIP or playlist"}};
    }

    if (gui_is_rom_loading())
        return {{"error", "Another media load is already in progress"}};

    if (!gui_load_rom(file_path.c_str()))
        return {{"error", "Failed to load media file"}};

    return {{"file_path", file_path}};
}

bool DebugAdapter::IsMediaLoading() const
{
    return gui_is_rom_loading() && emu_is_media_loading();
}

json DebugAdapter::FinishLoadMedia(const std::string& file_path)
{
    if (gui_is_rom_loading())
        gui_finish_loading_rom();

    bool folder = MediaFile::IsDirectory(file_path.c_str());

    if (!folder && emu_hard_disk_is_image(file_path.c_str()))
    {
        for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
        {
            Emu_HardDiskInfo info;
            emu_hard_disk_get_info(i, &info);

            if (strcmp(info.pending ? info.pending_path : info.path, file_path.c_str()) != 0)
                continue;

            json result = hard_disk_json(i);
            result["success"] = true;
            return result;
        }

        return {{"error", "Failed to attach the hard disk image"}};
    }

    if (!folder && emu_memory_card_is_image(file_path.c_str()))
    {
        if (!m_core->GetMemoryCard()->IsInserted())
            return {{"error", "Failed to insert the IC memory card image"}};

        json result = memory_card_json(m_core);
        result["success"] = true;
        return result;
    }

    if (!folder && emu_floppy_is_image(file_path.c_str()))
    {
        if (gui_floppy_is_pending())
            return {{"error", "The disk in drive 0 has unsaved changes, confirm the insert in the GUI or use insert_floppy"}};

        return {{"success", true}, {"file_path", file_path}, {"drive", 0}};
    }

    if (!m_core->GetMedia()->IsReady())
    {
        const char* error = emu_get_media_load_error();
        return {{"error", error[0] ? error : "Failed to load media file"}};
    }

    return {{"success", true}, {"file_path", file_path}};
}

json DebugAdapter::ListSaveStateSlots()
{
    json result;
    json slots = json::array();
    json empty_slots = json::array();

    update_savestates_data();

    for (int i = 0; i < 5; i++)
    {
        json slot;
        slot["slot"] = i + 1;

        if (emu_savestates[i].magic == GT_SAVESTATE_MAGIC)
        {
            slot["rom_name"] = emu_savestates[i].rom_name;
            slot["timestamp"] = emu_savestates[i].timestamp;
            slot["version"] = emu_savestates[i].version;
            slot["valid"] = (emu_savestates[i].version >= GT_SAVESTATE_MIN_VERSION && emu_savestates[i].version <= GT_SAVESTATE_VERSION);
            slot["has_screenshot"] = IsValidPointer(emu_savestates_screenshots[i].data);

            if (emu_savestates[i].emu_build[0] != 0)
                slot["emu_build"] = emu_savestates[i].emu_build;

            slots.push_back(slot);
        }
        else
        {
            empty_slots.push_back(i + 1);
        }
    }

    result["current_slot"] = config_emulator.save_slot + 1;
    result["empty_slots"] = empty_slots;
    result["slots"] = slots;

    return result;
}

json DebugAdapter::SelectSaveStateSlot(int slot)
{
    json result;

    if (slot < 1 || slot > 5)
    {
        result["error"] = "Invalid slot number (must be 1-5)";
        Log("[MCP] SelectSaveStateSlot failed: Invalid slot %d", slot);
        return result;
    }

    config_emulator.save_slot = slot - 1;

    result["success"] = true;
    result["slot"] = slot;

    return result;
}

json DebugAdapter::SaveState()
{
    json result;

    if (!m_core || emu_is_empty())
    {
        result["error"] = "Emulator is powered off";
        Log("[MCP] SaveState failed: Emulator is powered off");
        return result;
    }

    int slot = config_emulator.save_slot + 1;
    emu_save_state_slot(slot);

    result["success"] = true;
    result["slot"] = slot;
    result["rom_name"] = m_core->GetMedia()->GetFileName();

    return result;
}

json DebugAdapter::LoadState()
{
    json result;

    if (!m_core || emu_is_empty())
    {
        result["error"] = "Emulator is powered off";
        Log("[MCP] LoadState failed: Emulator is powered off");
        return result;
    }

    int slot = config_emulator.save_slot + 1;

    update_savestates_data();

    if (emu_savestates[config_emulator.save_slot].magic != GT_SAVESTATE_MAGIC)
    {
        result["error"] = "Save state slot is empty";
        Log("[MCP] LoadState failed: Slot %d is empty", slot);
        return result;
    }

    if (!emu_load_state_slot(slot))
    {
        result["error"] = m_core->GetStateError()[0] != 0 ? std::string("Failed to load state: ") +
            m_core->GetStateError() : "Failed to load state";
        Log("[MCP] LoadState failed: Slot %d", slot);
        return result;
    }

    result["success"] = true;
    result["slot"] = slot;
    result["frame_restored"] = !emu_frame_stale;
    AddMediaStateChanges(result);

    return result;
}

json DebugAdapter::SaveStateFile(const std::string& file_path)
{
    json result;

    if (file_path.empty())
    {
        result["error"] = "File path is required";
        Log("[MCP] SaveStateFile failed: File path is required");
        return result;
    }

    if (!m_core || emu_is_empty())
    {
        result["error"] = "Emulator is powered off";
        Log("[MCP] SaveStateFile failed: Emulator is powered off");
        return result;
    }

    if (!emu_save_state_file(file_path.c_str()))
    {
        result["error"] = "Failed to save state file";
        Log("[MCP] SaveStateFile failed: %s", file_path.c_str());
        return result;
    }

    result["success"] = true;
    result["file_path"] = file_path;

    return result;
}

json DebugAdapter::LoadStateFile(const std::string& file_path)
{
    json result;

    if (file_path.empty())
    {
        result["error"] = "File path is required";
        Log("[MCP] LoadStateFile failed: File path is required");
        return result;
    }

    if (!m_core || emu_is_empty())
    {
        result["error"] = "Emulator is powered off";
        Log("[MCP] LoadStateFile failed: Emulator is powered off");
        return result;
    }

    if (!is_absolute_path(file_path.c_str()))
    {
        result["error"] = "file_path must be an absolute path";
        return result;
    }

    if (!emu_load_state_file(file_path.c_str()))
    {
        result["error"] = m_core->GetStateError()[0] != 0 ? std::string("Failed to load state file: ") +
            m_core->GetStateError() : "Failed to load state file";
        Log("[MCP] LoadStateFile failed: %s", file_path.c_str());
        return result;
    }

    result["success"] = true;
    result["file_path"] = file_path;
    result["frame_restored"] = !emu_frame_stale;
    AddMediaStateChanges(result);

    return result;
}

void DebugAdapter::AddMediaStateChanges(json& result)
{
    u32 changes = m_core->GetHardDiskStateChanges();

    if (m_core->IsMemoryCardStateChanged())
        result["memory_card_changed"] = true;

    if (changes == 0)
        return;

    json ids = json::array();

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        if (IS_SET_BIT(changes, i))
            ids.push_back(i);
    }

    result["hard_disks_changed"] = ids;
}

u16 DebugAdapter::ButtonMask(const std::string& button) const
{
    std::string name = to_lower_ascii(button);

    if (name == "up") return GT_GAMEPAD_UP;
    if (name == "down") return GT_GAMEPAD_DOWN;
    if (name == "left") return GT_GAMEPAD_LEFT;
    if (name == "right") return GT_GAMEPAD_RIGHT;
    if (name == "select") return GT_GAMEPAD_SELECT;
    if (name == "run") return GT_GAMEPAD_RUN;
    if (name == "a") return GT_GAMEPAD_A;
    if (name == "b") return GT_GAMEPAD_B;
    if (name == "c") return GT_GAMEPAD_C;
    if (name == "x") return GT_GAMEPAD_X;
    if (name == "y") return GT_GAMEPAD_Y;
    if (name == "z") return GT_GAMEPAD_Z;
    if (name == "zoom") return GT_GAMEPAD_ZOOM;

    return 0;
}

bool DebugAdapter::IsControllerButton(const std::string& button) const
{
    return ButtonMask(button) != 0;
}

json DebugAdapter::ControllerButton(int player, const std::string& button, const std::string& action)
{
    if (player < 1 || player > GT_MAX_GAMEPADS)
        return {{"error", "Invalid player number (must be 1-2)"}};

    u16 mask = ButtonMask(button);

    if (mask == 0)
        return {{"error", "Invalid button name"}};

    // A mouse moves with the directions, held or one step per tap, and clicks with A (left) and B (right)
    if (IsMouseController(player))
    {
        const u16 directions = GT_GAMEPAD_UP | GT_GAMEPAD_DOWN | GT_GAMEPAD_LEFT | GT_GAMEPAD_RIGHT;

        if ((mask & (directions | GT_GAMEPAD_A | GT_GAMEPAD_B)) == 0)
            return {{"error", "A mouse only supports up, down, left, right, A (left button) and B (right button)"}};

        if (mask & directions)
        {
            if (action != "press" && action != "release" && action != "press_and_release")
                return {{"error", "Invalid action"}};

            ForgetMousePointer(player);

            json result = {{"success", true}, {"player", player}, {"button", button}, {"action", action}};

            if (action == "press_and_release")
            {
                int delta_x = mask == GT_GAMEPAD_LEFT ? -k_mcp_mouse_motion_step :
                    (mask == GT_GAMEPAD_RIGHT ? k_mcp_mouse_motion_step : 0);
                int delta_y = mask == GT_GAMEPAD_UP ? -k_mcp_mouse_motion_step :
                    (mask == GT_GAMEPAD_DOWN ? k_mcp_mouse_motion_step : 0);
                ApplyMouseMotion(player, delta_x, delta_y);
                result["mouse_delta_x"] = delta_x;
                result["mouse_delta_y"] = delta_y;
            }
            else
                result["__mouse_motion"] = true;

            return result;
        }
    }

    bool delayed_release = false;

    if (action == "press")
        m_buttons[player - 1] |= mask;
    else if (action == "release")
        m_buttons[player - 1] &= (u16)~mask;
    else if (action == "press_and_release")
    {
        m_buttons[player - 1] |= mask;
        delayed_release = true;
    }
    else
        return {{"error", "Invalid action"}};

    ApplyControllerState(player);
    json result = {
        {"success", true},
        {"player", player},
        {"button", button},
        {"action", action}
    };

    if (delayed_release)
        result["__delayed_release"] = true;

    return result;
}

static const char* const k_controller_type_names[] =
{
    "none", "original_gamepad", "marty_gamepad", "six_button_gamepad", "mouse"
};

static const int k_controller_type_count = (int)(sizeof(k_controller_type_names) / sizeof(k_controller_type_names[0]));

// The setting in use follows so the desktop routes its host mouse and bindings the same way
json DebugAdapter::ControllerSetType(int player, const std::string& type)
{
    if (player < 1 || player > GT_MAX_GAMEPADS)
        return {{"error", "Invalid player number (must be 1-2)"}};

    std::string name = to_lower_ascii(type);
    int setting = -2;

    if (name == "auto")
        setting = config_ControllerType_Auto;

    for (int i = 0; (setting == -2) && (i < k_controller_type_count); i++)
    {
        if (name == k_controller_type_names[i])
            setting = i;
    }

    if (setting == -2)
        return {{"error", "Invalid controller type (must be: auto, none, original_gamepad, marty_gamepad, six_button_gamepad, mouse)"}};

    emu_game_set_session(Emu_Game_Setting_Port1 + player - 1, setting);
    json result = ControllerGetType(player);
    result["setting"] = name;
    return result;
}

json DebugAdapter::ControllerGetType(int player)
{
    if (player < 1 || player > GT_MAX_GAMEPADS)
        return {{"error", "Invalid player number (must be 1-2)"}};

    static const char* const k_sources[] = { "explicit", "database", "default", "fallback" };
    int setting = emu_game_get(Emu_Game_Setting_Port1 + player - 1);
    int type = (int)emu_get_pad_type((GT_Controllers)(player - 1));
    const char* name = type >= 0 && type < k_controller_type_count ? k_controller_type_names[type] : "unknown";
    const char* setting_name = setting == config_ControllerType_Auto ? "auto" : (setting >= 0 &&
        setting < k_controller_type_count ? k_controller_type_names[setting] : "unknown");
    json result = {{"success", true}, {"player", player}, {"type", name}, {"setting", setting_name},
        {"source", k_sources[emu_get_pad_source((GT_Controllers)(player - 1))]}};
    GT_Controller_Type wanted = GT_CONTROLLER_NONE;

    if (emu_get_pad_mismatch((GT_Controllers)(player - 1), &wanted))
        result["database_type"] = k_controller_type_names[wanted];

    return result;
}

bool DebugAdapter::IsMouseController(int player) const
{
    if (player < 1 || player > GT_MAX_GAMEPADS)
        return false;

    return emu_get_pad_type((GT_Controllers)(player - 1)) == GT_CONTROLLER_MOUSE;
}

bool DebugAdapter::ApplyMouseMotion(int player, int delta_x, int delta_y)
{
    if (!IsMouseController(player))
        return false;

    if (delta_x != 0 || delta_y != 0)
        emu_set_mouse_delta((GT_Controllers)(player - 1), delta_x, delta_y);

    return true;
}

int DebugAdapter::FindMousePlayer() const
{
    for (int player = 1; player <= GT_MAX_GAMEPADS; player++)
    {
        if (IsMouseController(player))
            return player;
    }

    return 0;
}

bool DebugAdapter::IsMouseMotionPending(int player) const
{
    Input::Input_State* state = m_core->GetInput()->GetState();
    return (state->mouse_x[player - 1] != 0) || (state->mouse_y[player - 1] != 0);
}

void DebugAdapter::SetMouseButton(int player, u16 mask, bool pressed)
{
    if (pressed)
        m_buttons[player - 1] |= mask;
    else
        m_buttons[player - 1] &= (u16)~mask;

    ApplyControllerState(player);
}

static const int k_mcp_mouse_max_changed = 16384;
static const size_t k_mcp_mouse_max_search = 40000000;
static const int k_mcp_mouse_min_pixels = 4;
static const int k_mcp_mouse_min_size = 3;
static const int k_mcp_mouse_max_size = 48;
static const double k_mcp_mouse_min_scale = 1.0 / 64.0;
static const double k_mcp_mouse_max_scale = 8.0;
static const int k_mcp_mouse_gain_counts = 16;
static const int k_mcp_mouse_gain_pixels = 4;
static const int k_mcp_mouse_template_pixels = 8;

static bool IsMovedPointerPixel(const u32* before, const u32* out, int width, int height, int index, int shift_x,
    int shift_y)
{
    int x = (index % width) + shift_x;
    int y = (index / width) + shift_y;

    if ((x < 0) || (y < 0) || (x >= width) || (y >= height))
        return false;

    int moved = (y * width) + x;
    return (out[moved] == before[index]) && (out[moved] != before[moved]);
}

static void FindPointerShift(const u32* before, const u32* out, int width, int height, const std::vector<int>& changed,
    int counts_x, int counts_y, int& shift_x, int& shift_y)
{
    int range_x = (int)(abs(counts_x) * k_mcp_mouse_max_scale) + 8;
    int range_y = (int)(abs(counts_y) * k_mcp_mouse_max_scale) + 8;
    int sign_x = counts_x < 0 ? -1 : 1;
    int sign_y = counts_y < 0 ? -1 : 1;
    size_t stride = 1 + ((changed.size() * (size_t)(range_x + 1) * (size_t)(range_y + 1)) / k_mcp_mouse_max_search);
    int best = 0;
    shift_x = 0;
    shift_y = 0;

    for (int y = 0; y <= range_y; y++)
    {
        for (int x = 0; x <= range_x; x++)
        {
            if ((x == 0) && (y == 0))
                continue;

            int score = 0;

            for (size_t i = 0; i < changed.size(); i += stride)
            {
                if (IsMovedPointerPixel(before, out, width, height, changed[i], x * sign_x, y * sign_y))
                    score++;
            }

            if (score > best)
            {
                best = score;
                shift_x = x * sign_x;
                shift_y = y * sign_y;
            }
        }
    }
}

static bool SplitPointerRegions(const std::vector<int>& changed, int width, int height, int counts_x, int counts_y,
    std::vector<int>& pointer, int& shift_x, int& shift_y)
{
    int sign_x = counts_x < 0 ? -1 : 1;
    int sign_y = counts_y < 0 ? -1 : 1;
    std::vector<int> along(changed.size());

    for (size_t i = 0; i < changed.size(); i++)
        along[i] = ((changed[i] % width) * sign_x) + ((changed[i] / width) * sign_y);

    std::vector<int> sorted(along);
    std::sort(sorted.begin(), sorted.end());
    int gap = 0;
    int split = 0;

    for (size_t i = 1; i < sorted.size(); i++)
    {
        if ((sorted[i] - sorted[i - 1]) > gap)
        {
            gap = sorted[i] - sorted[i - 1];
            split = sorted[i];
        }
    }

    if (gap < 2)
        return false;

    int old_left = width;
    int old_top = height;
    int new_left = width;
    int new_top = height;
    int new_count = 0;
    pointer.clear();

    for (size_t i = 0; i < changed.size(); i++)
    {
        int x = changed[i] % width;
        int y = changed[i] / width;

        if (along[i] < split)
        {
            pointer.push_back(changed[i]);
            old_left = MIN(old_left, x);
            old_top = MIN(old_top, y);
        }
        else
        {
            new_count++;
            new_left = MIN(new_left, x);
            new_top = MIN(new_top, y);
        }
    }

    if (((int)pointer.size() < k_mcp_mouse_min_pixels) || (new_count < k_mcp_mouse_min_pixels))
        return false;

    shift_x = new_left - old_left;
    shift_y = new_top - old_top;
    return true;
}

bool DebugAdapter::FindMousePointer(int player, const u32* before, const u32* out, const u32* back, int width,
    int height, int counts_x, int counts_y, McpMouseMiss& miss, std::string& reason)
{
    miss = MCP_MOUSE_MISS_UNSEEN;
    std::vector<int> changed;

    for (int i = 0; i < width * height; i++)
    {
        if ((before[i] != out[i]) && (before[i] == back[i]))
            changed.push_back(i);
    }

    if (changed.empty())
    {
        reason = "nothing on screen moved and came back";
        return false;
    }

    if ((int)changed.size() > k_mcp_mouse_max_changed)
    {
        reason = std::to_string(changed.size()) + " pixels changed, too many for a pointer";
        return false;
    }

    int shift_x = 0;
    int shift_y = 0;
    FindPointerShift(before, out, width, height, changed, counts_x, counts_y, shift_x, shift_y);

    std::vector<int> pointer;
    int left = width;
    int top = height;
    int right = -1;
    int bottom = -1;

    for (size_t i = 0; i < changed.size(); i++)
    {
        if (!IsMovedPointerPixel(before, out, width, height, changed[i], shift_x, shift_y))
            continue;

        int x = changed[i] % width;
        int y = changed[i] / width;
        pointer.push_back(changed[i]);
        left = MIN(left, x);
        top = MIN(top, y);
        right = MAX(right, x);
        bottom = MAX(bottom, y);
    }

    bool weak = ((int)pointer.size() < k_mcp_mouse_min_pixels) || ((pointer.size() * 4) < changed.size());
    std::vector<int> split;
    int split_x = 0;
    int split_y = 0;

    if (weak && SplitPointerRegions(changed, width, height, counts_x, counts_y, split, split_x, split_y))
    {
        pointer.swap(split);
        shift_x = split_x;
        shift_y = split_y;
        left = width;
        top = height;
        right = -1;
        bottom = -1;

        for (size_t i = 0; i < pointer.size(); i++)
        {
            left = MIN(left, pointer[i] % width);
            top = MIN(top, pointer[i] / width);
            right = MAX(right, pointer[i] % width);
            bottom = MAX(bottom, pointer[i] / width);
        }
    }
    else if ((int)pointer.size() < k_mcp_mouse_min_pixels)
    {
        reason = "no group of pixels moved together";
        return false;
    }

    int pointer_width = right - left + 1;
    int pointer_height = bottom - top + 1;
    std::string box = std::to_string(pointer_width) + "x" + std::to_string(pointer_height) + " at " +
        std::to_string(left) + "," + std::to_string(top);

    if ((abs(shift_x) < pointer_width) && (abs(shift_y) < pointer_height))
    {
        miss = MCP_MOUSE_MISS_OVERLAP;
        reason = "the " + box + " pointer moved less than its size";
        return false;
    }

    miss = MCP_MOUSE_MISS_REJECTED;
    bool small_x = (pointer_width < k_mcp_mouse_min_size) && (left > 0) && (right < (width - 1));
    bool small_y = (pointer_height < k_mcp_mouse_min_size) && (top > 0) && (bottom < (height - 1));

    if (small_x || small_y)
    {
        reason = "only a " + box + " box moved, too small for a pointer";
        return false;
    }

    if ((pointer_width > k_mcp_mouse_max_size) || (pointer_height > k_mcp_mouse_max_size))
    {
        reason = "a " + box + " box moved, too big for a pointer";
        return false;
    }

    double gain_x = (double)shift_x / counts_x;
    double gain_y = (double)shift_y / counts_y;
    bool edge_x = counts_x > 0 ? ((right + shift_x) >= (width - 1)) : ((left + shift_x) <= 0);
    bool edge_y = counts_y > 0 ? ((bottom + shift_y) >= (height - 1)) : ((top + shift_y) <= 0);
    bool reliable_x = !edge_x && (gain_x >= k_mcp_mouse_min_scale) && (gain_x <= k_mcp_mouse_max_scale);
    bool reliable_y = !edge_y && (gain_y >= k_mcp_mouse_min_scale) && (gain_y <= k_mcp_mouse_max_scale);

    if (!reliable_x && !reliable_y)
    {
        if (edge_x || edge_y)
            reason = "the " + box + " pointer stopped at the screen edge";
        else
            reason = "the " + box + " box moved " + std::to_string(shift_x) + "," + std::to_string(shift_y) +
                " pixels for " + std::to_string(counts_x) + "," + std::to_string(counts_y) +
                " counts, out of range for a pointer";

        return false;
    }

    McpMousePointer& result = m_mouse_pointers[player - 1];
    bool known = IsMousePointerKnown(player);

    result.pixels_per_count_x = reliable_x ? gain_x : (known ? result.pixels_per_count_x : gain_y);
    result.pixels_per_count_y = reliable_y ? gain_y : (known ? result.pixels_per_count_y : gain_x);
    result.valid = true;
    result.x = left;
    result.y = top;
    result.width = pointer_width;
    result.height = pointer_height;
    result.screen_width = width;
    result.screen_height = height;
    result.frame = emu_frame_counter;
    result.generation = emu_machine_generation;
    result.estimated = false;
    result.pixels.assign((size_t)pointer_width * pointer_height, 0);
    result.mask.assign((size_t)pointer_width * pointer_height, 0);

    for (size_t i = 0; i < pointer.size(); i++)
    {
        int offset = (((pointer[i] / width) - top) * pointer_width) + (pointer[i] % width) - left;
        result.mask[offset] = 1;
        result.pixels[offset] = before[pointer[i]];
    }

    miss = MCP_MOUSE_MISS_NONE;
    return true;
}

// The pointer's own image, found where all of it is drawn and nowhere else, and each axis that moved enough counts
// measures its gain again, for software whose pointer speed isn't constant
bool DebugAdapter::LocateMousePointer(int player, const u32* frame, int width, int height, int origin_x, int origin_y,
    int counts_x, int counts_y)
{
    if (!IsMousePointerKnown(player))
        return false;

    McpMousePointer& pointer = m_mouse_pointers[player - 1];

    if ((pointer.screen_width != width) || (pointer.screen_height != height) || pointer.pixels.empty() ||
        (pointer.width < k_mcp_mouse_min_size) || (pointer.height < k_mcp_mouse_min_size) ||
        (pointer.width > k_mcp_mouse_max_size) || (pointer.height > k_mcp_mouse_max_size))
        return false;

    std::vector<int> offsets;
    std::vector<u32> colors;

    for (int y = 0; y < pointer.height; y++)
    {
        for (int x = 0; x < pointer.width; x++)
        {
            int index = (y * pointer.width) + x;

            if (pointer.mask[index] == 0)
                continue;

            offsets.push_back((y * width) + x);
            colors.push_back(pointer.pixels[index]);
        }
    }

    if ((int)offsets.size() < k_mcp_mouse_template_pixels)
        return false;

    int best_x = -1;
    int best_y = -1;
    int matches = 0;

    for (int y = 0; y <= (height - pointer.height); y++)
    {
        for (int x = 0; x <= (width - pointer.width); x++)
        {
            const u32* base = frame + (y * width) + x;
            size_t i = 0;

            while ((i < offsets.size()) && (base[offsets[i]] == colors[i]))
                i++;

            if (i < offsets.size())
                continue;

            best_x = x;
            best_y = y;

            if (++matches > 1)
                return false;
        }
    }

    if (matches == 0)
        return false;

    int shift_x = best_x - origin_x;
    int shift_y = best_y - origin_y;

    bool edge_x = (best_x <= 0) || ((best_x + pointer.width) >= width);
    bool edge_y = (best_y <= 0) || ((best_y + pointer.height) >= height);

    if (!edge_x && (abs(counts_x) >= k_mcp_mouse_gain_counts) && (abs(shift_x) >= k_mcp_mouse_gain_pixels))
    {
        double gain = (double)shift_x / counts_x;

        if ((gain >= k_mcp_mouse_min_scale) && (gain <= k_mcp_mouse_max_scale))
            pointer.pixels_per_count_x = gain;
    }

    if (!edge_y && (abs(counts_y) >= k_mcp_mouse_gain_counts) && (abs(shift_y) >= k_mcp_mouse_gain_pixels))
    {
        double gain = (double)shift_y / counts_y;

        if ((gain >= k_mcp_mouse_min_scale) && (gain <= k_mcp_mouse_max_scale))
            pointer.pixels_per_count_y = gain;
    }

    pointer.x = best_x;
    pointer.y = best_y;
    pointer.frame = emu_frame_counter;
    pointer.estimated = false;
    return true;
}

const McpMousePointer& DebugAdapter::GetMousePointer(int player) const
{
    return m_mouse_pointers[player - 1];
}

bool DebugAdapter::IsMousePointerKnown(int player) const
{
    const McpMousePointer& pointer = m_mouse_pointers[player - 1];
    GT_Runtime_Info runtime;
    emu_get_runtime(runtime);

    return pointer.valid && (pointer.generation == emu_machine_generation) &&
        (pointer.screen_width == runtime.screen_width) && (pointer.screen_height == runtime.screen_height);
}

void DebugAdapter::MoveMousePointerEstimate(int player, int counts_x, int counts_y)
{
    if (!IsMousePointerKnown(player))
        return;

    McpMousePointer& pointer = m_mouse_pointers[player - 1];
    int x = pointer.x + (int)floor((counts_x * pointer.pixels_per_count_x) + 0.5);
    int y = pointer.y + (int)floor((counts_y * pointer.pixels_per_count_y) + 0.5);

    pointer.x = CLAMP(x, 0, pointer.screen_width - 1);
    pointer.y = CLAMP(y, 0, pointer.screen_height - 1);
    pointer.estimated = true;
}

void DebugAdapter::ForgetMousePointer(int player)
{
    m_mouse_pointers[player - 1].valid = false;
}

bool DebugAdapter::IsMouseButtonHeld(int player) const
{
    return (m_buttons[player - 1] & (GT_GAMEPAD_A | GT_GAMEPAD_B)) != 0;
}

json DebugAdapter::MouseGetCursor(int player)
{
    if (!m_core || emu_is_empty())
        return {{"error", "Emulator is powered off"}};

    if (player == 0)
        player = FindMousePlayer();

    if (player == 0)
        return {{"error", "No game port is set to mouse, use controller_set_type"}};

    if (!IsMouseController(player))
        return {{"error", "Port " + std::to_string(player) + " is not a mouse"}};

    const McpMousePointer& pointer = m_mouse_pointers[player - 1];
    json result = {{"success", true}, {"player", player}};

    if (!IsMousePointerKnown(player))
    {
        result["known"] = false;
        return result;
    }

    const u32* frame = (const u32*)emu_frame_buffer;
    int total = 0;
    int matched = 0;

    if (IsValidPointer(frame))
    {
        for (int y = 0; y < pointer.height; y++)
        {
            for (int x = 0; x < pointer.width; x++)
            {
                int offset = (y * pointer.width) + x;
                int screen_x = pointer.x + x;
                int screen_y = pointer.y + y;

                if (!pointer.mask[offset] || (screen_x < 0) || (screen_y < 0) || (screen_x >= pointer.screen_width) ||
                    (screen_y >= pointer.screen_height))
                    continue;

                total++;

                if (frame[(screen_y * pointer.screen_width) + screen_x] == pointer.pixels[offset])
                    matched++;
            }
        }
    }

    result["known"] = true;
    result["x"] = pointer.x;
    result["y"] = pointer.y;
    result["box"] = {{"x", pointer.x}, {"y", pointer.y}, {"width", pointer.width}, {"height", pointer.height}};
    result["pixels_per_count"] = {{"x", pointer.pixels_per_count_x}, {"y", pointer.pixels_per_count_y}};
    result["measured_frames_ago"] = emu_frame_counter - pointer.frame;
    result["visible"] = (total > 0) && ((matched * 10) >= (total * 9));

    if (pointer.estimated)
        result["estimated"] = true;

    return result;
}

bool DebugAdapter::GetKeyCode(const std::string& name, GT_Keys& key) const
{
    std::string upper = to_upper_ascii(name);

    if (upper == "ENTER")
        upper = "RETURN";
    else if (upper == "ESC")
        upper = "ESCAPE";

    for (int i = 0; i < k_debug_key_name_count; i++)
    {
        if (upper == k_debug_key_names[i].name)
        {
            key = k_debug_key_names[i].key;
            return true;
        }
    }

    return false;
}

json DebugAdapter::KeyboardKey(const std::string& key, const std::string& action, const json& modifiers)
{
    GT_Keys code = GT_KEY_NONE;
    GT_Keys held_with[k_mcp_max_modifiers];
    int count = 0;

    if (!GetKeyCode(key, code))
        return {{"error", "Invalid key name '" + key + "'"}};

    if (action != "press" && action != "release" && action != "press_and_release")
        return {{"error", "Invalid action"}};

    if (!modifiers.is_null() && (!modifiers.is_array() || modifiers.size() > (size_t)k_mcp_max_modifiers))
        return {{"error", "modifiers must be a list of up to 4 key names"}};

    for (size_t i = 0; i < modifiers.size(); i++)
    {
        GT_Keys modifier = GT_KEY_NONE;

        if (!modifiers[i].is_string() || !GetKeyCode(modifiers[i].get<std::string>(), modifier))
            return {{"error", "Invalid modifier " + modifiers[i].dump()}};

        bool repeated = modifier == code;

        for (int j = 0; j < count; j++)
            repeated = repeated || held_with[j] == modifier;

        if (repeated)
            return {{"error", "A key appears twice in the combination"}};

        held_with[count++] = modifier;
    }

    json result = {{"success", true}, {"key", gui_debug_key_name(code)}, {"action", action}};

    if (count > 0)
    {
        json names = json::array();

        for (int i = 0; i < count; i++)
            names.push_back(gui_debug_key_name(held_with[i]));

        result["modifiers"] = names;
    }

    if (action == "release")
    {
        ReleaseKey(code);

        for (int i = count - 1; i >= 0; i--)
            ReleaseKey(held_with[i]);

        return result;
    }

    int pressed = 0;
    bool held = true;

    while (held && pressed < count)
        held = PressKey(held_with[pressed++]);

    if (held)
        held = PressKey(code);
    else
        pressed--;

    result["dropped"] = !held;

    if (!held)
    {
        for (int i = pressed - 1; i >= 0; i--)
            ReleaseKey(held_with[i]);

        result["reason"] = "The keyboard buffer is full: nothing has read port 0600h, so the press was lost";
    }
    else if (action == "press_and_release")
    {
        json releases = json::array();
        releases.push_back(gui_debug_key_name(code));

        for (int i = count - 1; i >= 0; i--)
            releases.push_back(gui_debug_key_name(held_with[i]));

        result["__delayed_keys"] = releases;
    }

    return result;
}

bool DebugAdapter::PressKey(GT_Keys key)
{
    bool held = emu_key_pressed(key);
    m_keys[key] = m_keys[key] || held;
    return held;
}

void DebugAdapter::ReleaseKey(GT_Keys key)
{
    m_keys[key] = false;
    emu_key_released(key);
}

void DebugAdapter::ReleaseKeys()
{
    for (int i = 0; i < GT_KEY_COUNT; i++)
    {
        if (m_keys[i])
            ReleaseKey((GT_Keys)i);
    }
}

static json key_map_layer(KeyMap* key_map, GT_Key_Map_Layer layer)
{
    json entries = json::object();

    for (int usage = 0; usage < GT_HOST_KEY_COUNT; usage++)
    {
        const GT_Key_Map_Entry& entry = key_map->GetLayerEntry(layer, (u16)usage);
        const char* name = KeyMap::GetHostKeyName((u16)usage);

        if (entry.set && IsValidPointer(name))
            entries[name] = KeyMap::FormatTargets(entry);
    }

    return entries;
}

static std::string key_map_layout_target(const GT_Key_Map_Char& target, int level)
{
    const char* name = KeyMap::GetKeyName((GT_Keys)target.key);
    std::string text = IsValidPointer(name) ? name : "none";

    if (target.shift != 0)
        return "shift + " + text;

    return ((level & 1) != 0) ? text + " (shift off)" : text;
}

static std::string key_map_drives(KeyMap* key_map, u16 usage, int level, bool active)
{
    GT_Key_Map_Char target;
    bool layout = active ? key_map->GetActiveLayoutTarget(usage, level, &target) :
        key_map->ResolveLayoutTarget(usage, level, &target);

    if (layout)
        return key_map_layout_target(target, level);

    return KeyMap::FormatTargets(active ? key_map->GetActiveEntry(usage) : key_map->GetEntry(usage));
}

json DebugAdapter::GetKeyMap()
{
    KeyMap* key_map = m_core->GetKeyMap();
    GT_Key_Map_Layer edit_layer = key_map->GetEditLayer();
    key_map->SetEditLayer(GT_KEY_MAP_USER);
    bool reached[GT_KEY_COUNT];
    json remapped = json::object();
    json layout_keys = json::object();
    int levels = key_map->HasHostLevels() ? GT_KEY_MAP_LEVELS : 2;

    key_map->GetReachable(reached);

    for (int usage = 0; usage < GT_HOST_KEY_COUNT; usage++)
    {
        GT_Key_Map_Layer layer = GT_KEY_MAP_BUILT_IN;
        const GT_Key_Map_Entry& entry = key_map->GetEntry((u16)usage, &layer);
        const char* name = KeyMap::GetHostKeyName((u16)usage);

        if (!IsValidPointer(name))
            continue;

        if (layer != GT_KEY_MAP_BUILT_IN)
            remapped[name] = KeyMap::FormatTargets(entry);

        if (!key_map->UsesLayout((u16)usage))
            continue;

        json drives = json::array();

        for (int level = 0; level < levels; level++)
        {
            GT_Key_Map_Char target;

            if (level < 2)
                drives.push_back(key_map_drives(key_map, (u16)usage, level, false));
            else if (key_map->GetLayoutTarget((u16)usage, level, &target))
                drives.push_back(key_map_layout_target(target, level));
            else
                drives.push_back(json());
        }

        layout_keys[name] = drives;
    }

    json unreachable = json::array();

    for (int key = GT_KEY_NONE + 1; key < GT_KEY_COUNT; key++)
    {
        const char* name = KeyMap::GetKeyName((GT_Keys)key);

        if (IsValidPointer(name) && !reached[key])
            unreachable.push_back(name);
    }

    json result;
    result["enabled"] = key_map->IsEnabled();
    result["layout"] = key_map->GetLayout() == GT_KEY_LAYOUT_CHARACTER ? "host" : "jis";
    result["mapper_open"] = m_core->GetKeyMapper()->IsOpen();
    result["file"] = emu_key_map_get_path();
    result["user"] = key_map_layer(key_map, GT_KEY_MAP_USER);
    result["global"] = key_map_layer(key_map, GT_KEY_MAP_GLOBAL);
    result["remapped"] = remapped;
    result["layout_keys"] = layout_keys;
    result["unreachable"] = unreachable;
    key_map->SetEditLayer(edit_layer);
    return result;
}

json DebugAdapter::SetKeyBinding(const std::string& host, const std::string& keys)
{
    KeyMap* key_map = m_core->GetKeyMap();
    u16 usage = 0;
    GT_Key_Map_Entry entry;
    std::string error;
    GT_Key_Map_Layer layer = emu_key_map_get_path()[0] != 0 ? GT_KEY_MAP_USER : GT_KEY_MAP_GLOBAL;
    GT_Key_Map_Layer edit_layer = key_map->GetEditLayer();

    if (keys == "default")
    {
        int found = KeyMap::FindHostKey(host.c_str());

        if (found < 0)
            return {{"error", "Unknown host key " + host}};

        GT_Key_Map_Entry empty;
        memset(&empty, 0, sizeof(empty));
        key_map->SetEntry(layer, (u16)found, empty);
        key_map->SetChanged(layer, true);
        usage = (u16)found;
    }
    else
    {
        if (!KeyMap::ParseEntry(host, keys, &usage, &entry, &error))
            return {{"error", error}};

        GT_Keys targets[GT_KEY_MAP_TARGETS];

        for (int i = 0; i < entry.count; i++)
            targets[i] = (GT_Keys)entry.keys[i];

        key_map->SetEditLayer(layer);
        key_map->Bind(usage, targets, entry.count);
    }

    emu_key_map_save();
    key_map->SetEditLayer(GT_KEY_MAP_USER);
    std::string bound = KeyMap::FormatTargets(key_map->GetEntry(usage));
    key_map->SetEditLayer(edit_layer);
    const char* file = layer == GT_KEY_MAP_GLOBAL ? emu_key_map_get_global_path() : emu_key_map_get_path();
    return {{"success", true}, {"host", KeyMap::GetHostKeyName(usage)}, {"keys", bound}, {"file", file}};
}

json DebugAdapter::SetKeyMapping(const json& arguments)
{
    bool has_enabled = arguments.contains("enabled") && arguments["enabled"].is_boolean();
    bool has_layout = arguments.contains("layout") && arguments["layout"].is_string();
    std::string layout = has_layout ? arguments["layout"].get<std::string>() : "";

    if (!has_enabled && !has_layout)
        return {{"error", "Give enabled, layout or both"}};

    if (has_layout && (layout != "host") && (layout != "jis"))
        return {{"error", "layout must be host or jis"}};

    if (has_enabled && (m_core->GetKeyMap()->IsEnabled() != arguments["enabled"].get<bool>()))
        emu_key_mapping_toggle();

    if (has_layout)
    {
        config_input.keyboard_layout = (layout == "jis") ? GT_KEY_LAYOUT_POSITION : GT_KEY_LAYOUT_CHARACTER;
        emu_set_keyboard_layout(config_input.keyboard_layout);
    }

    return {{"success", true}, {"enabled", m_core->GetKeyMap()->IsEnabled()},
        {"layout", m_core->GetKeyMap()->GetLayout() == GT_KEY_LAYOUT_CHARACTER ? "host" : "jis"}};
}

json DebugAdapter::HostKey(const std::string& key, const std::string& action)
{
    int usage = KeyMap::FindHostKey(to_lower_ascii(key).c_str());

    if (usage < 0)
        return {{"error", "Unknown host key '" + key + "'"}};

    bool delayed_release = false;
    bool mapper_open = m_core->GetKeyMapper()->IsOpen();
    std::string drives = mapper_open ? "" :
        key_map_drives(m_core->GetKeyMap(), (u16)usage, m_core->GetKeyMap()->GetHostLevel(), true);

    if (action == "press")
        emu_host_key_pressed(usage);
    else if (action == "release")
        emu_host_key_released(usage);
    else if (action == "press_and_release")
    {
        emu_host_key_pressed(usage);
        if (mapper_open)
            emu_host_key_released(usage);
        else
            delayed_release = true;
    }
    else
        return {{"error", "Invalid action"}};

    json result = {{"success", true}, {"key", KeyMap::GetHostKeyName((u16)usage)}, {"action", action}};

    if (mapper_open)
        result["to_mapper"] = true;
    else
        result["drives"] = drives;

    if (delayed_release)
        result["__delayed_host_release"] = usage;

    return result;
}

json DebugAdapter::SetKeyMapperOpen(bool open)
{
    if (emu_is_empty())
        return {{"error", "Emulator is powered off"}};

    if (emu_key_mapper_is_open() != open)
        emu_key_mapper_toggle();

    return {{"success", true}, {"open", emu_key_mapper_is_open()}};
}

json DebugAdapter::GetInputState()
{
    static const char* names[] = {
        "up", "down", "left", "right", "select", "run",
        "A", "B", "C", "X", "Y", "Z", "zoom"
    };
    static const u16 masks[] = {
        GT_GAMEPAD_UP, GT_GAMEPAD_DOWN, GT_GAMEPAD_LEFT, GT_GAMEPAD_RIGHT,
        GT_GAMEPAD_SELECT, GT_GAMEPAD_RUN, GT_GAMEPAD_A, GT_GAMEPAD_B,
        GT_GAMEPAD_C, GT_GAMEPAD_X, GT_GAMEPAD_Y, GT_GAMEPAD_Z, GT_GAMEPAD_ZOOM
    };

    json players = json::array();

    for (int player = 0; player < GT_MAX_GAMEPADS; player++)
    {
        json pressed = json::array();
        u16 buttons = m_core->GetInput()->GetGamePadState(player).buttons;

        for (size_t i = 0; i < sizeof(masks) / sizeof(masks[0]); i++)
        {
            if (buttons & masks[i])
                pressed.push_back(names[i]);
        }

        json port = ControllerGetType(player + 1);
        json entry = {{"player", player + 1}, {"type", port["type"]}, {"setting", port["setting"]},
            {"source", port["source"]}, {"pressed", pressed}};

        if (port.contains("database_type"))
            entry["database_type"] = port["database_type"];

        if (IsMouseController(player + 1))
        {
            json cursor = MouseGetCursor(player + 1);

            if (!cursor.contains("error"))
            {
                cursor.erase("success");
                cursor.erase("player");
                entry["cursor"] = cursor;
            }
            else
                entry["cursor"] = {{"known", false}};
        }

        players.push_back(entry);
    }

    json keys = json::array();
    Keyboard::Keyboard_State* keyboard = m_core->GetKeyboard()->GetState();

    for (int i = 0; i < GT_KEY_COUNT; i++)
    {
        if (keyboard->keys[i] && IsValidPointer(gui_debug_key_name(i)))
            keys.push_back(gui_debug_key_name(i));
    }

    return {{"players", players}, {"keys_held", keys}};
}

json DebugAdapter::GetRewindStatus()
{
    json result;
    result["enabled"] = config_rewind.enabled;
    result["debug_mode"] = config_debug.debug;
    result["snapshot_count"] = rewind_get_snapshot_count();
    result["frames_per_snapshot"] = rewind_get_frames_per_snapshot();
    result["recorded_seconds"] = rewind_get_recorded_seconds();
    result["memory_usage"] = (u64)rewind_get_memory_usage();
    result["memory_budget"] = (u64)rewind_get_memory_budget();
    return result;
}

json DebugAdapter::RewindSeek(int snapshot)
{
    bool paused = emu_is_paused() || emu_is_debug_idle();

    if (!paused)
        return {{"error", "Pause the emulator before seeking the rewind buffer"}};

    int count = rewind_get_snapshot_count();

    if (count == 0)
        return {{"error", "No rewind snapshots available"}};

    if (snapshot < 1 || snapshot > count)
        return {{"error", "Snapshot out of range (1-" + std::to_string(count) + ")"}};

    int age = count - snapshot;

    if (!gui_debug_rewind_seek(age))
        return {{"error", "Failed to load snapshot"}};

    I386* cpu = m_core->GetI386();
    I386_Debug_State state;
    cpu->CopyDebugState(state);

    json result;
    result["success"] = true;
    result["snapshot"] = snapshot;
    result["total"] = count;
    result["age_seconds"] = rewind_get_age_seconds(age);
    result["cs"] = Hex(state.segment[I386_SEGMENT_CS].selector, 4);
    result["eip"] = Hex32(state.eip);
    result["linear_pc"] = Hex32(cpu->GetCurrentLinearPC());
    AddMediaStateChanges(result);
    return result;
}

#if defined(REWIND_CHECK)
json DebugAdapter::RewindCheck(bool normal_mode, double pop_seconds)
{
    if (normal_mode)
    {
        config_debug.debug = false;
        emu_resume();
    }

    bool popped = false;

    if (pop_seconds > 0.0)
    {
        if (!emu_is_paused())
            emu_pause();

        rewind_set_active(true);
        popped = rewind_pop(pop_seconds);
        rewind_set_active(false);
    }

    int passed = 0;
    int failed = 0;
    rewind_get_check_counts(&passed, &failed);

    json result;
    result["popped"] = popped;
    result["debug_mode"] = config_debug.debug;
    result["snapshot_count"] = rewind_get_snapshot_count();
    result["recorded_seconds"] = rewind_get_recorded_seconds();
    result["check_passed"] = passed;
    result["check_failed"] = failed;
    return result;
}
#endif

void DebugAdapter::ApplyControllerState(int player)
{
    GT_GamePad_State state = {m_buttons[player - 1]};
    m_core->GetInput()->SetInjectedGamePadState(player - 1, state);
}

void DebugAdapter::ClearControllerState()
{
    for (int player = 0; player < GT_MAX_GAMEPADS; player++)
    {
        m_buttons[player] = 0;
        GT_GamePad_State state = {0};
        m_core->GetInput()->SetInjectedGamePadState(player, state);
    }

    ReleaseKeys();
}

std::string DebugAdapter::Hex(u32 value, int digits) const
{
    std::ostringstream stream;

    stream << std::hex << std::uppercase << std::setfill('0') << std::setw(digits) << value;
    return stream.str();
}

std::string DebugAdapter::Hex32(u32 value) const
{
    return Hex(value, 8);
}

std::string DebugAdapter::FormatAreaOffset(const GuiDebugMemoryArea& area, u32 offset) const
{
    int digits = 1;
    u64 last = area.size > 0 ? area.size - 1 : 0;

    while (last >>= 4)
        digits++;

    return Hex(offset, MAX(digits, 4));
}

bool DebugAdapter::ParseAreaOffset(const GuiDebugMemoryArea& area, const std::string& text, u32& offset,
    std::string& error)
{
    if (area.source.space == GT_DEBUG_MEMORY_LINEAR)
    {
        McpAddress address;

        if (!ParseAddress(text, address, error))
            return false;

        offset = address.linear;
        return true;
    }

    if (!parse_hex_text(text, offset))
    {
        error = "Invalid offset format '" + text + "'";
        return false;
    }

    return true;
}

bool DebugAdapter::GetAreaRange(const GuiDebugMemoryArea& area, const json& arguments, u32& start, u32& size,
    std::string& error)
{
    const u64 max_size = 0x04000000;
    start = 0;

    if (arguments.contains("start"))
    {
        if (!arguments["start"].is_string() || !ParseAreaOffset(area, arguments["start"].get<std::string>(), start, error))
        {
            if (error.empty())
                error = "start must be a hex string";

            return false;
        }
    }

    u64 range = area.size - MIN((u64)start, area.size);

    if (arguments.contains("size"))
    {
        u32 requested = 0;

        if (!arguments["size"].is_string() || !parse_hex_text(arguments["size"].get<std::string>(), requested))
        {
            error = "size must be a hex string";
            return false;
        }

        range = MIN((u64)requested, range);
    }

    if (range == 0 || range > max_size)
    {
        error = "Give start and size (hex, at most 4000000) for areas larger than 64 MB";
        return false;
    }

    size = (u32)range;
    return true;
}

std::string DebugAdapter::FormatLogical(u16 selector, u32 offset, bool code32)
{
    return Hex(selector, 4) + ":" + Hex(offset, code32 ? 8 : 4);
}

const char* DebugAdapter::GetSymbolAt(u32 linear)
{
    return gui_debug_get_symbol(linear);
}
