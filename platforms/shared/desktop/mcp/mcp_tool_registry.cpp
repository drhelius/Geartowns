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

#include "mcp_tool_registry.h"
#include <cctype>
#include <sstream>
#include "common/string_utils.h"

static const char* json_type_name(const json& value)
{
    if (value.is_object()) return "object";
    if (value.is_array()) return "array";
    if (value.is_string()) return "string";
    if (value.is_boolean()) return "boolean";
    if (value.is_number_integer() || value.is_number_unsigned()) return "integer";
    if (value.is_number()) return "number";
    if (value.is_null()) return "null";
    return "unknown";
}

static bool json_type_matches(const json& value, const std::string& type)
{
    if (type == "object") return value.is_object();
    if (type == "array") return value.is_array();
    if (type == "string") return value.is_string();
    if (type == "boolean") return value.is_boolean();
    if (type == "integer") return value.is_number_integer() || value.is_number_unsigned();
    if (type == "number") return value.is_number();
    if (type == "null") return value.is_null();
    return true;
}

static std::string json_path_child(const std::string& path, const std::string& child)
{
    return path.empty() ? child : path + "." + child;
}

static bool validate_json_schema(const json& value, const json& schema, const std::string& path, std::string& error)
{
    if (!schema.is_object())
        return true;

    if (schema.contains("type") && schema["type"].is_string())
    {
        std::string type = schema["type"].get<std::string>();

        if (!json_type_matches(value, type))
        {
            error = "Parameter '" + path + "' must be " + type + ", got " + json_type_name(value);
            return false;
        }
    }

    if (schema.contains("enum") && schema["enum"].is_array())
    {
        bool found = false;

        for (json::const_iterator it = schema["enum"].begin(); it != schema["enum"].end(); ++it)
        {
            if (value == *it)
            {
                found = true;
                break;
            }
        }

        if (!found)
        {
            error = "Parameter '" + path + "' has an invalid value";
            return false;
        }
    }

    if (value.is_number())
    {
        double number = value.get<double>();

        if (schema.contains("minimum") && schema["minimum"].is_number() && number < schema["minimum"].get<double>())
        {
            error = "Parameter '" + path + "' is below the minimum";
            return false;
        }

        if (schema.contains("maximum") && schema["maximum"].is_number() && number > schema["maximum"].get<double>())
        {
            error = "Parameter '" + path + "' is above the maximum";
            return false;
        }
    }

    if (value.is_array())
    {
        if (schema.contains("minItems") && schema["minItems"].is_number_integer() &&
            value.size() < schema["minItems"].get<size_t>())
        {
            error = "Parameter '" + path + "' has too few items";
            return false;
        }

        if (schema.contains("maxItems") && schema["maxItems"].is_number_integer() &&
            value.size() > schema["maxItems"].get<size_t>())
        {
            error = "Parameter '" + path + "' has too many items";
            return false;
        }

        if (schema.contains("items") && schema["items"].is_object())
        {
            for (size_t i = 0; i < value.size(); i++)
            {
                std::ostringstream item_path;
                item_path << path << "[" << i << "]";

                if (!validate_json_schema(value[i], schema["items"], item_path.str(), error))
                    return false;
            }
        }
    }

    if (value.is_object())
    {
        if (schema.contains("required") && schema["required"].is_array())
        {
            for (json::const_iterator it = schema["required"].begin(); it != schema["required"].end(); ++it)
            {
                if (it->is_string() && !value.contains(it->get<std::string>()))
                {
                    error = "Missing required parameter '" + json_path_child(path, it->get<std::string>()) + "'";
                    return false;
                }
            }
        }

        const json* properties = NULL;

        if (schema.contains("properties") && schema["properties"].is_object())
            properties = &schema["properties"];

        for (json::const_iterator it = value.begin(); it != value.end(); ++it)
        {
            std::string child_path = json_path_child(path, it.key());

            if (properties && properties->contains(it.key()))
            {
                if (!validate_json_schema(it.value(), (*properties)[it.key()], child_path, error))
                    return false;
            }
            else if (schema.contains("additionalProperties") && schema["additionalProperties"].is_boolean() &&
                !schema["additionalProperties"].get<bool>())
            {
                error = "Unexpected parameter '" + child_path + "'";
                return false;
            }
            else if (schema.contains("additionalProperties") && schema["additionalProperties"].is_object())
            {
                if (!validate_json_schema(it.value(), schema["additionalProperties"], child_path, error))
                    return false;
            }
        }
    }

    if (schema.contains("oneOf") && schema["oneOf"].is_array())
    {
        int matches = 0;

        for (json::const_iterator it = schema["oneOf"].begin(); it != schema["oneOf"].end(); ++it)
        {
            std::string alternative_error;

            if (validate_json_schema(value, *it, path, alternative_error))
                matches++;
        }

        if (matches != 1)
        {
            error = path.empty() ? "Arguments must match exactly one of the schema's oneOf alternatives" :
                "Parameter '" + path + "' must match exactly one of its oneOf alternatives";
            return false;
        }
    }

    return true;
}

struct McpToolCategory
{
    const char* name;
    const char* description;
};

struct McpToolCategoryTools
{
    const char* category;
    const char* const* tools;
    size_t count;
};

#define MCP_ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))

static const McpToolCategory kMcpToolCategories[] =
{
    {"execution", "Pause, resume, step, frame-step, reset, run to an address and fast-forward."},
    {"breakpoints", "Execute, read, write and I/O breakpoints by address or range, and interrupt breakpoints by vector or IRQ line."},
    {"memory", "Memory areas, bytes and I/O ports, address translation, the Memory Workspace selection, bookmarks, watches and frozen values, and value and pattern searches."},
    {"cpu", "Intel 80386 registers, flags, mode, segments, descriptor tables and page tables, and writing registers."},
    {"disassembly", "Disassembly, the call stack and disassembler bookmarks."},
    {"symbols", "Add, remove, load, list and look up user symbols and automatic labels."},
    {"hardware_system", "The 8259A PICs, the 8253 timers, the uPD71071 DMA, the MSM58321 clock, system control, the keyboard interface and the serial port."},
    {"hardware_video", "The CRTC and the high-resolution CRTC, the output controller, palettes, VRAM layers and the sprite engine, writing CRTC registers, and layers and sprites as PNG."},
    {"hardware_audio", "The YM3438 FM chip and its registers, the RF5C68 PCM chip, the 16-bit PCM of the later models, MIDI, electronic volumes and sound interrupts, and muting sources or channels."},
    {"hardware_cdrom", "The CD-ROM controller, the disc TOC and CD audio, and reading disc sectors."},
    {"hardware_floppy", "The MB8877 floppy controller, and reading a track's sectors."},
    {"hardware_scsi", "The SCSI host interface, and reading hard disk sectors."},
    {"media", "Load firmware and media, the CD-ROM drive and playlist, insert, create, eject, swap and write-protect floppies, attach, detach and flush hard disks, insert and eject the IC memory card, recent media and the loaded media."},
    {"capture", "Screenshots, audio samples and AVI video recording."},
    {"state", "Save state slots, and saving or loading state in a slot or a file."},
    {"rewind", "The rewind buffer and seeking its snapshots."},
    {"input", "The game port pads and devices, the mouse and the FM Towns keyboard, typed text, frame-timed input macros, the host key map and the keyboard mapper."},
    {"trace", "Record and read executed instructions and hardware events."},
    {"profiler", "Profile CPU cycles and calls per function and interrupt vector."},
    {"tools", "Tools that fit no other category."}
};

static const char* const kMcpExecutionTools[] =
{
    "debug_pause", "debug_continue", "debug_step_into", "debug_step_over", "debug_step_out",
    "debug_step_frame", "debug_run_to_cursor", "debug_reset", "debug_get_status", "pause_emulation",
    "toggle_fast_forward"
};

static const char* const kMcpBreakpointTools[] =
{
    "breakpoints"
};

static const char* const kMcpMemoryTools[] =
{
    "list_memory_areas", "read_memory", "write_memory", "write_io_port", "translate_address", "memory_selection",
    "memory_bookmarks", "memory_watches", "memory_search_capture", "memory_search", "memory_find"
};

static const char* const kMcpCpuTools[] =
{
    "get_i386_status", "write_i386_register", "get_i386_descriptors", "get_page_directory"
};

static const char* const kMcpDisassemblyTools[] =
{
    "get_disassembly", "disassembler_bookmarks", "get_call_stack"
};

static const char* const kMcpSymbolTools[] =
{
    "symbols"
};

static const char* const kMcpSystemTools[] =
{
    "get_pic_status", "get_pit_status", "get_dma_status", "get_rtc_status", "get_system_status",
    "get_keyboard_status", "get_serial_status"
};

static const char* const kMcpVideoTools[] =
{
    "get_crtc_status", "get_crtc_registers", "write_crtc_register", "get_hires_crtc_status", "write_hires_crtc_register",
    "get_video_output_status", "get_palettes",
    "get_frame_buffer", "list_sprites", "get_sprite"
};

static const char* const kMcpAudioTools[] =
{
    "get_ym3438_status", "get_ym3438_registers", "get_rf5c68_status", "get_pcm16_status", "get_midi_status",
    "get_sound_status", "set_audio_mute"
};

static const char* const kMcpCdromTools[] =
{
    "get_cdrom_status", "list_cdrom_tracks", "read_cdrom_sector"
};

static const char* const kMcpFloppyTools[] =
{
    "get_fdc_status", "read_floppy_sector"
};

static const char* const kMcpScsiTools[] =
{
    "get_scsi_status", "read_hard_disk_sector"
};

static const char* const kMcpMediaTools[] =
{
    "load_media", "cdrom_tray", "get_media_info", "list_recent_media", "load_bios", "insert_floppy",
    "create_blank_floppy", "eject_floppy", "swap_floppies", "set_floppy_write_protect", "attach_hard_disk",
    "detach_hard_disk", "flush_hard_disks", "insert_memory_card", "eject_memory_card"
};

static const char* const kMcpCaptureTools[] =
{
    "get_screenshot", "get_audio_samples", "start_video_recording", "stop_video_recording"
};

static const char* const kMcpStateTools[] =
{
    "list_save_state_slots", "save_state", "load_state"
};

static const char* const kMcpRewindTools[] =
{
    "get_rewind_status", "rewind_seek",
#if defined(REWIND_CHECK)
    "rewind_check",
#endif
};

static const char* const kMcpInputTools[] =
{
    "controller_button", "controller_set_type", "get_input_state", "keyboard_key", "keyboard_type", "controller_macro",
    "mouse_move", "mouse_click", "get_key_map", "set_key_binding", "set_key_mapping", "host_key", "open_key_mapper",
    "close_key_mapper"
};

static const char* const kMcpTraceTools[] =
{
    "get_trace_log", "set_trace_log"
};

static const char* const kMcpProfilerTools[] =
{
    "set_profiler", "get_profiler_data"
};

static const char* const kMcpDirectTools[] =
{
    "load_media", "load_bios", "get_media_info", "debug_pause", "debug_continue", "debug_step_into", "debug_step_over",
    "debug_step_out", "debug_get_status", "get_i386_status", "read_memory", "write_memory", "get_disassembly",
    "breakpoints", "get_screenshot", "get_audio_samples", "controller_button"
};

static const McpToolCategoryTools kMcpToolCategoryTools[] =
{
    {"execution", kMcpExecutionTools, MCP_ARRAY_COUNT(kMcpExecutionTools)},
    {"breakpoints", kMcpBreakpointTools, MCP_ARRAY_COUNT(kMcpBreakpointTools)},
    {"memory", kMcpMemoryTools, MCP_ARRAY_COUNT(kMcpMemoryTools)},
    {"cpu", kMcpCpuTools, MCP_ARRAY_COUNT(kMcpCpuTools)},
    {"disassembly", kMcpDisassemblyTools, MCP_ARRAY_COUNT(kMcpDisassemblyTools)},
    {"symbols", kMcpSymbolTools, MCP_ARRAY_COUNT(kMcpSymbolTools)},
    {"hardware_system", kMcpSystemTools, MCP_ARRAY_COUNT(kMcpSystemTools)},
    {"hardware_video", kMcpVideoTools, MCP_ARRAY_COUNT(kMcpVideoTools)},
    {"hardware_audio", kMcpAudioTools, MCP_ARRAY_COUNT(kMcpAudioTools)},
    {"hardware_cdrom", kMcpCdromTools, MCP_ARRAY_COUNT(kMcpCdromTools)},
    {"hardware_floppy", kMcpFloppyTools, MCP_ARRAY_COUNT(kMcpFloppyTools)},
    {"hardware_scsi", kMcpScsiTools, MCP_ARRAY_COUNT(kMcpScsiTools)},
    {"media", kMcpMediaTools, MCP_ARRAY_COUNT(kMcpMediaTools)},
    {"capture", kMcpCaptureTools, MCP_ARRAY_COUNT(kMcpCaptureTools)},
    {"state", kMcpStateTools, MCP_ARRAY_COUNT(kMcpStateTools)},
    {"rewind", kMcpRewindTools, MCP_ARRAY_COUNT(kMcpRewindTools)},
    {"input", kMcpInputTools, MCP_ARRAY_COUNT(kMcpInputTools)},
    {"trace", kMcpTraceTools, MCP_ARRAY_COUNT(kMcpTraceTools)},
    {"profiler", kMcpProfilerTools, MCP_ARRAY_COUNT(kMcpProfilerTools)}
};

const size_t kMcpSearchToolLimit = 20;
const size_t kMcpSearchSchemaLimit = 5;

McpToolRegistry::McpToolRegistry()
{
    m_tools = json::array();
}

void McpToolRegistry::SetTools(const json& tools)
{
    m_tools = json::array();

    if (!tools.is_array())
        return;

    for (json::const_iterator it = tools.begin(); it != tools.end(); ++it)
    {
        if (!it->is_object() || !it->contains("name") || !(*it)["name"].is_string())
            continue;

        if (IsRouterToolName((*it)["name"].get<std::string>()))
            continue;

        m_tools.push_back(*it);
    }
}

bool McpToolRegistry::IsEmpty() const
{
    return !m_tools.is_array() || m_tools.empty();
}

bool McpToolRegistry::HasTool(const std::string& tool_name) const
{
    return FindTool(tool_name) != NULL;
}

bool McpToolRegistry::HasCategory(const std::string& category) const
{
    const size_t category_count = MCP_ARRAY_COUNT(kMcpToolCategories);

    for (size_t i = 0; i < category_count; i++)
    {
        if ((category == kMcpToolCategories[i].name) && HasToolInCategory(category))
            return true;
    }

    return false;
}

bool McpToolRegistry::ValidateArguments(const std::string& tool_name, const json& arguments, std::string& error) const
{
    const json* tool = FindTool(tool_name);

    if (!tool)
    {
        error = "Unknown tool '" + tool_name + "'";
        return false;
    }

    if (!tool->contains("inputSchema") || !(*tool)["inputSchema"].is_object())
    {
        error = "Tool has no valid input schema";
        return false;
    }

    return validate_json_schema(arguments, (*tool)["inputSchema"], "", error);
}

json McpToolRegistry::GetCategoryNames() const
{
    json categories = json::array();
    const size_t category_count = MCP_ARRAY_COUNT(kMcpToolCategories);

    for (size_t i = 0; i < category_count; i++)
    {
        if (HasToolInCategory(kMcpToolCategories[i].name))
            categories.push_back(kMcpToolCategories[i].name);
    }

    return categories;
}

json McpToolRegistry::GetDirectTools() const
{
    json tools = json::array();

    for (json::const_iterator it = m_tools.begin(); it != m_tools.end(); ++it)
    {
        std::string name = (*it)["name"].get<std::string>();

        if (IsDirectToolName(name))
            tools.push_back(*it);
    }

    return tools;
}

json McpToolRegistry::GetToolSchema(const std::string& tool_name) const
{
    const json* tool = FindTool(tool_name);

    if ((tool == NULL) || !tool->contains("inputSchema"))
        return json::object();

    return (*tool)["inputSchema"];
}

json McpToolRegistry::SearchTools(const std::string& query, const std::string& category) const
{
    json result = json::object();
    json tools = json::array();
    const json* exact = FindTool(query);

    if (!category.empty())
        result["category"] = GetCategoryDescription(category);

    if ((exact != NULL) && !category.empty() && (ToolCategoryForName(query) != category))
        exact = NULL;

    if (exact != NULL)
        tools.push_back(ToolToSearchJson(*exact));

    std::string query_lower = to_lower_ascii(query);

    for (json::const_iterator it = m_tools.begin(); it != m_tools.end(); ++it)
    {
        std::string name = (*it)["name"].get<std::string>();

        if ((&(*it) == exact) || (!category.empty() && (ToolCategoryForName(name) != category)))
            continue;

        std::string haystack = name + " ";
        haystack += it->value("title", "");
        haystack += " ";
        haystack += it->value("description", "");
        haystack += " ";
        haystack += AliasesForTool(name);

        std::string haystack_lower = to_lower_ascii(haystack);
        std::istringstream terms(query_lower);
        std::string term;
        bool matches = true;

        while (terms >> term)
        {
            if (haystack_lower.find(term) == std::string::npos)
            {
                matches = false;
                break;
            }
        }

        if (!matches)
            continue;

        if (tools.size() == kMcpSearchToolLimit)
        {
            result["more"] = true;
            break;
        }

        tools.push_back(ToolToSearchJson(*it));
    }

    for (size_t i = 0; i < tools.size(); i++)
    {
        if ((tools.size() <= kMcpSearchSchemaLimit) || ((i == 0) && (exact != NULL)))
            tools[i]["inputSchema"] = GetToolSchema(tools[i]["name"].get<std::string>());
    }

    if (tools.size() > kMcpSearchSchemaLimit)
        result["hint"] = "Search a tool's exact name for its inputSchema";

    result["matches"] = tools;
    return result;
}

bool McpToolRegistry::IsRouterTool(const std::string& tool_name, const std::string& router_tool_name) const
{
    return NormalizeToolName(tool_name) == router_tool_name;
}

std::string McpToolRegistry::GetCategoryDescription(const std::string& category) const
{
    const size_t category_count = MCP_ARRAY_COUNT(kMcpToolCategories);

    for (size_t i = 0; i < category_count; i++)
    {
        if (category == kMcpToolCategories[i].name)
            return kMcpToolCategories[i].description;
    }

    return "";
}

bool McpToolRegistry::IsRouterToolName(const std::string& tool_name) const
{
    std::string name = NormalizeToolName(tool_name);

    return (name == "search_tools") || (name == "execute_tool");
}

std::string McpToolRegistry::NormalizeToolName(std::string tool_name) const
{
    size_t pos = 0;

    while ((pos = tool_name.find('.', pos)) != std::string::npos)
    {
        tool_name[pos] = '_';
        pos++;
    }

    return tool_name;
}

bool McpToolRegistry::StringContains(const std::string& text, const std::string& needle) const
{
    return text.find(needle) != std::string::npos;
}

bool McpToolRegistry::ToolNameInList(const std::string& name, const char* const* tools, size_t count) const
{
    for (size_t i = 0; i < count; i++)
    {
        if (name == tools[i])
            return true;
    }

    return false;
}

bool McpToolRegistry::IsDirectToolName(const std::string& tool_name) const
{
    return ToolNameInList(NormalizeToolName(tool_name), kMcpDirectTools, MCP_ARRAY_COUNT(kMcpDirectTools));
}

std::string McpToolRegistry::ToolCategoryForName(const std::string& tool_name) const
{
    std::string name = NormalizeToolName(tool_name);
    const size_t category_count = MCP_ARRAY_COUNT(kMcpToolCategoryTools);

    for (size_t i = 0; i < category_count; i++)
    {
        if (ToolNameInList(name, kMcpToolCategoryTools[i].tools, kMcpToolCategoryTools[i].count))
            return kMcpToolCategoryTools[i].category;
    }

    return "tools";
}

std::string McpToolRegistry::AliasesForTool(const std::string& tool_name) const
{
    std::string name = NormalizeToolName(tool_name);
    std::string aliases = ToolCategoryForName(name);

    if (StringContains(name, "controller"))
        aliases += " input joypad gamepad button tap press release";
    if (StringContains(name, "video_recording"))
        aliases += " record movie clip capture avi mjpeg gameplay";
    if (StringContains(name, "rewind"))
        aliases += " save savestate slot snapshot time travel history";
    if (StringContains(name, "keyboard"))
        aliases += " key type text typing jis kana";
    if (StringContains(name, "i386"))
        aliases += " cpu 80386 x86 registers eax eip eflags cr0 segments";
    if (StringContains(name, "translate"))
        aliases += " paging pde pte physical linear logical segment";
    if (StringContains(name, "macro"))
        aliases += " input script sequence pad gamepad joypad keyboard key mouse button tap press release wait";
    if (StringContains(name, "io_port"))
        aliases += " out port poke hardware register";

    return aliases;
}

const json* McpToolRegistry::FindTool(const std::string& tool_name) const
{
    std::string normalized_name = NormalizeToolName(tool_name);

    for (json::const_iterator it = m_tools.begin(); it != m_tools.end(); ++it)
    {
        std::string name = (*it)["name"].get<std::string>();

        if (NormalizeToolName(name) == normalized_name)
            return &(*it);
    }

    return NULL;
}

bool McpToolRegistry::HasToolInCategory(const std::string& category) const
{
    for (json::const_iterator it = m_tools.begin(); it != m_tools.end(); ++it)
    {
        if (ToolCategoryForName((*it)["name"].get<std::string>()) == category)
            return true;
    }

    return false;
}

json McpToolRegistry::ToolToSearchJson(const json& tool) const
{
    json result;
    std::string name = tool.value("name", "");

    result["name"] = name;
    result["description"] = tool.value("description", "");

    if (IsDirectToolName(name))
        result["direct"] = true;

    return result;
}
