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

#include <math.h>
#include "imgui.h"
#include "imgui_internal.h"
#include "implot.h"
#include "fonts/RobotoMedium.h"
#include "fonts/MaterialIcons.h"
#include "fonts/IconsMaterialDesign.h"
#include "fonts/BIZUDGothic.h"
#include "config.h"
#include "application.h"
#include "emu.h"
#include "ogl_renderer.h"
#include "utils.h"
#include "geartowns.h"
#include "media/media_file.h"

#define GUI_IMPORT
#include "gui.h"
#include "gui_menus.h"
#include "gui_shader.h"
#include "gui_popups.h"
#include "gui_floppy.h"
#include "gui_firmware.h"
#include "gui_hard_disks.h"
#include "gui_memory_card.h"
#include "gui_notifications.h"
#include "gui_drive_activity.h"
#include "emu_floppy.h"
#include "emu_game.h"
#include "emu_hard_disk.h"
#include "emu_memory_card.h"
#include "gui_actions.h"
#include "gui_colors.h"
#include "gui_filedialogs.h"
#include "events.h"
#include "game_focus.h"
#include "debug/gui_debug_disassembler.h"
#include "debug/gui_debug.h"

static bool error_window_active = false;
static char error_message[4096] = "";
static bool loading_rom_active = false;
static int pending_state_slot = 0;
static std::string pending_state_path;
static std::string pending_floppies[config_floppy_drives];
static char loading_rom_path[4096] = "";
static char loading_symbol_path[4096] = "";
static bool loading_physical_cdrom = false;
static bool loading_auto = false;
static bool loading_keep_debug = false;
static bool output_focus_requested = false;
static bool output_focus_restore = false;
static bool output_blocked = false;
static bool output_debug = false;
static bool output_powered = false;
static bool output_game_focus = false;
static bool output_captured = false;
static void main_window(void);
static void update_output_focus(bool output_was_focused);
static void show_error_window(void);
static void show_quit_popup(void);
static void show_loading_popup(void);
static void update_key_mapper_pointer(const ImVec2& min, const ImVec2& max);
static void draw_virtual_keyboard(const ImVec2& min, const ImVec2& max);
static void select_save_slot(int slot);
static bool finish_loading_rom(void);
static void load_pending_state(void);
static void insert_pending_floppies(void);
static void start_loading_rom(const char* path, const char* symbol_path);
static void notify_firmware(void);
static void update_window_visibility_padding(void);
static void set_style(void);
static void set_style_light(ImGuiStyle& style);
static void set_style_dark(ImGuiStyle& style);

bool gui_init(void)
{
    gui_main_window_width = 0;
    gui_main_window_height = 0;
    gui_main_menu_height = 0;
    gui_in_use = false;
    gui_dialog_in_use = false;
    gui_shortcut_open_rom = false;
    gui_configured_key = NULL;
    gui_configured_button = NULL;
    gui_configured_hotkey = NULL;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGui::StyleColorsDark();
    ImGuiIO& io = ImGui::GetIO();

    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigDockingWithShift = true;
    io.IniFilename = config_imgui_file_path;

#if defined(__APPLE__) || defined(_WIN32)
    if (config_debug.multi_viewport)
        io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
#endif

    gui_roboto_font = io.Fonts->AddFontFromMemoryCompressedTTF(RobotoMedium_compressed_data, RobotoMedium_compressed_size, 17.0f, NULL, io.Fonts->GetGlyphRangesCyrillic());

    float iconFontSize = 20.0f;
    static const ImWchar icons_ranges[] = { ICON_MIN_MD, ICON_MAX_16_MD, 0 };
    ImFontConfig icons_config;
    icons_config.MergeMode = true;
    icons_config.PixelSnapH = true;
    icons_config.GlyphMinAdvanceX = iconFontSize;
    icons_config.GlyphOffset = { 0.0f, 5.0f };
    gui_material_icons_font = io.Fonts->AddFontFromMemoryCompressedTTF(MaterialIcons_compressed_data, MaterialIcons_compressed_size, iconFontSize, &icons_config, icons_ranges);

    ImFontConfig japanese_config;
    japanese_config.MergeMode = true;
    japanese_config.FontDataOwnedByAtlas = false;
    io.Fonts->AddFontFromMemoryTTF((void*)BIZUDGothic_data, BIZUDGothic_size, 17.0f, &japanese_config);

    // Memory editor columns need one ProggyClean cell (7 px per 13 px) per Shift-JIS byte
    // Shift-JIS has these Latin-1 symbols as double-byte characters, so the Japanese font draws them
    // ProggyClean glyphs sit 1 px lower per 13 px, ProggyForever 1 px per 32 px, and the Japanese baseline follows
    static const ImWchar latin_ranges[] = { 0x00A7, 0x00A8, 0x00B0, 0x00B1, 0x00B4, 0x00B4, 0x00B6, 0x00B6, 0x00D7, 0x00D7, 0x00F7, 0x00F7, 0 };
    static const ImWchar not_half_width_ranges[] = { 0x0001, 0xFF60, 0xFFA0, 0xFFFF, 0 };
    ImFontConfig font_cfg;
    font_cfg.GlyphExcludeRanges = latin_ranges;

    for (int i = 0; i < 4; i++)
    {
        font_cfg.SizePixels = (13.0f + (i * 3));
        float cell = font_cfg.SizePixels * 7.0f / 13.0f;
        font_cfg.GlyphMinAdvanceX = font_cfg.GlyphMaxAdvanceX = cell;

        for (int type = 0; type < 2; type++)
        {
            if (type == 0)
                gui_default_fonts[type][i] = io.Fonts->AddFontDefaultVector(&font_cfg);
            else
                gui_default_fonts[type][i] = io.Fonts->AddFontDefaultBitmap(&font_cfg);

            japanese_config.GlyphOffset = { 0.0f, font_cfg.SizePixels / ((type == 0) ? 32.0f : 13.0f) };
            japanese_config.GlyphExcludeRanges = not_half_width_ranges;
            japanese_config.GlyphMinAdvanceX = japanese_config.GlyphMaxAdvanceX = cell;
            io.Fonts->AddFontFromMemoryTTF((void*)BIZUDGothic_data, BIZUDGothic_size, font_cfg.SizePixels, &japanese_config);

            japanese_config.GlyphExcludeRanges = NULL;
            japanese_config.GlyphMinAdvanceX = japanese_config.GlyphMaxAdvanceX = cell * 2.0f;
            io.Fonts->AddFontFromMemoryTTF((void*)BIZUDGothic_data, BIZUDGothic_size, font_cfg.SizePixels, &japanese_config);
        }
    }

    gui_apply_settings();

    if (gui_bios_path[0] != '\0')
        gui_load_bios(gui_bios_path);

    if (config_emulator.power_on_startup)
    {
        emu_power_on();

        if (emu_get_start_paused() && !config_debug.debug)
            emu_pause();
    }

    gui_debug_init();
    gui_init_menus();

    return true;
}

void gui_apply_settings(void)
{
    gui_default_font = gui_default_fonts[config_debug.font_type][config_debug.font_size];

    set_style();

    emu_get_core()->GetVirtualKeyboard()->SetTop(config_input.virtual_keyboard_position == 1);
    emu_audio_sync = config_audio.sync;

    emu_audio_mute(!config_audio.enable);
    emu_audio_set_master_volume(config_audio.master_volume);
    emu_audio_set_source_volume(Audio::AUDIO_SOURCE_FM, config_audio.fm_volume);
    emu_audio_set_source_volume(Audio::AUDIO_SOURCE_PCM, config_audio.pcm_volume);
    emu_audio_set_source_volume(Audio::AUDIO_SOURCE_CDDA, config_audio.cdda_volume);
    emu_audio_set_source_volume(Audio::AUDIO_SOURCE_BUZZER, config_audio.buzzer_volume);
    emu_audio_set_source_volume(Audio::AUDIO_SOURCE_PCM16, config_audio.pcm16_volume);
    emu_audio_set_synth_volume(GT_MIDI_ENGINE_MT32, config_audio.mt32_volume);
    emu_audio_set_synth_volume(GT_MIDI_ENGINE_SOUNDFONT, config_audio.gm_volume);

    strncpy_fit(gui_savestates_path, config_emulator.savestates_path.c_str(), sizeof(gui_savestates_path));
    strncpy_fit(gui_mt32_path, config_audio.mt32_rom_path.c_str(), sizeof(gui_mt32_path));
    strncpy_fit(gui_soundfont_path, config_audio.soundfont.c_str(), sizeof(gui_soundfont_path));
    strncpy_fit(gui_savefiles_path, config_emulator.savefiles_path.c_str(), sizeof(gui_savefiles_path));
    strncpy_fit(gui_screenshots_path, config_emulator.screenshots_path.c_str(), sizeof(gui_screenshots_path));
    strncpy_fit(gui_video_recordings_path, config_emulator.video_recordings_path.c_str(), sizeof(gui_video_recordings_path));

    strncpy_fit(gui_bios_path, config_emulator.bios_path.c_str(), sizeof(gui_bios_path));
    strncpy_fit(gui_mcp_http_address, config_emulator.mcp_http_address.c_str(), sizeof(gui_mcp_http_address));

    emu_set_preload_cdrom(config_emulator.preload_cdrom);
    emu_set_ffwd_loads(config_emulator.ffwd_loads);
    emu_set_dynarec(config_emulator.dynarec);
    emu_set_native_resolution(config_video.native_resolution);
    emu_set_drive_letter_assignment(config_emulator.hard_disk_drive_letters);
    emu_apply_boot_device();
    emu_apply_firmware_folders();
    emu_game_apply();
}

void gui_destroy(void)
{
    gui_debug_auto_save_settings();
    gui_debug_destroy();
    ImPlot::DestroyContext();
    if (!ImGui::GetIO().BackendRendererUserData)
        ImGui::DestroyContext();
}

void gui_render(void)
{
    bool keyboard_was_active = events_is_keyboard_active();
    bool output_was_focused = gui_main_window_focused;
    output_captured = events_is_keyboard_captured();
    ImGui::NewFrame();

    update_window_visibility_padding();

    if (config_debug.debug)
        ImGui::DockSpaceOverViewport();

    gui_in_use = gui_dialog_in_use;

    gui_main_menu();
    update_output_focus(output_was_focused);

    gui_main_window_hovered = false;
    gui_main_window_focused = false;
    gui_main_window_active = false;
    gui_main_window_sdl_window_id = 0;

    if ((!config_debug.debug && emu_is_powered_on()) || (config_debug.debug && config_debug.show_screen))
        main_window();

    gui_debug_windows();
    gui_shader_parameters_window();

    if (config_emulator.show_info)
        gui_show_info();

    if (config_emulator.show_firmware)
        gui_firmware_window();

    gui_hard_disks_update();
    gui_memory_card_update();

    show_loading_popup();
    gui_notifications_render();
    if (application_is_quit_pending())
        show_quit_popup();
    else
        show_error_window();

    if (!config_debug.debug && !emu_is_empty())
    {
        ImGuiIO& io = ImGui::GetIO();
        gui_main_window_focused = (!io.WantCaptureKeyboard || gui_main_window_active) && !io.WantTextInput;
    }

    if (keyboard_was_active && !events_is_keyboard_active())
    {
        events_release_keyboard();
        events_release_mouse();
    }

    ImGui::Render();
}

void gui_hotkey(config_HotkeyIndex hotkey, bool pressed)
{
    if (hotkey == config_HotkeyIndex_Rewind)
    {
        if (pressed)
            gui_action_rewind_pressed();
        else
            gui_action_rewind_released();

        return;
    }

    if (!pressed)
        return;

    switch (hotkey)
    {
    case config_HotkeyIndex_OpenROM:
        if (!loading_rom_active && !emu_get_core()->GetMedia()->IsPhysicalCdRom())
            gui_shortcut_open_rom = true;
        break;
    case config_HotkeyIndex_Quit:
        application_trigger_quit();
        break;
    case config_HotkeyIndex_Reset:
        gui_action_reset();
        break;
    case config_HotkeyIndex_PowerOn:
        gui_action_power_on();
        break;
    case config_HotkeyIndex_PowerOff:
        gui_action_power_off();
        break;
    case config_HotkeyIndex_Pause:
        gui_action_pause();
        break;
    case config_HotkeyIndex_FFWD:
        config_emulator.ffwd = !config_emulator.ffwd;
        gui_action_ffwd();
        break;
    case config_HotkeyIndex_Mute:
        config_audio.enable = !config_audio.enable;
        emu_audio_mute(!config_audio.enable);
        gui_notify(gui_NotificationInfo, config_audio.enable ? ICON_MD_VOLUME_UP : ICON_MD_VOLUME_OFF,
            config_audio.enable ? "Audio unmuted" : "Audio muted", NULL, "mute", gui_NotificationDurationShort);
        break;
    case config_HotkeyIndex_SaveState:
        gui_action_save_state(NULL);
        break;
    case config_HotkeyIndex_LoadState:
        gui_action_load_state(NULL);
        break;
    case config_HotkeyIndex_SelectSlot1:
        select_save_slot(0);
        break;
    case config_HotkeyIndex_SelectSlot2:
        select_save_slot(1);
        break;
    case config_HotkeyIndex_SelectSlot3:
        select_save_slot(2);
        break;
    case config_HotkeyIndex_SelectSlot4:
        select_save_slot(3);
        break;
    case config_HotkeyIndex_SelectSlot5:
        select_save_slot(4);
        break;
    case config_HotkeyIndex_Screenshot:
        gui_action_save_screenshot(NULL);
        break;
    case config_HotkeyIndex_VideoRecording:
        gui_action_toggle_video_recording();
        break;
    case config_HotkeyIndex_Fullscreen:
        if (emu_is_video_recording())
            break;
        config_emulator.fullscreen = !config_emulator.fullscreen;
        application_trigger_fullscreen(config_emulator.fullscreen);
        break;
    case config_HotkeyIndex_GameFocus:
        game_focus_toggle();
        break;
    case config_HotkeyIndex_MouseCapture:
        game_focus_toggle_mouse();
        break;
    case config_HotkeyIndex_VirtualKeyboard:
        emu_virtual_keyboard_toggle();
        break;
    case config_HotkeyIndex_KeyboardMapper:
        emu_key_mapper_toggle();
        break;
    case config_HotkeyIndex_KeyMapping:
        gui_action_toggle_key_mapping();
        break;
    case config_HotkeyIndex_PasteKeystrokes:
        gui_action_paste_keystrokes();
        break;
    case config_HotkeyIndex_DebugStepOver:
        if (config_debug.debug)
            emu_debug_step_over();

        break;
    case config_HotkeyIndex_DebugStepInto:
        if (config_debug.debug)
            emu_debug_step_into();

        break;
    case config_HotkeyIndex_DebugStepOut:
        if (config_debug.debug)
            emu_debug_step_out();

        break;
    case config_HotkeyIndex_DebugStepFrame:
        if (config_debug.debug)
            emu_debug_step_frame();

        break;
    case config_HotkeyIndex_DebugBreak:
        if (config_debug.debug)
            emu_debug_break();

        break;
    case config_HotkeyIndex_DebugContinue:
        if (config_debug.debug)
            emu_debug_continue();

        break;
    case config_HotkeyIndex_DebugRunToCursor:
        if (config_debug.debug)
            gui_debug_runtocursor();

        break;
    case config_HotkeyIndex_DebugBreakpoint:
        if (config_debug.debug)
            gui_debug_toggle_breakpoint();

        break;
    case config_HotkeyIndex_DebugGoBack:
        if (config_debug.debug)
            gui_debug_go_back();

        break;
    case config_HotkeyIndex_ShowMainMenu:
        config_emulator.always_show_menu = !config_emulator.always_show_menu;
        break;
    default:
        break;
    }
}

void gui_load_bios(const char* path)
{
    if (!emu_load_bios(path))
    {
        GT_Machine_Model model = emu_get_core()->GetPendingMachineConfig().model;
        std::string message("No firmware for the ");
        message += k_machine_profiles[model].name;
        message += " was found in:\n";
        message += path;
        gui_set_error_message(message.c_str());
        strncpy_fit(gui_bios_path, config_emulator.bios_path.c_str(), sizeof(gui_bios_path));
        return;
    }

    config_emulator.bios_path = path;
    strncpy_fit(gui_bios_path, path, sizeof(gui_bios_path));
    notify_firmware();
}

void gui_load_model_firmware(GT_Machine_Model model, const char* path)
{
    config_machine.firmware_paths[model] = path;
    emu_apply_firmware_folders();

    if (model != emu_get_core()->GetPendingMachineConfig().model)
        return;

    if (emu_reload_firmware())
        notify_firmware();
    else
        gui_notify(gui_NotificationError, ICON_MD_MEMORY, "No firmware found", path[0] != '\0' ? path : NULL);
}

void gui_get_firmware_status(GT_Machine_Model model, char* text, size_t text_size)
{
    const GT_Firmware_Source& source = emu_get_core()->GetFirmwareSource(model);
    const char* name = get_filename(source.path);

    if (name[0] == '\0')
        name = source.path;

    switch (source.type)
    {
        case GT_FIRMWARE_SOURCE_MODEL_FOLDER:
            snprintf(text, text_size, "Own folder");
            break;
        case GT_FIRMWARE_SOURCE_OWN_SET:
            snprintf(text, text_size, "Ready, %s%s", name, source.zip ? "" : "/");
            break;
        case GT_FIRMWARE_SOURCE_COMPATIBLE_SET:
            snprintf(text, text_size, "Ready, %s (compatible)", k_firmware_sets[source.set].description);
            break;
        case GT_FIRMWARE_SOURCE_UNKNOWN:
            snprintf(text, text_size, "Ready, unknown ROMs in %s%s", name, source.zip ? "" : "/");
            break;
        case GT_FIRMWARE_SOURCE_OTHER_SET:
            snprintf(text, text_size, "Ready, %s (for another model)", k_firmware_sets[source.set].description);
            break;
        default:
            snprintf(text, text_size, "Not found");
            break;
    }
}

ImVec4 gui_get_firmware_status_color(GT_Machine_Model model)
{
    switch (emu_get_core()->GetFirmwareSource(model).type)
    {
        case GT_FIRMWARE_SOURCE_NONE:
            return red;
        case GT_FIRMWARE_SOURCE_COMPATIBLE_SET:
        case GT_FIRMWARE_SOURCE_UNKNOWN:
        case GT_FIRMWARE_SOURCE_OTHER_SET:
            return amber;
        default:
            return green;
    }
}

bool gui_load_rom(const char* path, const char* symbol_path, int playlist_index)
{
    if (loading_rom_active)
        return false;

    GeartownsCore* core = emu_get_core();
    int drives = emu_is_empty() ? core->GetPendingMachineConfig().floppy_drives : core->GetMachineConfig().floppy_drives;

    bool folder = MediaFile::IsDirectory(path);

    if (!folder && emu_hard_disk_is_image(path))
        return gui_hard_disks_load(path);

    if (!folder && emu_memory_card_is_image(path))
        return gui_memory_card_load(path);

    if (!folder && emu_floppy_is_image(path))
    {
        if (drives == 0)
        {
            gui_set_error_message("This machine has no floppy drive.");
            return false;
        }

        return gui_floppy_open(path, symbol_path);
    }

    if (core->GetMedia()->IsPhysicalCdRom())
    {
        gui_set_error_message("Eject the physical disc first.");
        return false;
    }

    std::string folder_path = folder ? trim_trailing_separators(path) : "";
    const char* media_path = folder ? folder_path.c_str() : path;

    if (!folder && ends_with_no_case(path, ".m3u"))
    {
        bool floppies = false;

        if (!emu_cdrom_playlist_load(path, &floppies))
        {
            std::string message("Error loading playlist:\n");
            message += path;
            gui_set_error_message(message.c_str());
            return false;
        }

        if (floppies && (drives > 0))
            gui_floppy_open_disks(path);

        media_path = emu_cdrom_playlist_get_path(playlist_index);

        if (!IsValidPointer(media_path))
            media_path = emu_cdrom_playlist_get_path(0);

        emu_cdrom_playlist_select(media_path);
    }
    else if (!emu_cdrom_playlist_select(media_path))
        emu_cdrom_playlist_clear();

    config_push_recent_media(folder ? folder_path : path);
    start_loading_rom(media_path, symbol_path);
    return true;
}

bool gui_load_playlist_disc(int index)
{
    const char* path = emu_cdrom_playlist_get_path(index);

    if (loading_rom_active || !IsValidPointer(path))
        return false;

    emu_cdrom_playlist_select(path);
    start_loading_rom(path, NULL);
    loading_auto = false;
    loading_keep_debug = true;
    return true;
}

static void start_loading_rom(const char* path, const char* symbol_path)
{
    loading_physical_cdrom = false;
    loading_auto = true;
    loading_keep_debug = false;
    gui_debug_auto_save_settings();
    emu_resume();

    strncpy_fit(loading_rom_path, path, sizeof(loading_rom_path));

    if (IsValidPointer(symbol_path) && (strlen(symbol_path) > 0))
        strncpy_fit(loading_symbol_path, symbol_path, sizeof(loading_symbol_path));
    else
        loading_symbol_path[0] = '\0';

    loading_rom_active = true;

    emu_load_media_async(path);
}

void gui_load_physical_cdrom(const char* device_id)
{
#if defined(GT_ENABLE_PHYSICAL_CDROM)
    if (loading_rom_active)
    {
        Debug("Ignoring physical CD-ROM load request while another media load is active: %s", device_id);
        return;
    }

    Log("Starting physical CD-ROM load from %s", device_id);
    emu_cdrom_playlist_clear();
    loading_physical_cdrom = true;
    loading_auto = true;
    loading_keep_debug = false;
    gui_debug_auto_save_settings();
    emu_resume();

    strncpy_fit(loading_rom_path, device_id, sizeof(loading_rom_path));
    loading_symbol_path[0] = '\0';
    loading_rom_active = true;

    emu_load_physical_cdrom_async(device_id);
#else
    UNUSED(device_id);
#endif
}

void gui_load_media_symbols(const char* media_path, const char* symbol_path)
{
    if (IsValidPointer(symbol_path) && symbol_path[0] != '\0')
    {
        gui_debug_load_symbols_file(symbol_path);
        return;
    }

    gui_debug_load_symbols_file((path_strip_extension(media_path) + ".sym").c_str());
}

bool gui_is_rom_loading(void)
{
    return loading_rom_active;
}

bool gui_finish_loading_rom(void)
{
    if (!loading_rom_active || emu_is_media_loading())
        return false;

    loading_rom_active = false;
    gui_dialog_in_use = false;
    bool success = emu_finish_media_loading();

    insert_pending_floppies();

    if (success)
        success = finish_loading_rom();
    else
    {
        std::string message = emu_get_media_load_error();
        if (message.empty())
            message = "Error loading media";

        message += ":\n";
        message += loading_rom_path;
        gui_set_error_message(message.c_str());
    }

    load_pending_state();
    return success;
}

void gui_load_state_after_media(int slot, const char* path)
{
    pending_state_slot = slot;
    pending_state_path = IsValidPointer(path) ? path : "";

    if (!loading_rom_active)
        load_pending_state();
}

void gui_insert_floppy_after_media(int drive, const char* path)
{
    pending_floppies[drive] = path;

    if (!loading_rom_active)
        insert_pending_floppies();
}

void gui_set_error_message(const char* message)
{
    strncpy_fit(error_message, message, sizeof(error_message));
    error_window_active = true;
}

void gui_center_next_window(void)
{
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
}

void gui_close_popup(void)
{
    ImGui::CloseCurrentPopup();
    gui_dialog_in_use = false;
}

static void show_quit_popup(void)
{
    const char* title = "Unsaved Changes on Quit";
    gui_dialog_in_use = true;
    if (!ImGui::IsPopupOpen(title))
        ImGui::OpenPopup(title);

    gui_center_next_window();
    if (!ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize))
        return;

    bool unsaved = false;
    for (int i = 0; i < config_floppy_drives; i++)
    {
        Emu_FloppyInfo info;
        if (!emu_floppy_get_info(i, &info) || !info.dirty)
            continue;

        unsaved = true;
        ImGui::PushID(i);
        ImGui::Text("Floppy %d: %s", i + 1, info.path[0] ? get_filename(info.path) : "Saved-state image");
        ImGui::SameLine();
        if (ImGui::Button("Save As..."))
            gui_file_dialog_save_floppy(i);
        ImGui::PopID();
    }

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        Emu_HardDiskInfo info;
        if (emu_hard_disk_get_info(i, &info) && info.unflushed)
        {
            unsaved = true;
            ImGui::Text("Hard disk ID %d: %s", i, get_filename(info.path));
        }
    }

    Emu_MemoryCardInfo card;
    if (emu_memory_card_get_info(&card) && card.dirty)
    {
        unsaved = true;
        ImGui::Text("IC memory card: %s", get_filename(card.path));
    }

    if (unsaved)
        ImGui::Text("These changes could not be saved. Retry or quit without them.");
    else
        ImGui::Text("All changes have been saved.");

    ImGui::Separator();
    ImGui::BeginDisabled(gui_file_dialog_is_active());

    if (ImGui::Button(unsaved ? "Retry" : "Quit", ImVec2(100, 0)))
    {
        if (application_try_quit())
            gui_close_popup();
        else
            gui_set_error_message("Unable to save all changes. Check free space and file permissions.");
    }

    if (unsaved)
    {
        ImGui::SameLine();
        if (ImGui::Button("Quit Without Saving", ImVec2(160, 0)))
        {
            gui_close_popup();
            application_quit_without_saving();
        }
    }

    ImGui::SameLine();

    if (ImGui::Button("Cancel", ImVec2(100, 0)))
    {
        gui_close_popup();
        application_cancel_quit();
    }

    ImGui::EndDisabled();
    show_error_window();
    ImGui::EndPopup();
}

float gui_get_combo_width(float text_width)
{
    return text_width + (ImGui::GetStyle().FramePadding.x * 2.0f) + ImGui::GetFrameHeight();
}

bool gui_has_open_window(void)
{
    ImGuiContext* context = ImGui::GetCurrentContext();

    for (int i = 0; i < context->Windows.Size; i++)
    {
        ImGuiWindow* window = context->Windows[i];

        if (window->Active && (window->Flags & ImGuiWindowFlags_NoTitleBar) == 0)
            return true;
    }

    return false;
}

void gui_set_style(void)
{
    set_style();
}

static void notify_firmware(void)
{
    GeartownsCore* core = emu_get_core();
    GT_Machine_Model model = core->GetPendingMachineConfig().model;
    Firmware* firmware = core->GetFirmware();
    std::string unknown;
    char status[256];

    for (int i = 0; i < GT_FIRMWARE_COUNT; i++)
    {
        GT_Firmware_Type type = (GT_Firmware_Type)i;
        const GT_Firmware_Info& info = firmware->GetInfo(type);

        if (!info.loaded || info.recognized)
            continue;

        char entry[64];
        snprintf(entry, sizeof(entry), "%s%s (CRC %08X)", unknown.empty() ? "" : ", ", Firmware::GetFileName(type),
            info.crc);
        unknown += entry;
    }

    if (!unknown.empty())
    {
        snprintf(status, sizeof(status), "Unknown firmware for the %s", k_machine_profiles[model].name);
        gui_notify(gui_NotificationWarning, ICON_MD_MEMORY, status, unknown.c_str());
    }
    else if (firmware->GetSource().type == GT_FIRMWARE_SOURCE_OTHER_SET)
    {
        snprintf(status, sizeof(status), "%s on the %s", k_firmware_sets[firmware->GetSource().set].description,
            k_machine_profiles[model].name);
        gui_notify(gui_NotificationWarning, ICON_MD_MEMORY, "Firmware made for another model", status);
    }
    else
    {
        gui_get_firmware_status(model, status, sizeof(status));
        gui_notify(gui_NotificationSuccess, ICON_MD_MEMORY, "Firmware loaded", status);
    }
}

static void update_window_visibility_padding(void)
{
    static bool initialized = false;
    static ImVec2 previous_work_size(0.0f, 0.0f);

    ImGuiViewport* viewport = ImGui::GetMainViewport();

    if (!viewport || viewport->WorkSize.x <= 0.0f || viewport->WorkSize.y <= 0.0f)
        return;

    ImGuiStyle& style = ImGui::GetStyle();
    bool viewport_shrank = initialized && ((viewport->WorkSize.x < previous_work_size.x) || (viewport->WorkSize.y < previous_work_size.y));

    style.DisplayWindowPadding = viewport_shrank ? ImVec2(100.0f, 70.0f) : ImVec2(19.0f, 19.0f);

    previous_work_size = viewport->WorkSize;
    initialized = true;
}

static void main_window(void)
{

    GT_Runtime_Info runtime;
    emu_get_runtime(runtime);

    ImGuiIO& io = ImGui::GetIO();

    float framebuffer_scale_x = io.DisplayFramebufferScale.x;
    float framebuffer_scale_y = io.DisplayFramebufferScale.y;

    if (framebuffer_scale_x <= 0.0f)
        framebuffer_scale_x = 1.0f;

    if (framebuffer_scale_y <= 0.0f)
        framebuffer_scale_y = 1.0f;

    float logical_w = io.DisplaySize.x;
    float logical_h = io.DisplaySize.y - (application_show_menu ? (float)gui_main_menu_height : 0.0f);
    int w = (int)logical_w;
    int h = (int)logical_h;
    int physical_w = (int)floorf(logical_w * framebuffer_scale_x);
    int physical_h = (int)floorf(logical_h * framebuffer_scale_y);

    int selected_ratio = config_debug.debug ? config_debug.ratio : config_video.ratio;
    float ratio = 0;

    switch (selected_ratio)
    {
        case 1:
            ratio = 4.0f / 3.0f;
            break;
        case 2:
            ratio = 16.0f / 9.0f;
            break;
        case 3:
            ratio = 16.0f / 10.0f;
            break;
        case 4:
            ratio = 6.0f / 5.0f;
            break;
        default:
            ratio = (float)runtime.display_width / (float)runtime.display_height;
    }

    if (!config_debug.debug && config_video.scale == 3)
    {
        ratio = logical_w / logical_h;
    }

    int base_width = runtime.display_width;
    int base_height = runtime.display_height;

    int w_corrected, h_corrected;
    int scale_multiplier = 0;

    if (config_debug.debug)
    {
        scale_multiplier = config_debug.scale;
        w_corrected = selected_ratio == 0 ? base_width : (int)round(base_height * ratio);
        h_corrected = base_height;
    }
    else
    {
        if (selected_ratio == 0)
        {
            w_corrected = base_width;
            h_corrected = base_height;
        }
        else
        {
            w_corrected = (int)round(base_height * ratio);
            h_corrected = base_height;
        }

        switch (config_video.scale)
        {
        case 0:
        {
            int factor_w = physical_w / w_corrected;
            int factor_h = physical_h / h_corrected;
            scale_multiplier = (factor_w < factor_h) ? factor_w : factor_h;
            break;
        }

        case 1:
            scale_multiplier = config_video.scale_manual;
            break;
        case 2:
            scale_multiplier = 1;
            h_corrected = h;
            w_corrected = (int)round(h * ratio);
            break;
        case 3:
            scale_multiplier = 1;
            w_corrected = w;
            h_corrected = h;
            break;
        default:
            scale_multiplier = 1;
            break;
        }

        if (config_video.scale <= 1 && scale_multiplier < 1)
        {
            scale_multiplier = 1;
        }
    }

    float image_w = (float)(w_corrected * scale_multiplier);
    float image_h = (float)(h_corrected * scale_multiplier);

    if (config_debug.debug || config_video.scale <= 1)
    {
        image_w /= framebuffer_scale_x;
        image_h /= framebuffer_scale_y;
    }

    int image_logical_width = (int)ceilf(image_w);
    int image_logical_height = (int)ceilf(image_h);
    int image_physical_width = (int)roundf(image_w * framebuffer_scale_x);
    int image_physical_height = (int)roundf(image_h * framebuffer_scale_y);

    if (image_physical_width < 1)
        image_physical_width = 1;

    if (image_physical_height < 1)
        image_physical_height = 1;

    gui_main_window_width = image_logical_width;
    gui_main_window_height = image_logical_height;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar;
    bool window_visible = false;

    if (config_debug.debug)
    {
        flags |= ImGuiWindowFlags_AlwaysAutoResize;

        ImGui::SetNextWindowPos(ImVec2(779.0f, gui_main_menu_height + 6.0f), ImGuiCond_FirstUseEver);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

        if (output_focus_requested && !output_blocked)
        {
            ImGui::SetNextWindowFocus();
            output_focus_requested = false;
        }

        const char* title = output_captured ? "Output (Keyboard Captured)###debug_output" : "Output###debug_output";
        window_visible = ImGui::Begin(title, &config_debug.show_screen, flags);
        gui_main_window_hovered = ImGui::IsWindowHovered();
        gui_main_window_focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    }
    else
    {
        float window_x = (logical_w - image_w) * 0.5f;
        float window_y = ((logical_h - image_h) * 0.5f) + (application_show_menu ? (float)gui_main_menu_height : 0.0f);

        window_x = roundf(window_x * framebuffer_scale_x) / framebuffer_scale_x;
        window_y = roundf(window_y * framebuffer_scale_y) / framebuffer_scale_y;

        ImGui::SetNextWindowSize(ImVec2(image_w, image_h));
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->Pos + ImVec2(window_x, window_y));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

        flags |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus;

        window_visible = ImGui::Begin(GT_TITLE, 0, flags);
        gui_main_window_hovered = ImGui::IsWindowHovered();
        gui_main_window_focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    }

    gui_main_window_active = ImGui::GetCurrentContext()->ActiveIdPreviousFrame == ImGui::GetCurrentWindow()->MoveId;

    ImGuiViewport* output_viewport = ImGui::GetWindowViewport();
    SDL_WindowID output_window_id = output_viewport ? (SDL_WindowID)(intptr_t)output_viewport->PlatformHandle : 0;

    if (output_window_id != 0)
        gui_main_window_sdl_window_id = output_window_id;
    else if (application_sdl_window)
        gui_main_window_sdl_window_id = SDL_GetWindowID(application_sdl_window);

    OglRendererScreenGeometry screen_geometry;
    screen_geometry.physical_width = image_physical_width;
    screen_geometry.physical_height = image_physical_height;
    screen_geometry.framebuffer_scale = framebuffer_scale_x;
    ogl_renderer_set_screen_geometry(&screen_geometry);

    float tex_h = 1.0f;
    float tex_v = 1.0f;
    ogl_renderer_get_screen_uv(&tex_h, &tex_v);

    ImVec2 image_size(image_w, image_h);
    ImVec2 layout_max = ImGui::GetCursorScreenPos() + image_size;
    ImVec2 image_min = gui_snap_to_physical_pixel(ImGui::GetCursorScreenPos());
    ImVec2 image_max = image_min + image_size;

    if (image_w > 0.0f && image_h > 0.0f)
    {
        ImGui::InvisibleButton("##output_image", image_size, ImGuiButtonFlags_MouseButtonLeft |
            ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);

        if (ImGui::IsItemActive())
            gui_main_window_hovered = true;

        if (ImGui::GetCurrentContext()->ActiveIdPreviousFrame == ImGui::GetItemID())
            gui_main_window_active = true;
    }
    else
        ImGui::Dummy(image_size);

    if (window_visible)
    {
        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        ImVec2 clip_min = draw_list->GetClipRectMin();
        ImVec2 clip_max = draw_list->GetClipRectMax();

        if (!ImGui::IsWindowDocked())
        {
            if (clip_max.x > layout_max.x - 1.0f)
                clip_max.x = fmaxf(clip_max.x, image_max.x);
            if (clip_max.y > layout_max.y - 1.0f)
                clip_max.y = fmaxf(clip_max.y, image_max.y);
        }

        draw_list->PushClipRect(clip_min, clip_max, false);
        draw_list->AddImage((ImTextureID)(intptr_t)ogl_renderer_get_screen_texture(), image_min, image_max, ImVec2(0, 0), ImVec2(tex_h, tex_v));
        if (emu_virtual_keyboard_is_open())
            draw_virtual_keyboard(image_min, image_max);
        draw_list->PopClipRect();

        if (emu_key_mapper_is_open())
            update_key_mapper_pointer(image_min, image_max);

        gui_notifications_render_output(image_min, image_max);
        gui_drive_activity_render_output(image_min, image_max);

        if (config_video.fps)
            gui_show_fps(image_min, image_max);
    }

    ImGui::End();

    ImGui::PopStyleVar();
    ImGui::PopStyleVar();
    ImGui::PopStyleVar();
}

ImVec2 gui_snap_to_physical_pixel(const ImVec2& pos)
{
    ImGuiViewport* viewport = ImGui::GetWindowViewport();
    ImVec2 scale = viewport->FramebufferScale;

    if (scale.x <= 0.0f || scale.y <= 0.0f)
        scale = ImGui::GetIO().DisplayFramebufferScale;

    float x = ceilf(((pos.x - viewport->Pos.x) * scale.x) - 0.5f - 0.01f);
    float y = ceilf(((pos.y - viewport->Pos.y) * scale.y) - 0.5f - 0.01f);

    return ImVec2(viewport->Pos.x + (x / scale.x), viewport->Pos.y + (y / scale.y));
}

static void update_output_focus(bool output_was_focused)
{
    if (!config_debug.debug)
    {
        output_debug = false;
        output_focus_requested = false;
        return;
    }

    bool blocked = gui_in_use || gui_dialog_in_use || gui_file_dialog_is_active() ||
        ImGui::IsPopupOpen((const char*)NULL, ImGuiPopupFlags_AnyPopup);
    bool powered = !emu_is_empty();
    bool game_focus = game_focus_is_on() || game_focus_is_mouse_on();

    if (!output_debug || (powered && !output_powered) || (game_focus && !output_game_focus))
        output_focus_requested = true;

    if (blocked && !output_blocked)
        output_focus_restore = output_was_focused;
    else if (!blocked && output_blocked && output_focus_restore)
        output_focus_requested = true;

    output_debug = true;
    output_blocked = blocked;
    output_powered = powered;
    output_game_focus = game_focus;
}

static void draw_virtual_keyboard(const ImVec2& min, const ImVec2& max)
{
    VirtualKeyboard* keyboard = emu_get_core()->GetVirtualKeyboard();
    static const int opacity[] = { 50, 65, 85, 100 };
    keyboard->SetOpacity(opacity[config_input.virtual_keyboard_opacity]);

    float width = max.x - min.x;
    float height = (max.y - min.y) * VirtualKeyboard::Height / VirtualKeyboard::ScreenHeight;
    if (width <= 0.0f || height <= 0.0f)
        return;

    float top = keyboard->IsTop() ? min.y : max.y - height;
    ImVec2 mouse = ImGui::GetMousePos();
    bool over = gui_main_window_hovered && !gui_in_use && ImGui::IsMousePosValid(&mouse) &&
        mouse.x >= min.x && mouse.x < max.x && mouse.y >= top && mouse.y < top + height;
    int x = over ? (int)((mouse.x - min.x) * VirtualKeyboard::Width / width) : -1;
    int y = over ? (int)((mouse.y - top) * VirtualKeyboard::Height / height) : -1;
    keyboard->SetPointer(x, y, ImGui::IsMouseDown(ImGuiMouseButton_Left), ImGui::IsMouseDown(ImGuiMouseButton_Right), false);
    config_input.virtual_keyboard_position = keyboard->IsTop() ? 1 : 0;

    if (keyboard->IsOpen())
    {
        top = keyboard->IsTop() ? min.y : max.y - height;
        ImTextureID texture = (ImTextureID)(intptr_t)ogl_renderer_get_keyboard_texture();
        ImGui::GetWindowDrawList()->AddImage(texture, ImVec2(min.x, top), ImVec2(max.x, top + height));
    }
}

static void update_key_mapper_pointer(const ImVec2& min, const ImVec2& max)
{
    GT_Runtime_Info runtime;
    emu_get_runtime(runtime);
    ImVec2 mouse = ImGui::GetMousePos();
    float width = max.x - min.x;
    float height = max.y - min.y;

    if ((width <= 0.0f) || (height <= 0.0f) || !ImGui::IsMousePosValid(&mouse))
        return;

    int x = (int)(((mouse.x - min.x) * (float)runtime.screen_width) / width);
    int y = (int)(((mouse.y - min.y) * (float)runtime.screen_height) / height);
    emu_key_mapper_set_pointer(x, y);

    bool over = gui_main_window_hovered && !gui_in_use;
    u8 buttons = 0;

    if (over && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        buttons |= KEY_MAPPER_BUTTON_LEFT;

    if (over && ImGui::IsMouseDown(ImGuiMouseButton_Right))
        buttons |= KEY_MAPPER_BUTTON_RIGHT;

    emu_key_mapper_set_buttons(buttons);
}

static void show_loading_popup(void)
{
    if (!loading_rom_active)
        return;

    if (!emu_is_media_loading())
    {
        gui_finish_loading_rom();
        return;
    }

    gui_dialog_in_use = true;

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    const ImGuiStyle& style = ImGui::GetStyle();
    ImVec4 loading_highlight = style.Colors[ImGuiCol_HeaderHovered];
    ImVec4 loading_background = style.Colors[ImGuiCol_PopupBg];
    ImVec4 loading_border = loading_highlight;
    loading_background.w = 0.95f;
    loading_border.w = 0.80f;

    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(30.0f, 20.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f, 12.0f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, loading_background);
    ImGui::PushStyleColor(ImGuiCol_Border, loading_border);
    ImGui::OpenPopup("##loading");

    if (ImGui::BeginPopupModal("##loading", NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove))
    {
        ImGui::PushFont(gui_roboto_font);

        ImGui::PushStyleColor(ImGuiCol_Text, loading_highlight);
        ImGui::TextUnformatted(ICON_MD_HOURGLASS_EMPTY);
        ImGui::PopStyleColor();

        ImGui::SameLine();
        ImGui::Text("LOADING...");

        ImGui::PopFont();
        ImGui::EndPopup();
    }

    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

static void select_save_slot(int slot)
{
    config_emulator.save_slot = slot;

    char message[32];
    snprintf(message, sizeof(message), "Save slot %d selected", slot + 1);
    gui_notify(gui_NotificationInfo, ICON_MD_SAVE, message, NULL, "slot", gui_NotificationDurationShort);
}

static bool finish_loading_rom(void)
{
    if (!loading_keep_debug)
        gui_debug_reset();

    if (!loading_physical_cdrom)
        gui_load_media_symbols(loading_rom_path, loading_symbol_path);

    if (!loading_keep_debug)
        gui_debug_auto_load_settings();

    bool machine_changed = loading_auto && emu_latch_auto_media();

    if (machine_changed)
    {
        emu_reset();

        if (emu_get_start_paused() && !config_debug.debug)
            emu_pause();
    }

    u32 left_out = emu_get_core()->GetCDROMMedia()->GetFolderLeftOut();

    if (left_out > 0)
    {
        char message[96];
        snprintf(message, sizeof(message), "CD-ROM loaded with %u %s left out", left_out,
            left_out == 1 ? "entry" : "entries");
        gui_notify(gui_NotificationWarning, ICON_MD_ALBUM, message,
            "Some files or folders were unreadable or exceeded the disc limits.");
    }
    else if (emu_get_core()->GetMedia()->IsReady())
    {
        gui_notify(gui_NotificationSuccess, ICON_MD_ALBUM, "CD-ROM loaded", emu_get_core()->GetMedia()->GetFileName());
    }

    return true;
}

static void load_pending_state(void)
{
    if (!pending_state_path.empty())
        gui_action_load_state(pending_state_path.c_str());
    else if (pending_state_slot > 0)
        gui_action_load_state_slot(pending_state_slot);

    pending_state_slot = 0;
    pending_state_path.clear();
}

static void insert_pending_floppies(void)
{
    for (int i = 0; i < config_floppy_drives; i++)
    {
        std::string path = pending_floppies[i];
        pending_floppies[i].clear();

        if (!path.empty())
            gui_floppy_insert(i, path.c_str());
    }
}

static void show_error_window(void)
{
    if (error_window_active)
    {
        error_window_active = false;
        ImGui::OpenPopup("Error");
    }

    gui_center_next_window();

    if (ImGui::BeginPopupModal("Error", NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::Text("%s\n\n", error_message);
        ImGui::Separator();

        if (ImGui::Button("OK"))
        {
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }
}

static void set_style(void)
{
    ImGuiStyle& style = ImGui::GetStyle();

    style.Alpha = 1.0f;
    style.DisabledAlpha = 0.6000000238418579f;
    style.WindowPadding = ImVec2(8.0f, 8.0f);
    style.WindowRounding = 4.0f;
    style.WindowBorderSize = 1.0f;
    style.WindowMinSize = ImVec2(32.0f, 32.0f);
    style.WindowTitleAlign = ImVec2(0.0f, 0.5f);
    style.WindowMenuButtonPosition = ImGuiDir_Left;
    style.ChildRounding = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupRounding = 4.0f;
    style.PopupBorderSize = 1.0f;
    style.FramePadding = ImVec2(4.0f, 3.0f);
    style.FrameRounding = 2.5f;
    style.FrameBorderSize = 0.0f;
    style.ItemSpacing = ImVec2(8.0f, 4.0f);
    style.ItemInnerSpacing = ImVec2(4.0f, 4.0f);
    style.CellPadding = ImVec2(4.0f, 2.0f);
    style.IndentSpacing = 21.0f;
    style.ColumnsMinSpacing = 6.0f;
    style.ScrollbarSize = 11.0f;
    style.ScrollbarRounding = 2.5f;
    style.GrabMinSize = 10.0f;
    style.GrabRounding = 2.0f;
    style.TabRounding = 3.5f;
    style.TabBorderSize = 0.0f;
    style.TabCloseButtonMinWidthUnselected = 0.0f;
    style.ColorButtonPosition = ImGuiDir_Right;
    style.ButtonTextAlign = ImVec2(0.5f, 0.5f);
    style.SelectableTextAlign = ImVec2(0.0f, 0.0f);

    if (config_emulator.theme == config_Theme_Light)
        set_style_light(style);
    else
        set_style_dark(style);
}

static void set_style_light(ImGuiStyle& style)
{
    ImGui::StyleColorsLight();

    const ImVec4 text = gui_color(0x21201C);
    const ImVec4 text_secondary = gui_color(0x63635E);
    const ImVec4 window = gui_color(0xF9F9F8);
    const ImVec4 child = gui_color(0xFDFDFC);
    const ImVec4 popup = gui_color(0xFDFDFC);
    const ImVec4 control = gui_color(0xF1F0EF);
    const ImVec4 neutral_active = gui_color(0xE2E1DE);
    const ImVec4 border_subtle = gui_color(0xDAD9D6);
    const ImVec4 border = gui_color(0xCFCECA);
    const ImVec4 grab = gui_color(0xBCBBB5);
    const ImVec4 grab_hover = gui_color(0x82827C);
    const ImVec4 slider_grab = gui_color(0x8D8D86);
    const ImVec4 accent_soft = gui_color(0xD0F3F7);
    const ImVec4 accent_hover = gui_color(0xCAF1F6);
    const ImVec4 accent_selected = gui_color(0xB5E9F0);
    const ImVec4 accent_edge = gui_color(0x3DB9CF);
    const ImVec4 accent_ink = gui_color(0x0D748E);
    const ImVec4 accent_strong = gui_color(0x0D3C48);
    const ImVec4 accent_bright = gui_color(0x0091F5);

    style.Colors[ImGuiCol_Text] = text;
    style.Colors[ImGuiCol_TextDisabled] = text_secondary;
    style.Colors[ImGuiCol_WindowBg] = window;
    style.Colors[ImGuiCol_ChildBg] = child;
    style.Colors[ImGuiCol_PopupBg] = popup;
    style.Colors[ImGuiCol_Border] = border;
    style.Colors[ImGuiCol_BorderShadow] = gui_color(0x000000, 0.0f);
    style.Colors[ImGuiCol_FrameBg] = control;
    style.Colors[ImGuiCol_FrameBgHovered] = accent_soft;
    style.Colors[ImGuiCol_FrameBgActive] = accent_selected;
    style.Colors[ImGuiCol_TitleBg] = control;
    style.Colors[ImGuiCol_TitleBgActive] = accent_bright;
    style.Colors[ImGuiCol_TitleBgCollapsed] = control;
    style.Colors[ImGuiCol_MenuBarBg] = window;
    style.Colors[ImGuiCol_ScrollbarBg] = window;
    style.Colors[ImGuiCol_ScrollbarGrab] = grab;
    style.Colors[ImGuiCol_ScrollbarGrabHovered] = grab_hover;
    style.Colors[ImGuiCol_ScrollbarGrabActive] = accent_ink;
    style.Colors[ImGuiCol_CheckMark] = accent_ink;
    style.Colors[ImGuiCol_SliderGrab] = slider_grab;
    style.Colors[ImGuiCol_SliderGrabActive] = accent_ink;
    style.Colors[ImGuiCol_Button] = control;
    style.Colors[ImGuiCol_ButtonHovered] = accent_soft;
    style.Colors[ImGuiCol_ButtonActive] = accent_selected;
    style.Colors[ImGuiCol_Header] = control;
    style.Colors[ImGuiCol_HeaderHovered] = accent_soft;
    style.Colors[ImGuiCol_HeaderActive] = accent_selected;
    style.Colors[ImGuiCol_Separator] = border_subtle;
    style.Colors[ImGuiCol_SeparatorHovered] = accent_ink;
    style.Colors[ImGuiCol_SeparatorActive] = accent_ink;
    style.Colors[ImGuiCol_ResizeGrip] = gui_color(0xBCBBB5, 0.55f);
    style.Colors[ImGuiCol_ResizeGripHovered] = gui_color(0x3DB9CF, 0.80f);
    style.Colors[ImGuiCol_ResizeGripActive] = gui_color(0x0D748E, 0.95f);
    style.Colors[ImGuiCol_Tab] = control;
    style.Colors[ImGuiCol_TabHovered] = accent_soft;
    style.Colors[ImGuiCol_TabActive] = accent_selected;
    style.Colors[ImGuiCol_TabUnfocused] = window;
    style.Colors[ImGuiCol_TabUnfocusedActive] = neutral_active;
    style.Colors[ImGuiCol_PlotLines] = accent_ink;
    style.Colors[ImGuiCol_PlotLinesHovered] = accent_strong;
    style.Colors[ImGuiCol_PlotHistogram] = accent_ink;
    style.Colors[ImGuiCol_PlotHistogramHovered] = accent_strong;
    style.Colors[ImGuiCol_TableHeaderBg] = control;
    style.Colors[ImGuiCol_TableBorderStrong] = border;
    style.Colors[ImGuiCol_TableBorderLight] = border_subtle;
    style.Colors[ImGuiCol_TableRowBg] = gui_color(0x000000, 0.0f);
    style.Colors[ImGuiCol_TableRowBgAlt] = gui_color(0x21201C, 0.03f);
    style.Colors[ImGuiCol_TextSelectedBg] = accent_hover;
    style.Colors[ImGuiCol_DragDropTarget] = accent_bright;
    style.Colors[ImGuiCol_NavHighlight] = gui_color(0x0091F5, 0.90f);
    style.Colors[ImGuiCol_NavWindowingHighlight] = gui_color(0x21201C, 0.70f);
    style.Colors[ImGuiCol_NavWindowingDimBg] = gui_color(0x21201C, 0.20f);
    style.Colors[ImGuiCol_ModalWindowDimBg] = gui_color(0x21201C, 0.30f);

    style.Colors[ImGuiCol_DockingPreview] = gui_color(0x0091F5, 0.45f);
    style.Colors[ImGuiCol_DockingEmptyBg] = ImVec4(config_video.background_color_debugger[config_Theme_Light][0],
        config_video.background_color_debugger[config_Theme_Light][1],
        config_video.background_color_debugger[config_Theme_Light][2], 1.0f);
    style.Colors[ImGuiCol_TabSelected] = accent_selected;
    style.Colors[ImGuiCol_TabSelectedOverline] = accent_bright;
    style.Colors[ImGuiCol_TabDimmed] = window;
    style.Colors[ImGuiCol_TabDimmedSelected] = control;
    style.Colors[ImGuiCol_TabDimmedSelectedOverline] = accent_edge;
}

static void set_style_dark(ImGuiStyle& style)
{
    ImGui::StyleColorsDark();

    style.Colors[ImGuiCol_Text] = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.5921568870544434f, 0.5921568870544434f, 0.5921568870544434f, 1.0f);
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.060085229575634f, 0.060085229575634f, 0.06008583307266235f, 1.0f);
    style.Colors[ImGuiCol_ChildBg] = ImVec4(0.05882352963089943f, 0.05882352963089943f, 0.05882352963089943f, 1.0f);
    style.Colors[ImGuiCol_PopupBg] = ImVec4(0.1176470592617989f, 0.1176470592617989f, 0.1176470592617989f, 1.0f);
    style.Colors[ImGuiCol_Border] = ImVec4(0.1802574992179871f, 0.1802556961774826f, 0.1802556961774826f, 1.0f);
    style.Colors[ImGuiCol_BorderShadow] = ImVec4(0.3058823645114899f, 0.3058823645114899f, 0.3058823645114899f, 1.0f);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.1843137294054031f, 0.1843137294054031f, 0.1843137294054031f, 1.0f);
    style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.270386278629303f, 0.2703835666179657f, 0.2703848779201508f, 1.0f);
    style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_TitleBg] = ImVec4(0.1450980454683304f, 0.1450980454683304f, 0.1490196138620377f, 1.0f);
    style.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.1450980454683304f, 0.1450980454683304f, 0.1490196138620377f, 1.0f);
    style.Colors[ImGuiCol_MenuBarBg] = ImVec4(0.1176470592617989f, 0.1176470592617989f, 0.1176470592617989f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.1176470592617989f, 0.1176470592617989f, 0.1176470592617989f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.6266094446182251f, 0.6266031861305237f, 0.6266063451766968f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.9999899864196777f, 0.9999899864196777f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.9999899864196777f, 0.9999899864196777f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_CheckMark] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.0f, 0.7647058823529412f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_Button] = ImVec4(0.184547483921051f, 0.184547483921051f, 0.1845493316650391f, 1.0f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.0f, 0.7647058823529412f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_Header] = ImVec4(0.1843137294054031f, 0.1843137294054031f, 0.1843137294054031f, 1.0f);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.0f, 0.7647058823529412f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_Separator] = ImVec4(0.1803921610116959f, 0.1803921610116959f, 0.1803921610116959f, 1.0f);
    style.Colors[ImGuiCol_SeparatorHovered] = ImVec4(0.1803921610116959f, 0.1803921610116959f, 0.1803921610116959f, 1.0f);
    style.Colors[ImGuiCol_SeparatorActive] = ImVec4(0.1803921610116959f, 0.1803921610116959f, 0.1803921610116959f, 1.0f);
    style.Colors[ImGuiCol_ResizeGrip] = ImVec4(0.2489270567893982f, 0.2489245682954788f, 0.2489245682954788f, 1.0f);
    style.Colors[ImGuiCol_ResizeGripHovered] = ImVec4(1.0f, 0.9999899864196777f, 0.9999899864196777f, 1.0f);
    style.Colors[ImGuiCol_ResizeGripActive] = ImVec4(1.0f, 0.9999899864196777f, 0.9999899864196777f, 1.0f);
    style.Colors[ImGuiCol_Tab] = ImVec4(0.1450980454683304f, 0.1450980454683304f, 0.1490196138620377f, 1.0f);
    style.Colors[ImGuiCol_TabHovered] = ImVec4(0.0f, 0.7647058823529412f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_TabActive] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_TabUnfocused] = ImVec4(0.1450980454683304f, 0.1450980454683304f, 0.1490196138620377f, 1.0f);
    style.Colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_PlotLines] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_PlotLinesHovered] = ImVec4(0.0f, 0.7647058823529412f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_PlotHistogram] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_PlotHistogramHovered] = ImVec4(0.0f, 0.7647058823529412f, 1.0f, 1.0f);
    style.Colors[ImGuiCol_TableHeaderBg] = ImVec4(0.1882352977991104f, 0.1882352977991104f, 0.2000000029802322f, 1.0f);
    style.Colors[ImGuiCol_TableBorderStrong] = ImVec4(0.3098039329051971f, 0.3098039329051971f, 0.3490196168422699f, 1.0f);
    style.Colors[ImGuiCol_TableBorderLight] = ImVec4(0.2274509817361832f, 0.2274509817361832f, 0.2470588237047195f, 1.0f);
    style.Colors[ImGuiCol_TableRowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    style.Colors[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 1.0f, 1.0f, 0.05999999865889549f);
    style.Colors[ImGuiCol_TextSelectedBg] = ImVec4(0.0f, 0.5686274509803922f, 0.9607843137254902f, 1.0f);
    style.Colors[ImGuiCol_DragDropTarget] = ImVec4(0.1450980454683304f, 0.1450980454683304f, 0.1490196138620377f, 1.0f);
    style.Colors[ImGuiCol_NavHighlight] = ImVec4(0.1450980454683304f, 0.1450980454683304f, 0.1490196138620377f, 1.0f);
    style.Colors[ImGuiCol_NavWindowingHighlight] = ImVec4(1.0f, 1.0f, 1.0f, 0.699999988079071f);
    style.Colors[ImGuiCol_NavWindowingDimBg] = ImVec4(0.800000011920929f, 0.800000011920929f, 0.800000011920929f, 0.2000000029802322f);
    style.Colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.1450980454683304f, 0.1450980454683304f, 0.1490196138620377f, 0.7f);

    style.Colors[ImGuiCol_DockingPreview] = style.Colors[ImGuiCol_HeaderActive] * ImVec4(1.0f, 1.0f, 1.0f, 0.7f);
    style.Colors[ImGuiCol_DockingEmptyBg] = ImVec4(config_video.background_color_debugger[config_emulator.theme][0], config_video.background_color_debugger[config_emulator.theme][1], config_video.background_color_debugger[config_emulator.theme][2], 1.00f);
    style.Colors[ImGuiCol_TabHovered] = style.Colors[ImGuiCol_HeaderHovered];
    style.Colors[ImGuiCol_TabSelected] = gui_lerp_color(style.Colors[ImGuiCol_HeaderActive], style.Colors[ImGuiCol_TitleBgActive], 0.60f);
    style.Colors[ImGuiCol_TabSelectedOverline] = style.Colors[ImGuiCol_HeaderActive];
    style.Colors[ImGuiCol_TabDimmed] = gui_lerp_color(style.Colors[ImGuiCol_Tab], style.Colors[ImGuiCol_TitleBg], 0.60f);
    style.Colors[ImGuiCol_TabDimmedSelected] = gui_lerp_color(style.Colors[ImGuiCol_TabSelected], style.Colors[ImGuiCol_TitleBg], 0.40f);
    style.Colors[ImGuiCol_TabDimmedSelectedOverline] = gui_lerp_color(style.Colors[ImGuiCol_TabSelected], style.Colors[ImGuiCol_TitleBg], 0.20f);
}
