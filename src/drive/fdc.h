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

#ifndef FDC_H
#define FDC_H

#include <iostream>
#include "../common/common.h"
#include "mb8877.h"
#include "floppy_disk.h"

#define FDC_DRIVES GT_MAX_FLOPPY_DRIVES

class PIC;
class Scheduler;
class UPD71071;
class StateSerializer;
class TraceLogger;

class FDC
{
public:
    struct FDC_State
    {
        u8 drive_control;
        u8 drive_select;
        u8 drive_switch;
        bool high_speed;
        bool mode_b;
        bool in_use;
        bool ready;
        bool intrq;
        u8 cylinders[FDC_DRIVES];
        u64 ready_clocks[FDC_DRIVES];
        bool disk_changed[FDC_DRIVES];
        u64 spin_clocks;
    };

public:
    FDC();
    ~FDC();
    void Init(PIC* pic, Scheduler* scheduler, UPD71071* dma);
    void SetTraceLogger(TraceLogger* trace_logger);
    void Reset();
    void SetInternalDrives(int drives);
    void SetThreeMode(bool three_mode);
    void SetFeatures(u32 features);
    u8 Read(u16 port, u64 clocks);
    u8 Peek(u16 port, u64 clocks) const;
    void Write(u16 port, u8 value, u64 clocks);
    void Synchronize(u64 clocks);
    void HandleEvent(u64 clocks);
    bool InsertDisk(int drive, const u8* data, u32 size, bool write_protected, u32 base_crc, u32 data_crc = 0, const u8* source = NULL, u32 source_size = 0);
    void EjectDisk(int drive);
    void SwapDisks();
    bool ImportDiskRaw(int drive, const u8* raw, u32 size);
    FloppyDisk* GetDisk(int drive);
    MB8877* GetMB8877();
    FDC_State* GetState();
    void SaveState(std::ostream& stream, bool media = true);
    void LoadState(std::istream& stream, int version = GT_SAVESTATE_VERSION);

    FloppyDisk* GetSelectedDisk();
    int GetSelectedTrack() const;
    bool IsSelectedReadable() const;
    bool IsSelectedFormattable() const;
    bool IsReady(u64 clocks) const;
    bool IsSpinning() const;
    bool IsIndex(u64 clocks) const;
    bool IsTrackZero() const;
    bool IsWriteProtected() const;
    bool IsDoubleDensity() const;
    u32 GetCycleClocks() const;
    u32 GetByteClocks() const;
    u32 GetRPM() const;
    void Step(bool in);
    void SetINTRQ(bool active);
    void SetDRQ(bool active);

    int GetSelectedDrive() const;
    void Access(bool write);
    u32 GetAccessCount(int drive) const;
    void SetReadCallback(void* context, GT_Read_Callback callback);
    void NotifyRead();
    u32 GetWriteCount(int drive) const;

private:
    u8 ReadDriveStatus(u64 clocks) const;
    void ChangeDisk(int drive);
    void ChangeSelection(int previous, u64 clocks);
    void SeeDiskChange(u64 clocks);
    void UpdateIRQ();
    void UpdateReady(u64 clocks);
    void UpdateNextEvent(u64 clocks);
    void TraceDrive(u8 event, u8 value);
    static bool DMAReadCallback(void* device, u16& value, bool word);
    static bool DMAWriteCallback(void* device, u16 value, bool word);
    void Serialize(StateSerializer& serializer, int version);
    void SanitizeState();

private:
    PIC* m_pic;
    Scheduler* m_scheduler;
    UPD71071* m_dma;
    TraceLogger* m_trace_logger;
    MB8877 m_mb8877;
    FloppyDisk m_disks[FDC_DRIVES];
    FDC_State m_state;
    u32 m_access_count[FDC_DRIVES];
    u32 m_write_count[FDC_DRIVES];
    void* m_read_context;
    GT_Read_Callback m_read_callback;
    int m_internal_drives;
    bool m_three_mode;
    u32 m_features;
};

static const int k_fdc_irq = 6;
static const int k_fdc_dma_channel = 0;
static const u8 k_fdc_last_cylinder = 82;
static const u8 k_fdc_irq_enable = 0x01;
static const u8 k_fdc_double_density = 0x02;
static const u8 k_fdc_side = 0x04;
static const u8 k_fdc_motor = 0x10;
static const u8 k_fdc_slow_clock = 0x20;

// A swapped disk leaves the drive not ready until a status read sees it, or for as long as a manual swap takes
// The Model 1/2 has no disk change line, Towns OS spots a swap by polling the ready bit about every 2 s
// Once seen, the drive spins the new disk up: ready 430-530 ms after an insert with the motor on, measured on a Marty
static const u64 k_fdc_disk_swap_clocks = GT_MACHINE_CLOCK_RATE * 3;
static const u64 k_fdc_disk_change_clocks = ((u64)GT_MACHINE_CLOCK_RATE * 480) / 1000;

// A drive reports ready and shows the index once its spin-up ends
// The index hole passes the sensor in 2.9% of a turn
static const u64 k_fdc_spin_up_clocks = ((u64)GT_MACHINE_CLOCK_RATE * 363) / 1000;
static const u64 k_fdc_index_width = (k_mb8877_turn * 29) / 1000;

#include "fdc_inline.h"

#endif /* FDC_H */
