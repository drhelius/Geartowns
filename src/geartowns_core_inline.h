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

INLINE void GeartownsCore::Pause(bool paused)
{
    m_paused = paused;
}

INLINE bool GeartownsCore::IsPaused()
{
    return m_paused;
}

INLINE bool GeartownsCore::IsPoweredOn()
{
    return m_powered;
}

INLINE const GT_Machine_Settings& GeartownsCore::GetMachineSettings()
{
    return m_machine_settings;
}

INLINE const GT_Machine_Config& GeartownsCore::GetMachineConfig()
{
    return m_machine_config;
}

INLINE const GT_Machine_Config& GeartownsCore::GetPendingMachineConfig()
{
    return m_pending_machine_config;
}

INLINE const GT_Machine_Report& GeartownsCore::GetMachineReport()
{
    return m_machine_report;
}

INLINE const GT_Machine_Report& GeartownsCore::GetPendingMachineReport()
{
    return m_pending_machine_report;
}

INLINE bool GeartownsCore::HasFirmware(GT_Machine_Model model)
{
    return m_firmware_sources[model].type != GT_FIRMWARE_SOURCE_NONE;
}

INLINE const GT_Firmware_Source& GeartownsCore::GetFirmwareSource(GT_Machine_Model model)
{
    return m_firmware_sources[model];
}

INLINE Firmware* GeartownsCore::GetFirmware()
{
    return m_firmware;
}

INLINE Media* GeartownsCore::GetMedia()
{
    return m_media;
}

INLINE Audio* GeartownsCore::GetAudio()
{
    return m_audio;
}

INLINE Input* GeartownsCore::GetInput()
{
    return m_input;
}

INLINE KeyMap* GeartownsCore::GetKeyMap()
{
    return m_key_map;
}

INLINE KeyMapper* GeartownsCore::GetKeyMapper()
{
    return m_key_mapper;
}

INLINE VirtualKeyboard* GeartownsCore::GetVirtualKeyboard()
{
    return m_virtual_keyboard;
}

INLINE Memory* GeartownsCore::GetMemory()
{
    return m_memory;
}

INLINE I386* GeartownsCore::GetI386()
{
    return m_i386;
}

INLINE X87* GeartownsCore::GetX87()
{
    return m_x87;
}

INLINE IO* GeartownsCore::GetIO()
{
    return m_io;
}

INLINE PIC* GeartownsCore::GetPIC()
{
    return m_pic;
}

INLINE PIT* GeartownsCore::GetPIT()
{
    return m_pit;
}

INLINE SystemControl* GeartownsCore::GetSystemControl()
{
    return m_system_control;
}

INLINE Scheduler* GeartownsCore::GetScheduler()
{
    return m_scheduler;
}

INLINE Video* GeartownsCore::GetVideo()
{
    return m_video;
}

INLINE CdRom* GeartownsCore::GetCDROM()
{
    return m_cdrom;
}

INLINE CdRomMedia* GeartownsCore::GetCDROMMedia()
{
    return m_cdrom_media;
}

INLINE CdRomAudio* GeartownsCore::GetCDROMAudio()
{
    return m_cdrom_audio;
}

INLINE FDC* GeartownsCore::GetFDC()
{
    return m_fdc;
}

INLINE ScsiController* GeartownsCore::GetSCSI()
{
    return m_scsi;
}

INLINE MemoryCard* GeartownsCore::GetMemoryCard()
{
    return m_memory_card;
}

INLINE SerialPort* GeartownsCore::GetSerialPort()
{
    return m_serial_port;
}

INLINE Keyboard* GeartownsCore::GetKeyboard()
{
    return m_keyboard;
}

INLINE TraceLogger* GeartownsCore::GetTraceLogger()
{
    return m_trace_logger;
}

INLINE Profiler* GeartownsCore::GetProfiler()
{
    return m_profiler;
}

INLINE MSM58321* GeartownsCore::GetRTC()
{
    return m_rtc;
}

INLINE UPD71071* GeartownsCore::GetDMA()
{
    return m_dma;
}
