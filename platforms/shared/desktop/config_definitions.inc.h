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

#include "config_macros.h"
#include "hotkeys.h"
#include "shader_preset.h"

static void process_machine_model(config_Operation operation, int* model);
static void process_machine_value(config_Operation operation, const char* key, int* value, const int* values, int count);
static void process_machine_fpu(config_Operation operation, int* fpu);
static void process_machine_speed_mode(config_Operation operation, int* speed_mode);
static void process_machine_midi_card(config_Operation operation, int* midi_card);

static inline void process(config_Operation operation)
{
    //**************************************
    // Debug
    //**************************************

    // Debugger
    CONFIG_BOOL("Debug", "Debug", config_debug.debug, false);
    CONFIG_BOOL("Debug", "Screen", config_debug.show_screen, true);
    CONFIG_BOOL("Debug", "Memory", config_debug.show_memory, false);
    CONFIG_BOOL("Debug", "Disassembler", config_debug.show_disassembler, true);
    CONFIG_BOOL("Debug", "Processor", config_debug.show_processor, true);
    CONFIG_BOOL("Debug", "ProcessorDetails", config_debug.show_processor_details, false);
    CONFIG_BOOL("Debug", "FPU", config_debug.show_x87, false);
    CONFIG_BOOL("Debug", "CallStack", config_debug.show_call_stack, false);
    CONFIG_BOOL("Debug", "DescriptorTables", config_debug.show_i386_descriptors, false);
    CONFIG_BOOL("Debug", "Paging", config_debug.show_i386_paging, false);
    CONFIG_BOOL("Debug", "TraceLogger", config_debug.show_trace_logger, false);
    CONFIG_BOOL("Debug", "Profiler", config_debug.show_profiler, false);
    CONFIG_BOOL("Debug", "Breakpoints", config_debug.show_breakpoints, false);
    CONFIG_BOOL("Debug", "Symbols", config_debug.show_symbols, false);
    CONFIG_BOOL("Debug", "Rewind", config_debug.show_rewind, false);
    CONFIG_BOOL("Debug", "Interrupts", config_debug.show_pic, false);
    CONFIG_BOOL("Debug", "Timers", config_debug.show_pit, false);
    CONFIG_BOOL("Debug", "DMA", config_debug.show_dma, false);
    CONFIG_BOOL("Debug", "RTC", config_debug.show_rtc, false);
    CONFIG_BOOL("Debug", "SystemControl", config_debug.show_system_control, false);
    CONFIG_BOOL("Debug", "Keyboard", config_debug.show_keyboard, false);
    CONFIG_BOOL("Debug", "GamePorts", config_debug.show_game_ports, false);
    CONFIG_BOOL("Debug", "CRTC", config_debug.show_crtc, false);
    CONFIG_BOOL("Debug", "CRTCRegisters", config_debug.show_crtc_registers, false);
    CONFIG_BOOL("Debug", "HiResCRTC", config_debug.show_hires_crtc, false);
    CONFIG_BOOL("Debug", "VideoOutput", config_debug.show_video_output, false);
    CONFIG_BOOL("Debug", "Palettes", config_debug.show_palettes, false);
    CONFIG_BOOL("Debug", "Framebuffers", config_debug.show_framebuffers, false);
    CONFIG_BOOL("Debug", "Sprites", config_debug.show_sprites, false);
    CONFIG_INT_RANGE("Debug", "FramebufferTab", config_debug.framebuffer_tab, 0, 0, 3);
    CONFIG_INT_RANGE("Debug", "FramebufferZoom", config_debug.framebuffer_zoom, 0, 0, 2);
    CONFIG_BOOL("Debug", "FramebufferShowWindow", config_debug.framebuffer_show_window, true);
    CONFIG_INT_RANGE("Debug", "FramebufferSpritePage", config_debug.framebuffer_sprite_page, 0, 0, 1);
    CONFIG_BOOL("Debug", "SpritePNGCheckerboard", config_debug.sprite_png_checkerboard, false);
    CONFIG_INT_RANGE("Debug", "FramebufferCustomOffset", config_debug.framebuffer_custom_offset, 0, 0, 0xFFFFF);
    CONFIG_INT_RANGE("Debug", "FramebufferCustomFormat", config_debug.framebuffer_custom_format, 0, 0, 3);
    CONFIG_INT_RANGE("Debug", "FramebufferCustomWidth", config_debug.framebuffer_custom_width, 512, 1, 1024);
    CONFIG_INT_RANGE("Debug", "FramebufferCustomHeight", config_debug.framebuffer_custom_height, 256, 1, 512);
    CONFIG_INT_RANGE("Debug", "FramebufferCustomPalette", config_debug.framebuffer_custom_palette, 0, 0, 2);
    CONFIG_INT_RANGE("Debug", "SpriteFilter", config_debug.sprite_filter, 0, 0, 2);
    CONFIG_BOOL("Debug", "YM3438", config_debug.show_ym3438, false);
    CONFIG_BOOL("Debug", "YM3438Registers", config_debug.show_ym3438_registers, false);
    CONFIG_BOOL("Debug", "RF5C68", config_debug.show_rf5c68, false);
    CONFIG_BOOL("Debug", "PCM16", config_debug.show_pcm16, false);
    CONFIG_BOOL("Debug", "MIDI", config_debug.show_midi, false);
    CONFIG_BOOL("Debug", "SoundControl", config_debug.show_sound_control, false);
    CONFIG_INT_RANGE("Debug", "RF5C68WaveBank", config_debug.rf5c68_wave_bank, 0, 0, 15);
    CONFIG_BOOL("Debug", "CDROM", config_debug.show_cdrom, false);
    CONFIG_BOOL("Debug", "CDROMTOC", config_debug.show_cdrom_toc, false);
    CONFIG_BOOL("Debug", "CDROMAudio", config_debug.show_cdrom_audio, false);
    CONFIG_BOOL("Debug", "FDC", config_debug.show_fdc, false);
    CONFIG_BOOL("Debug", "FloppyDrives", config_debug.show_floppy_drives, false);
    CONFIG_BOOL("Debug", "SCSI", config_debug.show_scsi, false);
    CONFIG_BOOL("Debug", "SCSIDisks", config_debug.show_scsi_disks, false);
    CONFIG_BOOL("Debug", "SerialPort", config_debug.show_serial_port, false);
    CONFIG_BOOL("Debug", "DiskViewer", config_debug.show_disk_viewer, false);
    CONFIG_INT_RANGE("Debug", "DiskViewerDrive", config_debug.disk_viewer_drive, 0, 0, 1);
    CONFIG_INT_RANGE("Debug", "DiskViewerCylinder", config_debug.disk_viewer_cylinder, 0, 0, 81);
    CONFIG_INT_RANGE("Debug", "DiskViewerHead", config_debug.disk_viewer_head, 0, 0, 1);
    CONFIG_BOOL("Debug", "AutoDebugSettings", config_debug.auto_debug_settings, false);

    // Trace logger
    CONFIG_BOOL("Debug", "TraceCounter", config_debug.trace_counter, true);
    CONFIG_BOOL("Debug", "TraceTime", config_debug.trace_time, false);
    CONFIG_BOOL("Debug", "TraceKeepAcrossResets", config_debug.trace_keep_across_resets, true);
    CONFIG_BOOL("Debug", "TraceCycles", config_debug.trace_cycles, false);
    CONFIG_BOOL("Debug", "TraceLinear", config_debug.trace_linear, false);
    CONFIG_BOOL("Debug", "TraceRegisters", config_debug.trace_registers, false);
    CONFIG_BOOL("Debug", "TraceSegments", config_debug.trace_segments, false);
    CONFIG_BOOL("Debug", "TraceFlags", config_debug.trace_flags, false);
    CONFIG_BOOL("Debug", "TraceBytes", config_debug.trace_bytes, false);
    CONFIG_BOOL("Debug", "TraceCpuEnabled", config_debug.trace_cpu_enabled, true);
    CONFIG_BOOL("Debug", "TraceCpu", config_debug.trace_cpu, true);
    CONFIG_BOOL("Debug", "TraceIo", config_debug.trace_io, false);
    CONFIG_BOOL("Debug", "TracePic", config_debug.trace_pic, false);
    CONFIG_BOOL("Debug", "TraceTimer", config_debug.trace_timer, false);
    CONFIG_BOOL("Debug", "TraceDma", config_debug.trace_dma, false);
    CONFIG_BOOL("Debug", "TraceVideo", config_debug.trace_video, false);
    CONFIG_BOOL("Debug", "TraceSprite", config_debug.trace_sprite, false);
    CONFIG_BOOL("Debug", "TraceFm", config_debug.trace_fm, false);
    CONFIG_BOOL("Debug", "TracePcm", config_debug.trace_pcm, false);
    CONFIG_BOOL("Debug", "TracePcm16", config_debug.trace_pcm16, false);
    CONFIG_BOOL("Debug", "TraceMidi", config_debug.trace_midi, false);
    CONFIG_BOOL("Debug", "TraceMixer", config_debug.trace_mixer, false);
    CONFIG_BOOL("Debug", "TraceCdrom", config_debug.trace_cdrom, false);
    CONFIG_BOOL("Debug", "TraceFdc", config_debug.trace_fdc, false);
    CONFIG_BOOL("Debug", "TraceScsi", config_debug.trace_scsi, false);
    CONFIG_BOOL("Debug", "TraceSerial", config_debug.trace_serial, false);
    CONFIG_BOOL("Debug", "TraceKeyboard", config_debug.trace_keyboard, false);
    CONFIG_BOOL("Debug", "TraceInput", config_debug.trace_input, false);
    CONFIG_BOOL("Debug", "TraceSystem", config_debug.trace_system, false);
    CONFIG_INT_RANGE("Debug", "TraceCpuInterruptEvents", config_debug.trace_cpu_interrupt_events,
        TRACE_CPU_INTERRUPT_EVENT_DEFAULT, 0, TRACE_CPU_INTERRUPT_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceIoEvents", config_debug.trace_io_events, TRACE_IO_EVENT_ALL, 0, TRACE_IO_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TracePicEvents", config_debug.trace_pic_events, TRACE_PIC_EVENT_DEFAULT, 0,
        TRACE_PIC_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceTimerEvents", config_debug.trace_timer_events, TRACE_TIMER_EVENT_ALL, 0,
        TRACE_TIMER_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceDmaEvents", config_debug.trace_dma_events, TRACE_DMA_EVENT_ALL, 0,
        TRACE_DMA_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceVideoEvents", config_debug.trace_video_events, TRACE_VIDEO_EVENT_DEFAULT, 0,
        TRACE_VIDEO_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceSpriteEvents", config_debug.trace_sprite_events, TRACE_SPRITE_EVENT_ALL, 0,
        TRACE_SPRITE_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceFmEvents", config_debug.trace_fm_events, TRACE_FM_EVENT_DEFAULT, 0,
        TRACE_FM_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TracePcmEvents", config_debug.trace_pcm_events, TRACE_PCM_EVENT_ALL, 0,
        TRACE_PCM_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TracePcm16Events", config_debug.trace_pcm16_events, TRACE_PCM16_EVENT_DEFAULT, 0,
        TRACE_PCM16_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceMidiEvents", config_debug.trace_midi_events, TRACE_MIDI_EVENT_DEFAULT, 0,
        TRACE_MIDI_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceMixerEvents", config_debug.trace_mixer_events, TRACE_MIXER_EVENT_ALL, 0,
        TRACE_MIXER_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceCdromEvents", config_debug.trace_cdrom_events, TRACE_CDROM_EVENT_ALL, 0,
        TRACE_CDROM_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceFdcEvents", config_debug.trace_fdc_events, TRACE_FDC_EVENT_ALL, 0,
        TRACE_FDC_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceScsiEvents", config_debug.trace_scsi_events, TRACE_SCSI_EVENT_DEFAULT, 0,
        TRACE_SCSI_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceSerialEvents", config_debug.trace_serial_events, TRACE_SERIAL_EVENT_DEFAULT, 0,
        TRACE_SERIAL_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceKeyboardEvents", config_debug.trace_keyboard_events, TRACE_KEYBOARD_EVENT_ALL, 0,
        TRACE_KEYBOARD_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceInputEvents", config_debug.trace_input_events, TRACE_INPUT_EVENT_DEFAULT, 0,
        TRACE_INPUT_EVENT_ALL);
    CONFIG_INT_RANGE("Debug", "TraceSystemEvents", config_debug.trace_system_events, TRACE_SYSTEM_EVENT_DEFAULT, 0,
        TRACE_SYSTEM_EVENT_ALL);
    CONFIG_INT("Debug", "TraceVBlankWatchAddress", config_debug.trace_vblank_watch_address, 0);
    CONFIG_INT_RANGE("Debug", "TraceVBlankWatchOperation", config_debug.trace_vblank_watch_operation, 1, 0, 2);
    CONFIG_INT_RANGE("Debug", "TraceOutput", config_debug.trace_output, 0, 0, 1);
    CONFIG_INT_RANGE("Debug", "TraceCapacity", config_debug.trace_capacity, 0, 0, 4);
    CONFIG_INT_RANGE("Debug", "TraceDiskDirOption", config_debug.trace_disk_dir_option, 0, 0, 2);
    CONFIG_INT_RANGE("Debug", "TraceDiskSize", config_debug.trace_disk_size, 2, 0, 6);
    CONFIG_STRING_NOT_EMPTY("Debug", "TraceDiskPath", config_debug.trace_disk_path, config_root_path);
    CONFIG_STRING("Debug", "TraceFilterCode", config_debug.trace_filter_code, "");
    CONFIG_STRING("Debug", "TraceFilterPorts", config_debug.trace_filter_ports, "");
    CONFIG_STRING("Debug", "TraceFilterInterrupts", config_debug.trace_filter_interrupts, "");

    // Disassembler
    CONFIG_BOOL("Debug", "DisBytes", config_debug.dis_show_bytes, true);
    CONFIG_BOOL("Debug", "DisSymbols", config_debug.dis_show_symbols, true);
    CONFIG_BOOL("Debug", "DisSegment", config_debug.dis_show_segment, true);
    CONFIG_BOOL("Debug", "DisAutoSymbols", config_debug.dis_show_auto_symbols, true);
    CONFIG_BOOL("Debug", "DisDimAutoSymbols", config_debug.dis_dim_auto_symbols, false);
    CONFIG_BOOL("Debug", "DisReplaceSymbols", config_debug.dis_replace_symbols, true);
    CONFIG_BOOL("Debug", "DisReplaceLabels", config_debug.dis_replace_labels, true);
    CONFIG_INT_RANGE("Debug", "DisLookAheadCount", config_debug.dis_look_ahead_count, 20, 0, 100);
    CONFIG_BOOL("Debug", "StepSkipInterrupts", config_debug.step_skip_interrupts, false);

    // Interface
    CONFIG_INT_RANGE("Debug", "FontType", config_debug.font_type, 0, 0, 1);
    CONFIG_INT_RANGE("Debug", "FontSize", config_debug.font_size, 0, 0, 3);
    CONFIG_INT_RANGE("Debug", "Scale", config_debug.scale, 1, 1, 10);
    CONFIG_INT_RANGE("Debug", "AspectRatio", config_debug.ratio, 0, 0, 3);
    CONFIG_BOOL("Debug", "MultiViewport", config_debug.multi_viewport, false);
    CONFIG_BOOL("Debug", "SingleInstance", config_debug.single_instance, false);

    //**************************************
    // Emulator
    //**************************************

    // Window and interface
    CONFIG_BOOL("Emulator", "Maximized", config_emulator.maximized, false);
    CONFIG_BOOL("Emulator", "FullScreen", config_emulator.fullscreen, false);
    CONFIG_INT("Emulator", "FullScreenMode", config_emulator.fullscreen_mode, 0);
    CONFIG_BOOL("Emulator", "AlwaysShowMenu", config_emulator.always_show_menu, false);
    CONFIG_INT_RANGE("Emulator", "Theme", config_emulator.theme, config_Theme_Dark, config_Theme_Light, config_Theme_Dark);
    CONFIG_INT("Emulator", "WindowWidth", config_emulator.window_width,
               operation == config_Operation_Defaults ? 800 : 770);
    CONFIG_INT("Emulator", "WindowHeight", config_emulator.window_height,
               operation == config_Operation_Defaults ? 640 : 600);
    CONFIG_BOOL("Emulator", "ShowNotifications", config_emulator.show_notifications, true);
    CONFIG_INT_RANGE("Emulator", "NotificationDuration", config_emulator.notification_duration, 4, 3, 10);
    CONFIG_BOOL("Emulator", "ShowDriveActivity", config_emulator.show_drive_activity, true);
    CONFIG_BOOL("Emulator", "AllowScreenSaver", config_emulator.allow_screensaver, false);

    // Emulation
    CONFIG_INT("Emulator", "FFWD", config_emulator.ffwd_speed, 1);
    CONFIG_BOOL("Emulator", "FFWDLoads", config_emulator.ffwd_loads, false);
    CONFIG_BOOL("Emulator", "FFWDLoadsNotification", config_emulator.ffwd_loads_notification, true);
    CONFIG_INT_RANGE("Emulator", "RunAhead", config_emulator.runahead, 0, 0, 3);
    CONFIG_INT_RANGE("Emulator", "SaveSlot", config_emulator.save_slot, 0, 0, 4);
    CONFIG_BOOL("Emulator", "RotateSaveSlot", config_emulator.rotate_save_slot, false);
    CONFIG_BOOL("Emulator", "StartPaused", config_emulator.start_paused, false);
    CONFIG_BOOL("Emulator", "PowerOnAtStartup", config_emulator.power_on_startup, true);
    CONFIG_INT_RANGE("Emulator", "DefaultBootDevice", config_emulator.default_boot_device, GT_BOOT_DEVICE_AUTO,
        GT_BOOT_DEVICE_AUTO, GT_BOOT_DEVICE_COUNT - 1);
    CONFIG_BOOL("Emulator", "PauseWhenInactive", config_emulator.pause_when_inactive, false);
    CONFIG_BOOL("Emulator", "PreloadCDROM", config_emulator.preload_cdrom, false);
    CONFIG_INT_RANGE("Emulator", "CDROMSpeed", config_emulator.cdrom_speed, 0, 0, 4);
    CONFIG_BOOL("Emulator", "Dynarec", config_emulator.dynarec, true);

    // Files and paths
    CONFIG_INT("Emulator", "SaveStatesDirOption", config_emulator.savestates_dir_option, 0);
    CONFIG_STRING_NOT_EMPTY("Emulator", "SaveStatesPath", config_emulator.savestates_path, config_root_path);
    CONFIG_INT("Emulator", "SaveFilesDirOption", config_emulator.savefiles_dir_option, 0);
    CONFIG_STRING_NOT_EMPTY("Emulator", "SaveFilesPath", config_emulator.savefiles_path, config_root_path);
    CONFIG_INT("Emulator", "ScreenshotDirOption", config_emulator.screenshots_dir_option, 0);
    CONFIG_STRING_NOT_EMPTY("Emulator", "ScreenshotPath", config_emulator.screenshots_path, config_root_path);
    CONFIG_INT("Emulator", "VideoRecordingDirOption", config_emulator.video_recordings_dir_option, 0);
    CONFIG_STRING_NOT_EMPTY("Emulator", "VideoRecordingPath", config_emulator.video_recordings_path, config_root_path);
    CONFIG_STRING_ARRAY("Emulator", "RecentROM%d", config_emulator.recent_roms, config_max_recent_roms, "");

    // Firmware
    CONFIG_STRING("Firmware", "Default", config_emulator.bios_path, "");

    for (int i = 0; i < GT_MACHINE_RELEASE_ORDER_COUNT; i++)
    {
        GT_Machine_Model model = k_machine_release_order[i];
        CONFIG_STRING("Firmware", k_machine_profiles[model].key, config_machine.firmware_paths[model], "");
    }

    // Floppy drives
    CONFIG_INT_RANGE("Floppy", "RememberChanges", config_emulator.floppy_changes, 2, 0, 2);
    CONFIG_BOOL("Floppy", "Drive1WriteProtected", config_emulator.floppy_write_protected[0], false);
    CONFIG_BOOL("Floppy", "Drive2WriteProtected", config_emulator.floppy_write_protected[1], false);
    CONFIG_STRING_ARRAY("Floppy", "Recent%d", config_emulator.recent_floppies, config_max_recent_floppies, "");

    // Hard disks
    CONFIG_INT_ARRAY("HardDisk", "WriteProtected%d", config_emulator.hard_disk_write_protected, GT_MAX_HARD_DISKS, 0);
    CONFIG_STRING_ARRAY("HardDisk", "Recent%d", config_emulator.recent_hard_disks, config_max_recent_hard_disks, "");
    CONFIG_BOOL("HardDisk", "AssignDriveLetters", config_emulator.hard_disk_drive_letters, true);
    CONFIG_BOOL("HardDisk", "FastTiming", config_emulator.hard_disk_fast_timing, false);

    // IC memory card
    CONFIG_BOOL("MemoryCard", "WriteProtected", config_emulator.memory_card_write_protected, false);
    CONFIG_STRING_ARRAY("MemoryCard", "Recent%d", config_emulator.recent_memory_cards, config_max_recent_memory_cards, "");

    // Remembered drives
    CONFIG_BOOL("Drives", "Remember", config_emulator.remember_drives, false);
    CONFIG_STRING_ARRAY("Drives", "HardDisk%d", config_drives.hard_disks, GT_MAX_HARD_DISKS, "");
    CONFIG_STRING_ARRAY("Drives", "Floppy%d", config_drives.floppies, config_floppy_drives, "");
    CONFIG_INT_ARRAY("Drives", "FloppyIndex%d", config_drives.floppy_indexes, config_floppy_drives, 0);
    CONFIG_STRING("Drives", "MemoryCard", config_drives.memory_card, "");
    CONFIG_STRING("Drives", "CDROM", config_drives.cdrom, "");
    CONFIG_INT_MIN("Drives", "CDROMIndex", config_drives.cdrom_index, 0, 0);

    CONFIG_STRING("Serial", "Device", config_serial.device, "");
    CONFIG_INT_RANGE("Serial", "Lines", config_serial.lines, config_SerialLines_Device, 0, config_SerialLines_Count - 1);

    // File dialogs
    CONFIG_STRING("FileDialogs", "ROM", config_file_dialogs.rom, "");
    CONFIG_STRING("FileDialogs", "States", config_file_dialogs.states, "");
    CONFIG_STRING("FileDialogs", "Floppies", config_file_dialogs.floppies, "");
    CONFIG_STRING("FileDialogs", "FloppyFiles", config_file_dialogs.floppy_files, "");
    CONFIG_STRING("FileDialogs", "HardDisks", config_file_dialogs.hard_disks, "");
    CONFIG_STRING("FileDialogs", "MemoryCards", config_file_dialogs.memory_cards, "");
    CONFIG_STRING("FileDialogs", "Screenshots", config_file_dialogs.screenshots, "");
    CONFIG_STRING("FileDialogs", "Recordings", config_file_dialogs.recordings, "");
    CONFIG_STRING("FileDialogs", "Debug", config_file_dialogs.debug, "");

    // Services
    CONFIG_INT("Emulator", "MCPTCPPort", config_emulator.mcp_tcp_port, 7777);
    CONFIG_STRING_NOT_EMPTY("Emulator", "MCPHTTPAddress", config_emulator.mcp_http_address, "127.0.0.1");

    // Machine
    process_machine_model(operation, &config_machine.model);
    process_machine_value(operation, "CPUSpeed", &config_machine.cpu_mhz, k_machine_cpu_speeds_mhz, GT_MACHINE_CPU_SPEED_COUNT);
    process_machine_value(operation, "RAM", &config_machine.ram_mb, k_machine_ram_sizes_mb, GT_MACHINE_RAM_SIZE_COUNT);
    process_machine_fpu(operation, &config_machine.fpu);
    process_machine_speed_mode(operation, &config_machine.speed_mode);
    process_machine_midi_card(operation, &config_machine.midi_card);
    CONFIG_BOOL("Machine", "PrefetchQueue", config_machine.prefetch, false);

    //**************************************
    // Video
    //**************************************

    // Display
    CONFIG_INT("Video", "Scale", config_video.scale, 0);
    CONFIG_INT_RANGE("Video", "ScaleManual", config_video.scale_manual, 1, 1, 20);
    CONFIG_INT_RANGE("Video", "AspectRatio", config_video.ratio, 1, 0, 3);
    CONFIG_BOOL("Video", "NativeResolution", config_video.native_resolution, true);
    CONFIG_BOOL("Video", "FPS", config_video.fps, false);
    CONFIG_INT_RANGE("Video", "ShaderMode", config_video.shader_mode, config_ShaderMode_PixelPerfect, config_ShaderMode_PixelPerfect, config_ShaderMode_External);

    if (operation == config_Operation_Write)
    {
        std::string preset_file = get_filename(config_video.shader_preset_path.c_str());
        CONFIG_STRING("Video", "ShaderPresetFile", preset_file, "");
    }
    else
    {
        CONFIG_STRING("Video", "ShaderPresetFile", config_video.shader_preset_path, "");
    }

    CONFIG_INT_RANGE("Video", "MonitorBrightness", config_video.monitor.brightness, config_monitor_defaults.brightness, -100, 100);
    CONFIG_INT_RANGE("Video", "MonitorContrast", config_video.monitor.contrast, config_monitor_defaults.contrast, 50, 200);
    CONFIG_INT_RANGE("Video", "MonitorSaturation", config_video.monitor.saturation, config_monitor_defaults.saturation, 0, 200);
    CONFIG_INT_RANGE("Video", "MonitorHue", config_video.monitor.hue, config_monitor_defaults.hue, -60, 60);
    CONFIG_INT_RANGE("Video", "MonitorTemperature", config_video.monitor.temperature, config_monitor_defaults.temperature, 4000, 12000);
    CONFIG_INT_RANGE("Video", "MonitorGamma", config_video.monitor.gamma, config_monitor_defaults.gamma, 50, 200);

    CONFIG_INT_RANGE("Video", "SyncMode", config_video.sync_mode, config_VideoSync_Fixed, config_VideoSync_Disabled, config_VideoSync_VRR);
    CONFIG_INT_RANGE("Video", "RecordingScale", config_video.recording_scale, 2, 1, 20);
    CONFIG_INT_RANGE("Video", "RecordingAspectRatio", config_video.recording_ratio, 0, 0, 4);
    CONFIG_INT_RANGE("Video", "RecordingQuality", config_video.recording_quality, 2, 0, 4);

    // Background colors
    CONFIG_FLOAT("Video", "BackgroundColorR", config_video.background_color[config_Theme_Dark][0], 0.1f);
    CONFIG_FLOAT("Video", "BackgroundColorG", config_video.background_color[config_Theme_Dark][1], 0.1f);
    CONFIG_FLOAT("Video", "BackgroundColorB", config_video.background_color[config_Theme_Dark][2], 0.1f);
    CONFIG_FLOAT("Video", "BackgroundColorDebuggerR", config_video.background_color_debugger[config_Theme_Dark][0], 0.2f);
    CONFIG_FLOAT("Video", "BackgroundColorDebuggerG", config_video.background_color_debugger[config_Theme_Dark][1], 0.2f);
    CONFIG_FLOAT("Video", "BackgroundColorDebuggerB", config_video.background_color_debugger[config_Theme_Dark][2], 0.2f);
    CONFIG_FLOAT("Video", "BackgroundColorLightR", config_video.background_color[config_Theme_Light][0], 128.0f / 255.0f);
    CONFIG_FLOAT("Video", "BackgroundColorLightG", config_video.background_color[config_Theme_Light][1], 128.0f / 255.0f);
    CONFIG_FLOAT("Video", "BackgroundColorLightB", config_video.background_color[config_Theme_Light][2], 128.0f / 255.0f);
    CONFIG_FLOAT("Video", "BackgroundColorDebuggerLightR",
                 config_video.background_color_debugger[config_Theme_Light][0],
                 233.0f / 255.0f);
    CONFIG_FLOAT("Video", "BackgroundColorDebuggerLightG",
                 config_video.background_color_debugger[config_Theme_Light][1],
                 232.0f / 255.0f);
    CONFIG_FLOAT("Video", "BackgroundColorDebuggerLightB",
                 config_video.background_color_debugger[config_Theme_Light][2],
                 230.0f / 255.0f);

    //**************************************
    // Audio
    //**************************************

    CONFIG_BOOL("Audio", "Enable", config_audio.enable, true);
    CONFIG_BOOL("Audio", "Sync", config_audio.sync, true);
    CONFIG_FLOAT_RANGE("Audio", "MasterVolume", config_audio.master_volume, 1.0f, 0.0f, 2.0f);
    CONFIG_FLOAT_RANGE("Audio", "FMVolume", config_audio.fm_volume, 1.0f, 0.0f, 2.0f);
    CONFIG_FLOAT_RANGE("Audio", "PCMVolume", config_audio.pcm_volume, 1.0f, 0.0f, 2.0f);
    CONFIG_FLOAT_RANGE("Audio", "CDDAVolume", config_audio.cdda_volume, 1.0f, 0.0f, 2.0f);
    CONFIG_FLOAT_RANGE("Audio", "BuzzerVolume", config_audio.buzzer_volume, 1.0f, 0.0f, 2.0f);
    CONFIG_FLOAT_RANGE("Audio", "PCM16Volume", config_audio.pcm16_volume, 1.0f, 0.0f, 2.0f);
    CONFIG_FLOAT_RANGE("Audio", "MT32Volume", config_audio.mt32_volume, 1.0f, 0.0f, 2.0f);
    CONFIG_FLOAT_RANGE("Audio", "GMVolume", config_audio.gm_volume, 1.0f, 0.0f, 2.0f);
    CONFIG_INT_RANGE("Audio", "MIDIGMOut", config_audio.midi_gm_out, GT_MIDI_OUT_BUILTIN, 0, GT_MIDI_OUT_COUNT - 1);
    CONFIG_STRING("Audio", "MIDIGMPort", config_audio.midi_gm_port, "");
    CONFIG_INT_RANGE("Audio", "MIDIMT32Out", config_audio.midi_mt32_out, GT_MIDI_OUT_BUILTIN, 0, GT_MIDI_OUT_COUNT - 1);
    CONFIG_STRING("Audio", "MIDIMT32Port", config_audio.midi_mt32_port, "");
    CONFIG_INT_RANGE("Audio", "MIDIMusic", config_audio.midi_music, 0, 0, GT_MIDI_SYNTH_COUNT);
    CONFIG_INT_RANGE("Audio", "MT32ROMDirOption", config_audio.mt32_rom_dir_option, 0, 0, 1);
    CONFIG_STRING("Audio", "MT32ROMPath", config_audio.mt32_rom_path, "");
    CONFIG_INT_RANGE("Audio", "MT32Model", config_audio.mt32_model, GT_MT32_MODEL_AUTO, 0, GT_MT32_MODEL_COUNT - 1);
    CONFIG_INT_RANGE("Audio", "SoundFontOption", config_audio.soundfont_option, 0, 0, 1);
    CONFIG_STRING("Audio", "SoundFont", config_audio.soundfont, "");
    CONFIG_INT("Audio", "BufferCount", config_audio.buffer_count, 3);

    //**************************************
    // Rewind
    //**************************************

    CONFIG_BOOL("Rewind", "Enabled", config_rewind.enabled, false);
    CONFIG_INT_RANGE("Rewind", "FramesPerSnapshot", config_rewind.frames_per_snapshot, 4, 1, 60);
    CONFIG_INT_RANGE("Rewind", "Memory", config_rewind.memory_mb, 256, 128, 2048);
    CONFIG_FLOAT_RANGE("Rewind", "Speed", config_rewind.speed, 2.0f, 1.0f, 8.0f);

    //**************************************
    // Input
    //**************************************

    CONFIG_BOOL("Input", "AllowUpDown", config_input.allow_up_down, false);
    CONFIG_BOOL("Input", "AllowSharedGamepads", config_input.allow_shared_gamepads, false);
    CONFIG_INT_RANGE("Input", "MouseSensitivity", config_emulator.mouse_sensitivity, 5, 1, 15);
    CONFIG_INT_RANGE("Input", "KeyboardLayout", config_input.keyboard_layout, GT_KEY_LAYOUT_CHARACTER, GT_KEY_LAYOUT_CHARACTER, GT_KEY_LAYOUT_POSITION);
    CONFIG_INT_RANGE("Input", "VirtualKeyboardPosition", config_input.virtual_keyboard_position, 0, 0, 1);
    CONFIG_INT_RANGE("Input", "VirtualKeyboardOpacity", config_input.virtual_keyboard_opacity, 2, 0, 3);

    // Players
    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        char section[32];
        snprintf(section, sizeof(section), "Input%d", i + 1);
        CONFIG_INT_RANGE(section, "ControllerType", config_input.controller_type[i], config_ControllerType_Auto, config_ControllerType_Auto, GT_CONTROLLER_MOUSE);
        CONFIG_INT_RANGE(section, "KeyboardMode", config_input.keyboard_mode[i], i == 0 ? config_KeyboardMode_Gamepad : config_KeyboardMode_Towns, config_KeyboardMode_Gamepad, config_KeyboardMode_Towns);
    }

    // Keyboard
    const SDL_Scancode keyboard_defaults[GT_MAX_GAMEPADS][15] = {
        { SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN,
          SDL_SCANCODE_A, SDL_SCANCODE_S, SDL_SCANCODE_X, SDL_SCANCODE_Z, SDL_SCANCODE_Z, SDL_SCANCODE_X,
          SDL_SCANCODE_C, SDL_SCANCODE_V, SDL_SCANCODE_B, SDL_SCANCODE_N, SDL_SCANCODE_M },
        { SDL_SCANCODE_J, SDL_SCANCODE_L, SDL_SCANCODE_I, SDL_SCANCODE_K,
          SDL_SCANCODE_G, SDL_SCANCODE_H, SDL_SCANCODE_Y, SDL_SCANCODE_T, SDL_SCANCODE_T, SDL_SCANCODE_Y,
          SDL_SCANCODE_U, SDL_SCANCODE_6, SDL_SCANCODE_7, SDL_SCANCODE_8, SDL_SCANCODE_9 }
    };

    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        char section[32];
        snprintf(section, sizeof(section), "InputKeyboard%d", i + 1);
        CONFIG_SCANCODE(section, "KeyLeft", config_input_keyboard[i].key_left, keyboard_defaults[i][0]);
        CONFIG_SCANCODE(section, "KeyRight", config_input_keyboard[i].key_right, keyboard_defaults[i][1]);
        CONFIG_SCANCODE(section, "KeyUp", config_input_keyboard[i].key_up, keyboard_defaults[i][2]);
        CONFIG_SCANCODE(section, "KeyDown", config_input_keyboard[i].key_down, keyboard_defaults[i][3]);
        CONFIG_SCANCODE(section, "KeySelect", config_input_keyboard[i].key_select, keyboard_defaults[i][4]);
        CONFIG_SCANCODE(section, "KeyRun", config_input_keyboard[i].key_run, keyboard_defaults[i][5]);
        CONFIG_SCANCODE(section, "KeyA", config_input_keyboard[i].key_A, keyboard_defaults[i][6]);
        CONFIG_SCANCODE(section, "KeyB", config_input_keyboard[i].key_B, keyboard_defaults[i][7]);
        CONFIG_SCANCODE(section, "Key6A", config_input_keyboard[i].key_6_A, keyboard_defaults[i][8]);
        CONFIG_SCANCODE(section, "Key6B", config_input_keyboard[i].key_6_B, keyboard_defaults[i][9]);
        CONFIG_SCANCODE(section, "KeyC", config_input_keyboard[i].key_C, keyboard_defaults[i][10]);
        CONFIG_SCANCODE(section, "KeyX", config_input_keyboard[i].key_X, keyboard_defaults[i][11]);
        CONFIG_SCANCODE(section, "KeyY", config_input_keyboard[i].key_Y, keyboard_defaults[i][12]);
        CONFIG_SCANCODE(section, "KeyZ", config_input_keyboard[i].key_Z, keyboard_defaults[i][13]);
        CONFIG_SCANCODE(section, "KeyZoom", config_input_keyboard[i].key_zoom, keyboard_defaults[i][14]);
    }

    // Gamepads
    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        char section[32];
        snprintf(section, sizeof(section), "InputGamepad%d", i + 1);
        CONFIG_INT_RANGE(section, "GamepadDirectional", config_input_gamepad[i].gamepad_directional, 0, 0, 2);
        CONFIG_BOOL(section, "GamepadInvertX", config_input_gamepad[i].gamepad_invert_x_axis, false);
        CONFIG_BOOL(section, "GamepadInvertY", config_input_gamepad[i].gamepad_invert_y_axis, false);
        CONFIG_INT(section, "GamepadSelect", config_input_gamepad[i].gamepad_select, SDL_GAMEPAD_BUTTON_BACK);
        CONFIG_INT(section, "GamepadRun", config_input_gamepad[i].gamepad_run, SDL_GAMEPAD_BUTTON_START);
        CONFIG_INT(section, "GamepadXAxis", config_input_gamepad[i].gamepad_x_axis, SDL_GAMEPAD_AXIS_LEFTX);
        CONFIG_INT(section, "GamepadYAxis", config_input_gamepad[i].gamepad_y_axis, SDL_GAMEPAD_AXIS_LEFTY);
        CONFIG_INT(section, "GamepadA", config_input_gamepad[i].gamepad_A, SDL_GAMEPAD_BUTTON_EAST);
        CONFIG_INT(section, "GamepadB", config_input_gamepad[i].gamepad_B, SDL_GAMEPAD_BUTTON_SOUTH);
        CONFIG_INT(section, "Gamepad6A", config_input_gamepad[i].gamepad_6_A, SDL_GAMEPAD_BUTTON_WEST);
        CONFIG_INT(section, "Gamepad6B", config_input_gamepad[i].gamepad_6_B, SDL_GAMEPAD_BUTTON_SOUTH);
        CONFIG_INT(section, "GamepadC", config_input_gamepad[i].gamepad_C, SDL_GAMEPAD_BUTTON_EAST);
        CONFIG_INT(section, "GamepadX", config_input_gamepad[i].gamepad_X, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        CONFIG_INT(section, "GamepadY", config_input_gamepad[i].gamepad_Y, SDL_GAMEPAD_BUTTON_NORTH);
        CONFIG_INT(section, "GamepadZ", config_input_gamepad[i].gamepad_Z, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        CONFIG_INT(section, "GamepadZoom", config_input_gamepad[i].gamepad_zoom, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    }

    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        char section[32];
        snprintf(section, sizeof(section), "InputGamepad%dKeys", i + 1);
        GT_Gamepad_Mapping& keys = config_input_gamepad_keys[i];
        GT_Gamepad_Mapping defaults;
        GamepadKeys::GetDefaultMapping(&defaults);

        std::string use = k_gamepad_uses[keys.use].id;
        CONFIG_STRING_NOT_EMPTY(section, "Use", use, k_gamepad_uses[defaults.use].id);
        int mode = GamepadKeys::FindUse(to_lower_ascii(use).c_str());
        keys.use = mode >= 0 ? mode : defaults.use;

        std::string mouse = k_gamepad_mice[keys.mouse].id;
        CONFIG_STRING_NOT_EMPTY(section, "Mouse", mouse, k_gamepad_mice[defaults.mouse].id);
        int source = GamepadKeys::FindMouse(to_lower_ascii(mouse).c_str());
        keys.mouse = source >= 0 ? source : defaults.mouse;
        CONFIG_INT_RANGE(section, "MouseSpeed", keys.mouse_speed, defaults.mouse_speed, 1, 15);
        CONFIG_INT_RANGE(section, "DeadZone", keys.dead_zone, defaults.dead_zone, 0, 50);

        for (int j = 0; j < GT_GAMEPAD_INPUT_COUNT; j++)
        {
            std::string name = GamepadKeys::GetTargetName(keys.targets[j]);
            CONFIG_STRING_NOT_EMPTY(section, k_gamepad_inputs[j].id, name, GamepadKeys::GetTargetName(defaults.targets[j]));
            int target = GamepadKeys::FindTarget(to_lower_ascii(name).c_str());
            keys.targets[j] = target >= 0 ? target : defaults.targets[j];
        }
    }

    // Gamepad shortcuts
    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        char section[32];
        snprintf(section, sizeof(section), "InputGamepadShortcuts%d", i + 1);

        for (int j = 0; j < config_HotkeyIndex_COUNT; j++)
        {
            char key[64];
            snprintf(key, sizeof(key), "Shortcut%s", hotkey_definitions[j].name);
            CONFIG_INT(section, key, config_input_gamepad_shortcuts[i].gamepad_shortcuts[j], SDL_GAMEPAD_BUTTON_INVALID);
        }
    }

    // Hotkeys
    for (int i = 0; i < config_HotkeyIndex_COUNT; i++)
        CONFIG_HOTKEY(hotkey_definitions[i].name, config_hotkeys[i], hotkey_definitions[i].key, hotkeys_default_mod(i));
}

//**************************************
// Emulator-specific behavior
//**************************************

static void before_read(int file_version);
static void after_read(int file_version);
static void before_write(void);
static void after_write(void);
static void before_defaults(void);
static void after_defaults(void);
static void normalize(void);
static void migrate(int file_version);
static void migrate_hotkeys(void);
static void sync_shader_preset_parameter_defaults(void);

static void before_read(int file_version)
{
    migrate(file_version);

    if (!config_ini_data["Hotkeys"].has("PasteKeystrokesScancode") &&
        (read_int("Hotkeys", "VideoRecordingScancode", 0) == SDL_SCANCODE_V) &&
        (read_int("Hotkeys", "VideoRecordingMod", 0) == (HOTKEY_PRIMARY_KMOD | SDL_KMOD_SHIFT)))
    {
        config_ini_data["Hotkeys"].remove("VideoRecordingScancode");
        config_ini_data["Hotkeys"].remove("VideoRecordingMod");
    }
}

static void after_read(int file_version)
{
    hotkeys_validate();
    if (file_version < 11 && !config_ini_data["Hotkeys"].has("VirtualKeyboardScancode"))
        hotkeys_check_default(config_HotkeyIndex_VirtualKeyboard);
    sync_shader_preset_parameter_defaults();
}

static void before_write(void)
{
    if (config_emulator.ffwd)
        config_audio.sync = true;
}

static void after_write(void)
{
    sync_shader_preset_parameter_defaults();
}

static void before_defaults(void)
{
}

static void after_defaults(void)
{
    config_emulator.paused = false;
    config_emulator.ffwd = false;
    config_emulator.show_info = false;
    config_emulator.show_firmware = false;
}

static void normalize(void)
{
#if defined(GT_DISABLE_DISASSEMBLER)
    config_debug.debug = false;
#endif
#if !defined(_WIN32)
    if (config_video.sync_mode == config_VideoSync_VRR)
        config_video.sync_mode = config_VideoSync_Fixed;
#endif
}

static void migrate(int file_version)
{
    std::string stored;

    if (file_version < 7)
    {
        if (get_setting("Emulator", "LastOpenPath", &stored))
            write_string("FileDialogs", "ROM", stored);

        config_ini_data["Emulator"].remove("LastOpenPath");
    }

    if ((file_version < 8) && get_setting("Emulator", "CDROMSpeed", &stored) && (atoi(stored.c_str()) > 0))
        write_int("Emulator", "CDROMSpeed", atoi(stored.c_str()) + 1);

    if ((file_version < 9) && (read_int("Hotkeys", "CaptureMouseScancode", SDL_SCANCODE_F1) == SDL_SCANCODE_F1) &&
        (read_int("Hotkeys", "CaptureMouseMod", SDL_KMOD_NONE) == SDL_KMOD_NONE))
    {
        write_int("Hotkeys", "CaptureMouseScancode", SDL_SCANCODE_M);
        write_int("Hotkeys", "CaptureMouseMod", SDL_KMOD_CTRL | SDL_KMOD_SHIFT);
    }

    if (file_version < 10)
        migrate_hotkeys();
}

static void migrate_hotkeys(void)
{
    struct migrate_Hotkey
    {
        const char* name;
        int key;
        int mod;
    };

    static const migrate_Hotkey old_defaults[] =
    {
        { "OpenROM", SDL_SCANCODE_O, SDL_KMOD_CTRL }, { "ReloadROM", SDL_SCANCODE_D, SDL_KMOD_CTRL },
        { "Quit", SDL_SCANCODE_Q, SDL_KMOD_CTRL }, { "Reset", SDL_SCANCODE_R, SDL_KMOD_CTRL },
        { "Pause", SDL_SCANCODE_P, SDL_KMOD_CTRL }, { "FFWD", SDL_SCANCODE_F, SDL_KMOD_CTRL },
        { "Rewind", SDL_SCANCODE_BACKSPACE, SDL_KMOD_NONE }, { "SaveState", SDL_SCANCODE_S, SDL_KMOD_CTRL },
        { "LoadState", SDL_SCANCODE_L, SDL_KMOD_CTRL }, { "Screenshot", SDL_SCANCODE_X, SDL_KMOD_CTRL },
        { "Fullscreen", SDL_SCANCODE_F12, SDL_KMOD_NONE }, { "ShowMainMenu", SDL_SCANCODE_M, SDL_KMOD_CTRL },
        { "SelectSlot1", SDL_SCANCODE_1, SDL_KMOD_CTRL }, { "SelectSlot2", SDL_SCANCODE_2, SDL_KMOD_CTRL },
        { "SelectSlot3", SDL_SCANCODE_3, SDL_KMOD_CTRL }, { "SelectSlot4", SDL_SCANCODE_4, SDL_KMOD_CTRL },
        { "SelectSlot5", SDL_SCANCODE_5, SDL_KMOD_CTRL }, { "Mute", SDL_SCANCODE_U, SDL_KMOD_CTRL },
        { "VideoRecording", SDL_SCANCODE_R, SDL_KMOD_CTRL | SDL_KMOD_SHIFT },
        { "PowerOn", SDL_SCANCODE_O, SDL_KMOD_CTRL | SDL_KMOD_SHIFT },
        { "PowerOff", SDL_SCANCODE_F, SDL_KMOD_CTRL | SDL_KMOD_SHIFT }
    };

    static const char* const old_shortcuts[] =
    {
        "OpenROM", "ReloadROM", "Quit", "Reset", "Pause", "FFWD", "Rewind", "SaveState", "LoadState", "Screenshot",
        "Fullscreen", "ShowMainMenu", "DebugStepInto", "DebugStepOver", "DebugStepOut", "DebugStepFrame",
        "DebugContinue", "DebugBreak", "DebugRunToCursor", "DebugBreakpoint", "DebugGoBack", "SelectSlot1",
        "SelectSlot2", "SelectSlot3", "SelectSlot4", "SelectSlot5", "GameFocus", "Mute", "VideoRecording", NULL,
        "PowerOn", "PowerOff", "KeyboardMapper", "KeyMapping"
    };

    char scancode_key[64];
    char mod_key[64];

    for (size_t i = 0; i < sizeof(old_defaults) / sizeof(old_defaults[0]); i++)
    {
        snprintf(scancode_key, sizeof(scancode_key), "%sScancode", old_defaults[i].name);
        snprintf(mod_key, sizeof(mod_key), "%sMod", old_defaults[i].name);

        if ((read_int("Hotkeys", scancode_key, old_defaults[i].key) == old_defaults[i].key) &&
            (read_int("Hotkeys", mod_key, old_defaults[i].mod) == old_defaults[i].mod))
        {
            config_ini_data["Hotkeys"].remove(scancode_key);
            config_ini_data["Hotkeys"].remove(mod_key);
        }
    }

    int capture_key = read_int("Hotkeys", "CaptureMouseScancode", SDL_SCANCODE_M);
    int capture_mod = read_int("Hotkeys", "CaptureMouseMod", SDL_KMOD_CTRL | SDL_KMOD_SHIFT);

    if ((capture_key != SDL_SCANCODE_UNKNOWN) &&
        ((capture_key != SDL_SCANCODE_M) || (capture_mod != (SDL_KMOD_CTRL | SDL_KMOD_SHIFT))))
    {
        write_int("Hotkeys", "GameFocusScancode", capture_key);
        write_int("Hotkeys", "GameFocusMod", capture_mod);
    }

    config_ini_data["Hotkeys"].remove("CaptureMouseScancode");
    config_ini_data["Hotkeys"].remove("CaptureMouseMod");
    config_ini_data["Hotkeys"].remove("CaptureKeyboardScancode");
    config_ini_data["Hotkeys"].remove("CaptureKeyboardMod");
    config_ini_data["Input"].remove("CaptureKeyboard");

    for (int i = 0; i < GT_MAX_GAMEPADS; i++)
    {
        char section[32];
        snprintf(section, sizeof(section), "InputGamepadShortcuts%d", i + 1);

        for (size_t j = 0; j < sizeof(old_shortcuts) / sizeof(old_shortcuts[0]); j++)
        {
            char old_key[32];
            snprintf(old_key, sizeof(old_key), "Shortcut%d", (int)j);
            std::string stored;

            if (!get_setting(section, old_key, &stored))
                continue;

            config_ini_data[section].remove(old_key);

            if (old_shortcuts[j] == NULL)
                continue;

            char new_key[64];
            snprintf(new_key, sizeof(new_key), "Shortcut%s", old_shortcuts[j]);
            write_int(section, new_key, atoi(stored.c_str()));
        }
    }
}

static void process_machine_model(config_Operation operation, int* model)
{
    bool known = (*model >= 0) && (*model < GT_MACHINE_COUNT);
    std::string text = known ? k_machine_profiles[*model].key : "auto";
    process_string(operation, "Machine", "Model", &text, "auto", false);
    *model = GT_MACHINE_AUTO;

    for (int i = 0; i < GT_MACHINE_RELEASE_ORDER_COUNT; i++)
    {
        if (text == k_machine_profiles[k_machine_release_order[i]].key)
            *model = k_machine_release_order[i];
    }
}

static void process_machine_value(config_Operation operation, const char* key, int* value, const int* values, int count)
{
    std::string text = *value > 0 ? std::to_string(*value) : "auto";
    int parsed = 0;
    process_string(operation, "Machine", key, &text, "auto", false);
    *value = GT_MACHINE_AUTO;

    if (!parse_int_string(text, &parsed))
        return;

    for (int i = 0; i < count; i++)
    {
        if (parsed == values[i])
            *value = parsed;
    }
}

static void process_machine_fpu(config_Operation operation, int* fpu)
{
    std::string text = *fpu < 0 ? "auto" : *fpu == 0 ? "none" : "80387";
    process_string(operation, "Machine", "FPU", &text, "auto", false);
    *fpu = text == "none" ? 0 : text == "80387" ? 1 : GT_MACHINE_AUTO;
}

static void process_machine_speed_mode(config_Operation operation, int* speed_mode)
{
    std::string text = *speed_mode < 0 ? "auto" : *speed_mode == 0 ? "compatible" : "high";
    process_string(operation, "Machine", "SpeedMode", &text, "auto", false);
    *speed_mode = text == "compatible" ? 0 : text == "high" ? 1 : GT_MACHINE_AUTO;
}

static void process_machine_midi_card(config_Operation operation, int* midi_card)
{
    std::string text = *midi_card < 0 ? "auto" : *midi_card == 0 ? "none" : "fitted";
    process_string(operation, "Machine", "MIDICard", &text, "auto", false);
    *midi_card = text == "none" ? 0 : text == "fitted" ? 1 : GT_MACHINE_AUTO;
}

static void sync_shader_preset_parameter_defaults(void)
{
    static ShaderPreset preset;
    int preset_count = shader_preset_get_bundled_count();

    for (int i = 0; i < preset_count; i++)
    {
        const ShaderPresetInfo* info = shader_preset_get_bundled(i);
        char error[512];
        if (!info || !shader_preset_load(info->path, &preset, error, sizeof(error)))
            continue;

        char preset_file[SHADER_PRESET_MAX_PATH];
        if (!shader_preset_get_config_path(preset.preset_path, preset_file, sizeof(preset_file)))
            continue;

        std::string section = shader_preset_section_name(preset_file);
        int variant = preset.default_variant;

        if (preset.variant_count > 0)
        {
            if (config_ini_data[section].has("Variant"))
            {
                int index = shader_preset_find_variant(&preset, config_ini_data[section]["Variant"].c_str());
                if (index >= 0)
                    variant = index;
            }
            else
            {
                write_string(section.c_str(), "Variant", preset.variants[variant].name);
            }
        }

        for (int j = 0; j < preset.parameter_count; j++)
        {
            ShaderPresetParameter* parameter = &preset.parameters[j];
            if (config_ini_data[section].has(parameter->name))
                continue;

            write_shader_float(section.c_str(), parameter->name, shader_preset_get_variant_value(&preset, variant, j));
        }
    }
}
