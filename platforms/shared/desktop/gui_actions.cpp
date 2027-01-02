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

#define GUI_ACTIONS_IMPORT
#include "gui_actions.h"

#include <string>
#include <time.h>
#include "application.h"
#include "config.h"
#include "display.h"
#include "emu.h"
#include "emu_serial.h"
#include "emu_game.h"
#include "ogl_renderer.h"
#include "events.h"
#include "gui.h"
#include "gui_notifications.h"
#include "input_macro.h"
#include "debug/gui_debug.h"
#include "debug/gui_debug_trace_logger.h"
#include "rewind.h"
#include "utils.h"
#include "video_recorder.h"

static std::string get_auto_file_path(int dir_option, const std::string& custom_path, const char* extension);

void gui_action_load_defaults(void)
{
    if (gui_is_rom_loading() || emu_is_media_loading())
        return;

    if (!gui_debug_trace_logger_stop())
        return;

    emu_stop_vgm_recording();
    emu_stop_video_recording();

    GeartownsCore* core = emu_get_core();
    gui_debug_auto_save_settings();
    core->EjectMedia();
    core->UnloadBios();

    config_load_defaults();
    emu_game_clear_session();
    emu_serial_set_device(config_serial.device.c_str());
    gui_apply_settings();

    emu_resume();
    emu_reset();

    gui_debug_reset();
    gui_debug_trace_logger_init();
    update_savestates_data();
    events_sync_input();
    events_update_keyboard_layout();
    ogl_renderer_unload_shader_preset();
    application_apply_settings();

    config_write();
    gui_notify(gui_NotificationSuccess, ICON_MD_SETTINGS_BACKUP_RESTORE, "Default settings restored");
}

void gui_action_power_on(void)
{
    if (!emu_is_empty() || gui_is_rom_loading() || emu_is_media_loading())
        return;

    emu_resume();

    if (!emu_power_on())
    {
        gui_notify(gui_NotificationError, NULL, "Unable to power on", "Firmware is not loaded");
        return;
    }

    gui_notify(gui_NotificationInfo, ICON_MD_POWER_SETTINGS_NEW, "Powered on", NULL, "power");

    if (emu_get_start_paused() && !config_debug.debug)
        emu_pause();
}

void gui_action_power_off(void)
{
    if (emu_is_empty() || gui_is_rom_loading() || emu_is_media_loading())
        return;

    emu_resume();
    emu_power_off();
    gui_notify(gui_NotificationInfo, ICON_MD_POWER_SETTINGS_NEW, "Powered off", NULL, "power");
}

void gui_action_reset(void)
{
    if (emu_is_empty())
        return;

    gui_notify(gui_NotificationInfo, ICON_MD_REFRESH, "Reset");
    emu_resume();
    emu_reset();

    if (emu_get_start_paused() && !config_debug.debug)
        emu_pause();
}

void gui_action_eject_media(void)
{
    Media* media = emu_get_core()->GetMedia();

    if (!media->IsReady())
        return;

    bool ejected = emu_eject_media();

    if (ejected)
        gui_notify(gui_NotificationInfo, ICON_MD_EJECT, "CD-ROM ejected");
    else
        gui_notify(gui_NotificationError, NULL, "Unable to eject CD-ROM");
}

void gui_action_pause(void)
{
    if (emu_is_empty())
        return;

    if (emu_is_paused())
    {
        emu_resume();
        gui_notify(gui_NotificationInfo, ICON_MD_PLAY_ARROW, "Resumed", NULL, "pause", gui_NotificationDurationShort);
    }
    else
    {
        emu_pause();
        gui_notify(gui_NotificationInfo, ICON_MD_PAUSE, "Paused", NULL, "pause", gui_NotificationDurationShort);
    }
}

void gui_action_ffwd(void)
{
    config_audio.sync = !config_emulator.ffwd;

    if (config_emulator.ffwd)
    {
        if (emu_is_ffwd())
            display_disable_vsync();

        gui_notify(gui_NotificationInfo, ICON_MD_FAST_FORWARD, "Fast forward on", NULL, "ffwd", gui_NotificationDurationShort);
    }
    else
    {
        display_use_vsync_if_enabled();
        emu_audio_reset();
        gui_notify(gui_NotificationInfo, ICON_MD_FAST_FORWARD, "Fast forward off", NULL, "ffwd", gui_NotificationDurationShort);
    }
}

void gui_action_rewind_pressed(void)
{
    if (emu_is_empty() || !config_rewind.enabled)
        return;

    if (rewind_get_snapshot_count() < 1 || rewind_is_active())
        return;

    emu_reset_rewind_timing();
    rewind_set_active(true);
    display_use_vsync_if_enabled();
    gui_notify(gui_NotificationInfo, ICON_MD_FAST_REWIND, "Rewinding", NULL, "rewind", gui_NotificationDurationBlink);
}

void gui_action_rewind_released(void)
{
    if (!rewind_is_active())
        return;

    rewind_set_active(false);
    events_sync_input();
    emu_reset_rewind_timing();

    if (emu_is_ffwd())
        display_disable_vsync();
    else
        display_use_vsync_if_enabled();

    emu_audio_reset();
}

void gui_action_save_screenshot(const char* path)
{
    if (!IsValidPointer(emu_frame_buffer))
        return;

    std::string file_path;

    if (IsValidPointer(path) && path[0] != '\0')
    {
        file_path = path;

        if (!path_has_extension(file_path))
            file_path += ".png";
    }
    else
        file_path = get_auto_file_path(config_emulator.screenshots_dir_option, config_emulator.screenshots_path, ".png");

    if (emu_save_screenshot(file_path.c_str()))
        gui_notify(gui_NotificationSuccess, ICON_MD_PHOTO_CAMERA, "Screenshot saved", file_path.c_str());
    else
        gui_notify(gui_NotificationError, NULL, "Unable to save screenshot", file_path.c_str());
}

bool gui_action_start_video_recording(const char* path)
{
    if (emu_is_empty())
        return false;

    std::string file_path;

    if (IsValidPointer(path) && path[0] != '\0')
        file_path = path;
    else
        file_path = get_auto_file_path(config_emulator.video_recordings_dir_option, config_emulator.video_recordings_path,
            ".avi");

    if (!emu_start_video_recording(file_path.c_str()))
    {
        gui_notify(gui_NotificationError, NULL, "Unable to start video recording", file_path.c_str());
        return false;
    }

    gui_notify(gui_NotificationInfo, ICON_MD_FIBER_MANUAL_RECORD, "Recording video", file_path.c_str(), "video");
    return true;
}

bool gui_action_stop_video_recording(void)
{
    if (!emu_stop_video_recording())
        return false;

    gui_notify(gui_NotificationSuccess, ICON_MD_VIDEOCAM, "Video saved", video_recorder_get_file_path(), "video");
    return true;
}

void gui_action_toggle_video_recording(void)
{
    if (emu_is_video_recording())
        gui_action_stop_video_recording();
    else
        gui_action_start_video_recording(NULL);
}

void gui_action_save_state(const char* path)
{
    if (emu_is_empty())
        return;

    if (IsValidPointer(path) && path[0] != '\0')
    {
        if (emu_save_state_file(path))
            gui_notify(gui_NotificationSuccess, ICON_MD_SAVE, "State saved", path);
        else
            gui_notify(gui_NotificationError, NULL, "Unable to save state", path);

        return;
    }

    int save_slot = config_emulator.save_slot;

    if (config_emulator.rotate_save_slot)
        save_slot = (save_slot + 1) % 5;

    int slot = save_slot + 1;
    char message[64];

    if (emu_save_state_slot(slot))
    {
        config_emulator.save_slot = save_slot;
        snprintf(message, sizeof(message), "State saved to slot %d", slot);
        gui_notify(gui_NotificationSuccess, ICON_MD_SAVE, message);
    }
    else
    {
        snprintf(message, sizeof(message), "Unable to save state to slot %d", slot);
        gui_notify(gui_NotificationError, NULL, message);
    }
}

void gui_action_load_state(const char* path)
{
    if (emu_is_empty())
        return;

    if (IsValidPointer(path) && path[0] != '\0')
    {
        if (emu_load_state_file(path))
            gui_notify(gui_NotificationSuccess, ICON_MD_RESTORE, "State loaded", path);
        else
            gui_notify(gui_NotificationError, NULL, "Unable to load state", path);

        return;
    }

    gui_action_load_state_slot(config_emulator.save_slot + 1);
}

void gui_action_load_state_slot(int slot)
{
    if (emu_is_empty())
        return;

    char message[64];

    if (emu_load_state_slot(slot))
    {
        snprintf(message, sizeof(message), "State loaded from slot %d", slot);
        gui_notify(gui_NotificationSuccess, ICON_MD_RESTORE, message);
    }
    else
    {
        snprintf(message, sizeof(message), "Unable to load state from slot %d", slot);
        gui_notify(gui_NotificationError, NULL, message);
    }
}

void gui_action_paste_keystrokes(void)
{
    if (emu_is_empty() || input_macro_get_owner() != Input_Macro_Owner_None)
        return;

    char* text = SDL_GetClipboardText();
    int characters = IsValidPointer(text) ? input_macro_count_characters(text) : 0;
    char message[64];

    if (characters == 0)
        gui_notify(gui_NotificationWarning, ICON_MD_CONTENT_PASTE, "The clipboard has no text");
    else if (characters > k_input_macro_max_paste)
    {
        snprintf(message, sizeof(message), "%d characters, the limit is %d", characters, k_input_macro_max_paste);
        gui_notify(gui_NotificationError, NULL, "Clipboard text too long to paste", message);
    }
    else
    {
        int skipped = 0;
        input_macro_find_untypeable(text, &skipped);
        int typed = input_macro_type_text(text, k_input_macro_frames_per_key, Input_Macro_Owner_GUI);

        if (typed == 0)
            gui_notify(gui_NotificationWarning, ICON_MD_CONTENT_PASTE, "Nothing to paste",
                "The FM Towns keyboard can't type the clipboard text");
        else
        {
            if (skipped > 0)
                snprintf(message, sizeof(message), "Pasting %d characters, %d skipped", typed, skipped);
            else
                snprintf(message, sizeof(message), "Pasting %d characters", typed);

            gui_notify(skipped > 0 ? gui_NotificationWarning : gui_NotificationInfo, ICON_MD_CONTENT_PASTE, message,
                skipped > 0 ? "The FM Towns keyboard can't type the skipped ones" : NULL, "paste");
        }
    }

    SDL_free(text);
}

void gui_action_stop_pasting(void)
{
    if (input_macro_get_owner() != Input_Macro_Owner_GUI)
        return;

    input_macro_stop();
    gui_notify(gui_NotificationInfo, ICON_MD_CONTENT_PASTE, "Pasting stopped", NULL, "paste");
}

void gui_action_toggle_key_mapping(void)
{
    if (emu_is_empty())
        return;

    emu_key_mapping_toggle();
    gui_notify(gui_NotificationInfo, ICON_MD_KEYBOARD, emu_key_mapping_is_enabled() ? "Key mapping on" :
        "Key mapping off", NULL, "key_mapping", gui_NotificationDurationShort);
}

static std::string get_auto_file_path(int dir_option, const std::string& custom_path, const char* extension)
{
    char date_time[32];
    get_file_date_time_string(time(NULL), date_time, sizeof(date_time));

    const char* base_path = config_root_path;
    const char* media_name = "Geartowns";

    if (!emu_is_empty())
    {
        media_name = emu_get_core()->GetMedia()->GetFileName();

        if (dir_option == Directory_Location_ROM &&
            emu_get_core()->GetMedia()->GetFileDirectory()[0] != '\0')
        {
            base_path = emu_get_core()->GetMedia()->GetFileDirectory();
        }
        else if (dir_option == Directory_Location_Custom)
        {
            base_path = custom_path.c_str();
        }
    }

    std::string file_path = base_path;
    append_path_component(file_path, media_name);
    file_path += " - ";
    file_path += date_time;
    file_path += extension;
    return file_path;
}
