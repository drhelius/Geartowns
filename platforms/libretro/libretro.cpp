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

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>
#include <string>
#include <vector>
#include "libretro.h"
#include "geartowns.h"
#include "input/gamepad_keys.h"
#include "media/media_file.h"
#include "audio/midi_card.h"
#include "audio/midi_synth_host.h"
#include "media/crc.h"
#include "common/idle_flush.h"
#include "drive/fdc.h"
#include "drive/floppy_disk.h"
#include "drive/floppy_image.h"
#include "drive/floppy_set.h"
#include "drive/hard_disk_image.h"
#include "drive/memory_card.h"
#include "system/i8251.h"
#include "system/i8253.h"
#include "system/msm58321.h"
#include "video/video.h"
#include "libretro_core_options.h"

#define RETRO_DEVICE_TOWNS_GAMEPAD    RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 0)
#define RETRO_DEVICE_TOWNS_6_BUTTON   RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 1)
#define RETRO_DEVICE_TOWNS_MARTY      RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 2)
#define RETRO_DEVICE_TOWNS_MOUSE      RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_MOUSE, 0)
#define RETRO_DEVICE_TOWNS_KEYBOARD   RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_KEYBOARD, 0)

#define MAX_PADS GT_MAX_GAMEPADS
#define AUTO_MOUSE_PORT 1
#define FRAMESKIP_MAX 4
#define RTC_FIXED_DATE 631152000
#define DISK_DRIVE_CDROM 0
#define DISK_DRIVE_FLOPPY_1 1
#define DISK_DRIVE_FLOPPY_2 2
#define DISK_DRIVE_COUNT (1 + FDC_DRIVES)
#define FFWD_MESSAGE_FRAMES 120
#define PLAYLIST_MAX_SIZE (1024 * 1024)
#define CONTENT_MAX_SIZE (k_floppy_max_image_size * 4)
#define INPUT_STATE_SIZE ((sizeof(float) * 2) + (sizeof(u16) * MAX_PADS))
#define INPUT_STATE_DPAD_MOUSE 0x8000

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static struct retro_log_callback logging;
retro_log_printf_t log_cb;
static unsigned message_interface_version = 0;
static bool libretro_supports_bitmasks = false;
static bool libretro_supports_dupe = false;
static bool libretro_supports_keyboard = false;
static bool categories_supported = false;
static bool frameskip_threshold_visible = true;
static bool gamepad_mouse_speed_visible = true;

static char retro_system_directory[4096];
static char retro_save_directory[4096];
static char retro_game_path[4096];
static bool content_loaded = false;
static bool controller_notice_pending = false;

static GeartownsCore* core;
static GT_Runtime_Info runtime_info;
static u8* frame_buffer;
static u32* keyboard_frame = NULL;
static int keyboard_button = RETRO_DEVICE_ID_JOYPAD_L3;
static bool keyboard_button_down = false;
static bool keyboard_mouse_blocked = false;
static bool keyboard_option_top = false;
static s16 audio_buf[GT_AUDIO_BUFFER_SIZE];
static int audio_sample_count = 0;
static size_t savestate_size = 0;
static GT_Machine_Settings machine_settings = { GT_MACHINE_AUTO, GT_MACHINE_AUTO, GT_MACHINE_AUTO, GT_MACHINE_AUTO,
    GT_MACHINE_AUTO, GT_MACHINE_AUTO, 0 };
#if !defined(GT_DISABLE_DYNAREC)
static int dynarec_option = -1;
#endif

static struct retro_midi_interface midi_interface;
static bool midi_supported = false;
static bool midi_output = false;
static bool midi_notified = false;
static u8 midi_restores = 0;
static u64 midi_frame_base = 0;
static u64 midi_last_sample = 0;
static bool midi_builtin = true;
static int midi_music = -1;
static int midi_mt32_model = GT_MT32_MODEL_AUTO;
static MidiSynthHost midi_host;

static int current_screen_width = 0;
static int current_screen_height = 0;
static float current_aspect_ratio = 0.0f;
static float current_fps = 60.0f;
static float aspect_ratio = 0.0f;
static int frameskip_type = 0;
static unsigned frameskip_threshold = 33;
static unsigned frameskip_counter = 0;
static bool frameskip_changed = false;
static bool audio_buffer_active = false;
static unsigned audio_buffer_occupancy = 0;
static bool audio_buffer_underrun = false;
static bool ffwd_loads = false;
static bool ffwd_notification = true;
static bool ffwd_override_supported = false;
static bool ffwd_override_active = false;
static int ffwd_message_frames = FFWD_MESSAGE_FRAMES;

static bool allow_up_down = false;
static int mouse_sensitivity = 5;
static int gamepad_mouse = GT_GAMEPAD_MOUSE_OFF;
static int gamepad_mouse_speed = 5;
static int dpad_mouse_frames = 0;
static unsigned requested_device[MAX_PADS] = {
    RETRO_DEVICE_JOYPAD,
    RETRO_DEVICE_JOYPAD
};
static unsigned input_device[MAX_PADS] = {
    RETRO_DEVICE_TOWNS_GAMEPAD,
    RETRO_DEVICE_TOWNS_MOUSE
};
static u16 joypad_previous[MAX_PADS];
static float mouse_remainder_x = 0.0f;
static float mouse_remainder_y = 0.0f;
static bool retro_key_down[RETROK_LAST];
static int pointer_last_x = 0;
static int pointer_last_y = 0;
static std::string key_map_path;
static std::string global_key_map_path;
static bool key_mapper_was_open = false;
static bool key_mapping_was_enabled = true;

static const unsigned k_retropad_inputs[GT_GAMEPAD_INPUT_LEFT_STICK_UP] =
{
    RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_Y, RETRO_DEVICE_ID_JOYPAD_X,
    RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT,
    RETRO_DEVICE_ID_JOYPAD_L, RETRO_DEVICE_ID_JOYPAD_R, RETRO_DEVICE_ID_JOYPAD_L2, RETRO_DEVICE_ID_JOYPAD_R2,
    RETRO_DEVICE_ID_JOYPAD_L3, RETRO_DEVICE_ID_JOYPAD_R3, RETRO_DEVICE_ID_JOYPAD_SELECT, RETRO_DEVICE_ID_JOYPAD_START
};

static const u16 k_joypad_buttons[RETRO_DEVICE_ID_JOYPAD_R + 1] = {
    GT_GAMEPAD_B, GT_GAMEPAD_C, GT_GAMEPAD_SELECT, GT_GAMEPAD_RUN, GT_GAMEPAD_UP, GT_GAMEPAD_DOWN, GT_GAMEPAD_LEFT,
    GT_GAMEPAD_RIGHT, GT_GAMEPAD_A, GT_GAMEPAD_X, GT_GAMEPAD_Y, GT_GAMEPAD_Z
};
static const u16 k_6_button_joypad_buttons[RETRO_DEVICE_ID_JOYPAD_R + 1] = {
    GT_GAMEPAD_B, GT_GAMEPAD_A, GT_GAMEPAD_SELECT, GT_GAMEPAD_RUN, GT_GAMEPAD_UP, GT_GAMEPAD_DOWN, GT_GAMEPAD_LEFT,
    GT_GAMEPAD_RIGHT, GT_GAMEPAD_C, GT_GAMEPAD_Y, GT_GAMEPAD_X, GT_GAMEPAD_Z
};
static const u16 k_gamepad_buttons = GT_GAMEPAD_UP | GT_GAMEPAD_DOWN | GT_GAMEPAD_LEFT | GT_GAMEPAD_RIGHT |
    GT_GAMEPAD_SELECT | GT_GAMEPAD_RUN | GT_GAMEPAD_A | GT_GAMEPAD_B;
static const u16 k_6_button_buttons = k_gamepad_buttons | GT_GAMEPAD_C | GT_GAMEPAD_X | GT_GAMEPAD_Y | GT_GAMEPAD_Z;

struct HostChar
{
    u16 usage;
    char plain;
    char shifted;
};

static const HostChar k_us_host_chars[] = {
    { 0x1E, '1', '!' }, { 0x1F, '2', '@' }, { 0x20, '3', '#' }, { 0x21, '4', '$' }, { 0x22, '5', '%' },
    { 0x23, '6', '^' }, { 0x24, '7', '&' }, { 0x25, '8', '*' }, { 0x26, '9', '(' }, { 0x27, '0', ')' },
    { 0x2D, '-', '_' }, { 0x2E, '=', '+' }, { 0x2F, '[', '{' }, { 0x30, ']', '}' }, { 0x31, '\\', '|' },
    { 0x33, ';', ':' }, { 0x34, '\'', '"' }, { 0x36, ',', '<' }, { 0x37, '.', '>' }, { 0x38, '/', '?' }
};

struct DiskSetImage
{
    std::string path;
    std::string label;
    std::string label_suffix;
    int image;
    int disk;
    u32 crc;
    bool crc_known;
    bool cdrom;
    bool save_disk;
};

static std::vector<DiskSetImage> disk_images;
static int drive_entry[DISK_DRIVE_COUNT] = { -1, -1, -1 };
static unsigned disk_index = 0;
static bool disk_ejected = true;
static int open_drive = -1;
static int open_entry = -1;
static unsigned disk_initial_index = 0;
static std::string disk_initial_path;
static std::string floppy_working_path[FDC_DRIVES];
static IdleFlush floppy_idle_flush[FDC_DRIVES];
static IdleFlush hard_disk_idle_flush;
static bool hard_disk_state_warned = false;
static std::string hard_disk_working_path[GT_MAX_HARD_DISKS];
static int memory_card_mode = 0;
static u32 memory_card_size = 1024 * 1024;
static std::string memory_card_path;
static IdleFlush memory_card_idle_flush;
static bool memory_card_state_warned = false;
static int floppy_drive = 0;
static bool floppy_multidrive = false;
static bool save_disk = false;
static GT_Boot_Device boot_device = GT_BOOT_DEVICE_AUTO;
static bool cmos_shared = true;
static bool cmos_shared_active = false;
static std::string cmos_path;
static IdleFlush cmos_idle_flush;

static bool load_content(const char* path);
static void unload_content(void);
static bool load_bios(void);
static void check_bios(void);
static void set_machine_config(void);
static void report_machine(void);
static void report_controllers(void);
static const char* get_controller_type_name(GT_Controller_Type type);
static void show_message(const char* message, unsigned priority, enum retro_log_level level, unsigned duration = 0);
static void get_system_av_info(struct retro_system_av_info* info);
static void audio_buffer_status(bool active, unsigned occupancy, bool underrun_likely);
static void update_frameskip(void);
static void update_load_ffwd(bool visible, GT_Run_Result result);
static void set_ffwd_override(bool enabled);
static bool is_normal_state_load(void);
static void midi_begin_frame(int av_enable, bool fast);
static void midi_end_frame(int av_enable, int frame_samples);
static void midi_write(MidiOut* midi);
static void midi_create_folders(const std::string& mt32, const std::string& soundfonts);
static void midi_scan(void);
static int midi_get_kind(void);
static int midi_get_engine(void);
static int midi_get_mt32_index(void);
static bool midi_activate(int engine);
static void set_controller_info(void);
static void set_input_descriptors(void);
static int add_input_descriptors(struct retro_input_descriptor* descriptors, int count, unsigned port, const struct retro_input_descriptor* source, int source_count);
static void clear_input_state(void);
static void clear_keyboard_state(void);
static void save_input_state(u8* data);
static void load_input_state(const u8* data);
static void reset_controller_devices(void);
static int get_mouse_port(void);
static int get_requested_mouse_port(void);
static unsigned resolve_controller_device(unsigned port);
static void update_controller_devices(unsigned port);
static void apply_controller_device(unsigned port, unsigned device, bool log_device);
static void release_controller_input(unsigned port);
static void poll_input(void);
static void apply_input(bool speculative, bool secondary);
static void present_frame(const u8* frame, const retro_game_geometry& geometry);
static u16 poll_gamepad(int port);
static void apply_gamepad(int port, u16 buttons);
static u16 filter_opposing(u16 buttons, u16 previous, u16 first, u16 second);
static void apply_mouse(int port, u16 dpad);
static void poll_gamepad_mouse(u16 dpad, bool& left, bool& right);
static void apply_key_mapper_pointer(void);
static u16 usage_from_retro_key(unsigned keycode);
static void key_map_set_host_chars(void);
static void key_map_load(void);
static void key_map_save(void);
static void key_map_update(void);
static void keyboard_event(bool down, unsigned keycode, uint32_t character, uint16_t key_modifiers);
static bool update_core_options_display(void);
static void check_variables(void);
static void update_floppy_drive(void);
static bool path_is_cd_content(const char* path);
static bool path_is_raw_floppy(const char* path);
static bool disk_load(const char* path);
static bool disk_add_images(const char* path, std::vector<DiskSetImage>& images, bool allow_playlist = true);
static bool disk_add_playlist(const char* path, std::vector<DiskSetImage>& images);
static bool disk_add_floppy_images(const char* path, std::vector<DiskSetImage>& images);
static bool disk_add_save_disk(const std::string& name, const char* label, const char* volume, std::vector<DiskSetImage>& images);
static unsigned disk_find_boot_floppy(void);
static int get_entry_drive(unsigned index);
static bool disk_insert(unsigned index, int drive);
static bool disk_eject(int drive);
static void disk_close_open_drive(int drive);
static void disk_sync(void);
static void disk_clear(void);
static void disk_shift_entry(int& entry, unsigned index, int delta);
static bool mount_state_media(const GT_SaveState_Media& media);
static bool mount_entries(const int* entries);
static int find_floppy_entry(u32 crc);
static int find_cdrom_entry(u32 crc);
static bool get_cdrom_crc(const char* path, u32* crc);
static void register_disk_control(void);
static bool disk_set_eject_state(bool ejected);
static bool disk_get_eject_state(void);
static unsigned disk_get_image_index(void);
static bool disk_set_image_index(unsigned index);
static unsigned disk_get_num_images(void);
static bool disk_replace_image_index(unsigned index, const struct retro_game_info* info);
static bool disk_add_image_index(void);
static bool disk_set_initial_image(unsigned index, const char* path);
static bool disk_get_image_path(unsigned index, char* path, size_t len);
static bool disk_get_image_label(unsigned index, char* label, size_t len);
static bool floppy_load_image(unsigned index, int floppy);
static bool floppy_flush(int floppy);
static void floppy_update(void);
static bool hard_disk_attach(const char* path);
static void hard_disk_update(void);
static void memory_card_load(void);
static bool memory_card_flush(void);
static void memory_card_update(void);
static void cmos_load(void);
static void cmos_save(void);
static void cmos_update(void);

static void fallback_log(enum retro_log_level level, const char *fmt, ...)
{
    (void)level;
    va_list va;
    va_start(va, fmt);
    vfprintf(stderr, fmt, va);
    va_end(va);
}

static bool IsJoypadDevice(unsigned device)
{
    return (device == RETRO_DEVICE_JOYPAD) ||
        (device == RETRO_DEVICE_TOWNS_GAMEPAD) ||
        (device == RETRO_DEVICE_TOWNS_MARTY) ||
        (device == RETRO_DEVICE_TOWNS_6_BUTTON);
}

static std::string get_file_name(const char* path, bool strip_extension)
{
    std::string name = path_filename(path);
    return strip_extension ? path_strip_extension(name) : name;
}

static std::string get_save_disk_name(const std::string& name)
{
    std::string sanitized(name.empty() ? "geartowns" : name);

    for (size_t i = 0; i < sanitized.size(); i++)
    {
        if ((unsigned char)sanitized[i] < 0x20 || strchr("<>:\"/\\|?*", sanitized[i]) != NULL)
            sanitized[i] = '_';
    }

    return sanitized;
}

unsigned retro_api_version(void)
{
    return RETRO_API_VERSION;
}

void retro_set_audio_sample(retro_audio_sample_t cb)
{
    (void)cb;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb)
{
    audio_batch_cb = cb;
}

void retro_set_input_poll(retro_input_poll_t cb)
{
    input_poll_cb = cb;
}

void retro_set_input_state(retro_input_state_t cb)
{
    input_state_cb = cb;
}

void retro_set_video_refresh(retro_video_refresh_t cb)
{
    video_cb = cb;
}

void retro_set_environment(retro_environment_t cb)
{
    environ_cb = cb;

    bool support_no_game = true;
    environ_cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &support_no_game);

    register_disk_control();
    set_controller_info();
    libretro_set_core_options(environ_cb, &categories_supported);

    frameskip_threshold_visible = true;
    gamepad_mouse_speed_visible = true;
    struct retro_core_options_update_display_callback display_callback = { update_core_options_display };
    environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK, &display_callback);
    update_core_options_display();

    ffwd_override_supported = environ_cb(RETRO_ENVIRONMENT_SET_FASTFORWARDING_OVERRIDE, NULL);

    if (!ffwd_override_supported)
    {
        struct retro_core_option_display display = { "geartowns_cdrom_fast_forward", false };
        environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
        display.key = "geartowns_cdrom_fast_forward_notification";
        environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
    }
}

void retro_init(void)
{
    struct retro_vfs_interface_info vfs_interface_info = { };
    vfs_interface_info.required_interface_version = 1;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &vfs_interface_info) && vfs_interface_info.iface)
        MediaFile::SetVfsInterface(vfs_interface_info.iface, vfs_interface_info.required_interface_version);
    else
        MediaFile::SetVfsInterface(NULL);

    if (environ_cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &logging))
        log_cb = logging.log;
    else
        log_cb = fallback_log;

    const char *dir = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &dir) && dir)
        snprintf(retro_system_directory, sizeof(retro_system_directory), "%s", dir);
    else
        snprintf(retro_system_directory, sizeof(retro_system_directory), "%s", ".");

    dir = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &dir) && dir)
        snprintf(retro_save_directory, sizeof(retro_save_directory), "%s", dir);
    else
        snprintf(retro_save_directory, sizeof(retro_save_directory), "%s", ".");

    log_cb(RETRO_LOG_INFO, "%s (%s) libretro\n", GT_TITLE, GT_VERSION);

    core = new GeartownsCore();
    core->Init();
    core->SetHardDiskMarkFolder(retro_save_directory);
    core->EnableHostHotkeys(true);
    core->LockRAMSize(true);
    core->GetRuntimeInfo(runtime_info);

    frame_buffer = new u8[GT_MAX_FRAME_BUFFER_WIDTH * GT_MAX_FRAME_BUFFER_HEIGHT * sizeof(u32)];

    clear_input_state();

    for (int i = 0; i < MAX_PADS; i++)
        apply_controller_device(i, input_device[i], false);

    libretro_supports_bitmasks = environ_cb(RETRO_ENVIRONMENT_GET_INPUT_BITMASKS, NULL);

    if (!environ_cb(RETRO_ENVIRONMENT_GET_CAN_DUPE, &libretro_supports_dupe))
        libretro_supports_dupe = false;

    if (!environ_cb(RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION, &message_interface_version))
        message_interface_version = 0;

    memset(&midi_interface, 0, sizeof(midi_interface));
    midi_supported = environ_cb(RETRO_ENVIRONMENT_GET_MIDI_INTERFACE, &midi_interface) &&
        IsValidPointer(midi_interface.output_enabled) && IsValidPointer(midi_interface.write);
    midi_output = false;

    uint64_t quirks = RETRO_SERIALIZATION_QUIRK_ENDIAN_DEPENDENT;
    environ_cb(RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS, &quirks);
}

void retro_deinit(void)
{
    if (content_loaded)
        unload_content();

    SafeDeleteArray(frame_buffer);
    SafeDeleteArray(keyboard_frame);
    keyboard_button = RETRO_DEVICE_ID_JOYPAD_L3;
    keyboard_option_top = false;
    SafeDelete(core);
    MediaFile::SetVfsInterface(NULL);

    message_interface_version = 0;
    libretro_supports_bitmasks = false;
    libretro_supports_dupe = false;
    libretro_supports_keyboard = false;
    audio_sample_count = 0;
    machine_settings.model = GT_MACHINE_AUTO;
    machine_settings.cpu_mhz = GT_MACHINE_AUTO;
    machine_settings.ram_mb = GT_MACHINE_AUTO;
    machine_settings.fpu = GT_MACHINE_AUTO;
    machine_settings.speed_mode = GT_MACHINE_AUTO;
    machine_settings.midi_card = GT_MACHINE_AUTO;
    machine_settings.prefetch = 0;
#if !defined(GT_DISABLE_DYNAREC)
    dynarec_option = -1;
#endif
    current_screen_width = 0;
    current_screen_height = 0;
    current_aspect_ratio = 0.0f;
    current_fps = 60.0f;
    aspect_ratio = 0.0f;
    frameskip_type = 0;
    frameskip_threshold = 33;
    frameskip_counter = 0;
    frameskip_changed = false;
    audio_buffer_active = false;
    ffwd_loads = false;
    ffwd_notification = true;
    ffwd_override_active = false;
    ffwd_message_frames = FFWD_MESSAGE_FRAMES;
    allow_up_down = false;
    mouse_sensitivity = 5;
    gamepad_mouse = GT_GAMEPAD_MOUSE_OFF;
    gamepad_mouse_speed = 5;
    disk_initial_index = 0;
    disk_initial_path.clear();
    floppy_drive = 0;
    floppy_multidrive = false;
    save_disk = false;
    cmos_shared = true;
    cmos_shared_active = false;
    cmos_path.clear();

    reset_controller_devices();
    clear_input_state();
}

void retro_reset(void)
{
    log_cb(RETRO_LOG_DEBUG, "Resetting...\n");

    check_variables();
    cmos_save();
    core->SetBootDevice(boot_device);
    core->ResetMedia();
    report_machine();
    clear_input_state();
}

void retro_set_controller_port_device(unsigned port, unsigned device)
{
    if (port >= MAX_PADS)
    {
        if (log_cb)
            log_cb(RETRO_LOG_DEBUG, "retro_set_controller_port_device invalid port number: %u\n", port);

        return;
    }

    if (device == RETRO_DEVICE_MOUSE)
        device = RETRO_DEVICE_TOWNS_MOUSE;

    int mouse_port = get_requested_mouse_port();

    if ((device == RETRO_DEVICE_TOWNS_MOUSE) && (mouse_port >= 0) && (mouse_port != (int)port))
    {
        if (log_cb)
            log_cb(RETRO_LOG_WARN, "Only one mouse is supported, controller port %u is unplugged\n", port + 1);

        device = RETRO_DEVICE_NONE;
    }

    requested_device[port] = device;
    update_controller_devices(port);
}

void retro_get_system_info(struct retro_system_info *info)
{
    memset(info, 0, sizeof(*info));
    info->library_name     = GT_TITLE;
    info->library_version  = GT_VERSION;
    info->need_fullpath    = true;
    info->block_extract    = true;
    info->valid_extensions = "cue|chd|iso|zip|d77|d88|hdm|xdf|img|mfm|bin|m3u|hdd|h0|h1|h2|h3|h4|h5|h6";
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
    get_system_av_info(info);
    current_fps = (float)info->timing.fps;
}

static bool speculative_frame(int av_enable)
{
    if (av_enable & RETRO_AV_ENABLE_HARD_DISABLE_AUDIO)
        return true;

    if (av_enable & RETRO_AV_ENABLE_AUDIO)
        return false;

    int context = RETRO_SAVESTATE_CONTEXT_NORMAL;
    return environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context) &&
        ((context == RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE) ||
        (context == RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_BINARY));
}

void retro_run(void)
{
    bool core_options_updated = false;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &core_options_updated) && core_options_updated)
        check_variables();

    if (frameskip_changed)
        update_frameskip();

    if (controller_notice_pending)
    {
        controller_notice_pending = false;
        report_controllers();
    }

    int av_enable = 0;

    if (!environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av_enable))
        av_enable = RETRO_AV_ENABLE_VIDEO | RETRO_AV_ENABLE_AUDIO;

    bool speculative = speculative_frame(av_enable);
    poll_input();
    apply_input(speculative, (av_enable & RETRO_AV_ENABLE_HARD_DISABLE_AUDIO) != 0);

    bool render = (av_enable & RETRO_AV_ENABLE_VIDEO) != 0;
    bool visible = render;

    if (render && frameskip_type > 0 && audio_buffer_active)
    {
        bool skip = frameskip_type == 1 ? audio_buffer_underrun : audio_buffer_occupancy < frameskip_threshold;

        if (skip && frameskip_counter < FRAMESKIP_MAX)
        {
            render = false;
            frameskip_counter++;
        }
        else
            frameskip_counter = 0;
    }

    audio_sample_count = 0;
    bool powered = core->IsPoweredOn();

    bool fast = false;
    if (!environ_cb(RETRO_ENVIRONMENT_GET_FASTFORWARDING, &fast))
        fast = false;

    bool hidden = (av_enable & (RETRO_AV_ENABLE_AUDIO | RETRO_AV_ENABLE_VIDEO)) == 0;
    bool restored = (midi_restores & 1) != 0;
    bool discard_midi = speculative || (hidden && !fast && !restored);
    MidiOut* midi = core->GetAudio()->GetMidiOut();
    MidiOut::MidiOut_Capture capture = midi->GetCapture();

    if (discard_midi)
        midi->SetCapture(MidiOut::MIDI_OUT_CAPTURE_OFF);
    else
        midi_begin_frame(av_enable, fast);

    GT_Run_Result result = core->RunToFrame(frame_buffer, audio_buf, &audio_sample_count, render);

    if (discard_midi)
        midi->SetCapture(capture);
    else
        midi_end_frame(av_enable, audio_sample_count / 2);

    update_load_ffwd(visible, result);
    key_map_update();
    floppy_update();

    if (!speculative)
        hard_disk_update();

    memory_card_update();
    cmos_update();

    if (powered && !core->IsPoweredOn())
    {
        show_message("Powered off by software", 2, RETRO_LOG_INFO);
        log_cb(RETRO_LOG_INFO, "Powered off by software\n");
        environ_cb(RETRO_ENVIRONMENT_SHUTDOWN, NULL);
    }

    retro_system_av_info info;
    get_system_av_info(&info);
    bool fps_changed = fabsf((float)info.timing.fps - current_fps) > 0.1f;
    bool geometry_changed = ((int)info.geometry.base_width != current_screen_width) ||
                            ((int)info.geometry.base_height != current_screen_height) ||
                            (info.geometry.aspect_ratio != current_aspect_ratio);

    if (fps_changed || geometry_changed)
    {
        current_screen_width = info.geometry.base_width;
        current_screen_height = info.geometry.base_height;
        current_aspect_ratio = info.geometry.aspect_ratio;
        current_fps = (float)info.timing.fps;

        if (fps_changed)
        {
            log_cb(RETRO_LOG_INFO, "Refresh rate changed to %.2f Hz\n", current_fps);
            environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &info);

            if (frameskip_type > 0)
                frameskip_changed = true;
        }
        else
        {
            environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &info.geometry);
        }
    }

    present_frame((render || !libretro_supports_dupe) ? frame_buffer : NULL, info.geometry);

    if (core->GetKeyMapper()->IsOpen())
    {
        int frames = MIN((int)(GT_AUDIO_SAMPLE_RATE / current_fps), GT_AUDIO_BUFFER_SIZE / 2);
        memset(audio_buf, 0, (size_t)frames * 2 * sizeof(s16));
        audio_sample_count = frames * 2;
    }

    if (audio_sample_count > 0)
        audio_batch_cb(audio_buf, audio_sample_count / 2);
}

bool retro_load_game(const struct retro_game_info *info)
{
    return load_content((info && info->path) ? info->path : "");
}

void retro_unload_game(void)
{
    unload_content();
}

unsigned retro_get_region(void)
{
    return RETRO_REGION_NTSC;
}

bool retro_load_game_special(unsigned game_type, const struct retro_game_info *info, size_t num_info)
{
    UNUSED(game_type);
    UNUSED(info);
    UNUSED(num_info);
    return false;
}

size_t retro_serialize_size(void)
{
    return savestate_size > 0 ? savestate_size + INPUT_STATE_SIZE : 0;
}

bool retro_serialize(void *data, size_t size)
{
    u8* buffer = reinterpret_cast<u8*>(data);
    size_t core_size = savestate_size;

    if ((savestate_size == 0) || (size < savestate_size + INPUT_STATE_SIZE) || !core->SaveState(buffer, core_size) ||
        (core_size != savestate_size))
        return false;

    save_input_state(buffer + savestate_size);
    return true;
}

static size_t get_state_core_size(const u8* buffer, size_t size)
{
    if (!IsValidPointer(buffer) || (savestate_size == 0) || (size < INPUT_STATE_SIZE))
        return 0;

    const size_t pcm16_size = 100;
    const size_t held_size = I8253_COUNTER_COUNT * sizeof(u16);
    const size_t uart_size = 2 * I8251_FIFO_SIZE + 11 * sizeof(u8) + 3 * sizeof(bool) + sizeof(u64);
    const size_t older_uart_size = 5 * sizeof(u8) + 2 * sizeof(bool) + sizeof(u64);
    static const struct
    {
        u32 version;
        size_t added;
    } layouts[] = {
        { GT_SAVESTATE_SERIAL_VERSION, uart_size + sizeof(u8) + sizeof(bool) },
        { GT_SAVESTATE_PREFETCH_VERSION, sizeof(bool) + sizeof(u8) + 2 * sizeof(u32) + I386_PREFETCH_SIZE },
        { GT_SAVESTATE_8253_HELD_VERSION, 2 * held_size },
        { GT_SAVESTATE_MIDI_VERSION, sizeof(bool) },
        { GT_SAVESTATE_TSC_VERSION, sizeof(u64) + sizeof(u32) },
        { GT_SAVESTATE_TLB_VERSION, I386_TLB_SIZE * (2 * sizeof(u32) + sizeof(u8)) },
        { GT_SAVESTATE_LINES_VERSION, I386_BUS_LINES / 2 * sizeof(u32) },
        { 34, 4 * sizeof(u64) + 2 * sizeof(u8) + 2 * sizeof(bool) },
        { 33, 2 * sizeof(u64) + sizeof(u8) + sizeof(u32) },
        { GT_SAVESTATE_8254_VERSION, 2 * I8253_COUNTER_COUNT * (2 * sizeof(u64) + sizeof(u8) + 2 * sizeof(bool)) },
        { 31, pcm16_size + sizeof(s8) + sizeof(u8) },
        { 30, 2 * sizeof(bool) + sizeof(u32) + 2 * sizeof(u64) },
        { 29, k_memory_backup_ram_size / 2 },
        { 28, sizeof(u8) },
        { 27, sizeof(u32) },
        { 26, 3 * sizeof(u64) },
        { GT_SAVESTATE_MIN_VERSION, 0 }
    };

    size_t core_size = savestate_size;
    u32 max_version = GT_SAVESTATE_VERSION;

    for (size_t i = 0; i < sizeof(layouts) / sizeof(layouts[0]); i++)
    {
        GT_SaveState_Header_Libretro header;
        if (core_size < sizeof(header))
            return 0;

        if (core_size <= size - INPUT_STATE_SIZE)
        {
            memcpy(&header, buffer + core_size - sizeof(header), sizeof(header));
            if ((header.magic == GT_SAVESTATE_MAGIC) && (header.version >= layouts[i].version) &&
                (header.version <= max_version))
                return core_size;
        }

        size_t added = layouts[i].added;
        if (core->GetMachineConfig().midi_card)
        {
            if (layouts[i].version == GT_SAVESTATE_MIDI_VERSION)
                return 0;
            if (layouts[i].version == GT_SAVESTATE_8253_HELD_VERSION)
                added += held_size;
            if (layouts[i].version == GT_SAVESTATE_SERIAL_VERSION)
                added += MIDI_CARD_OUTPUTS * (uart_size - older_uart_size);
        }

        if (added > core_size)
            return 0;

        core_size -= added;
        max_version = layouts[i].version - 1;
    }

    return 0;
}

bool retro_unserialize(const void *data, size_t size)
{
    const u8* buffer = reinterpret_cast<const u8*>(data);
    size_t core_size = get_state_core_size(buffer, size);

    if (core_size == 0)
        return false;

    GT_SaveState_Media media = {};
    bool loaded = core->LoadState(buffer, core_size, &media);

    if (!loaded && media.valid)
    {
        int entries[DISK_DRIVE_COUNT];
        bool ejected = disk_ejected;
        int drive = open_drive;
        int entry = open_entry;
        memcpy(entries, drive_entry, sizeof(entries));
        loaded = mount_state_media(media) && core->LoadState(buffer, core_size);

        if (loaded)
            disk_sync();
        else
        {
            mount_entries(entries);
            disk_ejected = ejected;
            open_drive = drive;
            open_entry = entry;
        }
    }

    if (loaded)
    {
        load_input_state(buffer + core_size);
        core->GetKeyMap()->Resync();

        if (is_normal_state_load())
        {
            core->ResetLoadDetection();
            set_ffwd_override(false);
            midi_restores |= 1;

            if (midi_output || core->GetAudio()->GetMidiSynth()->IsActive())
                core->GetAudio()->GetMidiOut()->Sync();
        }

        bool changed = core->GetHardDiskStateChanges() != 0;

        if (changed && !hard_disk_state_warned)
        {
            log_cb(RETRO_LOG_WARN, "The hard disk changed since this state was saved\n");
            show_message("The hard disk changed since this state was saved", 3, RETRO_LOG_WARN);
        }

        hard_disk_state_warned = changed;
        bool card_changed = core->IsMemoryCardStateChanged();

        if (card_changed && !memory_card_state_warned)
        {
            log_cb(RETRO_LOG_WARN, "The IC memory card changed since this state was saved\n");
            show_message("The IC memory card changed since this state was saved", 3, RETRO_LOG_WARN);
        }

        memory_card_state_warned = card_changed;
    }

    return loaded;
}

void *retro_get_memory_data(unsigned id)
{
    switch (id)
    {
        case RETRO_MEMORY_SAVE_RAM:
            return cmos_shared_active ? NULL : core->GetMemory()->GetCMOS();
        case RETRO_MEMORY_SYSTEM_RAM:
            return core->GetMemory()->GetWorkingRAM();
        case RETRO_MEMORY_VIDEO_RAM:
            return core->GetMemory()->GetVideoRAM();
    }

    return NULL;
}

size_t retro_get_memory_size(unsigned id)
{
    switch (id)
    {
        case RETRO_MEMORY_SAVE_RAM:
            return cmos_shared_active ? 0 : GT_CMOS_SIZE;
        case RETRO_MEMORY_SYSTEM_RAM:
            return core->GetMemory()->GetWorkingRAMSize();
        case RETRO_MEMORY_VIDEO_RAM:
            return core->GetMemory()->GetVideoRAMSize();
    }

    return 0;
}

void retro_cheat_reset(void)
{
}

void retro_cheat_set(unsigned index, bool enabled, const char *code)
{
    (void)index;
    (void)enabled;
    (void)code;
}

static bool load_content(const char* path)
{
    enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;

    if (!environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt))
    {
        log_cb(RETRO_LOG_ERROR, "XRGB8888 is not supported.\n");
        return false;
    }

    check_variables();

    if (frameskip_type > 0)
        frameskip_changed = true;

    snprintf(retro_game_path, sizeof(retro_game_path), "%s", path);
    log_cb(RETRO_LOG_INFO, "Loading %s\n", path[0] != 0 ? path : "no content");

    if (!load_bios())
    {
        unload_content();
        return false;
    }

    check_bios();
    midi_scan();
    set_machine_config();
    disk_clear();
    clear_input_state();

    if (!disk_load(path))
    {
        unload_content();
        return false;
    }

    core->LatchAutoMedia();
    cmos_load();
    memory_card_load();
    core->SetBootDevice(boot_device);

    if (!core->PowerOn())
    {
        log_cb(RETRO_LOG_ERROR, "Unable to power on the machine\n");
        unload_content();
        return false;
    }

    report_machine();
    key_map_load();
    content_loaded = true;
    midi_notified = false;
    midi_restores = 0;

    if (!core->GetMaxSaveStateSize(savestate_size))
        savestate_size = 0;

    log_cb(RETRO_LOG_INFO, "Save state size: %zu bytes\n", savestate_size);
    disk_sync();

    struct retro_memory_descriptor descriptors[8] = {};
    unsigned count = 0;
    u8* ram = core->GetMemory()->GetWorkingRAM();
    u32 ram_size = core->GetMemory()->GetWorkingRAMSize();

    for (u32 start = 0; (start < ram_size) && (count < sizeof(descriptors) / sizeof(descriptors[0])); count++)
    {
        u32 length = 1;

        while (length * 2 <= ram_size - start)
            length *= 2;

        descriptors[count].flags = RETRO_MEMDESC_SYSTEM_RAM;
        descriptors[count].ptr = ram + start;
        descriptors[count].start = start;
        descriptors[count].len = length;
        start += length;
    }

    struct retro_memory_map memory_map = { descriptors, count };
    environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &memory_map);

    bool achievements = true;
    environ_cb(RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS, &achievements);

    core->GetRuntimeInfo(runtime_info);

    struct retro_keyboard_callback keyboard = { keyboard_event };
    libretro_supports_keyboard = environ_cb(RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK, &keyboard);
    show_message("Turn on Game Focus to use the keyboard and mouse (Scroll Lock by default)", 3, RETRO_LOG_INFO);

    return true;
}

static void unload_content(void)
{
    if (midi_output)
    {
        MidiOut* midi = core->GetAudio()->GetMidiOut();
        midi->Silence();
        midi_write(midi);
        midi_output = false;
    }

    for (int i = 0; i < FDC_DRIVES; i++)
    {
        if (!floppy_flush(i))
            log_cb(RETRO_LOG_ERROR, "Unable to save the floppy %d changes\n", i + 1);

        core->EjectFloppy(i);
    }

    if (!core->FlushHardDisks())
        log_cb(RETRO_LOG_ERROR, "Unable to save the hard disk changes\n");

    if (!memory_card_flush())
        log_cb(RETRO_LOG_ERROR, "Unable to save the IC memory card changes\n");

    core->EjectMemoryCard();
    cmos_save();
    cmos_shared_active = false;
    set_ffwd_override(false);
    core->GetKeyMapper()->Close();
    core->GetVirtualKeyboard()->Close();
    key_map_save();
    key_map_path.clear();
    global_key_map_path.clear();
    core->EjectMedia();
    core->PowerOff();

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        core->DetachHardDisk(i);
        hard_disk_working_path[i].clear();
    }

    hard_disk_idle_flush.Reset();
    hard_disk_state_warned = false;
    memory_card_path.clear();
    memory_card_idle_flush.Reset();
    memory_card_state_warned = false;
    disk_clear();
    clear_input_state();

    content_loaded = false;
    retro_game_path[0] = 0;
    savestate_size = 0;
    current_fps = 60.0f;
    memset(frame_buffer, 0, GT_MAX_FRAME_BUFFER_WIDTH * GT_MAX_FRAME_BUFFER_HEIGHT * sizeof(u32));
}

static bool load_bios_folder(const char* folder, bool any_set)
{
    if (!core->LoadBios(folder))
        return false;

    return any_set || (!core->GetPendingMachineReport().fallback &&
        (core->GetFirmwareSource(core->GetPendingMachineConfig().model).type != GT_FIRMWARE_SOURCE_OTHER_SET));
}

static bool load_bios(void)
{
    std::string directory(retro_system_directory);
    append_path_component(directory, "geartowns");

    if (load_bios_folder(directory.c_str(), false) || load_bios_folder(retro_system_directory, false) ||
        load_bios_folder(directory.c_str(), true) || load_bios_folder(retro_system_directory, true))
        return true;

    log_cb(RETRO_LOG_INFO, "FM Towns firmware is searched in %s and %s, their subfolders and the MAME zips there\n",
        directory.c_str(), retro_system_directory);

    static char message[256];
    snprintf(message, sizeof(message), "No FM Towns firmware found for the %s",
        k_machine_profiles[core->GetPendingMachineConfig().model].name);
    show_message(message, 3, RETRO_LOG_ERROR);
    log_cb(RETRO_LOG_ERROR, "%s\n", message);
    return false;
}

static void check_bios(void)
{
    std::string unknown;
    Firmware* firmware = core->GetFirmware();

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

    const GT_Firmware_Source& source = firmware->GetSource();
    const char* model = k_machine_profiles[core->GetPendingMachineConfig().model].name;
    static char message[256];

    if (!unknown.empty())
        snprintf(message, sizeof(message), "Unknown firmware for the %s: %s", model, unknown.c_str());
    else if (source.type == GT_FIRMWARE_SOURCE_OTHER_SET)
        snprintf(message, sizeof(message), "Firmware made for another model: %s on the %s",
            k_firmware_sets[source.set].description, model);
    else
        return;

    show_message(message, 2, RETRO_LOG_WARN);
    log_cb(RETRO_LOG_WARN, "%s\n", message);
}

static void set_machine_config(void)
{
    core->SetMachineSettings(machine_settings);

    if (floppy_drive == 1 && core->GetPendingMachineConfig().floppy_drives < 2)
        log_cb(RETRO_LOG_WARN, "The machine has one floppy drive, disk control uses Floppy 1\n");
}

static void report_machine(void)
{
    controller_notice_pending = true;

    const GT_Machine_Config& config = core->GetMachineConfig();
    const GT_Machine_Report& report = core->GetMachineReport();
    bool disk = report.model == GT_MACHINE_SOURCE_FLOPPY;
    GT_Floppy_Notice floppy;
    bool floppy_notice = core->GetFloppyNotice(floppy);
    bool warning = (report.warning_count > 0) || floppy.warning;
    const char* title = IsValidPointer(report.title) ? report.title : "1.44 MB floppy disk";
    const char* origin = IsValidPointer(report.title) ? "game database" : "Auto";
    char source[256] = "";

    if (report.model == GT_MACHINE_SOURCE_DATABASE)
        snprintf(source, sizeof(source), " (Auto: game database, %s)", report.title);
    else if (disk)
        snprintf(source, sizeof(source), " (Auto: 1.44 MB floppy disk)");
    else if (report.model == GT_MACHINE_SOURCE_DEFAULT)
        snprintf(source, sizeof(source), " (Auto: not in the game database)");

    char cpu[96];
    get_machine_cpu_text(config, cpu, sizeof(cpu));
    log_cb(RETRO_LOG_INFO, "Machine: %s, %s, %u MB RAM, %d floppy drives%s\n", k_machine_profiles[config.model].name,
        cpu, config.ram_size / (1024 * 1024), config.floppy_drives, source);

    for (int i = 0; i < report.warning_count; i++)
        log_cb(RETRO_LOG_WARN, "%s\n", report.warnings[i]);

    for (int i = 0; i < floppy.line_count; i++)
        log_cb(floppy.warning ? RETRO_LOG_WARN : RETRO_LOG_INFO, "%s\n", floppy.lines[i]);

    char choices[256];
    get_machine_choices(config, report, choices, sizeof(choices));

    if ((!IsValidPointer(report.title) && !disk) || ((choices[0] == 0) && (report.warning_count == 0) && !floppy_notice))
        return;

    static char message[1024];

    if (choices[0])
        snprintf(message, sizeof(message), "%s: %s (%s)", title, choices, origin);
    else
        snprintf(message, sizeof(message), "%s (%s)", title, origin);

    for (int i = 0; i < report.warning_count; i++)
    {
        strncat_fit(message, ". ", sizeof(message));
        strncat_fit(message, report.warnings[i], sizeof(message));
    }

    for (int i = 0; i < floppy.line_count; i++)
    {
        strncat_fit(message, ". ", sizeof(message));
        strncat_fit(message, floppy.lines[i], sizeof(message));
    }

    show_message(message, 2, warning ? RETRO_LOG_WARN : RETRO_LOG_INFO);
}

// Runs on the first frame after load or reset, once the frontend has set the port devices
static void report_controllers(void)
{
    const GT_Machine_Report& report = core->GetMachineReport();
    char ports[256] = "";
    char value[64];

    for (int i = 0; i < MAX_PADS; i++)
    {
        GT_Controller_Type wanted = GT_CONTROLLER_NONE;
        GT_Controller_Type type = core->GetInput()->GetControllerType(i);

        if (!core->GetDatabaseController(i, wanted) || (type == wanted) ||
            ((wanted == GT_CONTROLLER_ORIGINAL_GAMEPAD) && (type == GT_CONTROLLER_MARTY_GAMEPAD)))
            continue;

        snprintf(value, sizeof(value), "%sset port %d to %s", ports[0] ? ", " : "", i + 1,
            get_controller_type_name(wanted));
        strncat_fit(ports, value, sizeof(ports));
    }

    if (!ports[0])
        return;

    static char message[512];
    snprintf(message, sizeof(message), "%s: %s", IsValidPointer(report.title) ? report.title : "Game database", ports);
    log_cb(RETRO_LOG_INFO, "%s\n", message);
    show_message(message, 1, RETRO_LOG_INFO);
}

static const char* get_controller_type_name(GT_Controller_Type type)
{
    switch (type)
    {
        case GT_CONTROLLER_ORIGINAL_GAMEPAD:
            return "Original gamepad";
        case GT_CONTROLLER_MARTY_GAMEPAD:
            return "Marty gamepad";
        case GT_CONTROLLER_6_BUTTON_GAMEPAD:
            return "6 button gamepad";
        case GT_CONTROLLER_MOUSE:
            return "Mouse";
        default:
            return "Unplugged";
    }
}

static void show_message(const char* message, unsigned priority, enum retro_log_level level, unsigned duration)
{
    if (message_interface_version >= 1)
    {
        struct retro_message_ext msg = {};
        msg.msg = message;
        msg.duration = duration > 0 ? duration : (level == RETRO_LOG_INFO ? 4000 : 7000);
        msg.priority = priority;
        msg.level = level;
        msg.target = RETRO_MESSAGE_TARGET_OSD;
        msg.type = RETRO_MESSAGE_TYPE_NOTIFICATION;
        msg.progress = -1;
        environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &msg);
        return;
    }

    struct retro_message msg = {};
    msg.msg = message;
    msg.frames = duration > 0 ? (duration * 60) / 1000 : 360;
    environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &msg);
}

static void present_frame(const u8* frame, const retro_game_geometry& geometry)
{
    int width = (int)geometry.base_width;
    int height = (int)geometry.base_height;
    VirtualKeyboard* keyboard = core->GetVirtualKeyboard();

    if (frame && keyboard->IsOpen() && width > 0 && height > 0)
    {
        if (!IsValidPointer(keyboard_frame))
            keyboard_frame = new u32[GT_MAX_FRAME_BUFFER_WIDTH * GT_MAX_FRAME_BUFFER_HEIGHT];

        int step_x = (runtime_info.screen_width << 16) / width;
        for (int y = 0; y < height; y++)
        {
            int line = (y * runtime_info.screen_height) / height;
            const u32* source = (const u32*)frame + line * runtime_info.screen_width;
            u32* row = keyboard_frame + y * width;
            if (width == runtime_info.screen_width)
                memcpy(row, source, width * sizeof(u32));
            else
            {
                int offset = step_x / 2;
                for (int x = 0; x < width; x++, offset += step_x)
                    row[x] = source[offset >> 16];
            }
        }

        int panel = (height * VirtualKeyboard::Height + VirtualKeyboard::ScreenHeight / 2) / VirtualKeyboard::ScreenHeight;
        int top = keyboard->IsTop() ? 0 : height - panel;
        keyboard->Render();
        keyboard->GetCanvas().Blend(keyboard_frame + top * width, width, panel);
        frame = (const u8*)keyboard_frame;
    }

    video_cb(frame, width, height, width * sizeof(u32));
}

static int keyboard_output_size(int size, int minimum, int maximum)
{
    if (size <= 0 || size >= minimum)
        return size;

    int scaled = size * ((minimum + size - 1) / size);
    return scaled <= maximum ? scaled : minimum;
}

static void get_system_av_info(struct retro_system_av_info* info)
{
    core->GetRuntimeInfo(runtime_info);

    info->geometry.base_width   = runtime_info.screen_width;
    info->geometry.base_height  = runtime_info.screen_height;
    if (core->GetVirtualKeyboard()->IsOpen())
    {
        info->geometry.base_width = keyboard_output_size(runtime_info.screen_width, VirtualKeyboard::Width,
            GT_MAX_FRAME_BUFFER_WIDTH);
        info->geometry.base_height = keyboard_output_size(runtime_info.screen_height, VirtualKeyboard::ScreenHeight,
            GT_MAX_FRAME_BUFFER_HEIGHT);
    }
    info->geometry.max_width    = GT_MAX_FRAME_BUFFER_WIDTH;
    info->geometry.max_height   = GT_MAX_FRAME_BUFFER_HEIGHT;
    info->geometry.aspect_ratio = aspect_ratio == 0.0f ?
        (float)runtime_info.display_width / (float)runtime_info.display_height : aspect_ratio;
    info->timing.fps            = 1000.0f / runtime_info.frame_time;
    info->timing.sample_rate    = GT_AUDIO_SAMPLE_RATE;
}

static void audio_buffer_status(bool active, unsigned occupancy, bool underrun_likely)
{
    audio_buffer_active = active;
    audio_buffer_occupancy = occupancy;
    audio_buffer_underrun = underrun_likely;
}

static void update_frameskip(void)
{
    struct retro_audio_buffer_status_callback callback = { audio_buffer_status };
    unsigned latency = 0;
    frameskip_changed = false;
    frameskip_counter = 0;
    audio_buffer_active = false;

    if (frameskip_type > 0 && environ_cb(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, &callback))
    {
        latency = (unsigned)ceilf(6.0f * 1000.0f / current_fps);
        latency = ((latency + 31) / 32) * 32;
    }
    else
        environ_cb(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, NULL);

    environ_cb(RETRO_ENVIRONMENT_SET_MINIMUM_AUDIO_LATENCY, &latency);
}

static void update_load_ffwd(bool visible, GT_Run_Result result)
{
    if (!ffwd_loads || !visible)
        return;

    bool loading = (result == GT_RUN_FRAME_READY) && core->UpdateLoadDetection();

    if (!ffwd_override_active && (ffwd_message_frames < FFWD_MESSAGE_FRAMES))
        ffwd_message_frames++;

    if (loading == ffwd_override_active)
        return;

    bool fastforwarding = false;

    if (loading && environ_cb(RETRO_ENVIRONMENT_GET_FASTFORWARDING, &fastforwarding) && fastforwarding)
        return;

    set_ffwd_override(loading);

    if (loading && ffwd_notification && (ffwd_message_frames >= FFWD_MESSAGE_FRAMES))
        show_message("Fast forwarding CD-ROM load", 1, RETRO_LOG_INFO, 2000);

    ffwd_message_frames = 0;
}

static void set_ffwd_override(bool enabled)
{
    if (enabled == ffwd_override_active)
        return;

    struct retro_fastforwarding_override ffwd = { 0.0f, enabled, false, false };
    environ_cb(RETRO_ENVIRONMENT_SET_FASTFORWARDING_OVERRIDE, &ffwd);
    ffwd_override_active = enabled;
}

static bool is_normal_state_load(void)
{
    enum retro_savestate_context context = RETRO_SAVESTATE_CONTEXT_UNKNOWN;

    if (environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context))
        return context == RETRO_SAVESTATE_CONTEXT_NORMAL;

    int av_enable = 0;

    if (environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av_enable))
        return (av_enable & RETRO_AV_ENABLE_FAST_SAVESTATES) == 0;

    return true;
}

// The frames RetroArch throws away for runahead have their audio off, and their MIDI goes with it. RetroArch rewinds
// with ordinary loads, so loads before two frames in a row are a rewind and play no notes
static void midi_begin_frame(int av_enable, bool fast)
{
    MidiOut* midi = core->GetAudio()->GetMidiOut();
    MidiSynth* synth = core->GetAudio()->GetMidiSynth();
    bool fitted = core->GetAudio()->GetMidiCard()->IsFitted();
    bool wanted = fitted && midi_builtin;
    bool output = fitted && !wanted && midi_supported && midi_interface.output_enabled();
    bool rewinding = midi_restores == 3;
    midi_restores = (u8)((midi_restores & 1) << 1);

    if (synth->IsOpen(GT_MIDI_ENGINE_MT32) && (midi_get_mt32_index() != midi_host.GetMT32Index()))
        midi_activate(GT_MIDI_ENGINE_MT32);

    int engine = wanted ? midi_get_engine() : GT_MIDI_ENGINE_NONE;
    synth->SetEngine(midi_activate(engine) ? engine : GT_MIDI_ENGINE_NONE);
    bool builtin = synth->IsActive();

    if (output != midi_output)
    {
        midi_output = output;
        midi->ForgetSynth();

        if (output)
            midi->Sync();
        else
            midi->Clear();
    }

    if (midi->TakeReset())
    {
        midi_notified = false;

        if (builtin)
            synth->Reset();
        else if (output)
            midi->Sync();
    }

    bool enabled = (output || builtin) && ((av_enable & RETRO_AV_ENABLE_AUDIO) != 0);
    MidiOut::MidiOut_Capture_Change change = midi->UpdateCapture(enabled, fast || rewinding, builtin);

    if (change == MidiOut::MIDI_OUT_CAPTURE_SILENCE)
        midi->Silence();
    else if (change == MidiOut::MIDI_OUT_CAPTURE_SYNC)
        midi->Sync();
}

static void midi_end_frame(int av_enable, int frame_samples)
{
    MidiOut* midi = core->GetAudio()->GetMidiOut();

    bool builtin = core->GetAudio()->GetMidiSynth()->IsActive();

    if (midi->HasPlayed() && !midi_output && !builtin && !midi_notified && (midi_builtin || midi_supported))
    {
        midi_notified = true;

        if (!midi_builtin)
            show_message("This game plays MIDI music. Turn on MIDI output in Settings > Audio > MIDI", 4,
                RETRO_LOG_INFO);
        else if (midi_get_kind() == GT_MIDI_SYNTH_MT32)
            show_message("This game plays MT-32 music. Put MT-32 ROMs in <system>/geartowns/mt32", 4, RETRO_LOG_INFO);
        else
            show_message("This game plays General MIDI music. Put a sound bank (.sf2) in <system>/geartowns/soundfonts", 4,
                RETRO_LOG_INFO);
    }

    if (midi_output)
        midi_write(midi);
    else if (!builtin)
        midi->Clear();

    if ((av_enable & RETRO_AV_ENABLE_AUDIO) != 0)
        midi_frame_base += (u64)MAX(frame_samples, 0);
}

static void midi_write(MidiOut* midi)
{
    int count = midi->GetMessageCount();
    const MidiOut::MidiOut_Message* messages = midi->GetMessages();
    const u8* data = midi->GetData();

    for (int i = 0; i < count; i++)
    {
        const MidiOut::MidiOut_Message& message = messages[i];
        u64 sample = message.offset == k_midi_out_immediate ? midi_frame_base : midi_frame_base + message.offset;
        u32 delta = 0;

        if (sample > midi_last_sample)
        {
            delta = (u32)MIN(((sample - midi_last_sample) * 1000000ULL) / GT_AUDIO_SAMPLE_RATE, (u64)0xFFFFFFFF);
            midi_last_sample = sample;
        }

        for (int j = 0; j < message.size; j++)
            midi_interface.write(data[message.data + j], j == 0 ? delta : 0);
    }

    if (count > 0)
    {
        if (IsValidPointer(midi_interface.flush))
            midi_interface.flush();

        midi->Clear();
    }
}

static void midi_create_folders(const std::string& mt32, const std::string& soundfonts)
{
    if (!MidiSynth::IsAvailable(GT_MIDI_ENGINE_MT32) && !MidiSynth::IsAvailable(GT_MIDI_ENGINE_SOUNDFONT))
        return;

    std::string parent(retro_system_directory);
    append_path_component(parent, "geartowns");
    MediaFile::MakeDirectory(parent.c_str());

    if (MidiSynth::IsAvailable(GT_MIDI_ENGINE_MT32))
        MediaFile::MakeDirectory(mt32.c_str());

    if (MidiSynth::IsAvailable(GT_MIDI_ENGINE_SOUNDFONT))
        MediaFile::MakeDirectory(soundfonts.c_str());
}

static void midi_scan(void)
{
    MidiSynth* synth = core->GetAudio()->GetMidiSynth();
    std::string mt32(retro_system_directory);
    std::string soundfonts(retro_system_directory);
    append_path_component(mt32, "geartowns");
    append_path_component(mt32, "mt32");
    append_path_component(soundfonts, "geartowns");
    append_path_component(soundfonts, "soundfonts");
    std::vector<std::string> mt32_folders;
    std::vector<std::string> soundfont_folders;
    std::string previous = midi_host.GetSoundFont();

    if (retro_system_directory[0] != 0)
    {
        midi_create_folders(mt32, soundfonts);
        mt32_folders.push_back(mt32);
        mt32_folders.push_back(retro_system_directory);
        soundfont_folders.push_back(soundfonts);
    }

    midi_host.ScanMT32(mt32_folders);
    midi_host.FindSoundFont(soundfont_folders);

    for (int i = 0; i < midi_host.GetMT32Count(); i++)
        log_cb(RETRO_LOG_INFO, "MT-32 ROMs: %s\n", midi_host.GetMT32(i).name);

    if (synth->IsOpen(GT_MIDI_ENGINE_MT32))
        synth->CloseMT32();

    if (midi_host.GetSoundFont() != previous)
        synth->CloseSoundFont();
}

static int midi_get_kind(void)
{
    int kind = midi_music >= 0 ? midi_music : core->GetDatabaseMidiSynth();

    if (kind < 0)
        kind = core->GetAudio()->GetMidiOut()->GetDetected();

    return kind >= 0 ? kind : GT_MIDI_SYNTH_GM;
}

static int midi_get_engine(void)
{
    int engine = midi_get_kind() == GT_MIDI_SYNTH_MT32 ? GT_MIDI_ENGINE_MT32 : GT_MIDI_ENGINE_SOUNDFONT;
    bool mt32 = midi_host.IsAvailable(GT_MIDI_ENGINE_MT32);
    bool soundfont = midi_host.IsAvailable(GT_MIDI_ENGINE_SOUNDFONT);

    if ((engine == GT_MIDI_ENGINE_MT32) && !mt32)
        engine = soundfont ? GT_MIDI_ENGINE_SOUNDFONT : GT_MIDI_ENGINE_NONE;
    else if ((engine == GT_MIDI_ENGINE_SOUNDFONT) && !soundfont)
        engine = mt32 ? GT_MIDI_ENGINE_MT32 : GT_MIDI_ENGINE_NONE;

    return engine;
}

static int midi_get_mt32_index(void)
{
    return midi_host.FindMT32(midi_mt32_model);
}

static bool midi_activate(int engine)
{
    MidiSynth* synth = core->GetAudio()->GetMidiSynth();

    if (engine == GT_MIDI_ENGINE_MT32)
    {
        int index = midi_get_mt32_index();

        if (synth->IsOpen(engine) && (index == midi_host.GetMT32Index()))
            return true;

        MidiSynthHost::MidiSynthHost_Open result = midi_host.OpenMT32(synth, index);

        if (result == MidiSynthHost::MIDI_SYNTH_HOST_OPENED)
            log_cb(RETRO_LOG_INFO, "Built-in MT-32: %s\n", midi_host.GetMT32(index).name);
        else if (result == MidiSynthHost::MIDI_SYNTH_HOST_FAILED)
            log_cb(RETRO_LOG_ERROR, "Unable to open the %s ROMs\n", midi_host.GetMT32(index).name);

        return result == MidiSynthHost::MIDI_SYNTH_HOST_OPENED;
    }

    if (engine == GT_MIDI_ENGINE_SOUNDFONT)
    {
        if (synth->IsOpen(engine))
            return true;

        MidiSynthHost::MidiSynthHost_Open result = midi_host.OpenSoundFont(synth);
        const char* path = midi_host.GetSoundFont().c_str();

        if (result == MidiSynthHost::MIDI_SYNTH_HOST_OPENED)
            log_cb(RETRO_LOG_INFO, "Built-in SoundFont: %s\n", path);
        else if (result == MidiSynthHost::MIDI_SYNTH_HOST_FAILED)
            log_cb(RETRO_LOG_ERROR, "Unable to load the SoundFont %s\n", path);

        return result == MidiSynthHost::MIDI_SYNTH_HOST_OPENED;
    }

    return false;
}

static void set_controller_info(void)
{
    static const struct retro_controller_description port_1[] = {
        { "Original gamepad", RETRO_DEVICE_JOYPAD },
        { "Marty gamepad", RETRO_DEVICE_TOWNS_MARTY },
        { "6 button gamepad", RETRO_DEVICE_TOWNS_6_BUTTON },
        { "Mouse", RETRO_DEVICE_TOWNS_MOUSE },
        { "Keyboard", RETRO_DEVICE_TOWNS_KEYBOARD }
    };

    static const struct retro_controller_description port_2[] = {
        { "Mouse", RETRO_DEVICE_JOYPAD },
        { "Original gamepad", RETRO_DEVICE_TOWNS_GAMEPAD },
        { "Marty gamepad", RETRO_DEVICE_TOWNS_MARTY },
        { "6 button gamepad", RETRO_DEVICE_TOWNS_6_BUTTON },
        { "Keyboard", RETRO_DEVICE_TOWNS_KEYBOARD }
    };

    static const struct retro_controller_info ports[] = {
        { port_1, 5 },
        { port_2, 5 },
        { NULL, 0 }
    };

    environ_cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*)ports);

    set_input_descriptors();
}

static void set_input_descriptors(void)
{
    static const struct retro_input_descriptor k_gamepad[] = {
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP,     "Up" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN,   "Down" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT,   "Left" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT,  "Right" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START,  "Run" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Select" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A,      "A" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B,      "B" }
    };

    static const struct retro_input_descriptor k_marty[] = {
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R,      "Zoom" }
    };

    static const struct retro_input_descriptor k_6_button[] = {
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP,     "Up" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN,   "Down" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT,   "Left" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT,  "Right" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START,  "Run" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Select" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y,      "A" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B,      "B" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A,      "C" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L,      "X" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X,      "Y" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R,      "Z" }
    };

    static const struct retro_input_descriptor k_mouse[] = {
        { 0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT,     "Mouse Left (A)" },
        { 0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_RIGHT,    "Mouse Right (B)" }
    };

    static const struct retro_input_descriptor k_gamepad_mouse[] = {
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2, "Gamepad Mouse Left" },
        { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, "Gamepad Mouse Right" },
        { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Analog Mouse X (Left)" },
        { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Analog Mouse Y (Left)" },
        { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, "Analog Mouse X (Right)" },
        { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, "Analog Mouse Y (Right)" }
    };

    struct retro_input_descriptor descriptors[64];
    int count = 0;

    for (unsigned port = 0; port < MAX_PADS; port++)
    {
        unsigned device = input_device[port];

        if (device == RETRO_DEVICE_TOWNS_6_BUTTON)
            count = add_input_descriptors(descriptors, count, port, k_6_button,
                (int)(sizeof(k_6_button) / sizeof(k_6_button[0])));
        else if (IsJoypadDevice(device))
            count = add_input_descriptors(descriptors, count, port, k_gamepad,
                (int)(sizeof(k_gamepad) / sizeof(k_gamepad[0])));

        if (device == RETRO_DEVICE_TOWNS_MARTY)
            count = add_input_descriptors(descriptors, count, port, k_marty,
                (int)(sizeof(k_marty) / sizeof(k_marty[0])));

        count = add_input_descriptors(descriptors, count, port, k_mouse, (int)(sizeof(k_mouse) / sizeof(k_mouse[0])));

        if (port == 0)
            count = add_input_descriptors(descriptors, count, port, k_gamepad_mouse,
                (int)(sizeof(k_gamepad_mouse) / sizeof(k_gamepad_mouse[0])));
    }

    if (keyboard_button >= 0 && input_device[0] != RETRO_DEVICE_NONE)
    {
        struct retro_input_descriptor toggle = { 0, RETRO_DEVICE_JOYPAD, 0, (unsigned)keyboard_button, "Virtual Keyboard" };
        descriptors[count++] = toggle;
    }

    memset(&descriptors[count], 0, sizeof(descriptors[count]));
    environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, descriptors);
}

static int add_input_descriptors(struct retro_input_descriptor* descriptors, int count, unsigned port,
    const struct retro_input_descriptor* source, int source_count)
{
    for (int i = 0; i < source_count; i++)
    {
        descriptors[count] = source[i];
        descriptors[count].port = port;
        count++;
    }

    return count;
}

static void clear_input_state(void)
{
    keyboard_button_down = false;
    keyboard_mouse_blocked = false;
    clear_keyboard_state();
    memset(joypad_previous, 0, sizeof(joypad_previous));
    dpad_mouse_frames = 0;
    mouse_remainder_x = 0.0f;
    mouse_remainder_y = 0.0f;
}

static void clear_keyboard_state(void)
{
    memset(retro_key_down, 0, sizeof(retro_key_down));

    if (core)
    {
        core->ReleaseAllHostKeys();
        core->ReleaseAllKeys();
    }
}

static void save_input_state(u8* data)
{
    memcpy(data, &mouse_remainder_x, sizeof(float));
    memcpy(data + sizeof(float), &mouse_remainder_y, sizeof(float));

    u16 previous[MAX_PADS];
    memcpy(previous, joypad_previous, sizeof(previous));

    if (dpad_mouse_frames > 0)
        previous[0] = (u16)(INPUT_STATE_DPAD_MOUSE | (dpad_mouse_frames << 4));

    memcpy(data + (sizeof(float) * 2), previous, sizeof(previous));
}

static void load_input_state(const u8* data)
{
    memcpy(&mouse_remainder_x, data, sizeof(float));
    memcpy(&mouse_remainder_y, data + sizeof(float), sizeof(float));
    memcpy(joypad_previous, data + (sizeof(float) * 2), sizeof(joypad_previous));

    dpad_mouse_frames = 0;
    if (joypad_previous[0] & INPUT_STATE_DPAD_MOUSE)
    {
        if ((gamepad_mouse == GT_GAMEPAD_MOUSE_DPAD) && (get_mouse_port() >= 0))
            dpad_mouse_frames = (joypad_previous[0] & ~INPUT_STATE_DPAD_MOUSE) >> 4;

        joypad_previous[0] = 0;
    }

    if (!(fabsf(mouse_remainder_x) < 1.0f))
        mouse_remainder_x = 0.0f;

    if (!(fabsf(mouse_remainder_y) < 1.0f))
        mouse_remainder_y = 0.0f;
}

static void reset_controller_devices(void)
{
    for (int i = 0; i < MAX_PADS; i++)
        requested_device[i] = RETRO_DEVICE_JOYPAD;

    for (int i = 0; i < MAX_PADS; i++)
        input_device[i] = resolve_controller_device(i);
}

static int get_mouse_port(void)
{
    for (int i = 0; i < MAX_PADS; i++)
    {
        if (input_device[i] == RETRO_DEVICE_TOWNS_MOUSE)
            return i;
    }

    return -1;
}

static int get_requested_mouse_port(void)
{
    for (int i = 0; i < MAX_PADS; i++)
    {
        if (requested_device[i] == RETRO_DEVICE_TOWNS_MOUSE)
            return i;
    }

    return -1;
}

static unsigned resolve_controller_device(unsigned port)
{
    if (requested_device[port] != RETRO_DEVICE_JOYPAD)
        return requested_device[port];

    if ((port == AUTO_MOUSE_PORT) && (get_requested_mouse_port() < 0))
        return RETRO_DEVICE_TOWNS_MOUSE;

    return RETRO_DEVICE_TOWNS_GAMEPAD;
}

static void update_controller_devices(unsigned port)
{
    for (unsigned i = 0; i < MAX_PADS; i++)
    {
        unsigned device = resolve_controller_device(i);

        if ((i != port) && (input_device[i] == device))
            continue;

        if ((input_device[i] != device) && core)
            release_controller_input(i);

        if ((i == AUTO_MOUSE_PORT) && (requested_device[i] == RETRO_DEVICE_JOYPAD) &&
            (device == RETRO_DEVICE_TOWNS_GAMEPAD) && (input_device[i] != device))
            show_message("Port 2: Original gamepad, the mouse is in port 1", 1, RETRO_LOG_INFO);

        input_device[i] = device;
        apply_controller_device(i, device, true);
    }

    set_input_descriptors();
}

static void apply_controller_device(unsigned port, unsigned device, bool log_device)
{
    if (!core || port >= MAX_PADS)
        return;

    GT_Controller_Type type = GT_CONTROLLER_NONE;
    const char* name = "Unplugged";

    switch (device)
    {
        case RETRO_DEVICE_TOWNS_GAMEPAD:
            type = GT_CONTROLLER_ORIGINAL_GAMEPAD;
            name = "Original gamepad";
            break;
        case RETRO_DEVICE_TOWNS_MARTY:
            type = GT_CONTROLLER_MARTY_GAMEPAD;
            name = "Marty gamepad";
            break;
        case RETRO_DEVICE_TOWNS_6_BUTTON:
            type = GT_CONTROLLER_6_BUTTON_GAMEPAD;
            name = "6 button gamepad";
            break;
        case RETRO_DEVICE_TOWNS_MOUSE:
            type = GT_CONTROLLER_MOUSE;
            name = "Mouse";
            break;
        case RETRO_DEVICE_KEYBOARD:
        case RETRO_DEVICE_TOWNS_KEYBOARD:
            name = "Keyboard";
            break;
        case RETRO_DEVICE_NONE:
            break;
        default:
            name = "Unsupported device";
            break;
    }

    if (log_device && log_cb)
        log_cb(RETRO_LOG_INFO, "Controller %u: %s\n", port, name);

    core->GetInput()->SetControllerType((int)port, type);
}

static void release_controller_input(unsigned port)
{
    if (port == 0)
    {
        core->GetVirtualKeyboard()->Close();
        keyboard_button_down = false;
    }

    GT_GamePad_State state = { 0 };
    core->GetInput()->SetGamePadState((int)port, state);
    joypad_previous[port] = 0;

    if (input_device[port] == RETRO_DEVICE_TOWNS_MOUSE)
    {
        mouse_remainder_x = 0.0f;
        mouse_remainder_y = 0.0f;
        dpad_mouse_frames = 0;
        core->GetInput()->ClearMouseInput((int)port);
    }
}

static void poll_input(void)
{
    input_poll_cb();

    for (unsigned i = 0; i < RETROK_LAST; i++)
    {
        if (!retro_key_down[i] && libretro_supports_keyboard)
            continue;

        bool down = input_state_cb(0, RETRO_DEVICE_KEYBOARD, 0, i) != 0;

        if (down != retro_key_down[i])
            keyboard_event(down, i, 0, 0);
    }
}

static GT_Host_Gamepad_State read_keyboard_gamepad(unsigned port)
{
    GT_Host_Gamepad_State state = { };
    int bits = 0;

    if (libretro_supports_bitmasks)
        bits = input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK);
    else
    {
        for (int i = 0; i <= RETRO_DEVICE_ID_JOYPAD_R3; i++)
            bits |= input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, i) ? (1 << i) : 0;
    }

    for (int i = 0; i < GT_GAMEPAD_INPUT_LEFT_STICK_UP; i++)
    {
        if (bits & (1 << k_retropad_inputs[i]))
            state.buttons |= 1u << i;
    }

    state.axes[GT_GAMEPAD_AXIS_LEFT_X] = input_state_cb(port, RETRO_DEVICE_ANALOG,
        RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
    state.axes[GT_GAMEPAD_AXIS_LEFT_Y] = input_state_cb(port, RETRO_DEVICE_ANALOG,
        RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y);

    return state;
}

static void apply_keyboard_pointer(void)
{
    VirtualKeyboard* keyboard = core->GetVirtualKeyboard();
    if (keyboard->IsOpen() || keyboard_mouse_blocked)
    {
        int dx = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X);
        int dy = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y);
        bool left = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT) != 0;
        bool right = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_RIGHT) != 0;
        bool touch = input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED) != 0;
        keyboard_mouse_blocked = left || right || touch;

        if (touch)
        {
            int x = input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_X);
            int y = input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_Y);
            x = ((x + 32767) * VirtualKeyboard::Width) / 65535;
            y = ((y + 32767) * VirtualKeyboard::ScreenHeight) / 65535;
            if (!keyboard->IsTop())
                y -= VirtualKeyboard::ScreenHeight - VirtualKeyboard::Height;
            keyboard->SetPointer(x, y, true, right, false);
        }
        else
            keyboard->MovePointer(dx, dy, left, right);
    }
}

static void apply_input(bool speculative, bool secondary)
{
    if (core->GetKeyMapper()->IsOpen())
    {
        apply_key_mapper_pointer();
        return;
    }

    VirtualKeyboard* keyboard = core->GetVirtualKeyboard();
    if (!speculative || secondary)
    {
        bool was_top = keyboard->IsTop();
        bool toggle = keyboard_button >= 0 && input_device[0] != RETRO_DEVICE_NONE &&
            input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, keyboard_button);
        if (toggle && !keyboard_button_down)
            keyboard->Toggle(0);

        keyboard_button_down = toggle;

        if (keyboard->IsPadCaptured(0))
            keyboard->UpdateGamepad(0, read_keyboard_gamepad(0), runtime_info.frame_time);

        apply_keyboard_pointer();

        if (!secondary && was_top != keyboard->IsTop())
        {
            struct retro_variable position = { "geartowns_virtual_keyboard_position", keyboard->IsTop() ? "top" : "bottom" };
            if (environ_cb(RETRO_ENVIRONMENT_SET_VARIABLE, &position))
                keyboard_option_top = keyboard->IsTop();
        }
    }

    int mouse_port = get_mouse_port();
    u16 dpad = 0;

    for (int i = 0; i < MAX_PADS; i++)
    {
        if (keyboard->IsPadCaptured(i) || (i == mouse_port && (keyboard->IsPadCaptured(0) || keyboard_mouse_blocked)))
        {
            apply_gamepad(i, 0);
            if (i == mouse_port)
                dpad_mouse_frames = 0;
            continue;
        }

        bool joypad = IsJoypadDevice(input_device[i]);
        bool use_dpad = (i == 0) && (mouse_port >= 0) && (gamepad_mouse == GT_GAMEPAD_MOUSE_DPAD);
        u16 buttons = (joypad || use_dpad) ? poll_gamepad(i) : 0;

        if (use_dpad)
        {
            dpad = buttons & (GT_GAMEPAD_UP | GT_GAMEPAD_DOWN | GT_GAMEPAD_LEFT | GT_GAMEPAD_RIGHT);
            buttons &= ~dpad;
        }

        if (i == mouse_port)
            apply_mouse(i, dpad);
        else
            apply_gamepad(i, joypad ? buttons : 0);
    }
}

static u16 poll_gamepad(int port)
{
    int bits = 0;

    if (libretro_supports_bitmasks)
        bits = input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK);
    else
    {
        for (int i = 0; i <= RETRO_DEVICE_ID_JOYPAD_R; i++)
            bits |= input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, i) ? (1 << i) : 0;
    }

    const u16* table = input_device[port] == RETRO_DEVICE_TOWNS_6_BUTTON ? k_6_button_joypad_buttons :
        k_joypad_buttons;
    u16 buttons = 0;

    for (int i = 0; i <= RETRO_DEVICE_ID_JOYPAD_R; i++)
    {
        if (IS_SET_BIT(bits, i))
            buttons |= table[i];
    }

    return buttons;
}

static void apply_gamepad(int port, u16 buttons)
{
    if (!allow_up_down)
    {
        buttons = filter_opposing(buttons, joypad_previous[port], GT_GAMEPAD_UP, GT_GAMEPAD_DOWN);
        buttons = filter_opposing(buttons, joypad_previous[port], GT_GAMEPAD_LEFT, GT_GAMEPAD_RIGHT);
    }

    joypad_previous[port] = buttons;

    if (input_device[port] == RETRO_DEVICE_TOWNS_6_BUTTON)
        buttons &= k_6_button_buttons;
    else if (input_device[port] == RETRO_DEVICE_TOWNS_MARTY)
        buttons = (u16)((buttons & k_gamepad_buttons) | ((buttons & GT_GAMEPAD_Z) ? GT_GAMEPAD_ZOOM : 0));
    else
        buttons &= k_gamepad_buttons;

    GT_GamePad_State state = { buttons };
    core->GetInput()->SetGamePadState(port, state);
}

static u16 filter_opposing(u16 buttons, u16 previous, u16 first, u16 second)
{
    if ((buttons & (first | second)) != (first | second))
        return buttons;

    bool second_held = (previous & second) && !(previous & first);
    return (u16)(buttons & ~(second_held ? first : second));
}

static void apply_mouse(int port, u16 dpad)
{
    float scale = (float)mouse_sensitivity / 6.0f;
    mouse_remainder_x += (float)input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X) * scale;
    mouse_remainder_y += (float)input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y) * scale;
    bool left = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT) != 0;
    bool right = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_RIGHT) != 0;

    if (gamepad_mouse != GT_GAMEPAD_MOUSE_OFF)
        poll_gamepad_mouse(dpad, left, right);

    int delta_x = (int)mouse_remainder_x;
    int delta_y = (int)mouse_remainder_y;
    mouse_remainder_x -= (float)delta_x;
    mouse_remainder_y -= (float)delta_y;
    core->GetInput()->SetMouseDelta(port, delta_x, delta_y);

    GT_GamePad_State state = { 0 };

    if (left)
        state.buttons |= GT_GAMEPAD_A;

    if (right)
        state.buttons |= GT_GAMEPAD_B;

    core->GetInput()->SetGamePadState(port, state);
}

static void poll_gamepad_mouse(u16 dpad, bool& left, bool& right)
{
    float speed = (float)gamepad_mouse_speed * 1.6f;

    if (gamepad_mouse == GT_GAMEPAD_MOUSE_DPAD)
    {
        int dx = ((dpad & GT_GAMEPAD_RIGHT) != 0) - ((dpad & GT_GAMEPAD_LEFT) != 0);
        int dy = ((dpad & GT_GAMEPAD_DOWN) != 0) - ((dpad & GT_GAMEPAD_UP) != 0);
        GamepadKeys::MoveDpadMouse(dx, dy, speed, dpad_mouse_frames, mouse_remainder_x, mouse_remainder_y);
    }
    else
    {
        unsigned index = gamepad_mouse == GT_GAMEPAD_MOUSE_LEFT_STICK ? RETRO_DEVICE_INDEX_ANALOG_LEFT :
            RETRO_DEVICE_INDEX_ANALOG_RIGHT;
        float x = (float)input_state_cb(0, RETRO_DEVICE_ANALOG, index, RETRO_DEVICE_ID_ANALOG_X) / 32767.0f;
        float y = (float)input_state_cb(0, RETRO_DEVICE_ANALOG, index, RETRO_DEVICE_ID_ANALOG_Y) / 32767.0f;
        float magnitude = sqrtf((x * x) + (y * y));
        const float deadzone = 0.15f;

        if (magnitude > deadzone)
        {
            float scale = ((MIN(magnitude, 1.0f) - deadzone) / (1.0f - deadzone)) * speed / magnitude;
            mouse_remainder_x += x * scale;
            mouse_remainder_y += y * scale;
        }
    }

    if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2))
        left = true;

    if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2))
        right = true;
}

static void apply_key_mapper_pointer(void)
{
    KeyMapper* mapper = core->GetKeyMapper();
    int x = input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_X);
    int y = input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_Y);
    int dx = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X);
    int dy = input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y);

    if ((x != pointer_last_x) || (y != pointer_last_y))
    {
        pointer_last_x = x;
        pointer_last_y = y;
        mapper->SetPointer(((x + 0x7FFF) * mapper->GetWidth()) / 0xFFFE, ((y + 0x7FFF) * mapper->GetHeight()) / 0xFFFE);
    }
    else if ((dx != 0) || (dy != 0))
        mapper->MovePointer(dx, dy);

    u8 buttons = 0;

    if (input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT) ||
        input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED))
        buttons |= KEY_MAPPER_BUTTON_LEFT;

    if (input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_RIGHT))
        buttons |= KEY_MAPPER_BUTTON_RIGHT;

    mapper->SetPointerButtons(buttons);
}

static void key_map_set_host_chars(void)
{
    static u32 chars[GT_HOST_KEY_COUNT][GT_KEY_MAP_LEVELS];
    memset(chars, 0, sizeof(chars));

    for (int i = 0; i < 26; i++)
    {
        chars[0x04 + i][0] = (u32)('a' + i);
        chars[0x04 + i][1] = (u32)('A' + i);
    }

    for (size_t i = 0; i < sizeof(k_us_host_chars) / sizeof(k_us_host_chars[0]); i++)
    {
        chars[k_us_host_chars[i].usage][0] = (u32)k_us_host_chars[i].plain;
        chars[k_us_host_chars[i].usage][1] = (u32)k_us_host_chars[i].shifted;
    }

    core->GetKeyMap()->SetHostChars(&chars[0][0]);
}

static void key_map_load(void)
{
    std::string error;

    key_map_set_host_chars();
    key_map_path.clear();
    global_key_map_path = retro_save_directory;
    append_path_component(global_key_map_path, "geartowns.keys");
    key_mapper_was_open = false;
    key_mapping_was_enabled = true;

    if (retro_game_path[0] != 0)
    {
        key_map_path = retro_save_directory;
        append_path_component(key_map_path, (get_save_disk_name(get_file_name(retro_game_path, true)) + ".keys").c_str());
        core->GetKeyMapper()->SetTitle(get_file_name(retro_game_path, false).c_str());
    }

    if ((key_map_path.size() == global_key_map_path.size()) &&
        ends_with_no_case(key_map_path.c_str(), global_key_map_path.c_str()))
        key_map_path.clear();

    if (key_map_path.empty())
        core->GetKeyMapper()->SetTitle("");

    if (!core->GetKeyMap()->LoadGlobalFile(global_key_map_path.c_str(), &error))
    {
        log_cb(RETRO_LOG_ERROR, "Ignoring the key map %s: %s\n", global_key_map_path.c_str(), error.c_str());
        show_message(("Key map ignored: " + error).c_str(), 4, RETRO_LOG_ERROR);
    }

    if (!core->GetKeyMap()->LoadFiles(key_map_path.c_str(), NULL, &error))
    {
        log_cb(RETRO_LOG_ERROR, "Ignoring the key map %s: %s\n", key_map_path.c_str(), error.c_str());
        show_message(("Key map ignored: " + error).c_str(), 4, RETRO_LOG_ERROR);
    }
}

static void key_map_save(void)
{
    bool saved = core->GetKeyMap()->SaveFile(GT_KEY_MAP_USER, key_map_path.c_str());
    saved = core->GetKeyMap()->SaveFile(GT_KEY_MAP_GLOBAL, global_key_map_path.c_str()) && saved;

    if (!saved)
    {
        log_cb(RETRO_LOG_ERROR, "Unable to save the key map\n");
        show_message("Unable to save the key map", 3, RETRO_LOG_ERROR);
    }
}

static void key_map_update(void)
{
    bool open = core->GetKeyMapper()->IsOpen();
    bool enabled = core->GetKeyMap()->IsEnabled();

    if (!open && key_mapper_was_open)
        key_map_save();

    if (enabled != key_mapping_was_enabled)
        show_message(enabled ? "Key mapping on" : "Key mapping off", 1, RETRO_LOG_INFO);

    key_mapper_was_open = open;
    key_mapping_was_enabled = enabled;
}

static u16 usage_from_retro_key(unsigned keycode)
{
    switch (keycode)
    {
        case RETROK_a: return 0x04;
        case RETROK_b: return 0x05;
        case RETROK_c: return 0x06;
        case RETROK_d: return 0x07;
        case RETROK_e: return 0x08;
        case RETROK_f: return 0x09;
        case RETROK_g: return 0x0A;
        case RETROK_h: return 0x0B;
        case RETROK_i: return 0x0C;
        case RETROK_j: return 0x0D;
        case RETROK_k: return 0x0E;
        case RETROK_l: return 0x0F;
        case RETROK_m: return 0x10;
        case RETROK_n: return 0x11;
        case RETROK_o: return 0x12;
        case RETROK_p: return 0x13;
        case RETROK_q: return 0x14;
        case RETROK_r: return 0x15;
        case RETROK_s: return 0x16;
        case RETROK_t: return 0x17;
        case RETROK_u: return 0x18;
        case RETROK_v: return 0x19;
        case RETROK_w: return 0x1A;
        case RETROK_x: return 0x1B;
        case RETROK_y: return 0x1C;
        case RETROK_z: return 0x1D;
        case RETROK_1: return 0x1E;
        case RETROK_2: return 0x1F;
        case RETROK_3: return 0x20;
        case RETROK_4: return 0x21;
        case RETROK_5: return 0x22;
        case RETROK_6: return 0x23;
        case RETROK_7: return 0x24;
        case RETROK_8: return 0x25;
        case RETROK_9: return 0x26;
        case RETROK_0: return 0x27;
        case RETROK_RETURN: return 0x28;
        case RETROK_ESCAPE: return 0x29;
        case RETROK_BACKSPACE: return 0x2A;
        case RETROK_TAB: return 0x2B;
        case RETROK_SPACE: return 0x2C;
        case RETROK_MINUS: return 0x2D;
        case RETROK_EQUALS: return 0x2E;
        case RETROK_CARET: return 0x2E;
        case RETROK_LEFTBRACKET: return 0x2F;
        case RETROK_AT: return 0x2F;
        case RETROK_RIGHTBRACKET: return 0x30;
        case RETROK_BACKSLASH: return 0x31;
        case RETROK_HASH: return 0x32;
        case RETROK_SEMICOLON: return 0x33;
        case RETROK_QUOTE: return 0x34;
        case RETROK_COLON: return 0x34;
        case RETROK_BACKQUOTE: return 0x35;
        case RETROK_COMMA: return 0x36;
        case RETROK_PERIOD: return 0x37;
        case RETROK_SLASH: return 0x38;
        case RETROK_OEM_102: return 0x64;
        case RETROK_UNDERSCORE: return 0x87;
        case RETROK_CAPSLOCK: return 0x39;
        case RETROK_F1: return 0x3A;
        case RETROK_F2: return 0x3B;
        case RETROK_F3: return 0x3C;
        case RETROK_F4: return 0x3D;
        case RETROK_F5: return 0x3E;
        case RETROK_F6: return 0x3F;
        case RETROK_F7: return 0x40;
        case RETROK_F8: return 0x41;
        case RETROK_F9: return 0x42;
        case RETROK_F10: return 0x43;
        case RETROK_F11: return 0x44;
        case RETROK_F12: return 0x45;
        case RETROK_F13: return 0x68;
        case RETROK_F14: return 0x69;
        case RETROK_F15: return 0x6A;
        case RETROK_PRINT: return 0x46;
        case RETROK_PAUSE: return 0x48;
        case RETROK_BREAK: return 0x48;
        case RETROK_INSERT: return 0x49;
        case RETROK_HOME: return 0x4A;
        case RETROK_PAGEUP: return 0x4B;
        case RETROK_DELETE: return 0x4C;
        case RETROK_PAGEDOWN: return 0x4E;
        case RETROK_RIGHT: return 0x4F;
        case RETROK_LEFT: return 0x50;
        case RETROK_DOWN: return 0x51;
        case RETROK_UP: return 0x52;
        case RETROK_KP_DIVIDE: return 0x54;
        case RETROK_KP_MULTIPLY: return 0x55;
        case RETROK_KP_MINUS: return 0x56;
        case RETROK_KP_PLUS: return 0x57;
        case RETROK_KP_ENTER: return 0x58;
        case RETROK_KP1: return 0x59;
        case RETROK_KP2: return 0x5A;
        case RETROK_KP3: return 0x5B;
        case RETROK_KP4: return 0x5C;
        case RETROK_KP5: return 0x5D;
        case RETROK_KP6: return 0x5E;
        case RETROK_KP7: return 0x5F;
        case RETROK_KP8: return 0x60;
        case RETROK_KP9: return 0x61;
        case RETROK_KP0: return 0x62;
        case RETROK_KP_PERIOD: return 0x63;
        case RETROK_KP_EQUALS: return 0x67;
        case RETROK_LCTRL: return 0xE0;
        case RETROK_RCTRL: return 0xE4;
        case RETROK_LSHIFT: return 0xE1;
        case RETROK_RSHIFT: return 0xE5;
        case RETROK_LALT: return 0xE2;
        case RETROK_RALT: return 0xE6;
        case RETROK_LSUPER: return 0xE3;
        case RETROK_RSUPER: return 0xE7;
        case RETROK_LMETA: return 0xE3;
        case RETROK_RMETA: return 0xE7;
        case RETROK_MENU: return 0x65;
        default: return 0;
    }
}

static void keyboard_event(bool down, unsigned keycode, uint32_t character, uint16_t key_modifiers)
{
    UNUSED(character);
    UNUSED(key_modifiers);

    if (!core || keycode >= RETROK_LAST)
        return;

    u16 usage = usage_from_retro_key(keycode);

    if ((usage == 0) || (retro_key_down[keycode] == down))
        return;

    retro_key_down[keycode] = down;

    if (down)
        core->HostKeyPressed(usage);
    else
        core->HostKeyReleased(usage);
}

static bool update_core_options_display(void)
{
    struct retro_variable var = { "geartowns_frameskip", NULL };
    bool threshold_visible = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value &&
        (strcmp(var.value, "Manual") == 0);

    var.key = "geartowns_analog_mouse";
    var.value = NULL;
    bool speed_visible = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value &&
        (strcmp(var.value, "Disabled") != 0);

    if ((threshold_visible == frameskip_threshold_visible) && (speed_visible == gamepad_mouse_speed_visible))
        return false;

    struct retro_core_option_display display = { "geartowns_frameskip_threshold", threshold_visible };
    environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);

    display.key = "geartowns_analog_mouse_speed";
    display.visible = speed_visible;
    environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);

    frameskip_threshold_visible = threshold_visible;
    gamepad_mouse_speed_visible = speed_visible;
    return true;
}

static void check_variables(void)
{
    struct retro_variable var = { };

    var.key = "geartowns_aspect_ratio";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        if (strcmp(var.value, "4:3 DAR") == 0)
            aspect_ratio = 4.0f / 3.0f;
        else if (strcmp(var.value, "16:9 DAR") == 0)
            aspect_ratio = 16.0f / 9.0f;
        else if (strcmp(var.value, "16:10 DAR") == 0)
            aspect_ratio = 16.0f / 10.0f;
        else
            aspect_ratio = 0.0f;
    }

    var.key = "geartowns_native_resolution";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetVideo()->EnableNativeResolution(strcmp(var.value, "Enabled") == 0);
    }

    var.key = "geartowns_frameskip";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        int type = strcmp(var.value, "Auto") == 0 ? 1 : strcmp(var.value, "Manual") == 0 ? 2 : 0;

        if (type != frameskip_type)
        {
            frameskip_type = type;
            frameskip_changed = true;
        }
    }

    var.key = "geartowns_frameskip_threshold";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        frameskip_threshold = (unsigned)CLAMP(atoi(var.value), 15, 60);
    }

    var.key = "geartowns_up_down_allowed";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        allow_up_down = (strcmp(var.value, "Enabled") == 0);
    }

    var.key = "geartowns_keyboard_layout";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetKeyMap()->SetLayout(strcmp(var.value, "jis") == 0 ? GT_KEY_LAYOUT_POSITION : GT_KEY_LAYOUT_CHARACTER);
    }

    var.key = "geartowns_virtual_keyboard";
    var.value = NULL;
    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        int button = strcmp(var.value, "r3") == 0 ? RETRO_DEVICE_ID_JOYPAD_R3 :
            strcmp(var.value, "off") == 0 ? -1 : RETRO_DEVICE_ID_JOYPAD_L3;
        if (keyboard_button != button)
        {
            keyboard_button = button;
            set_input_descriptors();
        }
    }

    var.key = "geartowns_virtual_keyboard_position";
    var.value = NULL;
    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        bool top = strcmp(var.value, "top") == 0;
        if (!content_loaded || top != keyboard_option_top)
            core->GetVirtualKeyboard()->SetTop(top);
        keyboard_option_top = top;
    }

    var.key = "geartowns_virtual_keyboard_opacity";
    var.value = NULL;
    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
        core->GetVirtualKeyboard()->SetOpacity(atoi(var.value));

    var.key = "geartowns_mouse_sensitivity";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        mouse_sensitivity = CLAMP(atoi(var.value), 1, 15);
    }

    var.key = "geartowns_analog_mouse";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        if (strcmp(var.value, "Left stick") == 0)
            gamepad_mouse = GT_GAMEPAD_MOUSE_LEFT_STICK;
        else if (strcmp(var.value, "Right stick") == 0)
            gamepad_mouse = GT_GAMEPAD_MOUSE_RIGHT_STICK;
        else if (strcmp(var.value, "D-Pad") == 0)
            gamepad_mouse = GT_GAMEPAD_MOUSE_DPAD;
        else
            gamepad_mouse = GT_GAMEPAD_MOUSE_OFF;

        if (gamepad_mouse != GT_GAMEPAD_MOUSE_DPAD)
            dpad_mouse_frames = 0;
    }

    var.key = "geartowns_analog_mouse_speed";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        gamepad_mouse_speed = CLAMP(atoi(var.value), 1, 10);
    }

    var.key = "geartowns_fm_volume";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetAudio()->SetFMVolume((float)CLAMP(atoi(var.value), 0, 200) / 100.0f);
    }

    var.key = "geartowns_pcm_volume";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetAudio()->SetPCMVolume((float)CLAMP(atoi(var.value), 0, 200) / 100.0f);
    }

    var.key = "geartowns_cdda_volume";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetAudio()->SetCDDAVolume((float)CLAMP(atoi(var.value), 0, 200) / 100.0f);
    }

    var.key = "geartowns_buzzer_volume";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetAudio()->SetBuzzerVolume((float)CLAMP(atoi(var.value), 0, 200) / 100.0f);
    }

    var.key = "geartowns_pcm16_volume";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetAudio()->SetPCM16Volume((float)CLAMP(atoi(var.value), 0, 200) / 100.0f);
    }

    var.key = "geartowns_mt32_volume";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetAudio()->SetMT32Volume((float)CLAMP(atoi(var.value), 0, 200) / 100.0f);
    }

    var.key = "geartowns_gm_volume";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetAudio()->SetGMVolume((float)CLAMP(atoi(var.value), 0, 200) / 100.0f);
    }

    var.key = "geartowns_cdrom_speed";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetCDROM()->SetReadSpeed(strcmp(var.value, "auto") == 0 ? 0 : CLAMP(atoi(var.value), 1, 8));
    }

    var.key = "geartowns_cdrom_fast_forward";
    var.value = NULL;

    bool loads = false;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        loads = ffwd_override_supported && (strcmp(var.value, "Enabled") == 0);
    }

    if (loads != ffwd_loads)
    {
        ffwd_loads = loads;
        ffwd_message_frames = FFWD_MESSAGE_FRAMES;
        core->ResetLoadDetection();
        set_ffwd_override(false);
    }

    var.key = "geartowns_cdrom_fast_forward_notification";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        ffwd_notification = (strcmp(var.value, "Enabled") == 0);
    }

    var.key = "geartowns_cdrom_preload";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetMedia()->PreloadCdRom(strcmp(var.value, "Enabled") == 0);
    }

    update_floppy_drive();

    var.key = "geartowns_floppy_multidrive";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        floppy_multidrive = (strcmp(var.value, "Enabled") == 0);
    }

    var.key = "geartowns_save_disk";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        save_disk = (strcmp(var.value, "Enabled") == 0);
    }

    var.key = "geartowns_model";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        machine_settings.model = GT_MACHINE_AUTO;

        for (int i = 0; i < GT_MACHINE_RELEASE_ORDER_COUNT; i++)
        {
            if (strcmp(var.value, k_machine_profiles[k_machine_release_order[i]].key) == 0)
                machine_settings.model = k_machine_release_order[i];
        }
    }

    var.key = "geartowns_cpu_clock";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        machine_settings.cpu_mhz = strcmp(var.value, "auto") == 0 ? GT_MACHINE_AUTO : atoi(var.value);
    }

    var.key = "geartowns_main_ram";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        machine_settings.ram_mb = strcmp(var.value, "auto") == 0 ? GT_MACHINE_AUTO : atoi(var.value);
    }

    var.key = "geartowns_fpu";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        machine_settings.fpu = strcmp(var.value, "none") == 0 ? 0 : strcmp(var.value, "80387") == 0 ? 1 : GT_MACHINE_AUTO;
    }

    var.key = "geartowns_speed_mode";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        machine_settings.speed_mode = strcmp(var.value, "compatible") == 0 ? 0 : strcmp(var.value, "high") == 0 ? 1 :
            GT_MACHINE_AUTO;
    }

    var.key = "geartowns_midi_card";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        machine_settings.midi_card = strcmp(var.value, "none") == 0 ? 0 : strcmp(var.value, "fitted") == 0 ? 1 :
            GT_MACHINE_AUTO;
    }

    var.key = "geartowns_prefetch";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
        machine_settings.prefetch = strcmp(var.value, "enabled") == 0 ? 1 : 0;

    var.key = "geartowns_midi";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
        midi_builtin = strcmp(var.value, "retroarch") != 0;

    var.key = "geartowns_midi_music";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        midi_music = -1;

        for (int i = 0; i < GT_MIDI_SYNTH_COUNT; i++)
        {
            if (strcmp(var.value, k_midi_synths[i].id) == 0)
                midi_music = i;
        }
    }

    var.key = "geartowns_mt32_model";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        for (int i = 0; i < GT_MT32_MODEL_COUNT; i++)
        {
            if (strcmp(var.value, k_mt32_models[i].id) == 0)
                midi_mt32_model = i;
        }
    }

    var.key = "geartowns_boot_device";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        static const char* const devices[GT_BOOT_DEVICE_COUNT] = { "auto", "cdrom", "floppy1", "floppy2", "hdd0",
            "hdd1", "hdd2", "hdd3", "hdd4", "card" };
        boot_device = GT_BOOT_DEVICE_AUTO;

        for (int i = 0; i < GT_BOOT_DEVICE_COUNT; i++)
        {
            if (strcmp(var.value, devices[i]) == 0)
                boot_device = (GT_Boot_Device)i;
        }
    }

    var.key = "geartowns_drive_letters";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->EnableDriveLetterAssignment(strcmp(var.value, "Enabled") == 0);
    }

    var.key = "geartowns_hard_disk_fast_timing";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->EnableFastHardDiskTiming(strcmp(var.value, "Enabled") == 0);
    }

    var.key = "geartowns_memory_card";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        memory_card_mode = strcmp(var.value, "Per Game") == 0 ? 1 : strcmp(var.value, "Shared") == 0 ? 2 : 0;
    }

    var.key = "geartowns_memory_card_size";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        u32 size = (u32)strtoul(var.value, NULL, 10) * 1024;
        memory_card_size = MemoryCard::IsValidSize(size) ? size : 1024 * 1024;
    }

    var.key = "geartowns_rtc";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        core->GetRTC()->SetStartTime(strcmp(var.value, "Fixed date") == 0 ? RTC_FIXED_DATE : 0);
    }

    var.key = "geartowns_cmos";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        cmos_shared = (strcmp(var.value, "Shared") == 0);
    }

#if !defined(GT_DISABLE_DYNAREC)
    var.key = "geartowns_dynarec";
    var.value = NULL;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
    {
        int dynarec = strcmp(var.value, "Enabled") == 0 ? 1 : 0;

        if (dynarec != dynarec_option)
        {
            dynarec_option = dynarec;
            core->GetI386()->EnableDynarec(dynarec == 1);

            if (dynarec == 1 && !core->GetI386()->IsDynarecEnabled())
                log_cb(RETRO_LOG_WARN, "Dynarec unavailable, the CPU runs in the interpreter\n");
        }
    }
#endif
}

static void update_floppy_drive(void)
{
    struct retro_variable var = { "geartowns_floppy_drive", NULL };

    if (!environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) || !var.value)
        return;

    int drive = strcmp(var.value, "Floppy 2") == 0 ? 1 : 0;

    if (drive != floppy_drive)
    {
        floppy_drive = drive;
        disk_sync();
    }
}

static bool path_is_cd_content(const char* path)
{
    return IsCdRomUri(path) || Media::IsCdRomName(path);
}

static bool path_is_raw_floppy(const char* path)
{
    std::vector<u8> data;
    return ends_with_no_case(path, ".bin") && MediaFile::ReadFile(path, k_floppy_max_image_size, &data) &&
        FloppyImage::IsRaw(data.data(), (u32)data.size());
}

static bool disk_load(const char* path)
{
    if (path[0] != 0 && !disk_add_images(path, disk_images))
        return false;

    if (save_disk)
    {
        std::string name = get_save_disk_name(get_file_name(retro_game_path, true)) + ".save.d77";

        if (!disk_add_save_disk(name, "Save Disk", NULL, disk_images))
            return false;
    }

    unsigned boot = 0;

    if (disk_initial_index < disk_images.size() && disk_images[disk_initial_index].cdrom &&
        disk_images[disk_initial_index].path == disk_initial_path)
        boot = disk_initial_index;

    disk_initial_index = 0;
    disk_initial_path.clear();

    if (disk_images.empty() || disk_images[boot].save_disk)
        return true;

    if (!disk_images[boot].cdrom && ends_with_no_case(path, ".zip"))
        boot = disk_find_boot_floppy();

    if (!disk_insert(boot, disk_images[boot].cdrom ? DISK_DRIVE_CDROM : DISK_DRIVE_FLOPPY_1))
        return false;

    for (size_t i = 0; i < disk_images.size(); i++)
    {
        if (disk_images[i].cdrom != disk_images[boot].cdrom && !disk_images[i].save_disk)
        {
            if (!disk_insert((unsigned)i, disk_images[i].cdrom ? DISK_DRIVE_CDROM : DISK_DRIVE_FLOPPY_1))
                return false;

            break;
        }
    }

    int boot_floppy = drive_entry[DISK_DRIVE_FLOPPY_1];
    bool multidrive = floppy_multidrive && boot_floppy >= 0 && core->GetPendingMachineConfig().floppy_drives > 1;

    for (size_t k = 1; multidrive && k < disk_images.size(); k++)
    {
        size_t i = ((size_t)boot_floppy + k) % disk_images.size();

        if (!disk_images[i].cdrom && !disk_images[i].save_disk)
        {
            if (!disk_insert((unsigned)i, DISK_DRIVE_FLOPPY_2))
                log_cb(RETRO_LOG_WARN, "Floppy MultiDrive: %s is not inserted in Floppy 2\n",
                    disk_images[i].path.c_str());

            break;
        }
    }

    disk_index = boot;
    disk_ejected = false;
    return true;
}

static bool disk_add_images(const char* path, std::vector<DiskSetImage>& images, bool allow_playlist)
{
    bool folder = !IsCdRomUri(path) && MediaFile::IsDirectory(path);

    if (!folder && ends_with_no_case(path, ".m3u"))
        return allow_playlist && disk_add_playlist(path, images);

    if (!folder && HardDiskImage::IsImage(path))
        return hard_disk_attach(path);

    if (!folder && (FloppyImage::IsImageName(path) || ends_with_no_case(path, ".zip") || path_is_raw_floppy(path)))
    {
        if (disk_add_floppy_images(path, images))
            return true;

        if (ends_with_no_case(path, ".zip"))
            show_message("This ZIP file has no floppy disk image, zipped CD-ROM images are not supported, "
                "use CHD instead", 3, RETRO_LOG_ERROR);

        log_cb(RETRO_LOG_ERROR, "Unable to read the floppy disk image %s\n", path);
        return false;
    }

    if (!folder && !path_is_cd_content(path))
    {
        log_cb(RETRO_LOG_ERROR, "Not a CD-ROM (CUE, CHD, ISO), floppy or hard disk image: %s\n", path);
        return false;
    }

    if (!folder && !IsCdRomUri(path))
    {
        MediaFile* file = MediaFile::OpenFile(path);

        if (!IsValidPointer(file))
            return false;

        SafeDelete(file);
    }

    DiskSetImage image;
    image.path = folder ? trim_trailing_separators(path) : path;
    image.label = path_filename(image.path);
    image.image = 0;
    image.disk = 0;
    image.crc = 0;
    image.crc_known = false;
    image.cdrom = true;
    image.save_disk = false;
    images.push_back(image);
    return true;
}

static bool disk_add_playlist(const char* path, std::vector<DiskSetImage>& images)
{
    std::vector<u8> data;
    std::vector<Media::PlaylistEntry> entries;

    if (!MediaFile::ReadFile(path, PLAYLIST_MAX_SIZE, &data) ||
        !Media::ParsePlaylist(path, reinterpret_cast<const char*>(data.data()), data.size(), entries))
        return false;

    std::string save_name = get_save_disk_name(get_file_name(path, true));
    int save_disks = 0;

    for (size_t i = 0; i < entries.size(); i++)
    {
        const Media::PlaylistEntry& entry = entries[i];

        if (entry.save_disk)
        {
            char suffix[32];
            char label[32];
            snprintf(suffix, sizeof(suffix), ".save%d.d77", save_disks);
            snprintf(label, sizeof(label), "Save Disk %d", save_disks);

            if (!disk_add_save_disk(save_name + suffix, label, entry.label.c_str(), images))
                return false;

            save_disks++;
            continue;
        }

        size_t first = images.size();

        if (!disk_add_images(entry.path.c_str(), images, false))
        {
            log_cb(RETRO_LOG_ERROR, "Playlist entry is missing or not a disk image: %s\n", entry.path.c_str());
            return false;
        }

        for (size_t j = first; entry.has_label && j < images.size(); j++)
            images[j].label = entry.label.empty() ? "" : entry.label + images[j].label_suffix;
    }

    return true;
}

static bool disk_add_floppy_images(const char* path, std::vector<DiskSetImage>& images)
{
    std::vector<FloppySet_Disk> disks;

    if (!FloppySet::ListDisks(path, disks))
        return false;

    for (size_t i = 0; i < disks.size(); i++)
    {
        const FloppySet_Disk& disk = disks[i];
        std::string file_name = get_file_name(disk.images > 1 ? disk.member.c_str() : path, false);
        std::string label = FloppySet::GetDiskLabel(disk);

        DiskSetImage image;
        image.path = path;
        image.label = file_name + label;
        image.label_suffix = (disk.images > 1 ? ": " + file_name : "") + label;
        image.image = disk.image;
        image.disk = disk.disk;
        image.crc = disk.crc;
        image.crc_known = true;
        image.cdrom = false;
        image.save_disk = false;
        images.push_back(image);
    }

    return true;
}

static bool disk_add_save_disk(const std::string& name, const char* label, const char* volume,
    std::vector<DiskSetImage>& images)
{
    std::string path(retro_save_directory);
    append_path_component(path, name.c_str());

    if (!MediaFile::Exists(path.c_str()))
    {
        u32 size = 0;
        u8* blank = FloppyImage::CreateBlank(FLOPPY_BLANK_2HD_1232, true, &size);

        if (IsValidPointer(blank))
            FloppyImage::SetDiskName(blank, size, volume);

        bool created = IsValidPointer(blank) && MediaFile::WriteFileAtomic(path.c_str(), blank, size);
        SafeDeleteArray(blank);

        if (!created)
        {
            log_cb(RETRO_LOG_ERROR, "Unable to create the save disk %s\n", path.c_str());
            return false;
        }

        log_cb(RETRO_LOG_INFO, "Save disk created: %s\n", path.c_str());
    }

    DiskSetImage image;
    image.path = path;
    image.label = label;
    image.image = 0;
    image.disk = 0;
    image.crc = CalculateCRC32(0, name.c_str(), name.size());
    image.crc_known = true;
    image.cdrom = false;
    image.save_disk = true;
    images.push_back(image);
    return true;
}

static unsigned disk_find_boot_floppy(void)
{
    for (size_t i = 0; i < disk_images.size(); i++)
    {
        const DiskSetImage& image = disk_images[i];

        if (!image.cdrom && !image.save_disk && FloppySet::IsBootDisk(image.path.c_str(), image.image, image.disk))
            return (unsigned)i;
    }

    return 0;
}

static int get_entry_drive(unsigned index)
{
    if (index < disk_images.size() && disk_images[index].cdrom)
        return DISK_DRIVE_CDROM;

    return DISK_DRIVE_FLOPPY_1 + (core->GetPendingMachineConfig().floppy_drives > 1 ? floppy_drive : 0);
}

static bool disk_insert(unsigned index, int drive)
{
    if (index >= disk_images.size() || disk_images[index].path.empty())
        return false;

    DiskSetImage& image = disk_images[index];

    if (drive == DISK_DRIVE_CDROM)
    {
        bool loaded = core->LoadMedia(image.path.c_str());
        drive_entry[DISK_DRIVE_CDROM] = loaded ? (int)index : -1;

        CdRomMedia* cdrom = core->GetCDROMMedia();

        if (loaded)
        {
            image.crc_known = core->GetMedia()->GetStateCRC(&image.crc);
            u32 left_out = cdrom->GetFolderLeftOut();

            if (left_out > 0)
            {
                char message[96];
                snprintf(message, sizeof(message), "CD-ROM loaded with %u %s left out", left_out,
                    left_out == 1 ? "entry" : "entries");
                show_message(message, 2, RETRO_LOG_WARN);
            }
        }
        else if (cdrom->GetFolderError()[0] != 0)
            show_message(cdrom->GetFolderError(), 3, RETRO_LOG_ERROR);
        else if (core->GetMedia()->IsChdParentMissing())
            show_message("Parent CHD not found in the same folder", 3, RETRO_LOG_ERROR);

        return loaded;
    }

    for (int i = DISK_DRIVE_FLOPPY_1; i < DISK_DRIVE_COUNT; i++)
    {
        if (i != drive && drive_entry[i] >= 0 && disk_images[drive_entry[i]].path == image.path &&
            disk_images[drive_entry[i]].image == image.image && disk_images[drive_entry[i]].disk == image.disk)
        {
            static char message[64];
            snprintf(message, sizeof(message), "This floppy disk is already in Floppy %d", i);
            show_message(message, 2, RETRO_LOG_WARN);
            return false;
        }
    }

    int floppy = drive - DISK_DRIVE_FLOPPY_1;

    if (!floppy_flush(floppy))
        return false;

    if (floppy_load_image(index, floppy))
        return true;

    if (!core->GetFloppy(floppy)->IsInserted())
    {
        drive_entry[drive] = -1;
        floppy_working_path[floppy].clear();
    }

    return false;
}

static bool disk_eject(int drive)
{
    if (drive == DISK_DRIVE_CDROM)
        core->EjectMedia();
    else
    {
        int floppy = drive - DISK_DRIVE_FLOPPY_1;

        if (!floppy_flush(floppy))
        {
            show_message("Unable to save the floppy disk changes, the disk stays in the drive", 3, RETRO_LOG_ERROR);
            return false;
        }

        core->EjectFloppy(floppy);
        floppy_working_path[floppy].clear();
    }

    drive_entry[drive] = -1;
    return true;
}

static void disk_close_open_drive(int drive)
{
    if (open_drive < 0 || open_drive == drive)
        return;

    if (open_entry >= 0 && drive_entry[open_drive] < 0)
        disk_insert((unsigned)open_entry, open_drive);

    open_drive = -1;
    open_entry = -1;
}

static void disk_sync(void)
{
    if (disk_ejected || disk_index >= disk_images.size())
        return;

    int drive = get_entry_drive(disk_index);

    if (drive_entry[drive] >= 0)
    {
        disk_index = (unsigned)drive_entry[drive];
        return;
    }

    disk_ejected = true;
    open_drive = drive;
    open_entry = -1;
}

static void disk_clear(void)
{
    disk_images.clear();
    disk_index = 0;
    disk_ejected = true;
    open_drive = -1;
    open_entry = -1;

    for (int i = 0; i < DISK_DRIVE_COUNT; i++)
        drive_entry[i] = -1;

    for (int i = 0; i < FDC_DRIVES; i++)
    {
        floppy_working_path[i].clear();
        floppy_idle_flush[i].Reset();
    }
}

static void disk_shift_entry(int& entry, unsigned index, int delta)
{
    if (entry < (int)index)
        return;

    entry = (delta < 0 && entry == (int)index) ? -1 : entry + delta;
}

static bool mount_state_media(const GT_SaveState_Media& media)
{
    int entries[DISK_DRIVE_COUNT];
    bool changed = false;

    for (int i = 0; i < DISK_DRIVE_COUNT; i++)
        entries[i] = drive_entry[i];

    u32 disc_crc = 0;

    if (!media.cdrom_inserted)
        entries[DISK_DRIVE_CDROM] = -1;
    else if (!core->GetMedia()->GetStateCRC(&disc_crc) || disc_crc != media.cdrom_crc)
    {
        entries[DISK_DRIVE_CDROM] = find_cdrom_entry(media.cdrom_crc);

        if (entries[DISK_DRIVE_CDROM] < 0)
            return false;
    }

    for (int i = 0; i < FDC_DRIVES; i++)
    {
        FloppyDisk* disk = core->GetFloppy(i);
        int drive = DISK_DRIVE_FLOPPY_1 + i;

        if (!media.floppy_inserted[i])
            entries[drive] = -1;
        else if (!disk->IsInserted() || disk->GetBaseCRC() != media.floppy_crc[i])
        {
            entries[drive] = find_floppy_entry(media.floppy_crc[i]);

            if (entries[drive] < 0)
                return false;
        }
    }

    for (int i = 0; i < DISK_DRIVE_COUNT; i++)
        changed = changed || entries[i] != drive_entry[i];

    if (!changed || !mount_entries(entries))
        return false;

    if (disk_ejected && disk_index < disk_images.size() && drive_entry[get_entry_drive(disk_index)] >= 0)
    {
        disk_ejected = false;
        open_drive = -1;
        open_entry = -1;
    }

    log_cb(RETRO_LOG_INFO, "Disks changed to match the save state\n");
    return true;
}

static bool mount_entries(const int* entries)
{
    for (int i = 0; i < DISK_DRIVE_COUNT; i++)
    {
        if (entries[i] != drive_entry[i] && drive_entry[i] >= 0 && (i != DISK_DRIVE_CDROM || entries[i] < 0) &&
            !disk_eject(i))
            return false;
    }

    for (int i = 0; i < DISK_DRIVE_COUNT; i++)
    {
        if (entries[i] != drive_entry[i] && entries[i] >= 0 && !disk_insert((unsigned)entries[i], i))
            return false;
    }

    return true;
}

static int find_floppy_entry(u32 crc)
{
    for (size_t i = 0; i < disk_images.size(); i++)
    {
        if (!disk_images[i].cdrom && disk_images[i].crc_known && disk_images[i].crc == crc)
            return (int)i;
    }

    return -1;
}

static int find_cdrom_entry(u32 crc)
{
    for (size_t i = 0; i < disk_images.size(); i++)
    {
        DiskSetImage& image = disk_images[i];

        if (!image.cdrom)
            continue;

        if (!image.crc_known)
            image.crc_known = get_cdrom_crc(image.path.c_str(), &image.crc);

        if (image.crc_known && image.crc == crc)
            return (int)i;
    }

    return -1;
}

static bool get_cdrom_crc(const char* path, u32* crc)
{
    CdRomMedia media;
    media.Init();

    if (!media.LoadFromFile(path, false))
        return false;

    return media.GetStateCRC(crc);
}

static void register_disk_control(void)
{
    struct retro_disk_control_ext_callback disk_control = {
        disk_set_eject_state,
        disk_get_eject_state,
        disk_get_image_index,
        disk_set_image_index,
        disk_get_num_images,
        disk_replace_image_index,
        disk_add_image_index,
        disk_set_initial_image,
        disk_get_image_path,
        disk_get_image_label
    };

    if (!environ_cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE, (void*)&disk_control))
    {
        struct retro_disk_control_callback legacy = {
            disk_set_eject_state,
            disk_get_eject_state,
            disk_get_image_index,
            disk_set_image_index,
            disk_get_num_images,
            disk_replace_image_index,
            disk_add_image_index
        };

        environ_cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE, (void*)&legacy);
    }
}

static bool disk_set_eject_state(bool ejected)
{
    update_floppy_drive();

    if (disk_ejected == ejected)
        return true;

    if (ejected)
    {
        if (disk_index < disk_images.size())
        {
            int drive = get_entry_drive(disk_index);
            int entry = drive_entry[drive];

            if (entry >= 0 && !disk_eject(drive))
                return false;

            open_drive = drive;
            open_entry = entry;
        }

        disk_ejected = true;
        return true;
    }

    if (disk_index < disk_images.size())
    {
        int drive = get_entry_drive(disk_index);
        disk_close_open_drive(drive);

        if (!disk_insert(disk_index, drive))
            return false;
    }

    open_drive = -1;
    open_entry = -1;
    disk_ejected = false;
    return true;
}

static bool disk_get_eject_state(void)
{
    update_floppy_drive();
    return disk_ejected;
}

static unsigned disk_get_image_index(void)
{
    update_floppy_drive();
    return disk_index;
}

static bool disk_set_image_index(unsigned index)
{
    update_floppy_drive();

    if (!disk_ejected || index > disk_images.size())
        return false;

    if (index < disk_images.size())
        disk_close_open_drive(get_entry_drive(index));

    disk_index = index;
    return true;
}

static unsigned disk_get_num_images(void)
{
    return (unsigned)disk_images.size();
}

static bool disk_replace_image_index(unsigned index, const struct retro_game_info* info)
{
    if (!disk_ejected || index >= disk_images.size())
        return false;

    for (int i = 0; i < DISK_DRIVE_COUNT; i++)
    {
        if (drive_entry[i] == (int)index)
            return false;
    }

    if (!info || !info->path)
    {
        disk_images.erase(disk_images.begin() + index);

        for (int i = 0; i < DISK_DRIVE_COUNT; i++)
            disk_shift_entry(drive_entry[i], index, -1);

        disk_shift_entry(open_entry, index, -1);

        if (disk_index > index || (disk_index >= disk_images.size() && disk_index > 0))
            disk_index--;

        return true;
    }

    std::vector<DiskSetImage> images;

    if (!disk_add_images(info->path, images) || images.empty())
        return false;

    if (open_entry == (int)index)
        open_entry = -1;

    int added = (int)images.size() - 1;
    disk_images[index] = images[0];
    disk_images.insert(disk_images.begin() + index + 1, images.begin() + 1, images.end());

    for (int i = 0; i < DISK_DRIVE_COUNT; i++)
        disk_shift_entry(drive_entry[i], index + 1, added);

    disk_shift_entry(open_entry, index + 1, added);

    if (disk_index > index)
        disk_index += added;

    return true;
}

static bool disk_add_image_index(void)
{
    if (!disk_ejected)
        return false;

    DiskSetImage image;
    image.image = 0;
    image.disk = 0;
    image.crc = 0;
    image.crc_known = false;
    image.cdrom = false;
    image.save_disk = false;
    disk_images.push_back(image);
    return true;
}

static bool disk_set_initial_image(unsigned index, const char* path)
{
    if (!path || !path[0])
        return false;

    disk_initial_index = index;
    disk_initial_path = path;
    return true;
}

static bool disk_get_image_path(unsigned index, char* path, size_t len)
{
    if (!path || len == 0 || index >= disk_images.size() || disk_images[index].path.empty())
        return false;

    snprintf(path, len, "%s", disk_images[index].path.c_str());
    return true;
}

static bool disk_get_image_label(unsigned index, char* label, size_t len)
{
    if (!label || len == 0 || index >= disk_images.size())
        return false;

    snprintf(label, len, "%s", disk_images[index].label.c_str());
    return true;
}

static bool floppy_load_image(unsigned index, int floppy)
{
    const DiskSetImage& image = disk_images[index];
    std::vector<u8> file;
    std::vector<u8> copy;
    std::string working(image.path);
    const u8* data = NULL;
    const u8* source = NULL;
    u32 size = 0;
    u32 source_size = 0;
    u32 data_crc = 0;

    if (image.save_disk)
    {
        if (!MediaFile::ReadFile(image.path.c_str(), CONTENT_MAX_SIZE, &file))
            return false;

        data = file.data();
        size = (u32)file.size();
    }
    else
    {
        u32 offset = 0;

        if (!FloppySet::ReadDisk(image.path.c_str(), image.image, image.disk, file, &offset, &size))
            return false;

        char suffix[64];
        bool earlier_member = false;

        for (size_t i = 0; !earlier_member && i < disk_images.size(); i++)
        {
            const DiskSetImage& other = disk_images[i];
            earlier_member = !other.cdrom && !other.save_disk && other.path == image.path &&
                other.image < image.image && other.crc == image.crc;
        }

        if (earlier_member)
            snprintf(suffix, sizeof(suffix), ".%08X.%d.%d.geartowns.d77", image.crc, image.image + 1, image.disk + 1);
        else if (FloppyImage::HasEarlierCopy(file.data(), (u32)file.size(), image.disk))
            snprintf(suffix, sizeof(suffix), ".%08X.%d.geartowns.d77", image.crc, image.disk + 1);
        else
            snprintf(suffix, sizeof(suffix), ".%08X.geartowns.d77", image.crc);

        working = retro_save_directory;
        append_path_component(working, (get_file_name(image.path.c_str(), true) + suffix).c_str());
        data = file.data() + offset;
        source = data;
        source_size = size;

        if (FloppySet::ReadWorkingCopy(working.c_str(), copy))
        {
            log_cb(RETRO_LOG_INFO, "Loading floppy working copy: %s\n", working.c_str());
            data_crc = FloppyImage::CalculateDataCRC(data, size);
            data = copy.data();
            size = (u32)copy.size();
        }
    }

    if (!core->InsertFloppy(floppy, data, size, false, image.crc, data_crc, source, source_size))
        return false;

    floppy_working_path[floppy] = working;
    floppy_idle_flush[floppy].Reset();
    drive_entry[DISK_DRIVE_FLOPPY_1 + floppy] = (int)index;
    log_cb(RETRO_LOG_INFO, "Floppy %d: %s\n", floppy + 1, image.path.c_str());
    return true;
}

static bool floppy_flush(int floppy)
{
    FloppyDisk* disk = core->GetFloppy(floppy);

    if (!disk->IsInserted() || !disk->IsDirty())
        return true;

    if (floppy_working_path[floppy].empty() ||
        !MediaFile::WriteFileAtomic(floppy_working_path[floppy].c_str(), disk->GetImage(), disk->GetImageSize()))
        return false;

    disk->ClearDirty();
    log_cb(RETRO_LOG_INFO, "Floppy changes saved to %s\n", floppy_working_path[floppy].c_str());
    return true;
}

static void floppy_update(void)
{
    for (int i = 0; i < FDC_DRIVES; i++)
    {
        FloppyDisk* disk = core->GetFloppy(i);

        if (!disk->IsInserted() ||
            !floppy_idle_flush[i].Tick(disk->GetWriteCount(), disk->IsDirty(), k_idle_flush_floppy_frames))
            continue;

        if (floppy_idle_flush[i].Done(floppy_flush(i)))
        {
            log_cb(RETRO_LOG_ERROR, "Unable to save the floppy %d changes\n", i + 1);
            show_message("Unable to save the floppy disk changes", 3, RETRO_LOG_ERROR);
        }
    }
}

static bool hard_disk_attach(const char* path)
{
    if (content_loaded)
    {
        log_cb(RETRO_LOG_ERROR, "Hard disks are attached with the content and can't be swapped: %s\n", path);
        return false;
    }

    int id = HardDiskImage::GetImageId(path);

    for (int i = 0; (id < 0) && (i < GT_MAX_HARD_DISKS); i++)
    {
        if (!core->GetHardDisk(i)->IsOpen())
            id = i;
    }

    if (id < 0)
    {
        log_cb(RETRO_LOG_ERROR, "Every SCSI ID already has a hard disk: %s\n", path);
        return false;
    }

    if (core->GetHardDisk(id)->IsOpen())
    {
        log_cb(RETRO_LOG_ERROR, "SCSI ID %d already has a hard disk: %s\n", id, path);
        return false;
    }

    std::string name = get_file_name(path, false);
    size_t dot = name.find_last_of('.');
    std::string working = retro_save_directory;
    std::string extension = ends_with_no_case(path, ".chd") ? ".hdd" : name.substr(dot);
    append_path_component(working, (get_save_disk_name(name.substr(0, dot)) + ".save" + extension).c_str());

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        const std::string& other = hard_disk_working_path[i];

        if (core->GetHardDisk(i)->IsOpen() && (other.length() == working.length()) &&
            ends_with_no_case(other.c_str(), working.c_str()))
        {
            log_cb(RETRO_LOG_ERROR, "The hard disk on SCSI ID %d already uses the working copy %s: %s\n", i,
                working.c_str(), path);
            return false;
        }
    }

    if (!core->AttachHardDisk(id, path, false, working.c_str()))
    {
        log_cb(RETRO_LOG_ERROR, "Unable to attach the hard disk image %s\n", path);
        return false;
    }

    hard_disk_working_path[id] = working;

    log_cb(RETRO_LOG_INFO, "Hard disk on SCSI ID %d: %s\n", id, path);
    return true;
}

static void hard_disk_update(void)
{
    u32 count = 0;
    u32 unflushed = 0;

    for (int i = 0; i < GT_MAX_HARD_DISKS; i++)
    {
        HardDiskImage* image = core->GetHardDisk(i);
        count += image->GetWriteCount();
        unflushed += image->GetUnflushedBlocks();
    }

    if (!hard_disk_idle_flush.Tick(count, unflushed != 0, k_idle_flush_hard_disk_frames,
        unflushed >= k_idle_flush_hard_disk_blocks))
        return;

    if (hard_disk_idle_flush.Done(core->FlushHardDisks()))
    {
        log_cb(RETRO_LOG_ERROR, "Unable to save the hard disk changes\n");
        show_message("Unable to save the hard disk changes", 3, RETRO_LOG_ERROR);
    }
}

static void memory_card_load(void)
{
    memory_card_path.clear();
    memory_card_idle_flush.Reset();
    core->EjectMemoryCard();

    if (memory_card_mode == 0)
        return;

    std::string name = memory_card_mode == 1 ? get_save_disk_name(get_file_name(retro_game_path, true)) : "geartowns";
    std::string path = retro_save_directory;
    append_path_component(path, (name + ".icm").c_str());
    std::vector<u8> data;
    bool loaded = MediaFile::ReadFile(path.c_str(), k_memory_card_max_size, &data);

    if (loaded || MediaFile::Exists(path.c_str()))
    {
        if (!loaded || !core->InsertMemoryCard(data.data(), (u32)data.size(), false))
        {
            log_cb(RETRO_LOG_ERROR, "Unable to load the IC memory card, a whole number of KB up to 64 MB: %s\n",
                path.c_str());
            show_message("Unable to load the IC memory card", 3, RETRO_LOG_ERROR);
            return;
        }
    }
    else
    {
        data.assign(memory_card_size, 0xFF);

        if (!MediaFile::WriteFileAtomic(path.c_str(), data.data(), memory_card_size) ||
            !core->InsertMemoryCard(data.data(), memory_card_size, false))
        {
            log_cb(RETRO_LOG_ERROR, "Unable to create the IC memory card %s\n", path.c_str());
            return;
        }

        log_cb(RETRO_LOG_INFO, "Created a blank IC memory card\n");
    }

    memory_card_path = path;
    log_cb(RETRO_LOG_INFO, "IC memory card: %s\n", path.c_str());
}

static bool memory_card_flush(void)
{
    MemoryCard* card = core->GetMemoryCard();

    if (!card->IsInserted() || !card->IsDirty())
        return true;

    if (memory_card_path.empty() || !MediaFile::WriteFileAtomic(memory_card_path.c_str(), card->GetImage(), card->GetSize()))
        return false;

    card->ClearDirty();
    log_cb(RETRO_LOG_INFO, "IC memory card changes saved to %s\n", memory_card_path.c_str());
    return true;
}

static void memory_card_update(void)
{
    MemoryCard* card = core->GetMemoryCard();

    if (!card->IsInserted() ||
        !memory_card_idle_flush.Tick(card->GetWriteCount(), card->IsDirty(), k_idle_flush_memory_card_frames))
        return;

    if (memory_card_idle_flush.Done(memory_card_flush()))
    {
        log_cb(RETRO_LOG_ERROR, "Unable to save the IC memory card changes\n");
        show_message("Unable to save the IC memory card changes", 3, RETRO_LOG_ERROR);
    }
}

static void cmos_load(void)
{
    GT_Machine_Model model = core->GetPendingMachineConfig().model;
    std::string name(k_machine_profiles[model].key);

    cmos_shared_active = cmos_shared;
    cmos_idle_flush.Reset();
    cmos_path = retro_save_directory;
    append_path_component(cmos_path, (name + ".geartowns.cmos").c_str());

    GT_CMOS_File_Result result = core->LoadCMOSFile(cmos_shared_active ? cmos_path.c_str() : NULL, model);

    if (result == GT_CMOS_FILE_LOADED)
        log_cb(RETRO_LOG_INFO, "CMOS loaded from %s\n", cmos_path.c_str());
    else if (result == GT_CMOS_FILE_INVALID)
        log_cb(RETRO_LOG_ERROR, "Invalid CMOS file: %s\n", cmos_path.c_str());
}

static void cmos_save(void)
{
    if (!cmos_shared_active)
        return;

    GT_CMOS_File_Result result = core->SaveCMOSFileIfChanged(cmos_path.c_str());

    if (result == GT_CMOS_FILE_UNCHANGED)
        return;

    bool saved = result == GT_CMOS_FILE_SAVED;

    if (saved)
        log_cb(RETRO_LOG_INFO, "CMOS saved to %s\n", cmos_path.c_str());

    if (cmos_idle_flush.Done(saved))
    {
        log_cb(RETRO_LOG_ERROR, "Unable to save the CMOS to %s\n", cmos_path.c_str());
        show_message("Unable to save the CMOS", 3, RETRO_LOG_ERROR);
    }
}

static void cmos_update(void)
{
    if (cmos_idle_flush.Tick(0, true, k_idle_flush_cmos_frames))
        cmos_save();
}
