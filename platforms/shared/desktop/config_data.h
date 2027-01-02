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

#ifndef CONFIG_DATA_H
#define CONFIG_DATA_H

#include <SDL3/SDL.h>
#include <string>
#include "geartowns.h"
#include "input/gamepad_keys.h"

static const int config_version = 12;
static const int config_minimum_version = 5;
static const int config_max_recent_roms = 10;
static const int config_max_recent_floppies = 10;
static const int config_max_recent_hard_disks = 10;
static const int config_max_recent_memory_cards = 10;
static const int config_floppy_drives = 2;
static const int config_ControllerType_Auto = -1;

enum config_ShaderMode
{
    config_ShaderMode_PixelPerfect = 0,
    config_ShaderMode_External = 1
};

enum config_Theme
{
    config_Theme_Light = 0,
    config_Theme_Dark = 1,
    config_Theme_Count = 2
};

enum config_VideoSync
{
    config_VideoSync_Disabled = 0,
    config_VideoSync_Fixed = 1,
    config_VideoSync_VRR = 2
};

enum config_KeyboardMode
{
    config_KeyboardMode_Gamepad = 0,
    config_KeyboardMode_Towns = 1
};

enum config_FloppyChanges
{
    config_FloppyChanges_Off = 0,
    config_FloppyChanges_Image = 1,
    config_FloppyChanges_Copy = 2,
    config_FloppyChanges_Count = 3
};

enum config_SerialLines
{
    config_SerialLines_Device = 0,
    config_SerialLines_Ready = 1,
    config_SerialLines_Count = 2
};

struct config_Emulator
{
    bool maximized;
    bool fullscreen;
    int fullscreen_mode;
    bool always_show_menu;
    int theme;
    bool paused;
    int save_slot;
    bool rotate_save_slot;
    bool start_paused;
    bool power_on_startup;
    int default_boot_device;
    bool pause_when_inactive;
    bool preload_cdrom;
    int cdrom_speed;
    bool dynarec;
    bool ffwd;
    int ffwd_speed;
    bool ffwd_loads;
    bool ffwd_loads_notification;
    int runahead;
    bool show_info;
    bool show_firmware;
    std::string recent_roms[config_max_recent_roms];
    int savestates_dir_option;
    std::string savestates_path;
    int savefiles_dir_option;
    std::string savefiles_path;
    int screenshots_dir_option;
    int video_recordings_dir_option;
    std::string bios_path;
    std::string screenshots_path;
    std::string video_recordings_path;
    int window_width;
    int window_height;
    bool show_notifications;
    int notification_duration;
    bool show_drive_activity;
    bool allow_screensaver;
    int mcp_tcp_port;
    std::string mcp_http_address;
    int mouse_sensitivity;
    int floppy_changes;
    bool floppy_write_protected[config_floppy_drives];
    std::string recent_floppies[config_max_recent_floppies];
    int hard_disk_write_protected[GT_MAX_HARD_DISKS];
    std::string recent_hard_disks[config_max_recent_hard_disks];
    bool hard_disk_drive_letters;
    bool hard_disk_fast_timing;
    bool memory_card_write_protected;
    std::string recent_memory_cards[config_max_recent_memory_cards];
    bool remember_drives;
};

struct config_Drives
{
    std::string hard_disks[GT_MAX_HARD_DISKS];
    std::string floppies[config_floppy_drives];
    int floppy_indexes[config_floppy_drives];
    std::string memory_card;
    std::string cdrom;
    int cdrom_index;
};

struct config_FileDialogs
{
    std::string rom;
    std::string states;
    std::string floppies;
    std::string floppy_files;
    std::string hard_disks;
    std::string memory_cards;
    std::string screenshots;
    std::string recordings;
    std::string debug;
};

struct config_Serial
{
    std::string device;
    int lines;
};

struct config_Machine
{
    int model;
    int cpu_mhz;
    int ram_mb;
    int fpu;
    int speed_mode;
    int midi_card;
    bool prefetch;
    std::string firmware_paths[GT_MACHINE_COUNT];
};

struct config_Monitor
{
    int brightness;
    int contrast;
    int saturation;
    int hue;
    int temperature;
    int gamma;
};

static const config_Monitor config_monitor_defaults = { 0, 100, 100, 0, 6500, 100 };

struct config_Video
{
    int scale;
    int scale_manual;
    int ratio;
    bool native_resolution;
    bool fps;
    int sync_mode;
    float background_color[config_Theme_Count][3];
    float background_color_debugger[config_Theme_Count][3];
    int shader_mode;
    std::string shader_preset_path;
    config_Monitor monitor;
    int recording_scale;
    int recording_ratio;
    int recording_quality;
};

struct config_Audio
{
    bool enable;
    bool sync;
    float master_volume;
    float fm_volume;
    float pcm_volume;
    float cdda_volume;
    float buzzer_volume;
    float pcm16_volume;
    float mt32_volume;
    float gm_volume;
    int midi_gm_out;
    std::string midi_gm_port;
    int midi_mt32_out;
    std::string midi_mt32_port;
    int midi_music;
    int mt32_rom_dir_option;
    std::string mt32_rom_path;
    int mt32_model;
    int soundfont_option;
    std::string soundfont;
    int buffer_count;
};

struct config_Rewind
{
    bool enabled;
    int frames_per_snapshot;
    int memory_mb;
    float speed;
};

struct config_Input
{
    bool allow_up_down;
    bool allow_shared_gamepads;
    int controller_type[GT_MAX_GAMEPADS];
    int keyboard_mode[GT_MAX_GAMEPADS];
    int keyboard_layout;
    int virtual_keyboard_position;
    int virtual_keyboard_opacity;
};

struct config_Input_Keyboard
{
    SDL_Scancode key_left;
    SDL_Scancode key_right;
    SDL_Scancode key_up;
    SDL_Scancode key_down;
    SDL_Scancode key_select;
    SDL_Scancode key_run;
    SDL_Scancode key_A;
    SDL_Scancode key_B;
    SDL_Scancode key_6_A;
    SDL_Scancode key_6_B;
    SDL_Scancode key_C;
    SDL_Scancode key_X;
    SDL_Scancode key_Y;
    SDL_Scancode key_Z;
    SDL_Scancode key_zoom;
};

struct config_Input_Gamepad
{
    int gamepad_directional;
    bool gamepad_invert_x_axis;
    bool gamepad_invert_y_axis;
    int gamepad_select;
    int gamepad_run;
    int gamepad_A;
    int gamepad_B;
    int gamepad_6_A;
    int gamepad_6_B;
    int gamepad_C;
    int gamepad_X;
    int gamepad_Y;
    int gamepad_Z;
    int gamepad_zoom;
    int gamepad_x_axis;
    int gamepad_y_axis;
};

enum config_HotkeyIndex
{
    config_HotkeyIndex_GameFocus = 0,
    config_HotkeyIndex_MouseCapture,
    config_HotkeyIndex_KeyboardMapper,
    config_HotkeyIndex_KeyMapping,
    config_HotkeyIndex_VirtualKeyboard,
    config_HotkeyIndex_PasteKeystrokes,
    config_HotkeyIndex_Fullscreen,
    config_HotkeyIndex_ShowMainMenu,
    config_HotkeyIndex_OpenROM,
    config_HotkeyIndex_Quit,
    config_HotkeyIndex_PowerOn,
    config_HotkeyIndex_PowerOff,
    config_HotkeyIndex_Reset,
    config_HotkeyIndex_Pause,
    config_HotkeyIndex_FFWD,
    config_HotkeyIndex_Rewind,
    config_HotkeyIndex_SaveState,
    config_HotkeyIndex_LoadState,
    config_HotkeyIndex_SelectSlot1,
    config_HotkeyIndex_SelectSlot2,
    config_HotkeyIndex_SelectSlot3,
    config_HotkeyIndex_SelectSlot4,
    config_HotkeyIndex_SelectSlot5,
    config_HotkeyIndex_Screenshot,
    config_HotkeyIndex_VideoRecording,
    config_HotkeyIndex_Mute,
    config_HotkeyIndex_DebugStepInto,
    config_HotkeyIndex_DebugStepOver,
    config_HotkeyIndex_DebugStepOut,
    config_HotkeyIndex_DebugStepFrame,
    config_HotkeyIndex_DebugContinue,
    config_HotkeyIndex_DebugBreak,
    config_HotkeyIndex_DebugRunToCursor,
    config_HotkeyIndex_DebugBreakpoint,
    config_HotkeyIndex_DebugGoBack,
    config_HotkeyIndex_COUNT
};

struct config_Input_Gamepad_Shortcuts
{
    int gamepad_shortcuts[config_HotkeyIndex_COUNT];
};

struct config_Hotkey
{
    SDL_Scancode key;
    SDL_Keymod mod;
    char str[64];
};

struct config_Debug
{
    bool debug;
    bool show_screen;
    bool show_memory;
    bool show_disassembler;
    bool show_processor;
    bool show_processor_details;
    bool show_x87;
    bool show_call_stack;
    bool show_i386_descriptors;
    bool show_i386_paging;
    bool show_trace_logger;
    bool show_profiler;
    bool trace_counter;
    bool trace_time;
    bool trace_keep_across_resets;
    bool trace_cycles;
    bool trace_linear;
    bool trace_registers;
    bool trace_segments;
    bool trace_flags;
    bool trace_bytes;
    bool trace_cpu_enabled;
    bool trace_cpu;
    bool trace_io;
    bool trace_pic;
    bool trace_timer;
    bool trace_dma;
    bool trace_video;
    bool trace_sprite;
    bool trace_fm;
    bool trace_pcm;
    bool trace_pcm16;
    bool trace_midi;
    bool trace_mixer;
    bool trace_cdrom;
    bool trace_fdc;
    bool trace_scsi;
    bool trace_serial;
    bool trace_keyboard;
    bool trace_input;
    bool trace_system;
    int trace_cpu_interrupt_events;
    int trace_io_events;
    int trace_pic_events;
    int trace_timer_events;
    int trace_dma_events;
    int trace_video_events;
    int trace_sprite_events;
    int trace_fm_events;
    int trace_pcm_events;
    int trace_pcm16_events;
    int trace_midi_events;
    int trace_mixer_events;
    int trace_cdrom_events;
    int trace_fdc_events;
    int trace_scsi_events;
    int trace_serial_events;
    int trace_keyboard_events;
    int trace_input_events;
    int trace_system_events;
    int trace_vblank_watch_address;
    int trace_vblank_watch_operation;
    int trace_output;
    int trace_capacity;
    int trace_disk_dir_option;
    int trace_disk_size;
    std::string trace_disk_path;
    std::string trace_filter_code;
    std::string trace_filter_ports;
    std::string trace_filter_interrupts;
    bool show_breakpoints;
    bool show_symbols;
    bool show_rewind;
    bool show_pic;
    bool show_pit;
    bool show_dma;
    bool show_rtc;
    bool show_system_control;
    bool show_keyboard;
    bool show_game_ports;
    bool show_crtc;
    bool show_crtc_registers;
    bool show_hires_crtc;
    bool show_video_output;
    bool show_palettes;
    bool show_framebuffers;
    bool show_sprites;
    int framebuffer_tab;
    int framebuffer_zoom;
    bool framebuffer_show_window;
    int framebuffer_sprite_page;
    bool sprite_png_checkerboard;
    int framebuffer_custom_offset;
    int framebuffer_custom_format;
    int framebuffer_custom_width;
    int framebuffer_custom_height;
    int framebuffer_custom_palette;
    int sprite_filter;
    bool show_ym3438;
    bool show_ym3438_registers;
    bool show_rf5c68;
    bool show_pcm16;
    bool show_midi;
    bool show_sound_control;
    int rf5c68_wave_bank;
    bool show_cdrom;
    bool show_cdrom_toc;
    bool show_cdrom_audio;
    bool show_fdc;
    bool show_floppy_drives;
    bool show_scsi;
    bool show_scsi_disks;
    bool show_serial_port;
    bool show_disk_viewer;
    int disk_viewer_drive;
    int disk_viewer_cylinder;
    int disk_viewer_head;
    bool auto_debug_settings;
    bool dis_show_bytes;
    bool dis_show_symbols;
    bool dis_show_segment;
    bool dis_show_auto_symbols;
    bool dis_dim_auto_symbols;
    bool dis_replace_symbols;
    bool dis_replace_labels;
    int dis_look_ahead_count;
    bool step_skip_interrupts;
    int font_type;
    int font_size;
    int scale;
    int ratio;
    bool multi_viewport;
    bool single_instance;
};

EXTERN config_Emulator config_emulator;
EXTERN config_FileDialogs config_file_dialogs;
EXTERN config_Drives config_drives;
EXTERN config_Machine config_machine;
EXTERN config_Serial config_serial;
EXTERN config_Video config_video;
EXTERN config_Audio config_audio;
EXTERN config_Rewind config_rewind;
EXTERN config_Input config_input;
EXTERN config_Input_Keyboard config_input_keyboard[GT_MAX_GAMEPADS];
EXTERN config_Input_Gamepad config_input_gamepad[GT_MAX_GAMEPADS];
EXTERN GT_Gamepad_Mapping config_input_gamepad_keys[GT_MAX_GAMEPADS];
EXTERN config_Input_Gamepad_Shortcuts config_input_gamepad_shortcuts[GT_MAX_GAMEPADS];
EXTERN config_Hotkey config_hotkeys[config_HotkeyIndex_COUNT];
EXTERN config_Debug config_debug;

#endif /* CONFIG_DATA_H */
