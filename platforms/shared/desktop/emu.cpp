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

#define EMU_IMPORT
#include "emu.h"

#include <SDL3/SDL.h>
#include <atomic>
#include <fstream>
#include <iterator>
#include <math.h>
#include <new>
#include <string.h>
#include <string>
#include <thread>
#include <vector>
#include "config.h"
#include "debug/gui_debug_trace_logger.h"
#include "emu_floppy.h"
#include "emu_game.h"
#include "emu_hard_disk.h"
#include "emu_memory_card.h"
#include "emu_midi.h"
#include "emu_serial.h"
#include "emu_synth.h"
#include "events.h"
#include "gui_notifications.h"
#include "input_macro.h"
#include "mcp/mcp_manager.h"
#include "rewind.h"
#include "runahead.h"
#include "sound_queue.h"
#include "utils.h"
#include "video_recorder.h"
#include "ogl_renderer.h"
#include "video/hires_crtc.h"
#include "video/sprite.h"
#include "video/video.h"
#include "drive/hard_disk_image.h"
#include "media/media_file.h"
#if defined(GT_ENABLE_PHYSICAL_CDROM)
#include "cdrom/cdrom_drive.h"
#endif

#define STB_IMAGE_WRITE_IMPLEMENTATION
#if defined(_WIN32)
#define STBIW_WINDOWS_UTF8
#endif
#include "stb_image_write.h"

enum Loading_State
{
    Loading_State_None = 0,
    Loading_State_Loading,
    Loading_State_Finished
};

struct Loading_Request
{
    CdRomMedia cdrom;
    Media media{ &cdrom };
    char path[GT_MAX_PATH];
    bool physical;
};

static GeartownsCore* geartowns = NULL;
static s16* audio_buffer = NULL;
static u8* rgba_frame_buffer = NULL;
static bool audio_enabled = true;
static McpManager* mcp_manager = NULL;
static Uint64 rewind_last_counter = 0;
static bool video_recording_output = false;
static bool emu_debug_step_start = false;
static bool ffwd_loads = false;
static bool load_ffwd = false;

static bool debug_start_override = false;
static bool debug_start_override_paused = false;

static std::atomic<int> loading_state(Loading_State_None);
static std::thread loading_thread;
static Loading_Request* loading_request = NULL;
static std::string loading_error;
static std::vector<std::string> cdrom_playlist;
static int cdrom_playlist_index = -1;
static std::string cdrom_playlist_file;
static int cmos_model = -1;
static GT_Boot_Device boot_device_override = GT_BOOT_DEVICE_AUTO;
static bool boot_device_overridden = false;
static bool boot_device_check = false;
static std::string key_map_path;
static std::string global_key_map_path;

static void start_media_loading(const char* path, bool physical);
static void load_media_thread_func(Loading_Request* request);
static void reset_mcp_audio(void);
static void reset_buffers(void);
static void set_debug_start_state(void);
static void leave_breakpoint(void);
static void reset_run_state(void);
static void on_machine_changed(void);
static const char* get_configurated_dir(int option, const char* path);
static void update_hard_disk_marks(void);
static void get_video_recording_size(const GT_Runtime_Info& runtime, int* width, int* height);
static void reset_rewind_timing(void);
static double get_rewind_pop_seconds(void);
static bool unload_media(void);
static bool get_floppy_state_path(int index, char* path, size_t path_size);
static void restore_state_frame(const char* path, int index);
static void after_state_loaded(const char* path, int index);
static bool get_cmos_path(int model, char* path, size_t path_size);
static void load_cmos(int model);
static void save_cmos(void);
static void sync_cmos(void);
static void notify_machine(void);
static void check_boot_device(void);
static void update_key_map(void);
static std::string get_key_map_path(std::string* title);
static std::string get_global_key_map_path(void);
static void save_key_map(void);
static Emu_Pad_Source pad_sources[GT_MAX_GAMEPADS];
static bool init_debug(void);
static void destroy_debug(void);
static void debug_decode(int buffer, const Emu_Debug_Buffer_Request* request, u8* output, int stride, Emu_Debug_Buffer_Info& info);
static u32 debug_rgba(u32 red, u32 green, u32 blue);
static u32 debug_direct_color(u16 value);
static void debug_draw_checkerboard(u32* pixels, int width, int height, int stride);
static u32 debug_single_to_canonical(u32 offset);
static int debug_layer_format(const Video::Video_State* state, int layer);
static u64 debug_video_key(void);
static void debug_palette(const Video::Video_State* state, int palette, u32* colors);
static void debug_hires_buffer_info(int page, Emu_Debug_Buffer_Info& info);
#if defined(GT_ENABLE_PHYSICAL_CDROM)
static void stop_physical_cdrom_after_error(void);
#endif

bool emu_init(bool host_audio)
{
    size_t frame_buffer_size = (size_t)GT_MAX_FRAME_BUFFER_WIDTH * GT_MAX_FRAME_BUFFER_HEIGHT * 4;
    emu_frame_buffer = new (std::nothrow) u8[frame_buffer_size];
    audio_buffer = new (std::nothrow) s16[GT_AUDIO_BUFFER_SIZE];

    if (!IsValidPointer(emu_frame_buffer) || !IsValidPointer(audio_buffer))
    {
        Error("Unable to allocate emulator buffers");
        SafeDeleteArray(emu_frame_buffer);
        SafeDeleteArray(audio_buffer);
        return false;
    }

    reset_buffers();

    if (!init_debug())
    {
        Error("Unable to allocate debugger buffers");
        SafeDeleteArray(emu_frame_buffer);
        SafeDeleteArray(audio_buffer);
        return false;
    }

    geartowns = new (std::nothrow) GeartownsCore();

    if (!IsValidPointer(geartowns))
    {
        Error("Unable to allocate Geartowns core");
        destroy_debug();
        SafeDeleteArray(emu_frame_buffer);
        SafeDeleteArray(audio_buffer);
        return false;
    }

    geartowns->Init();
    geartowns->GetMedia()->SetTempPath(config_temp_path);
    update_hard_disk_marks();
    emu_floppy_init();

    emu_host_audio_enabled = host_audio;
    emu_serial_init();

    if (emu_host_audio_enabled)
    {
        sound_queue_init();
        emu_midi_init();
    }

    emu_synth_init();

    for (int i = 0; i < 5; i++)
        InitPointer(emu_savestates_screenshots[i].data);

    emu_savestates_generation = 0;
    emu_debug_command = Debug_Command_None;
    emu_debug_pc_changed = false;
    emu_debug_step_frames_pending = 0;
    emu_debug_disable_breakpoints = false;
    emu_debug_breakpoint_stops = 0;
    rewind_init();
    runahead_init();

    mcp_manager = new (std::nothrow) McpManager();

    if (!IsValidPointer(mcp_manager))
    {
        runahead_destroy();
        rewind_destroy();
        emu_serial_destroy();
        emu_midi_destroy();
        sound_queue_destroy();
        SafeDelete(geartowns);
        destroy_debug();
        SafeDeleteArray(audio_buffer);
        SafeDeleteArray(emu_frame_buffer);
        return false;
    }

    mcp_manager->Init(geartowns);

    emu_frame_counter = 0;
    emu_video_frame_counter = 0;
    emu_audio_sync = true;
    emu_audio_rate_control = false;
    emu_audio_ratio = 1.0f;
    audio_enabled = true;
    return true;
}

void emu_destroy(bool discard_changes)
{
    if (loading_thread.joinable())
        loading_thread.join();

    SafeDelete(loading_request);
    loading_state.store(Loading_State_None);
    emu_stop_vgm_recording();
    emu_stop_video_recording();

    if (IsValidPointer(geartowns))
    {
        geartowns->GetVirtualKeyboard()->Close();
        geartowns->GetKeyMapper()->Close();
        save_key_map();
    }

    save_cmos();

    if (discard_changes)
    {
        for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
        {
            HardDiskImage* image = geartowns->GetHardDisk(i);
            if (image->GetUnflushedBlocks() != 0)
                image->Discard();
        }
    }
    else
    {
        if (!emu_floppy_flush())
            Error("Unable to save one or more floppy disks on exit");

        if (!emu_hard_disk_flush())
            Error("Unable to save one or more hard disks on exit");

        if (!emu_memory_card_flush())
            Error("Unable to save the IC memory card on exit");
    }

    runahead_destroy();
    rewind_destroy();
    SafeDelete(mcp_manager);
    emu_serial_destroy();
    emu_midi_destroy();
    sound_queue_destroy();
    SafeDelete(geartowns);
    SafeDeleteArray(audio_buffer);
    SafeDeleteArray(emu_frame_buffer);
    SafeDeleteArray(rgba_frame_buffer);
    destroy_debug();

    for (int i = 0; i < 5; i++)
        SafeDeleteArray(emu_savestates_screenshots[i].data);
}

void emu_update(void)
{
    if (loading_state.load() != Loading_State_None)
        return;

    check_boot_device();
    emu_mcp_pump_commands();
    if (loading_state.load() != Loading_State_None)
        return;

    input_macro_update(Input_Macro_Owner_GUI);
    emu_serial_update();

#if defined(GT_ENABLE_PHYSICAL_CDROM)
    if (geartowns->GetMedia()->HasPhysicalCdRomError())
    {
        stop_physical_cdrom_after_error();
        return;
    }
#endif

    emu_game_update();

    if (emu_is_empty())
    {
        geartowns->GetVirtualKeyboard()->Close();
        geartowns->GetKeyMapper()->Close();
        update_key_map();
        emu_midi_idle();
        return;
    }

    update_key_map();
    events_update_gamepad_keys(!geartowns->IsPaused() && !rewind_is_active() && !emu_is_debug_idle());

    if (geartowns->GetKeyMapper()->IsOpen())
    {
        int mapper_samples = 0;
        geartowns->RunToFrame(emu_frame_buffer, audio_buffer, &mapper_samples);
        emu_frame_stale = false;
        memset(audio_buffer, 0, GT_AUDIO_QUEUE_SIZE * sizeof(s16));
        sound_queue_write(audio_buffer, GT_AUDIO_QUEUE_SIZE, false);
        emu_midi_idle();
        return;
    }

    geartowns->GetAudio()->EnableChannelScopes(config_debug.debug && (config_debug.show_ym3438 || config_debug.show_rf5c68));

    int sample_count = 0;
    bool frame_executed = false;
    bool frame_completed = false;

    if (rewind_is_active())
    {
        emu_midi_rewind();
        double seconds = get_rewind_pop_seconds();

        if ((seconds > 0.0) && rewind_pop(seconds))
            emu_video_frame_counter++;

        int silence_count = GT_AUDIO_QUEUE_SIZE;
        memset(audio_buffer, 0, silence_count * sizeof(s16));
        sound_queue_write(audio_buffer, silence_count, false);

        if (config_debug.debug)
            emu_debug_update();

        return;
    }

    reset_rewind_timing();

    if (config_debug.debug)
    {
        bool stopped = false;
        bool breakpoint_hit = false;
        bool frames_stepped = false;

        runahead_stop();

        if (emu_debug_command != Debug_Command_None && !geartowns->IsPaused())
        {
            GeartownsCore::GT_Debug_Run debug_run;

            debug_run.step_debugger = emu_debug_command == Debug_Command_Step;
            debug_run.step_over = emu_debug_command == Debug_Command_StepOver;
            debug_run.step_start = emu_debug_step_start;
            debug_run.stop_on_breakpoint = !emu_debug_disable_breakpoints;
            debug_run.stop_on_run_to_breakpoint = true;
            debug_run.skip_interrupts_on_step = config_debug.step_skip_interrupts &&
                emu_debug_command == Debug_Command_Step;
            debug_run.stopped = false;
            debug_run.breakpoint_hit = false;

            emu_midi_begin_frame();
            rewind_commit_seek();
            emu_serial_begin_frame();

            GT_Run_Result result = geartowns->RunToFrame(emu_frame_buffer, audio_buffer, &sample_count, &debug_run);
            frame_executed = result != GT_RUN_NOT_READY;
            frame_completed = result == GT_RUN_FRAME_READY && !debug_run.stopped;
            stopped = debug_run.stopped;
            breakpoint_hit = debug_run.breakpoint_hit;

            if (result == GT_RUN_FRAME_READY)
                emu_debug_step_start = false;
        }

        // Frame steps run whole frames with breakpoints active; a breakpoint ends the remaining frames
        if (stopped)
            emu_debug_step_frames_pending = 0;
        else if (emu_debug_command == Debug_Command_StepFrame && frame_completed)
        {
            emu_debug_step_frames_pending--;
            frames_stepped = emu_debug_step_frames_pending <= 0;
        }

        if (stopped && breakpoint_hit)
            emu_debug_breakpoint_stops++;

        // Steps keep running frames until the core reports where they stop
        if (stopped || frames_stepped)
        {
            emu_debug_command = Debug_Command_None;
            emu_debug_step_frames_pending = 0;
            emu_debug_pc_changed = true;

            if (config_debug.dis_look_ahead_count > 0)
                geartowns->GetI386()->DisassembleAhead(config_debug.dis_look_ahead_count);
        }
    }
    else if (!geartowns->IsPaused())
    {
        emu_midi_begin_frame();
        rewind_commit_seek();
        emu_serial_begin_frame();

        GT_Run_Result result = GT_RUN_NOT_READY;
        int runahead = geartowns->GetFirmware()->IsReady() ? runahead_get_frames() : 0;

        if (runahead > 0)
        {
            runahead_run(runahead, emu_frame_buffer, audio_buffer, &sample_count);
            result = GT_RUN_FRAME_READY;
        }
        else
        {
            runahead_stop();
            result = geartowns->RunToFrame(emu_frame_buffer, audio_buffer, &sample_count);
            emu_update_load_ffwd(result);
        }

        frame_executed = result != GT_RUN_NOT_READY;
        frame_completed = result == GT_RUN_FRAME_READY;
    }

    if (frame_executed)
    {
        emu_serial_end_frame();

        if (frame_completed)
        {
            emu_frame_counter++;
            emu_video_frame_counter++;
            emu_frame_stale = false;
            emu_floppy_update();
            emu_hard_disk_update();
            emu_memory_card_update();
        }

        rewind_push(frame_completed);

        if (emu_mcp_is_running())
            mcp_manager->GetAudio().Push(audio_buffer, sample_count, emu_frame_counter, frame_completed);

        if (video_recorder_is_recording())
        {
            video_recorder_add_audio(audio_buffer, sample_count);

            if (frame_completed)
            {
                if (video_recording_output)
                    emu_video_recording_frame_pending = true;
                else
                {
                    GT_Runtime_Info runtime;
                    emu_get_runtime(runtime);
                    const u8* rgba = emu_get_rgba_frame(runtime.screen_width, runtime.screen_height);

                    if (IsValidPointer(rgba))
                        video_recorder_add_video(rgba, runtime.screen_width, runtime.screen_height, 4);
                }
            }
        }
    }

    if (sample_count > 0 && !geartowns->IsPaused())
        sound_queue_write(audio_buffer, sample_count, emu_audio_sync, emu_audio_rate_control, emu_audio_ratio, !emu_audio_sync);
    else if (geartowns->IsPaused())
    {
        int silence_count = GT_AUDIO_QUEUE_SIZE;
        memset(audio_buffer, 0, silence_count * sizeof(s16));
        sound_queue_write(audio_buffer, silence_count, false);
    }

    if (frame_executed)
        emu_midi_end_frame(sample_count);
    else
        emu_midi_idle();

    if (config_debug.debug)
        emu_debug_update();

    if (!geartowns->IsPoweredOn())
    {
        emu_memory_card_flush();
        reset_run_state();
        update_savestates_data();
        gui_notify(gui_NotificationInfo, ICON_MD_POWER_SETTINGS_NEW, "Powered off by software", NULL, "power");
    }
}

void emu_load_media_async(const char* file_path)
{
    start_media_loading(file_path, false);
}

void emu_load_physical_cdrom_async(const char* device_id)
{
#if defined(GT_ENABLE_PHYSICAL_CDROM)
    start_media_loading(device_id, true);
#else
    UNUSED(device_id);
#endif
}

static void start_media_loading(const char* path, bool physical)
{
    if (!IsValidPointer(path) || !path[0] || loading_state.load() != Loading_State_None)
        return;

    gui_debug_trace_logger_reset("media_change");
    Media* media = geartowns->GetMedia();
    loading_error.clear();
    loading_request = new Loading_Request();
    strncpy_fit(loading_request->path, path, sizeof(loading_request->path));
    loading_request->physical = physical;
    loading_request->media.SetTempPath(media->GetTempPath());
    loading_request->media.PreloadCdRom(media->IsPreloadCdRomEnabled());

    if (media->IsReady())
        geartowns->EjectMedia();

    loading_state.store(Loading_State_Loading);
    loading_thread = std::thread(load_media_thread_func, loading_request);
}

bool emu_is_media_loading(void)
{
    return loading_state.load() == Loading_State_Loading;
}

const char* emu_get_media_load_error(void)
{
    return loading_error.c_str();
}

bool emu_finish_media_loading(void)
{
    if (loading_state.load() != Loading_State_Finished)
        return false;

    loading_thread.join();
    bool loaded = loading_request->media.IsReady();
    if (loaded)
    {
        geartowns->GetMedia()->Swap(loading_request->media);
        geartowns->GetCDROM()->NotifyMediaChanged();
        reset_mcp_audio();
    }
    else
        loading_error = loading_request->media.IsChdParentMissing() ? "Parent CHD not found in the same folder" :
            loading_request->cdrom.GetFolderError();

    SafeDelete(loading_request);
    loading_state.store(Loading_State_None);
    emu_audio_reset();
    update_savestates_data();
    rewind_reset();
    return loaded;
}

void emu_set_gamepad_state(GT_Controllers controller, const GT_GamePad_State& state)
{
    if (!IsValidPointer(geartowns))
        return;

    geartowns->GetInput()->SetGamePadState((int)controller, state);
}

bool emu_key_pressed(GT_Keys key)
{
    return IsValidPointer(geartowns) && geartowns->KeyPressed(key);
}

void emu_key_released(GT_Keys key)
{
    if (IsValidPointer(geartowns))
        geartowns->KeyReleased(key);
}

void emu_host_key_pressed(int usage)
{
    if (IsValidPointer(geartowns))
        geartowns->HostKeyPressed((u16)usage);
}

void emu_host_key_released(int usage)
{
    if (IsValidPointer(geartowns))
        geartowns->HostKeyReleased((u16)usage);
}

void emu_release_all_host_keys(void)
{
    if (IsValidPointer(geartowns))
        geartowns->ReleaseAllHostKeys();
}

void emu_host_hotkey_used(void)
{
    if (IsValidPointer(geartowns))
        geartowns->DiscardDeferredHostKeys();
}

bool emu_has_pointer(void)
{
    if (!IsValidPointer(geartowns) || emu_is_empty())
        return false;

    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        if (emu_get_pad_type((GT_Controllers)i) == GT_CONTROLLER_MOUSE)
            return true;
    }

    return false;
}

bool emu_virtual_keyboard_is_open(void)
{
    return IsValidPointer(geartowns) && geartowns->GetVirtualKeyboard()->IsOpen();
}

void emu_virtual_keyboard_toggle(int pad)
{
    if (emu_is_empty() || emu_key_mapper_is_open())
        return;

    VirtualKeyboard* keyboard = geartowns->GetVirtualKeyboard();
    keyboard->Toggle(pad);

    if (keyboard->IsOpen())
        events_release_mouse();
}

bool emu_key_mapper_is_open(void)
{
    return IsValidPointer(geartowns) && geartowns->GetKeyMapper()->IsOpen();
}

void emu_key_mapper_toggle(void)
{
    if (!IsValidPointer(geartowns))
        return;

    KeyMapper* mapper = geartowns->GetKeyMapper();

    if (mapper->IsOpen())
    {
        mapper->Close();
        save_key_map();
        return;
    }

    if (emu_is_empty())
        return;

    update_key_map();
    geartowns->GetVirtualKeyboard()->Close();
    mapper->SetHotkeyNames(config_hotkeys[config_HotkeyIndex_KeyboardMapper].str,
        config_hotkeys[config_HotkeyIndex_KeyMapping].str);
    mapper->Open();
}

void emu_key_mapper_set_pointer(int x, int y)
{
    if (IsValidPointer(geartowns))
        geartowns->GetKeyMapper()->SetPointer(x, y);
}

void emu_key_mapper_set_buttons(u8 buttons)
{
    if (!IsValidPointer(geartowns))
        return;

    KeyMapper* mapper = geartowns->GetKeyMapper();
    mapper->SetPointerButtons(buttons);

    if (!mapper->IsOpen())
        save_key_map();
}

bool emu_key_mapping_is_enabled(void)
{
    return !IsValidPointer(geartowns) || geartowns->GetKeyMap()->IsEnabled();
}

void emu_key_mapping_toggle(void)
{
    if (IsValidPointer(geartowns))
        geartowns->GetKeyMap()->SetEnabled(!geartowns->GetKeyMap()->IsEnabled());
}

const char* emu_key_map_get_path(void)
{
    return key_map_path.c_str();
}

const char* emu_key_map_get_global_path(void)
{
    return global_key_map_path.c_str();
}

void emu_key_map_save(void)
{
    if (IsValidPointer(geartowns))
        save_key_map();
}

void emu_set_keyboard_layout(int layout)
{
    if (IsValidPointer(geartowns))
        geartowns->GetKeyMap()->SetLayout((GT_Key_Layout)layout);
}

void emu_set_host_chars(const u32* chars, const u16* level_keys, int level_key_count)
{
    if (!IsValidPointer(geartowns))
        return;

    geartowns->GetKeyMap()->SetHostChars(chars);
    geartowns->GetKeyMap()->SetLevelHostKeys(level_keys, level_key_count);
}

void emu_set_mouse_delta(GT_Controllers controller, int x, int y)
{
    if (IsValidPointer(geartowns))
        geartowns->GetInput()->SetMouseDelta((int)controller, x, y);
}

void emu_clear_mouse(GT_Controllers controller)
{
    if (IsValidPointer(geartowns))
        geartowns->GetInput()->ClearMouseInput((int)controller);
}

void emu_pause(void)
{
    if (IsValidPointer(geartowns))
        geartowns->Pause(true);
}

void emu_resume(void)
{
    if (IsValidPointer(geartowns))
        geartowns->Pause(false);
}

bool emu_is_paused(void)
{
    return IsValidPointer(geartowns) && geartowns->IsPaused();
}

bool emu_is_debug_idle(void)
{
    return config_debug.debug && emu_debug_command == Debug_Command_None;
}

bool emu_is_empty(void)
{
    if (loading_state.load() != Loading_State_None)
        return true;

    return !IsValidPointer(geartowns) || !geartowns->IsPoweredOn();
}

// Unlike emu_is_empty a running machine stays powered on while a disc swap loads
bool emu_is_powered_on(void)
{
    return IsValidPointer(geartowns) && geartowns->IsPoweredOn();
}

bool emu_power_on(void)
{
    if (!IsValidPointer(geartowns) || loading_state.load() != Loading_State_None)
        return false;

    gui_debug_trace_logger_reset("power");
    emu_game_restart();
    sync_cmos();
    update_hard_disk_marks();

    if (!geartowns->PowerOn())
        return false;

    boot_device_check = true;
    emu_update_pad_types();
    notify_machine();
    emu_floppy_check_drives();
    reset_run_state();
    set_debug_start_state();
    update_savestates_data();
    return true;
}

void emu_power_off(void)
{
    if (!IsValidPointer(geartowns) || loading_state.load() != Loading_State_None)
        return;

    gui_debug_trace_logger_reset("power");
    geartowns->PowerOff();
    emu_memory_card_flush();
    save_cmos();
    reset_run_state();
    update_savestates_data();
}

void emu_reset(void)
{
    if (!IsValidPointer(geartowns))
        return;

    gui_debug_trace_logger_reset("reset");
    emu_game_restart();
    sync_cmos();
    geartowns->ResetMedia();
    boot_device_check = true;
    emu_update_pad_types();
    notify_machine();
    emu_floppy_check_drives();
    reset_run_state();
    set_debug_start_state();
}

bool emu_cdrom_playlist_load(const char* path, bool* floppies)
{
    emu_cdrom_playlist_clear();

    std::string text;

    if (!MediaFile::ReadFile(path, k_media_file_no_limit, &text, true))
        return false;

    std::vector<Media::PlaylistEntry> entries;

    if (!Media::ParsePlaylist(path, text.c_str(), text.size(), entries))
        return false;

    bool others = false;

    for (size_t i = 0; i < entries.size(); i++)
    {
        const char* entry = entries[i].path.c_str();

        if (entries[i].save_disk)
            continue;

        if (MediaFile::IsDirectory(entry))
            cdrom_playlist.push_back(trim_trailing_separators(entry));
        else if (ends_with_no_case(entry, ".m3u") || emu_floppy_is_image(entry))
            others = true;
        else
            cdrom_playlist.push_back(entries[i].path);
    }

    if (IsValidPointer(floppies))
        *floppies = others;

    if (!cdrom_playlist.empty())
        cdrom_playlist_file = path;

    return !cdrom_playlist.empty();
}

void emu_cdrom_playlist_clear(void)
{
    cdrom_playlist.clear();
    cdrom_playlist_index = -1;
    cdrom_playlist_file.clear();
}

bool emu_cdrom_playlist_select(const char* path)
{
    for (size_t i = 0; i < cdrom_playlist.size(); i++)
    {
        if (cdrom_playlist[i] == path)
        {
            cdrom_playlist_index = (int)i;
            return true;
        }
    }

    return false;
}

int emu_cdrom_playlist_get_count(void)
{
    return (int)cdrom_playlist.size();
}

int emu_cdrom_playlist_get_index(void)
{
    return cdrom_playlist_index;
}

const char* emu_cdrom_playlist_get_file(void)
{
    return cdrom_playlist_file.c_str();
}

const char* emu_cdrom_playlist_get_path(int index)
{
    return (index >= 0) && (index < (int)cdrom_playlist.size()) ? cdrom_playlist[index].c_str() : NULL;
}

const char* emu_cdrom_playlist_get_name(int index)
{
    const char* path = emu_cdrom_playlist_get_path(index);

    if (!IsValidPointer(path))
        return NULL;

    return get_filename(path);
}

bool emu_eject_media(void)
{
    if (loading_state.load() != Loading_State_None)
    {
        Debug("Ignoring media eject request while media is loading");
        return false;
    }

#if defined(GT_ENABLE_PHYSICAL_CDROM)
    if (geartowns->GetMedia()->IsPhysicalCdRom())
    {
        char device_id[256];
        strncpy_fit(device_id, geartowns->GetMedia()->GetPhysicalCdRomDeviceId(), sizeof(device_id));
        unload_media();

        Log("Ejecting physical CD-ROM: %s", device_id);
        bool ejected = CdRomDrive::Eject(device_id);
        Debug("Physical CD-ROM eject finished: %s (%s)", device_id, ejected ? "success" : "failure");
        return ejected;
    }
#endif

    return unload_media();
}

void emu_set_preload_cdrom(bool enabled)
{
    if (IsValidPointer(geartowns))
        geartowns->GetMedia()->PreloadCdRom(enabled);
}

void emu_set_cdrom_speed(int speed)
{
    if (IsValidPointer(geartowns))
        geartowns->GetCDROM()->SetReadSpeed(speed);
}

void emu_set_ffwd_loads(bool enabled)
{
    ffwd_loads = enabled;
    emu_reset_load_ffwd();
}

void emu_reset_load_ffwd(void)
{
    load_ffwd = false;

    if (IsValidPointer(geartowns))
        geartowns->ResetLoadDetection();
}

void emu_update_load_ffwd(GT_Run_Result result)
{
    bool active = emu_is_load_ffwd();
    load_ffwd = ffwd_loads && (result == GT_RUN_FRAME_READY) && geartowns->UpdateLoadDetection();

    if (active && !load_ffwd && !config_emulator.ffwd)
        emu_audio_reset();
}

bool emu_is_load_ffwd(void)
{
    return load_ffwd && !config_debug.debug && !rewind_is_active() && !emu_is_paused() && !emu_serial_is_busy();
}

bool emu_is_ffwd(void)
{
    return (config_emulator.ffwd && !emu_serial_is_busy()) || emu_is_load_ffwd();
}

// The debugger only steps the interpreter while a breakpoint, a trace, the profiler or a step needs it
void emu_set_dynarec(bool enabled)
{
    if (!IsValidPointer(geartowns))
        return;

    geartowns->GetI386()->EnableDynarec(enabled);

    if (enabled && !geartowns->GetI386()->IsDynarecEnabled())
        Log("Dynarec unavailable, the CPU runs in the interpreter");
}

bool emu_is_dynarec_enabled(void)
{
    return IsValidPointer(geartowns) && geartowns->GetI386()->IsDynarecEnabled();
}

void emu_set_native_resolution(bool enabled)
{
    if (IsValidPointer(geartowns))
        geartowns->GetVideo()->EnableNativeResolution(enabled);
}

void emu_set_drive_letter_assignment(bool enabled)
{
    if (IsValidPointer(geartowns))
        geartowns->EnableDriveLetterAssignment(enabled);
}

void emu_set_fast_hard_disk_timing(bool enabled)
{
    if (IsValidPointer(geartowns))
        geartowns->EnableFastHardDiskTiming(enabled);
}

bool emu_parse_boot_device(const char* key, GT_Boot_Device* device)
{
    static const char* const k_keys[GT_BOOT_DEVICE_COUNT] = { "auto", "cdrom", "floppy1", "floppy2", "hard_disk0",
        "hard_disk1", "hard_disk2", "hard_disk3", "hard_disk4", "memory_card" };

    for (int i = 0; i < GT_BOOT_DEVICE_COUNT; i++)
    {
        if (strcmp(key, k_keys[i]) == 0)
        {
            *device = (GT_Boot_Device)i;
            return true;
        }
    }

    return false;
}

const char* emu_get_boot_device_name(GT_Boot_Device device)
{
    static const char* const k_names[GT_BOOT_DEVICE_COUNT] = { "Auto", "CD-ROM", "Floppy 1", "Floppy 2",
        "Hard Disk ID 0", "Hard Disk ID 1", "Hard Disk ID 2", "Hard Disk ID 3", "Hard Disk ID 4", "IC Memory Card" };

    return k_names[device];
}

void emu_override_boot_device(GT_Boot_Device device)
{
    boot_device_override = device;
    boot_device_overridden = true;
}

bool emu_is_boot_device_overridden(GT_Boot_Device* device)
{
    *device = boot_device_override;
    return boot_device_overridden;
}

void emu_apply_boot_device(void)
{
    if (IsValidPointer(geartowns))
        geartowns->SetDefaultBootDevice(boot_device_overridden ? boot_device_override :
            (GT_Boot_Device)config_emulator.default_boot_device);
}

void emu_apply_machine_settings(void)
{
    if (!IsValidPointer(geartowns))
        return;

    GT_Machine_Settings settings;
    settings.model = emu_game_get(Emu_Game_Setting_Model);
    settings.cpu_mhz = emu_game_get(Emu_Game_Setting_CPUSpeed);
    settings.ram_mb = emu_game_get(Emu_Game_Setting_RAM);
    settings.fpu = emu_game_get(Emu_Game_Setting_FPU);
    settings.speed_mode = emu_game_get(Emu_Game_Setting_SpeedMode);
    settings.midi_card = emu_game_get(Emu_Game_Setting_MidiCard);
    settings.prefetch = emu_game_get(Emu_Game_Setting_PrefetchQueue);
    geartowns->SetMachineSettings(settings);
}

bool emu_latch_auto_media(void)
{
    if (!IsValidPointer(geartowns))
        return false;

    bool hard_disks_changed = false;

    if (!emu_game_open(&hard_disks_changed))
        return false;

    emu_update_pad_types();

    if (!geartowns->IsPoweredOn())
        return false;

    if (geartowns->IsMachineConfigPending() || hard_disks_changed)
        return true;

    notify_machine();
    return false;
}

void emu_audio_mute(bool mute)
{
    audio_enabled = !mute;

    if (IsValidPointer(geartowns))
        geartowns->GetAudio()->Mute(mute);

    emu_audio_reset();
}

void emu_audio_set_master_volume(float volume)
{
    if (IsValidPointer(geartowns))
        geartowns->GetAudio()->SetMasterVolume(volume);
}

void emu_audio_set_source_volume(int source, float volume)
{
    if (!IsValidPointer(geartowns))
        return;

    Audio* audio = geartowns->GetAudio();

    switch (source)
    {
        case Audio::AUDIO_SOURCE_FM:
            audio->SetFMVolume(volume);
            break;
        case Audio::AUDIO_SOURCE_PCM:
            audio->SetPCMVolume(volume);
            break;
        case Audio::AUDIO_SOURCE_CDDA:
            audio->SetCDDAVolume(volume);
            break;
        case Audio::AUDIO_SOURCE_BUZZER:
            audio->SetBuzzerVolume(volume);
            break;
        case Audio::AUDIO_SOURCE_PCM16:
            audio->SetPCM16Volume(volume);
            break;
        default:
            break;
    }
}

void emu_audio_set_synth_volume(int engine, float volume)
{
    if (!IsValidPointer(geartowns))
        return;

    if (engine == GT_MIDI_ENGINE_MT32)
        geartowns->GetAudio()->SetMT32Volume(volume);
    else
        geartowns->GetAudio()->SetGMVolume(volume);
}

void emu_audio_set_source_mute(int source, bool mute)
{
    if (IsValidPointer(geartowns))
        geartowns->GetAudio()->SetSourceMute(source, mute);
}

bool emu_audio_is_source_muted(int source)
{
    return IsValidPointer(geartowns) && geartowns->GetAudio()->IsSourceMuted(source);
}

void emu_audio_reset(void)
{
    if (audio_enabled && sound_queue_is_open())
        sound_queue_flush();
    else
        emu_audio_restart();
}

void emu_audio_restart(void)
{
    if (!emu_host_audio_enabled)
        return;

    sound_queue_stop();

    if (audio_enabled)
        sound_queue_start(GT_AUDIO_SAMPLE_RATE, 2, GT_AUDIO_QUEUE_SIZE, config_audio.buffer_count);
}

bool emu_is_audio_enabled(void)
{
    return audio_enabled;
}

bool emu_is_audio_open(void)
{
    return sound_queue_is_open();
}

bool emu_save_state_slot(int index)
{
    if (emu_is_empty())
        return false;

    const char* dir = get_configurated_dir(config_emulator.savestates_dir_option,
        config_emulator.savestates_path.c_str());
    char path[GT_MAX_PATH];
    bool saved = get_floppy_state_path(index, path, sizeof(path)) ? geartowns->SaveState(path, -1, true) :
        geartowns->SaveState(dir, index, true);

    update_savestates_data();
    return saved;
}

bool emu_load_state_slot(int index)
{
    if (emu_is_empty())
        return false;

    const char* dir = get_configurated_dir(config_emulator.savestates_dir_option,
        config_emulator.savestates_path.c_str());
    char path[GT_MAX_PATH];

    if (get_floppy_state_path(index, path, sizeof(path)))
    {
        dir = path;
        index = -1;
    }

    if (!geartowns->LoadState(dir, index))
        return false;

    after_state_loaded(dir, index);
    return true;
}

bool emu_save_state_file(const char* file_path)
{
    if (emu_is_empty())
        return false;

    return geartowns->SaveState(file_path, -1, true);
}

bool emu_load_state_file(const char* file_path)
{
    if (emu_is_empty() || !geartowns->LoadState(file_path))
        return false;

    after_state_loaded(file_path, -1);
    return true;
}

void emu_debug_state_restored(void)
{
    reset_mcp_audio();

    geartowns->GetI386()->ResetDebuggerExecutionState();
    on_machine_changed();
}

void emu_input_state_restored(void)
{
    events_sync_input();
    geartowns->ReleaseAllKeys();
}

void update_savestates_data(void)
{
    emu_savestates_generation++;

    for (int i = 0; i < 5; i++)
    {
        emu_savestates[i].magic = 0;
        emu_savestates[i].rom_name[0] = 0;
        SafeDeleteArray(emu_savestates_screenshots[i].data);
        emu_savestates_screenshots[i].width = 0;
        emu_savestates_screenshots[i].height = 0;
        emu_savestates_screenshots[i].size = 0;
    }

    if (emu_is_empty())
        return;

    for (int i = 0; i < 5; i++)
    {
        const char* dir = get_configurated_dir(config_emulator.savestates_dir_option,
            config_emulator.savestates_path.c_str());
        char path[GT_MAX_PATH];
        int index = i + 1;

        if (get_floppy_state_path(index, path, sizeof(path)))
        {
            dir = path;
            index = -1;
        }

        if (!geartowns->GetSaveStateHeader(index, dir, &emu_savestates[i]))
            continue;

        if (emu_savestates[i].screenshot_size > 0)
        {
            emu_savestates_screenshots[i].data = new (std::nothrow) u8[emu_savestates[i].screenshot_size];

            if (!IsValidPointer(emu_savestates_screenshots[i].data))
                continue;

            emu_savestates_screenshots[i].size = emu_savestates[i].screenshot_size;

            if (!geartowns->GetSaveStateScreenshot(index, dir, &emu_savestates_screenshots[i]))
            {
                SafeDeleteArray(emu_savestates_screenshots[i].data);
                emu_savestates_screenshots[i].size = 0;
            }
        }
    }
}

void emu_get_runtime(GT_Runtime_Info& runtime)
{
    memset(&runtime, 0, sizeof(runtime));

    if (IsValidPointer(geartowns))
        geartowns->GetRuntimeInfo(runtime);
    else
    {
        runtime.screen_width = GT_FRAME_BUFFER_WIDTH;
        runtime.screen_height = GT_FRAME_BUFFER_HEIGHT;
        runtime.display_width = GT_FRAME_BUFFER_WIDTH;
        runtime.display_height = GT_FRAME_BUFFER_HEIGHT;
        runtime.sample_rate = GT_AUDIO_SAMPLE_RATE;
    }
}

double emu_get_frame_rate(void)
{
    if (!IsValidPointer(geartowns))
        return 60.0;

    GT_Runtime_Info runtime;
    emu_get_runtime(runtime);

    return runtime.frame_time > 0.0f ? 1000.0 / runtime.frame_time : 60.0;
}

void emu_get_info(char* info, int buffer_size)
{
    if (!IsValidPointer(info) || buffer_size <= 0)
        return;

    if (emu_is_empty())
    {
        strncpy_fit(info, "No media selected", (size_t)buffer_size);
        return;
    }

    Media* media = geartowns->GetMedia();
    Firmware* firmware = geartowns->GetFirmware();

    if (media->IsCDROM())
    {
        CdRomMedia* cdrom_media = geartowns->GetCDROMMedia();
        GT_CdRomMSF length = cdrom_media->GetCdRomLength();
        snprintf(info, (size_t)buffer_size, "File Name: %s\nPath: %s\nCD-ROM Tracks: %d\nCD-ROM Length: %02d:%02d:%02d\n"
            "CRC: %08X\nFirmware Ready: %s", media->GetFileName(), media->GetFilePath(), cdrom_media->GetTrackCount(),
            length.minutes, length.seconds, length.frames, media->GetCRC(), firmware->IsReady() ? "Yes" : "No");
        return;
    }

    snprintf(info, (size_t)buffer_size, "File Name: %s\nPath: %s\nSize: %d bytes\nCRC: %08X\nFirmware Ready: %s",
        media->GetFileName(), media->GetFilePath(), media->GetSize(), media->GetCRC(),
        firmware->IsReady() ? "Yes" : "No");
}

GeartownsCore* emu_get_core(void)
{
    return geartowns;
}

void emu_debug_step_over(void)
{
    if (!IsValidPointer(geartowns))
        return;

    leave_breakpoint();
    emu_debug_step_frames_pending = 0;
    emu_debug_command = Debug_Command_StepOver;
    emu_debug_step_start = true;
    emu_resume();
}

void emu_debug_step_into(void)
{
    leave_breakpoint();
    emu_debug_step_frames_pending = 0;
    emu_debug_command = Debug_Command_Step;
    emu_debug_step_start = true;
    emu_resume();
}

bool emu_debug_step_out(void)
{
    if (!IsValidPointer(geartowns))
        return false;

    leave_breakpoint();
    emu_debug_step_frames_pending = 0;
    bool call = geartowns->GetI386()->AddStepOutBreakpoint();

    if (call)
        emu_debug_command = Debug_Command_Continue;
    else
    {
        emu_debug_command = Debug_Command_Step;
        emu_debug_step_start = true;
    }

    emu_resume();
    return call;
}

void emu_debug_step_frame(void)
{
    emu_debug_step_frames(1);
}

void emu_debug_step_frames(int frames)
{
    if (frames < 1)
        frames = 1;

    leave_breakpoint();
    emu_debug_step_frames_pending += frames;
    emu_debug_command = Debug_Command_StepFrame;
    emu_resume();
}

void emu_debug_break(void)
{
    emu_resume();
    emu_debug_step_frames_pending = 0;
    emu_debug_step_start = false;

    if (!IsValidPointer(geartowns))
        return;

    geartowns->GetI386()->ClearRunToBreakpoint();

    if (emu_debug_command == Debug_Command_None)
        return;

    emu_debug_command = Debug_Command_None;
    emu_debug_pc_changed = true;

    if (config_debug.dis_look_ahead_count > 0)
        geartowns->GetI386()->DisassembleAhead(config_debug.dis_look_ahead_count);
}

void emu_debug_continue(void)
{
    leave_breakpoint();
    emu_debug_step_frames_pending = 0;
    emu_debug_command = Debug_Command_Continue;
    emu_resume();
}

void emu_debug_enable(void)
{
    if (config_debug.debug)
        return;

    config_debug.debug = true;
    emu_debug_command = Debug_Command_Continue;
    emu_debug_step_frames_pending = 0;

    if (IsValidPointer(geartowns))
    {
        geartowns->GetI386()->ClearRunToBreakpoint();
        geartowns->GetI386()->ClearBreakpointHit();
    }

    if (emu_is_paused())
        emu_debug_break();
}

void emu_debug_cancel_step(void)
{
    emu_debug_step_frames_pending = 0;
    emu_debug_step_start = false;

    if (IsValidPointer(geartowns))
        geartowns->GetI386()->ClearRunToBreakpoint();

    if (emu_debug_command != Debug_Command_Continue)
        emu_debug_command = Debug_Command_None;
}

void emu_debug_override_start(bool paused)
{
    debug_start_override = true;
    debug_start_override_paused = paused;
}

void emu_debug_clear_start_override(void)
{
    debug_start_override = false;
}

bool emu_get_start_paused(void)
{
    return debug_start_override ? debug_start_override_paused : config_emulator.start_paused;
}

static void leave_breakpoint(void)
{
    if (IsValidPointer(geartowns) && config_debug.debug && (emu_debug_command == Debug_Command_None))
        geartowns->GetI386()->SkipBreakpointAtPC();
}

static void set_debug_start_state(void)
{
    bool paused = emu_get_start_paused();

    emu_debug_command = (config_debug.debug && !paused) ? Debug_Command_Continue : Debug_Command_None;
    emu_debug_step_frames_pending = 0;
}

void emu_debug_update(void)
{
    static u64 framebuffer_key = 0;
    static u64 sprites_key = 0;

    if (emu_is_empty())
        return;

    u64 state_key = debug_video_key();

    if (!config_debug.show_framebuffers)
        framebuffer_key = 0;

    if (!config_debug.show_sprites)
        sprites_key = 0;

    if (config_debug.show_framebuffers)
    {
        Emu_Debug_Buffer_Request request;
        request.offset = (u32)config_debug.framebuffer_custom_offset;
        request.format = config_debug.framebuffer_custom_format + 1;
        request.width = config_debug.framebuffer_custom_width;
        request.height = config_debug.framebuffer_custom_height;
        request.palette = config_debug.framebuffer_custom_palette;

        int buffer = config_debug.framebuffer_tab;

        if (buffer == 2)
            buffer = config_debug.framebuffer_sprite_page == 0 ? Emu_Debug_Buffer_SpriteDisplay : Emu_Debug_Buffer_SpriteDraw;
        else if (buffer == 3)
            buffer = Emu_Debug_Buffer_Custom;

        u64 key = state_key;
        u32 view[6] = { (u32)buffer, request.offset, (u32)request.format, (u32)request.width, (u32)request.height,
            (u32)request.palette };

        for (int i = 0; i < 6; i++)
            key = (key ^ view[i]) * 1099511628211ULL;

        if (key != framebuffer_key)
        {
            framebuffer_key = key;
            emu_debug_decode_buffer(buffer, &request, emu_debug_framebuffer, emu_debug_framebuffer_info);
        }
    }

    if (config_debug.show_sprites && state_key != sprites_key)
    {
        sprites_key = state_key;

        for (int i = 0; i < (int)k_sprite_entries; i++)
        {
            int x = (i & 31) * 16;
            int y = (i >> 5) * 16;
            emu_debug_decode_sprite(i, emu_debug_sprite_atlas + (y * EMU_DEBUG_SPRITE_ATLAS_SIZE + x) * 4,
                EMU_DEBUG_SPRITE_ATLAS_SIZE);
        }

        Emu_Debug_Buffer_Info info;
        debug_decode(Emu_Debug_Buffer_SpriteDisplay, NULL, emu_debug_sprite_page, EMU_DEBUG_SPRITE_PAGE_SIZE, info);
    }
}

static u64 debug_video_key(void)
{
    Video::Video_State* state = geartowns->GetVideo()->GetState();
    u64 key = geartowns->GetMemory()->GetDebugSnapshotId() * 1099511628211ULL;

    key = (key ^ geartowns->GetScheduler()->GetClocks()) * 1099511628211ULL;

    for (int i = 0; i < VIDEO_CRTC_REGISTER_COUNT; i++)
        key = (key ^ state->crtc[i]) * 1099511628211ULL;

    if (geartowns->GetVideo()->HasHiresCRTC())
    {
        const HiresCRTC::HiresCRTC_State* hires = geartowns->GetVideo()->GetHiresCRTC()->GetState();

        for (int i = 0; i < HIRES_CRTC_REGISTER_COUNT; i++)
            key = (key ^ hires->registers[i]) * 1099511628211ULL;

        for (int i = 0; i < HIRES_CRTC_PALETTE_COUNT; i++)
        {
            for (int j = 0; j < HIRES_CRTC_PALETTE_SIZE; j++)
                key = (key ^ hires->palette[i][j]) * 1099511628211ULL;
        }
    }

    return key | 1;
}

void emu_debug_get_buffer_info(int buffer, const Emu_Debug_Buffer_Request* request, Emu_Debug_Buffer_Info& info)
{
    memset(&info, 0, sizeof(info));

    if (!IsValidPointer(geartowns))
        return;

    Video* video = geartowns->GetVideo();
    Video::Video_State* state = video->GetState();
    bool two_page = video->IsTwoPage();

    if (buffer == Emu_Debug_Buffer_Layer0 || buffer == Emu_Debug_Buffer_Layer1)
    {
        int layer = buffer;
        u32 unit = two_page ? 4 : 8;
        const u16* crtc = state->crtc;

        info.format = debug_layer_format(state, layer);
        info.single_page = !two_page;
        info.page_base = two_page ? (u32)layer << 18 : 0;
        info.page_size = two_page ? 0x40000 : 0x80000;
        info.stride = (u32)crtc[k_video_crtc_lo0 + layer * 4] * unit;

        if (info.stride == 0)
            info.stride = info.page_size / EMU_DEBUG_FRAMEBUFFER_HEIGHT;

        info.start = (u32)crtc[k_video_crtc_fa0 + layer * 4] * unit;

        if (layer == 0 && state->fmr_display_page)
            info.start += 0x20000;
        else if (layer == 1)
            info.start += video->GetSprite()->GetDisplayOffset();

        info.start &= info.page_size - 1;

        if (info.format == Video::VIDEO_LAYER_OFF)
            return;

        u32 pixels = info.format == Video::VIDEO_LAYER_4BPP ? info.stride * 2 :
            info.format == Video::VIDEO_LAYER_8BPP ? info.stride : info.stride / 2;
        info.width = (int)MIN(pixels, (u32)EMU_DEBUG_FRAMEBUFFER_WIDTH);
        info.height = (int)MIN(info.page_size / info.stride, (u32)EMU_DEBUG_FRAMEBUFFER_HEIGHT);

        u32 zoom = (u32)crtc[k_video_crtc_zoom] >> (layer * 8);
        u32 zoom_x = (zoom & 0x0F) + 1;
        u32 haj = crtc[k_video_crtc_haj0 + layer * 4];
        u32 hds = MAX((u32)crtc[k_video_crtc_hds0 + layer * 2], haj);
        u32 hde = crtc[k_video_crtc_hde0 + layer * 2];
        u32 vds = crtc[k_video_crtc_vds0 + layer * 2];
        u32 vde = crtc[k_video_crtc_vde0 + layer * 2];

        if (hde > hds && vde > vds)
        {
            u32 bits = (u32)emu_debug_format_bits(info.format);
            u32 first = info.start * 8 / bits;
            u32 skip = (hds - haj) / zoom_x;

            // Without CEN the rows turn around within 256 units, as Video::RenderLayerRow fetches them
            if ((crtc[k_video_crtc_cr0] & (0x10 << layer)) == 0)
            {
                u32 block = (unit << 8) * 8 / bits;
                info.window_wrap = (int)block;
                first = (first & ~(block - 1)) + (((first & (block - 1)) + skip) & (block - 1));
            }
            else
                first += skip;

            first %= info.page_size * 8 / bits;
            info.window = true;
            info.window_x = (int)(first % pixels);
            info.window_y = (int)(first / pixels);
            info.window_width = (int)((hde - hds) / zoom_x);
            info.window_height = (int)(((vde - vds) / 2) / (((zoom >> 4) & 0x0F) + 1));
        }

        return;
    }

    if (buffer == Emu_Debug_Buffer_SpriteDisplay || buffer == Emu_Debug_Buffer_SpriteDraw)
    {
        bool draw_half = video->GetSprite()->GetPage();
        u32 half = buffer == Emu_Debug_Buffer_SpriteDraw ? (draw_half ? k_sprite_half_size : 0) :
            video->GetSprite()->GetDisplayOffset();

        info.format = Video::VIDEO_LAYER_16BPP;
        info.page_base = k_sprite_work_base + half;
        info.page_size = k_sprite_half_size;
        info.stride = 512;
        info.width = 256;
        info.height = 256;
        return;
    }

    if (!IsValidPointer(request))
        return;

    info.format = CLAMP(request->format, 1, video->HasHiresCRTC() ? 4 : 3);
    info.page_base = 0;
    info.page_size = video->GetVRAMSize();
    info.start = request->offset & (info.page_size - 1);
    info.width = CLAMP(request->width, 1, EMU_DEBUG_FRAMEBUFFER_WIDTH);
    info.height = CLAMP(request->height, 1, EMU_DEBUG_FRAMEBUFFER_HEIGHT);
    info.stride = info.format == Video::VIDEO_LAYER_4BPP ? (u32)(info.width + 1) / 2 :
        (u32)info.width * (u32)(emu_debug_format_bits(info.format) / 8);
}

// What the viewers show: the compatibility CRTC's view of the layers has no use while the high-res CRTC runs
void emu_debug_get_view_info(int buffer, const Emu_Debug_Buffer_Request* request, Emu_Debug_Buffer_Info& info)
{
    bool layer = buffer == Emu_Debug_Buffer_Layer0 || buffer == Emu_Debug_Buffer_Layer1;

    if (!layer || !IsValidPointer(geartowns) || !geartowns->GetVideo()->IsHiresActive())
    {
        emu_debug_get_buffer_info(buffer, request, info);
        return;
    }

    memset(&info, 0, sizeof(info));
    debug_hires_buffer_info(buffer, info);
}

void emu_debug_decode_buffer(int buffer, const Emu_Debug_Buffer_Request* request, u8* output,
    Emu_Debug_Buffer_Info& info)
{
    debug_decode(buffer, request, output, EMU_DEBUG_FRAMEBUFFER_WIDTH, info);
}

void emu_debug_get_sprite(int index, Emu_Debug_Sprite& sprite)
{
    memset(&sprite, 0, sizeof(sprite));

    if (!IsValidPointer(geartowns) || index < 0 || index >= (int)k_sprite_entries)
        return;

    Video* video = geartowns->GetVideo();
    Sprite::Sprite_State* state = video->GetSprite()->GetState();
    const u8* entry = video->GetSpriteRAM() + index * 8;
    u16 first = (u16)(((state->registers[k_sprite_control1] & 0x03) << 8) | state->registers[k_sprite_control0]);

    sprite.index = index;
    sprite.address = (u32)index * 8;
    sprite.x = read_u16_le(entry);
    sprite.y = read_u16_le(entry + 2);
    sprite.attributes = read_u16_le(entry + 4);
    sprite.color = read_u16_le(entry + 6);
    sprite.offset = (sprite.attributes & k_sprite_attribute_offset) != 0;
    sprite.swap = (sprite.attributes & k_sprite_attribute_swap) != 0;
    sprite.flip_x = (sprite.attributes & k_sprite_attribute_flip_x) != 0;
    sprite.flip_y = (sprite.attributes & k_sprite_attribute_flip_y) != 0;
    sprite.half_x = (sprite.attributes & k_sprite_attribute_half_x) != 0;
    sprite.half_y = (sprite.attributes & k_sprite_attribute_half_y) != 0;
    sprite.table = (sprite.color & k_sprite_color_table) != 0;
    sprite.through = (sprite.color & k_sprite_color_through) != 0;
    sprite.hide = (sprite.color & k_sprite_color_hide) != 0;
    sprite.pattern = (u16)(sprite.attributes & (sprite.table ? 0x03FF : 0x03FC));
    sprite.pattern_address = (u32)sprite.pattern << 7;
    sprite.color_table = (u16)(sprite.color & 0x0FFF);
    sprite.color_table_address = (u32)sprite.color_table << 5;

    u32 x = sprite.x;
    u32 y = sprite.y;

    if (sprite.offset)
    {
        x += ((state->registers[k_sprite_offset_x + 1] & 0x01) << 8) | state->registers[k_sprite_offset_x];
        y += ((state->registers[k_sprite_offset_y + 1] & 0x01) << 8) | state->registers[k_sprite_offset_y];
    }

    sprite.screen_x = (int)(x & 0x1FF);
    sprite.screen_y = (int)(y & 0x1FF);
    sprite.drawn = index >= first;
    sprite.visible = sprite.drawn && !sprite.hide && !((sprite.screen_x >= 256 && sprite.screen_x + 15 < 512) ||
        (sprite.screen_y >= 256 && sprite.screen_y + 15 < 512 + 2));
}

void emu_debug_decode_sprite(int index, u8* output, int stride)
{
    Emu_Debug_Sprite sprite;
    emu_debug_get_sprite(index, sprite);

    if (!IsValidPointer(output) || !IsValidPointer(geartowns))
        return;

    const u8* ram = geartowns->GetVideo()->GetSpriteRAM();
    const u8* pattern = ram + sprite.pattern_address;
    const u8* table = ram + sprite.color_table_address;
    u32* pixels = (u32*)output;
    int flip_x = sprite.flip_x ? 0x0F : 0x00;
    int flip_y = sprite.flip_y ? 0x0F : 0x00;
    int shift_x = sprite.half_x ? 1 : 0;
    int shift_y = sprite.half_y ? 1 : 0;

    for (int y = 0; y < 16; y++)
        memset(pixels + y * stride, 0, 16 * sizeof(u32));

    for (int py = 0; py < 16; py++)
    {
        for (int px = 0; px < 16; px++)
        {
            int x = ((sprite.swap ? py : px) ^ flip_x) >> shift_x;
            int y = ((sprite.swap ? px : py) ^ flip_y) >> shift_y;

            if (sprite.table)
            {
                u8 data = pattern[(py << 3) + (px >> 1)];
                int entry = (px & 0x01) != 0 ? data >> 4 : data & 0x0F;

                if (entry != 0)
                    pixels[y * stride + x] = debug_direct_color(read_u16_le(table + entry * 2));
            }
            else
            {
                u16 value = read_u16_le(pattern + (py << 5) + (px << 1));

                if ((value & 0x8000) == 0)
                    pixels[y * stride + x] = debug_direct_color(value);
            }
        }
    }
}

int emu_get_debug_buffer_png(int buffer, const Emu_Debug_Buffer_Request* request, bool checkerboard,
    unsigned char** out_buffer)
{
    *out_buffer = NULL;
    u8* pixels = new (std::nothrow) u8[EMU_DEBUG_FRAMEBUFFER_WIDTH * EMU_DEBUG_FRAMEBUFFER_HEIGHT * 4];

    if (!IsValidPointer(pixels))
        return 0;

    Emu_Debug_Buffer_Info info;
    emu_debug_decode_buffer(buffer, request, pixels, info);

    if (checkerboard)
        debug_draw_checkerboard((u32*)pixels, info.width, info.height, EMU_DEBUG_FRAMEBUFFER_WIDTH);

    int size = 0;

    if (info.width > 0 && info.height > 0)
        *out_buffer = stbi_write_png_to_mem(pixels, EMU_DEBUG_FRAMEBUFFER_WIDTH * 4, info.width, info.height, 4, &size);

    SafeDeleteArray(pixels);
    return size;
}

int emu_get_sprite_png(int index, int scale, bool checkerboard, unsigned char** out_buffer)
{
    u32 sprite[16 * 16];
    scale = CLAMP(scale, 1, 16);
    int size = 16 * scale;
    u32* pixels = new (std::nothrow) u32[size * size];
    *out_buffer = NULL;

    if (!IsValidPointer(pixels))
        return 0;

    emu_debug_decode_sprite(index, (u8*)sprite, 16);

    if (checkerboard)
        debug_draw_checkerboard(sprite, 16, 16, 16);

    for (int y = 0; y < size; y++)
    {
        for (int x = 0; x < size; x++)
            pixels[y * size + x] = sprite[(y / scale) * 16 + (x / scale)];
    }

    int length = 0;
    *out_buffer = stbi_write_png_to_mem((const unsigned char*)pixels, size * 4, size, size, 4, &length);
    SafeDeleteArray(pixels);
    return length;
}

void emu_set_pad_type(GT_Controllers controller, GT_Controller_Type type)
{
    if (IsValidPointer(geartowns))
        geartowns->GetInput()->SetControllerType((int)controller, type);
}

GT_Controller_Type emu_get_pad_type(GT_Controllers controller)
{
    if (!IsValidPointer(geartowns))
        return GT_CONTROLLER_NONE;

    return geartowns->GetInput()->GetControllerType((int)controller);
}

void emu_update_pad_types(void)
{
    if (!IsValidPointer(geartowns))
        return;

    GT_Controller_Type types[GT_MAX_GAMEPADS];
    bool decided[GT_MAX_GAMEPADS];
    bool mouse = false;

    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        int setting = emu_game_get(Emu_Game_Setting_Port1 + i);
        decided[i] = setting != config_ControllerType_Auto;
        types[i] = decided[i] ? (GT_Controller_Type)setting : GT_CONTROLLER_NONE;
        pad_sources[i] = Emu_Pad_Source_Explicit;
        mouse = mouse || (types[i] == GT_CONTROLLER_MOUSE);
    }

    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        GT_Controller_Type type = GT_CONTROLLER_NONE;

        if (decided[i] || !geartowns->GetDatabaseController(i, type) || (mouse && (type == GT_CONTROLLER_MOUSE)))
            continue;

        types[i] = type;
        decided[i] = true;
        pad_sources[i] = Emu_Pad_Source_Database;
        mouse = mouse || (type == GT_CONTROLLER_MOUSE);
    }

    bool marty = geartowns->GetMachineConfig().model == GT_MACHINE_MARTY;

    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        if (!decided[i])
        {
            bool default_mouse = i == GT_CONTROLLER_2;
            types[i] = (default_mouse && !mouse) ? GT_CONTROLLER_MOUSE : GT_CONTROLLER_ORIGINAL_GAMEPAD;
            pad_sources[i] = (default_mouse && mouse) ? Emu_Pad_Source_Fallback : Emu_Pad_Source_Default;
            mouse = mouse || (types[i] == GT_CONTROLLER_MOUSE);
        }

        if (marty && (pad_sources[i] != Emu_Pad_Source_Explicit) && (types[i] == GT_CONTROLLER_ORIGINAL_GAMEPAD))
            types[i] = GT_CONTROLLER_MARTY_GAMEPAD;

        emu_set_pad_type((GT_Controllers)i, types[i]);
    }
}

Emu_Pad_Source emu_get_pad_source(GT_Controllers controller)
{
    return pad_sources[controller];
}

bool emu_get_pad_mismatch(GT_Controllers controller, GT_Controller_Type* wanted)
{
    GT_Controller_Type type = GT_CONTROLLER_NONE;

    if (!IsValidPointer(geartowns) || !geartowns->GetDatabaseController((int)controller, type))
        return false;

    GT_Controller_Type in_use = emu_get_pad_type(controller);

    if ((in_use == type) || ((type == GT_CONTROLLER_ORIGINAL_GAMEPAD) && (in_use == GT_CONTROLLER_MARTY_GAMEPAD)))
        return false;

    *wanted = type;
    return true;
}

const char* emu_get_pad_type_name(int type)
{
    static const char* const names[] = { "None", "Original Gamepad", "Marty Gamepad", "6 Button Gamepad", "Mouse" };
    return ((type >= GT_CONTROLLER_NONE) && (type <= GT_CONTROLLER_MOUSE)) ? names[type] : "Unknown";
}

bool emu_save_screenshot(const char* file_path)
{
    if (!IsValidPointer(file_path) || file_path[0] == '\0' || !IsValidPointer(emu_frame_buffer))
    {
        return false;
    }

    GT_Runtime_Info runtime;
    emu_get_runtime(runtime);
    const u8* rgba = emu_get_rgba_frame(runtime.screen_width, runtime.screen_height);
    int result = 0;

    if (IsValidPointer(rgba))
        result = stbi_write_png(file_path, runtime.screen_width, runtime.screen_height, 4, rgba, runtime.screen_width * 4);

    if (result != 0)
        Log("Screenshot saved to %s", file_path);
    else
        Error("Unable to save screenshot to %s", file_path);

    return result != 0;
}

int emu_get_screenshot_png(unsigned char** out_buffer)
{
    if (!IsValidPointer(out_buffer) || !IsValidPointer(emu_frame_buffer))
        return 0;

    *out_buffer = NULL;
    GT_Runtime_Info runtime;
    emu_get_runtime(runtime);
    const u8* rgba = emu_get_rgba_frame(runtime.screen_width, runtime.screen_height);

    if (!IsValidPointer(rgba))
        return 0;

    int size = 0;
    *out_buffer = stbi_write_png_to_mem(rgba, runtime.screen_width * 4, runtime.screen_width,
        runtime.screen_height, 4, &size);
    return size;
}

bool emu_start_vgm_recording(const char* file_path)
{
    if (emu_is_empty())
        return false;

    if (geartowns->GetAudio()->IsVgmRecording())
        emu_stop_vgm_recording();

    char game_name[GT_MAX_PATH];
    get_filename_without_extension(geartowns->GetMedia()->GetFileName(), game_name, sizeof(game_name));

    GT_VGM_Metadata metadata;
    metadata.game_name = game_name;
    metadata.system_name = "Fujitsu FM Towns";
    metadata.comment = "Created with " GT_TITLE " " GT_VERSION;

    if (!geartowns->GetAudio()->StartVgmRecording(file_path, GT_SOUND_CLOCK_RATE, metadata))
        return false;

    Log("VGM recording started: %s", file_path);
    return true;
}

void emu_stop_vgm_recording(void)
{
    if (geartowns->GetAudio()->IsVgmRecording())
    {
        geartowns->GetAudio()->StopVgmRecording();
        Log("VGM recording stopped");
    }
}

bool emu_is_vgm_recording(void)
{
    return geartowns->GetAudio()->IsVgmRecording();
}

bool emu_start_video_recording(const char* file_path)
{
    if (emu_is_empty())
        return false;

    if (video_recorder_is_recording() && !emu_stop_video_recording())
        return false;

    GT_Runtime_Info runtime;
    emu_get_runtime(runtime);

    int width = 0;
    int height = 0;
    video_recording_output = ogl_renderer_get_output_size(&width, &height) && (width > 1) && (height > 1);
    emu_video_recording_frame_pending = false;

    if (video_recording_output)
    {
        width &= ~1;
        height &= ~1;
    }
    else
        get_video_recording_size(runtime, &width, &height);

    if (!video_recorder_start(file_path, width, height, emu_get_frame_rate(), GT_AUDIO_SAMPLE_RATE,
        (Video_Recorder_Quality)config_video.recording_quality))
        return false;

    Log("Video recording started: %s (%dx%d%s)", file_path, width, height, video_recording_output ? ", shader output" : "");
    return true;
}

bool emu_stop_video_recording(void)
{
    if (!video_recorder_is_recording())
        return false;

    ogl_renderer_flush_recording();
    if (!video_recorder_stop())
        return false;

    Log("Video recording stopped");
    return true;
}

bool emu_is_video_recording(void)
{
    return video_recorder_is_recording();
}

static void get_video_recording_size(const GT_Runtime_Info& runtime, int* width, int* height)
{
    int selected_ratio = config_debug.debug ? config_debug.ratio : config_video.ratio;
    float ratio = 0.0f;

    if (config_video.recording_ratio > 0)
        selected_ratio = config_video.recording_ratio - 1;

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

    *height = runtime.display_height * config_video.recording_scale;
    *width = (int)roundf((float)*height * ratio);
    *width += *width & 1;
    *height += *height & 1;
}

bool emu_load_bios(const char* path)
{
    if (!IsValidPointer(geartowns))
        return false;

    sync_cmos();
    return geartowns->LoadBios(path);
}

void emu_apply_firmware_folders(void)
{
    if (!IsValidPointer(geartowns))
        return;

    for (int i = 0; i < GT_MACHINE_RELEASE_ORDER_COUNT; i++)
    {
        GT_Machine_Model model = k_machine_release_order[i];
        geartowns->SetModelFirmwareFolder(model, config_machine.firmware_paths[model].c_str());
    }

    geartowns->SearchFirmware();
}

bool emu_reload_firmware(void)
{
    if (!IsValidPointer(geartowns))
        return false;

    sync_cmos();
    return geartowns->ReloadFirmware();
}

void emu_mcp_set_transport(int mode, int tcp_port, const char* tcp_address)
{
    if (IsValidPointer(mcp_manager))
        mcp_manager->SetTransportMode((McpTransportMode)mode, tcp_port, tcp_address);
}

void emu_mcp_start(void)
{
    if (IsValidPointer(mcp_manager))
        mcp_manager->Start();
}

void emu_mcp_stop(void)
{
    if (IsValidPointer(mcp_manager))
        mcp_manager->Stop();
}

bool emu_mcp_is_running(void)
{
    return IsValidPointer(mcp_manager) && mcp_manager->IsRunning();
}

int emu_mcp_get_transport_mode(void)
{
    return IsValidPointer(mcp_manager) ? mcp_manager->GetTransportMode() : 0;
}

const char* emu_mcp_get_http_address(void)
{
    return IsValidPointer(mcp_manager) ? mcp_manager->GetTcpAddress() : "127.0.0.1";
}

int emu_mcp_get_http_port(void)
{
    return IsValidPointer(mcp_manager) ? mcp_manager->GetTcpPort() : 7777;
}

void emu_mcp_pump_commands(void)
{
    if (IsValidPointer(mcp_manager))
        mcp_manager->PumpCommands();
}

void emu_reset_rewind_timing(void)
{
    reset_rewind_timing();
}

static void load_media_thread_func(Loading_Request* request)
{
    request->cdrom.Init();
#if defined(GT_ENABLE_PHYSICAL_CDROM)
    if (request->physical)
        request->media.LoadPhysicalCdRom(request->path);
    else
#endif
        request->media.LoadMedia(request->path);

    loading_state.store(Loading_State_Finished);
}

static void reset_mcp_audio(void)
{
    if (emu_mcp_is_running())
        mcp_manager->GetAudio().Reset();
}

static void reset_buffers(void)
{
    reset_mcp_audio();

    size_t frame_buffer_size = (size_t)GT_MAX_FRAME_BUFFER_WIDTH * GT_MAX_FRAME_BUFFER_HEIGHT * 4;
    memset(emu_frame_buffer, 0, frame_buffer_size);
    memset(audio_buffer, 0, GT_AUDIO_BUFFER_SIZE * sizeof(s16));
    emu_frame_stale = false;
}

const u8* emu_get_rgba_frame(int width, int height)
{
    if (!IsValidPointer(rgba_frame_buffer))
        rgba_frame_buffer = new (std::nothrow) u8[(size_t)GT_MAX_FRAME_BUFFER_WIDTH * GT_MAX_FRAME_BUFFER_HEIGHT * 4];

    if (!IsValidPointer(rgba_frame_buffer))
        return NULL;

    const u32* source = (const u32*)emu_frame_buffer;
    u8* destination = rgba_frame_buffer;
    int pixels = width * height;

    for (int i = 0; i < pixels; i++, destination += 4)
    {
        u32 color = source[i];
        destination[0] = (u8)(color >> 16);
        destination[1] = (u8)(color >> 8);
        destination[2] = (u8)color;
        destination[3] = 0xFF;
    }

    return rgba_frame_buffer;
}

static void on_machine_changed(void)
{
    emu_debug_command = Debug_Command_None;
    emu_debug_step_frames_pending = 0;
    emu_debug_pc_changed = true;
    emu_machine_generation++;
    input_macro_stop();

    if (IsValidPointer(mcp_manager))
        mcp_manager->ReleasePendingButtons();
}

static void reset_run_state(void)
{
    on_machine_changed();
    emu_frame_counter = 0;
    load_ffwd = false;
    reset_buffers();
    emu_audio_reset();
    rewind_reset();
    runahead_reset();
}

static void update_hard_disk_marks(void)
{
    const char* directory = get_configurated_dir(config_emulator.savefiles_dir_option, config_emulator.savefiles_path.c_str());
    geartowns->SetHardDiskMarkFolder(IsValidPointer(directory) ? directory : config_root_path);
}

static const char* get_configurated_dir(int location, const char* path)
{
    switch ((Directory_Location)location)
    {
        default:
        case Directory_Location_Default:
            return config_root_path;
        case Directory_Location_ROM:
#if defined(GT_ENABLE_PHYSICAL_CDROM)
            if (geartowns->GetMedia()->IsPhysicalCdRom())
                return config_root_path;
#endif
            return NULL;
        case Directory_Location_Custom:
            return path;
    }
}

static bool unload_media(void)
{
    if (loading_state.load() != Loading_State_None)
        return false;

    if (!geartowns->GetMedia()->IsReady())
        return false;

    gui_debug_trace_logger_reset("media_change");
    reset_buffers();
    emu_audio_reset();
    geartowns->EjectMedia();
    rewind_reset();
    update_savestates_data();
    return true;
}

static void after_state_loaded(const char* path, int index)
{
    boot_device_check = false;
    restore_state_frame(path, index);
    emu_floppy_reconcile();
    emu_hard_disk_state_loaded(false);
    emu_memory_card_state_loaded(false);
    emu_debug_state_restored();
    emu_input_state_restored();
    emu_reset_load_ffwd();
    rewind_reset();
    emu_midi_state_loaded();
}

static void restore_state_frame(const char* path, int index)
{
    GT_Runtime_Info runtime;
    emu_get_runtime(runtime);
    GT_SaveState_Screenshot screenshot;
    screenshot.width = 0;
    screenshot.height = 0;
    screenshot.size = GT_MAX_FRAME_BUFFER_WIDTH * GT_MAX_FRAME_BUFFER_HEIGHT * 4;
    screenshot.data = new (std::nothrow) u8[screenshot.size];

    emu_frame_stale = !IsValidPointer(screenshot.data) || !geartowns->GetSaveStateScreenshot(index, path, &screenshot) ||
        ((int)screenshot.width != runtime.screen_width) || ((int)screenshot.height != runtime.screen_height);

    if (!emu_frame_stale)
        memcpy(emu_frame_buffer, screenshot.data, screenshot.size);

    SafeDeleteArray(screenshot.data);
}

static bool get_floppy_state_path(int index, char* path, size_t path_size)
{
    if (geartowns->GetMedia()->IsReady())
        return false;

    const char* content = emu_floppy_get_content_path();
    char directory[GT_MAX_PATH];

    if (content[0] == '\0')
        content = emu_hard_disk_get_content_path();

    char name[GT_MAX_PATH];
    char file_name[GT_MAX_PATH];

    switch ((Directory_Location)config_emulator.savestates_dir_option)
    {
        case Directory_Location_ROM:
            if (content[0] != '\0')
                get_directory(content, directory, sizeof(directory));
            else
                strncpy_fit(directory, config_root_path, sizeof(directory));
            break;
        case Directory_Location_Custom:
            strncpy_fit(directory, config_emulator.savestates_path.c_str(), sizeof(directory));
            break;
        default:
            strncpy_fit(directory, config_root_path, sizeof(directory));
            break;
    }

    if (content[0] != '\0')
        get_filename_without_extension(content, name, sizeof(name));
    else
        strncpy_fit(name, "FM Towns", sizeof(name));

    snprintf(file_name, sizeof(file_name), "%s.state%d", name, index);
    return join_path(directory, file_name, path, path_size);
}

static void update_key_map(void)
{
    std::string title;
    std::string path = get_key_map_path(&title);
    std::string global_path = get_global_key_map_path();
    KeyMap* key_map = geartowns->GetKeyMap();
    std::string error;

    geartowns->GetKeyMapper()->SetTitle(title.c_str());

    if ((path == key_map_path) && (global_path == global_key_map_path))
        return;

    save_key_map();

    if (global_path != global_key_map_path)
    {
        global_key_map_path = global_path;

        if (!key_map->LoadGlobalFile(global_path.c_str(), &error))
        {
            Log("Ignoring the key map %s: %s", global_path.c_str(), error.c_str());
            gui_notify(gui_NotificationError, ICON_MD_KEYBOARD, "Key map ignored", error.c_str(), "key_map");
        }
    }

    if (path == key_map_path)
        return;

    geartowns->GetKeyMapper()->Close();
    key_map_path = path;

    if (!key_map->LoadFiles(path.c_str(), NULL, &error))
    {
        Log("Ignoring the key map %s: %s", path.c_str(), error.c_str());
        gui_notify(gui_NotificationError, ICON_MD_KEYBOARD, "Key map ignored", error.c_str(), "key_map");
    }
}

static std::string get_key_map_path(std::string* title)
{
    const char* content = emu_game_get_content_path();

    *title = content[0] != '\0' ? get_filename(content) : "";

    if (content[0] == '\0')
        return "";

    const char* directory = get_configurated_dir(config_emulator.savefiles_dir_option, config_emulator.savefiles_path.c_str());
    char folder[GT_MAX_PATH];
    char name[GT_MAX_PATH];
    char path[GT_MAX_PATH];

    if (!IsValidPointer(directory))
    {
        get_directory(content, folder, sizeof(folder));
        directory = folder;
    }

    get_filename_without_extension(content, name, sizeof(name));
    join_path(directory, (std::string(name) + ".keys").c_str(), path, sizeof(path));

    std::string global = get_global_key_map_path();

    if ((global.size() == strlen(path)) && ends_with_no_case(path, global.c_str()))
    {
        *title = "";
        return "";
    }

    return path;
}

static std::string get_global_key_map_path(void)
{
    const char* directory = get_configurated_dir(config_emulator.savefiles_dir_option, config_emulator.savefiles_path.c_str());
    char path[GT_MAX_PATH];

    join_path(IsValidPointer(directory) ? directory : config_root_path, "FM Towns.keys", path, sizeof(path));
    return path;
}

static void save_key_map(void)
{
    KeyMap* key_map = geartowns->GetKeyMap();
    const std::string* paths[2] = { &key_map_path, &global_key_map_path };
    const GT_Key_Map_Layer layers[2] = { GT_KEY_MAP_USER, GT_KEY_MAP_GLOBAL };

    for (int i = 0; i < 2; i++)
    {
        if (key_map->SaveFile(layers[i], paths[i]->c_str()))
            continue;

        Log("Unable to save the key map %s", paths[i]->c_str());
        gui_notify(gui_NotificationError, ICON_MD_KEYBOARD, "Unable to save the key map", paths[i]->c_str(), "key_map");
    }
}

static bool get_cmos_path(int model, char* path, size_t path_size)
{
    const char* directory = get_configurated_dir(config_emulator.savefiles_dir_option, config_emulator.savefiles_path.c_str());
    char file_name[GT_MAX_PATH];

    if (!IsValidPointer(directory))
        directory = config_root_path;

    snprintf(file_name, sizeof(file_name), "%s.geartowns.cmos", k_machine_profiles[model].key);
    return join_path(directory, file_name, path, path_size);
}

static void load_cmos(int model)
{
    char path[GT_MAX_PATH];
    cmos_model = model;
    bool has_path = get_cmos_path(model, path, sizeof(path));
    GT_CMOS_File_Result result = geartowns->LoadCMOSFile(has_path ? path : NULL, (GT_Machine_Model)model);

    if (result == GT_CMOS_FILE_INVALID)
        Error("Invalid CMOS file: %s", path);
    else if (result == GT_CMOS_FILE_LOADED)
        Log("CMOS loaded from %s", path);
}

static void save_cmos(void)
{
    char path[GT_MAX_PATH];

    if ((cmos_model < 0) || !get_cmos_path(cmos_model, path, sizeof(path)))
        return;

    GT_CMOS_File_Result result = geartowns->SaveCMOSFileIfChanged(path);

    if (result == GT_CMOS_FILE_FAILED)
        Error("Unable to save CMOS: %s", path);
    else if (result == GT_CMOS_FILE_SAVED)
        Log("CMOS saved to %s", path);
}

static void notify_machine(void)
{
    const GT_Machine_Config& config = geartowns->GetMachineConfig();
    const GT_Machine_Report& report = geartowns->GetMachineReport();
    bool disk = report.model == GT_MACHINE_SOURCE_FLOPPY;
    GT_Floppy_Notice floppy;
    bool floppy_notice = geartowns->GetFloppyNotice(floppy);
    const char* title = IsValidPointer(report.title) ? report.title : "1.44 MB floppy disk";
    const char* origin = IsValidPointer(report.title) ? "game database" : "Auto";
    char value[48];
    char machine[256];
    std::string ports;
    std::string port_warnings;

    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        GT_Controller_Type type = emu_get_pad_type((GT_Controllers)i);
        GT_Controller_Type wanted = GT_CONTROLLER_NONE;
        GT_Controller_Type plain = (i == GT_CONTROLLER_2) ? GT_CONTROLLER_MOUSE : GT_CONTROLLER_ORIGINAL_GAMEPAD;

        if ((pad_sources[i] == Emu_Pad_Source_Database) && (type != plain))
        {
            snprintf(value, sizeof(value), "%sPort %d %s", ports.empty() ? "" : ", ", i + 1, emu_get_pad_type_name(type));
            ports += value;
        }

        if (emu_get_pad_mismatch((GT_Controllers)i, &wanted))
        {
            snprintf(value, sizeof(value), "%sPort %d should be %s", port_warnings.empty() ? "" : "\n", i + 1,
                emu_get_pad_type_name(wanted));
            port_warnings += value;
        }
    }

    get_machine_choices(config, report, machine, sizeof(machine));

    if ((!IsValidPointer(report.title) && !disk) || ((machine[0] == 0) && (report.warning_count == 0) &&
        !floppy_notice && ports.empty() && port_warnings.empty()))
        return;

    char message[256];
    std::string choices = machine;
    std::string detail;

    if (!ports.empty())
        choices += (choices.empty() ? "" : ", ") + ports;

    if (choices.empty())
        snprintf(message, sizeof(message), "%s (%s)", title, origin);
    else
        snprintf(message, sizeof(message), "%s: %s (%s)", title, choices.c_str(), origin);

    Log("%s", message);

    for (int i = 0; i < report.warning_count; i++)
    {
        Log("%s", report.warnings[i]);
        detail += (i > 0 ? "\n" : "");
        detail += report.warnings[i];
    }

    for (int i = 0; i < floppy.line_count; i++)
    {
        Log("%s", floppy.lines[i]);
        detail += (detail.empty() ? "" : "\n");
        detail += floppy.lines[i];
    }

    if (!port_warnings.empty())
    {
        Log("%s", port_warnings.c_str());
        detail += (detail.empty() ? "" : "\n");
        detail += port_warnings;
    }

    bool warning = (report.warning_count > 0) || floppy.warning || !port_warnings.empty();
    gui_notify(warning ? gui_NotificationWarning : gui_NotificationInfo, ICON_MD_MEMORY, message,
        detail.empty() ? NULL : detail.c_str(), "machine");
}

// Startup media may arrive after power-on, so the choice is settled before the first frame runs
static void check_boot_device(void)
{
    if (!boot_device_check)
        return;

    boot_device_check = false;
    GT_Boot_Device device = geartowns->GetSkippedBootDevice();

    if ((device == GT_BOOT_DEVICE_AUTO) || !geartowns->IsPoweredOn())
        return;

    if (geartowns->IsBootDeviceAvailable(device))
    {
        bool paused = geartowns->IsPaused();
        Log("%s is now available, restarting to boot from it", emu_get_boot_device_name(device));
        emu_reset();
        geartowns->Pause(paused);
        return;
    }

    const char* detail = geartowns->IsBootDeviceSupported(geartowns->GetMachineConfig().model) ?
        "No media available, using the normal boot order" :
        "This model's system ROM doesn't read boot keys, using the normal boot order";
    char message[64];
    snprintf(message, sizeof(message), "Can't boot from %s", emu_get_boot_device_name(device));
    Log("%s: %s", message, detail);
    gui_notify(gui_NotificationWarning, NULL, message, detail, "boot_device");
}

static void sync_cmos(void)
{
    int model = geartowns->GetPendingMachineConfig().model;

    save_cmos();

    if (model != cmos_model)
        load_cmos(model);
}

#if defined(GT_ENABLE_PHYSICAL_CDROM)
static void stop_physical_cdrom_after_error(void)
{
    char device_id[256];
    strncpy_fit(device_id, geartowns->GetMedia()->GetPhysicalCdRomDeviceId(), sizeof(device_id));

    if (!unload_media())
        return;

    Error("Physical CD-ROM media error on %s, disc ejected", device_id);
}
#endif

static void reset_rewind_timing(void)
{
    rewind_last_counter = 0;
}

static double get_rewind_pop_seconds(void)
{
    Uint64 now = SDL_GetPerformanceCounter();

    if (rewind_last_counter == 0)
    {
        rewind_last_counter = now;
        return 0.0;
    }

    double elapsed = (double)(now - rewind_last_counter) / (double)SDL_GetPerformanceFrequency();
    rewind_last_counter = now;

    if (elapsed < 0.0)
        elapsed = 0.0;
    else if (elapsed > 0.25)
        elapsed = 0.25;

    return elapsed * (double)config_rewind.speed;
}

static bool init_debug(void)
{
    emu_debug_framebuffer = new (std::nothrow) u8[EMU_DEBUG_FRAMEBUFFER_WIDTH * EMU_DEBUG_FRAMEBUFFER_HEIGHT * 4];
    emu_debug_sprite_atlas = new (std::nothrow) u8[EMU_DEBUG_SPRITE_ATLAS_SIZE * EMU_DEBUG_SPRITE_ATLAS_SIZE * 4];
    emu_debug_sprite_page = new (std::nothrow) u8[EMU_DEBUG_SPRITE_PAGE_SIZE * EMU_DEBUG_SPRITE_PAGE_SIZE * 4];
    memset(&emu_debug_framebuffer_info, 0, sizeof(emu_debug_framebuffer_info));

    if (!IsValidPointer(emu_debug_framebuffer) || !IsValidPointer(emu_debug_sprite_atlas) ||
        !IsValidPointer(emu_debug_sprite_page))
    {
        destroy_debug();
        return false;
    }

    memset(emu_debug_framebuffer, 0, EMU_DEBUG_FRAMEBUFFER_WIDTH * EMU_DEBUG_FRAMEBUFFER_HEIGHT * 4);
    memset(emu_debug_sprite_atlas, 0, EMU_DEBUG_SPRITE_ATLAS_SIZE * EMU_DEBUG_SPRITE_ATLAS_SIZE * 4);
    memset(emu_debug_sprite_page, 0, EMU_DEBUG_SPRITE_PAGE_SIZE * EMU_DEBUG_SPRITE_PAGE_SIZE * 4);
    return true;
}

static void destroy_debug(void)
{
    SafeDeleteArray(emu_debug_framebuffer);
    SafeDeleteArray(emu_debug_sprite_atlas);
    SafeDeleteArray(emu_debug_sprite_page);
}

static u32 debug_rgba(u32 red, u32 green, u32 blue)
{
    return red | (green << 8) | (blue << 16) | 0xFF000000U;
}

// GRB555, green on top
static u32 debug_direct_color(u16 value)
{
    u32 green = (value >> 10) & 0x1F;
    u32 red = (value >> 5) & 0x1F;
    u32 blue = value & 0x1F;
    return debug_rgba((red << 3) | (red >> 2), (green << 3) | (green >> 2), (blue << 3) | (blue >> 2));
}

static void debug_draw_checkerboard(u32* pixels, int width, int height, int stride)
{
    u32 light = debug_rgba(EMU_DEBUG_CHECKER_LIGHT, EMU_DEBUG_CHECKER_LIGHT, EMU_DEBUG_CHECKER_LIGHT);
    u32 dark = debug_rgba(EMU_DEBUG_CHECKER_DARK, EMU_DEBUG_CHECKER_DARK, EMU_DEBUG_CHECKER_DARK);

    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            if ((pixels[y * stride + x] >> 24) == 0)
                pixels[y * stride + x] = ((x / EMU_DEBUG_CHECKER_SIZE) + (y / EMU_DEBUG_CHECKER_SIZE)) & 1 ? dark : light;
        }
    }
}

static u32 debug_single_to_canonical(u32 offset)
{
    return ((offset & 0x00004) << 16) | ((offset & 0x7FFF8) >> 1) | (offset & 0x00003);
}

// The format the output controller selects, whether or not FDA0 shows the layer
static int debug_layer_format(const Video::Video_State* state, int layer)
{
    u8 output = state->output[0];

    if ((output & 0x10) != 0)
    {
        switch ((output >> (layer * 2)) & 0x03)
        {
            case 0x01: return Video::VIDEO_LAYER_4BPP;
            case 0x03: return Video::VIDEO_LAYER_16BPP;
            default: return Video::VIDEO_LAYER_OFF;
        }
    }

    if (layer != 0)
        return Video::VIDEO_LAYER_OFF;

    switch (output & 0x0F)
    {
        case 0x0A: return Video::VIDEO_LAYER_8BPP;
        case 0x0F: return Video::VIDEO_LAYER_16BPP;
        default: return Video::VIDEO_LAYER_OFF;
    }
}

// Palettes 0 and 1 are the 16 color banks, 2 the 256 color one, components in port order blue, red, green
// The page from its display start, with the window the CRTC shows of it
static void debug_hires_buffer_info(int page, Emu_Debug_Buffer_Info& info)
{
    HiresCRTC* crtc = geartowns->GetVideo()->GetHiresCRTC();
    const u32* registers = &crtc->GetState()->registers[page == 0 ? k_hires_crtc_page0 : k_hires_crtc_page1];
    u32 format = registers[8] & 0x07;
    bool two_page = crtc->IsTwoPage();

    if (format < 1 || format > 4 || (page == 1 && !two_page))
        return;

    info.format = (int)format;
    info.page_base = two_page ? (u32)page * k_hires_crtc_page_size : 0;
    info.page_size = two_page ? k_hires_crtc_page_size : k_hires_crtc_vram_size;

    u32 vram_width = MAX(registers[4] & 0xFFFF, 1U);
    u32 vram_height = MAX(registers[5] & 0xFFFF, 1U);
    u32 stride = MAX((vram_width * (u32)emu_debug_format_bits(info.format)) / 8, 1U);
    u32 zoom = registers[9];

    info.stride = stride;
    info.start = (((registers[7] & 0xFFFF) % vram_height) * stride) & (info.page_size - 1);
    info.width = (int)MIN(vram_width, (u32)EMU_DEBUG_FRAMEBUFFER_WIDTH);
    info.height = (int)CLAMP(info.page_size / stride, 1U, (u32)EMU_DEBUG_FRAMEBUFFER_HEIGHT);
    info.window = true;
    info.window_x = (int)((registers[6] & 0xFFFF) % vram_width);
    info.window_y = 0;
    info.window_wrap = (int)vram_width;
    info.window_width = (int)((registers[1] & 0xFFFF) / ((zoom & 0xFF) + 1));
    info.window_height = (int)((registers[3] & 0xFFFF) / (((zoom >> 8) & 0xFF) + 1));
}

static void debug_palette(const Video::Video_State* state, int palette, u32* colors)
{
    if (palette == 2)
    {
        for (int i = 0; i < 256; i++)
        {
            const u8* color = state->palette256[i];
            colors[i] = debug_rgba(color[1], color[2], color[0]);
        }

        return;
    }

    for (int i = 0; i < 16; i++)
    {
        const u8* color = state->palette16[palette & 1][i];
        colors[i] = debug_rgba(color[1] | (color[1] >> 4), color[2] | (color[2] >> 4), color[0] | (color[0] >> 4));
    }
}

static void debug_decode(int buffer, const Emu_Debug_Buffer_Request* request, u8* output, int stride,
    Emu_Debug_Buffer_Info& info)
{
    emu_debug_get_view_info(buffer, request, info);

    if (!IsValidPointer(output) || !IsValidPointer(geartowns))
        return;

    Video::Video_State* state = geartowns->GetVideo()->GetState();
    const u8* vram = state->vram;
    u32* pixels = (u32*)output;
    u32 colors[256];
    int palette = buffer == Emu_Debug_Buffer_Custom && IsValidPointer(request) ? request->palette : buffer == 1 ? 1 : 0;

    bool custom = buffer == Emu_Debug_Buffer_Custom;
    bool sprites = buffer == Emu_Debug_Buffer_SpriteDisplay || buffer == Emu_Debug_Buffer_SpriteDraw;
    bool hires = !custom && !sprites && geartowns->GetVideo()->IsHiresActive();
    u32 base = custom || hires ? info.start : 0;

    if (hires && (info.format == Video::VIDEO_LAYER_4BPP || info.format == Video::VIDEO_LAYER_8BPP))
    {
        const u32* entries = geartowns->GetVideo()->GetHiresCRTC()->GetState()->palette[(info.format - 1) * 2 + buffer];

        for (int i = 0; i < 256; i++)
            colors[i] = debug_rgba((entries[i] >> 8) & 0xFF, (entries[i] >> 16) & 0xFF, entries[i] & 0xFF);
    }
    else
        debug_palette(state, info.format == Video::VIDEO_LAYER_8BPP ? 2 : palette, colors);

    for (int y = 0; y < info.height; y++)
    {
        u32* line = pixels + y * stride;

        for (int x = 0; x < info.width; x++)
        {
            u32 offset = base + (u32)y * info.stride;

            if (info.format == Video::VIDEO_LAYER_4BPP)
                offset += (u32)x >> 1;
            else if (info.format == Video::VIDEO_LAYER_8BPP)
                offset += (u32)x;
            else if (info.format == Video::VIDEO_LAYER_24BPP)
                offset += (u32)x * 3;
            else
                offset += (u32)x * 2;

            u32 canonical = info.single_page ? debug_single_to_canonical(offset & (info.page_size - 1)) :
                info.page_base + (offset & (info.page_size - 1));

            if (info.format == Video::VIDEO_LAYER_4BPP)
            {
                u8 data = vram[canonical];
                line[x] = colors[(x & 1) ? data >> 4 : data & 0x0F];
            }
            else if (info.format == Video::VIDEO_LAYER_8BPP)
                line[x] = colors[vram[canonical]];
            else if (info.format == Video::VIDEO_LAYER_24BPP)
            {
                u32 mask = info.page_size - 1;
                u8 green = vram[info.page_base + ((offset + 1) & mask)];
                u8 red = vram[info.page_base + ((offset + 2) & mask)];
                line[x] = debug_rgba(red, green, vram[canonical]);
            }
            else
            {
                u32 next = info.single_page ? debug_single_to_canonical((offset + 1) & (info.page_size - 1)) :
                    info.page_base + ((offset + 1) & (info.page_size - 1));
                u16 value = (u16)(vram[canonical] | (vram[next] << 8));
                line[x] = sprites && (value & 0x8000) != 0 ? 0 : debug_direct_color(value);
            }
        }
    }
}
