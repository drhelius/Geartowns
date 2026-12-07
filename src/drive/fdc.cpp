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

#include "fdc.h"
#include "../system/pic.h"
#include "../system/scheduler.h"
#include "../system/upd71071.h"
#include "../common/trace_logger.h"
#include "../common/state_serializer.h"

FDC::FDC()
{
    InitPointer(m_pic);
    InitPointer(m_scheduler);
    InitPointer(m_dma);
    InitPointer(m_trace_logger);
    InitPointer(m_read_context);
    InitPointer(m_read_callback);
    memset(&m_state, 0, sizeof(m_state));
    memset(m_state.disk_changed, 1, sizeof(m_state.disk_changed));
    memset(m_access_count, 0, sizeof(m_access_count));
    memset(m_write_count, 0, sizeof(m_write_count));
    m_internal_drives = FDC_DRIVES;
    m_three_mode = false;
    m_features = 0;
}

FDC::~FDC()
{
}

void FDC::Init(PIC* pic, Scheduler* scheduler, UPD71071* dma)
{
    m_pic = pic;
    m_scheduler = scheduler;
    m_dma = dma;
    m_mb8877.Init(this);

    GT_DMA_Endpoint endpoint = { this, DMAReadCallback, DMAWriteCallback, NULL };
    m_dma->SetEndpoint(k_fdc_dma_channel, endpoint);

    Reset();
}

void FDC::SetTraceLogger(TraceLogger* trace_logger)
{
    m_trace_logger = trace_logger;
    m_mb8877.SetTraceLogger(trace_logger);
}

void FDC::SetReadCallback(void* context, GT_Read_Callback callback)
{
    m_read_context = context;
    m_read_callback = callback;
}

void FDC::NotifyRead()
{
    if (IsValidPointer(m_read_callback))
        m_read_callback(m_read_context);
}

// Disks stay in their drives, a disk present at power on is ready at once
void FDC::Reset()
{
    memset(&m_state, 0, sizeof(m_state));

    for (int i = 0; i < FDC_DRIVES; i++)
        m_state.disk_changed[i] = !m_disks[i].IsInserted();

    m_mb8877.Reset();
    UpdateIRQ();
    UpdateNextEvent(0);
}

// Drives past the internal ones are not fitted, so they never reach track zero or get ready
void FDC::SetInternalDrives(int drives)
{
    m_internal_drives = CLAMP(drives, 0, FDC_DRIVES);
}

// Three-mode internal drives add MODE-B and identify themselves
void FDC::SetFeatures(u32 features)
{
    m_features = features;
}

void FDC::SetThreeMode(bool three_mode)
{
    m_three_mode = three_mode;
}

u8 FDC::Read(u16 port, u64 clocks)
{
    Synchronize(clocks);

    switch (port)
    {
        case 0x0200:
            return m_mb8877.ReadStatus(clocks);
        case 0x0202:
            return m_mb8877.ReadTrackRegister();
        case 0x0204:
            return m_mb8877.ReadSectorRegister();
        case 0x0206:
            return m_mb8877.ReadData();
        case 0x0208:
        {
            u8 status = ReadDriveStatus(clocks);
            SeeDiskChange(clocks);
            return status;
        }
        case 0x020D:
            // FDDVEXT low tells that 0208h identifies the internal drives
            return m_three_mode ? 0x7F : 0xFF;
        case 0x020E:
            return m_state.drive_switch;
        default:
            return 0xFF;
    }
}

u8 FDC::Peek(u16 port, u64 clocks) const
{
    switch (port)
    {
        case 0x0200:
            return m_mb8877.PeekStatus(clocks);
        case 0x0202:
            return m_mb8877.ReadTrackRegister();
        case 0x0204:
            return m_mb8877.ReadSectorRegister();
        case 0x0206:
            return m_mb8877.PeekData();
        case 0x0208:
            return ReadDriveStatus(clocks);
        case 0x020D:
            return m_three_mode ? 0x7F : 0xFF;
        case 0x020E:
            return m_state.drive_switch;
        default:
            return 0xFF;
    }
}

// Bit 0 is DSKCHG from the 1F on, one after a disk change until a step pulse with a disk in the drive, as the
// disk BIOS reads it (the Data Book's 1F appendix says the opposite); the Model 1/2 has no such line and reads one
// The drive type reads 3.5 inch, or 011b for a three-mode drive
// The Marty has DSKCHG but no type lines, and reads 00h with no drive selected
u8 FDC::ReadDriveStatus(u64 clocks) const
{
    u8 type = m_three_mode ? 0x0C : 0x04;
    bool extended = (m_features & GT_MACHINE_FEATURE_FDD_STATUS) != 0;
    u8 drives = extended && (m_internal_drives >= 2) ? 0x80 : 0x00;
    int drive = GetSelectedDrive();

    if ((m_features & GT_MACHINE_FEATURE_FDD_NO_TYPE) != 0)
        return (IsReady(clocks) ? 0x02 : 0x00) | ((drive >= 0) && m_state.disk_changed[drive] ? 0x01 : 0x00) | drives;

    u8 changed = !extended || (drive < 0) || m_state.disk_changed[drive] ? 0x01 : 0x00;
    return (IsReady(clocks) ? 0x02 : 0x00) | changed | type | drives;
}

void FDC::Write(u16 port, u8 value, u64 clocks)
{
    Synchronize(clocks);

    switch (port)
    {
        case 0x0200:
            m_mb8877.WriteCommand(value, clocks);
            break;
        case 0x0202:
            m_mb8877.WriteTrackRegister(value, clocks);
            break;
        case 0x0204:
            m_mb8877.WriteSectorRegister(value, clocks);
            break;
        case 0x0206:
            m_mb8877.WriteData(value);
            break;
        case 0x0208:
            if ((value & k_fdc_motor) != 0 && (m_state.drive_control & k_fdc_motor) == 0)
                m_state.spin_clocks = clocks + k_fdc_spin_up_clocks;

            m_state.drive_control = value;
            TraceDrive(TRACE_FDC_DRIVE_CONTROL, value);
            UpdateIRQ();
            UpdateReady(clocks);
            break;
        case 0x020C:
        {
            int previous = GetSelectedDrive();

            // Speed and in-use are latched when a drive gets selected
            if ((m_state.drive_select & 0x0F) == 0 && (value & 0x0F) != 0)
            {
                m_state.high_speed = (value & 0x40) != 0;
                m_state.mode_b = m_three_mode && (value & 0x80) != 0;
                m_state.in_use = (value & 0x10) != 0;
            }

            m_state.drive_select = value;
            ChangeSelection(previous, clocks);
            TraceDrive(TRACE_FDC_DRIVE_SELECT, value);
            break;
        }
        case 0x020E:
        {
            int previous = GetSelectedDrive();
            m_state.drive_switch = value & 0x01;
            ChangeSelection(previous, clocks);
            TraceDrive(TRACE_FDC_DRIVE_SELECT, value);
            break;
        }
    }

    UpdateNextEvent(clocks);
}

void FDC::HandleEvent(u64 clocks)
{
    Synchronize(clocks);
    UpdateNextEvent(clocks);
}

bool FDC::InsertDisk(int drive, const u8* data, u32 size, bool write_protected, u32 base_crc, u32 data_crc, const u8* source, u32 source_size)
{
    if (drive < 0 || drive >= FDC_DRIVES ||
        !m_disks[drive].Insert(data, size, write_protected, base_crc, data_crc, source, source_size))
        return false;

    ChangeDisk(drive);
    return true;
}

void FDC::EjectDisk(int drive)
{
    if (drive < 0 || drive >= FDC_DRIVES)
        return;

    m_disks[drive].Eject();
    ChangeDisk(drive);
}

void FDC::SwapDisks()
{
    m_disks[0].Swap(m_disks[1]);
    ChangeDisk(0);
    ChangeDisk(1);
}

bool FDC::ImportDiskRaw(int drive, const u8* raw, u32 size)
{
    if (drive < 0 || drive >= FDC_DRIVES || !m_disks[drive].ImportRaw(raw, size))
        return false;

    ChangeDisk(drive);
    return true;
}

void FDC::SetINTRQ(bool active)
{
    m_state.intrq = active;
    UpdateIRQ();
}

void FDC::SetDRQ(bool active)
{
    m_dma->SetRequest(k_fdc_dma_channel, active);
}

// A disk change aborts a transfer on that drive and keeps it not ready until a status read sees it
void FDC::ChangeDisk(int drive)
{
    u64 clocks = m_scheduler->GetClocks();
    m_state.disk_changed[drive] = true;
    m_state.ready_clocks[drive] = clocks + k_fdc_disk_swap_clocks;

    if (drive == GetSelectedDrive())
        m_mb8877.MediaChanged(clocks);

    UpdateReady(clocks);
    UpdateNextEvent(clocks);
}

void FDC::ChangeSelection(int previous, u64 clocks)
{
    if (GetSelectedDrive() != previous)
        m_mb8877.MediaChanged(clocks);

    UpdateReady(clocks);
}

void FDC::SeeDiskChange(u64 clocks)
{
    int drive = GetSelectedDrive();

    if (drive < 0 || m_state.ready_clocks[drive] <= clocks + k_fdc_disk_change_clocks)
        return;

    m_state.ready_clocks[drive] = clocks + k_fdc_disk_change_clocks;
    UpdateNextEvent(clocks);
}

void FDC::UpdateIRQ()
{
    m_pic->SetIRQLine(k_fdc_irq, m_state.intrq && (m_state.drive_control & k_fdc_irq_enable) != 0);
}

void FDC::UpdateReady(u64 clocks)
{
    bool ready = IsReady(clocks);

    if (ready == m_state.ready)
        return;

    m_state.ready = ready;
    m_mb8877.ReadyChanged(ready);
}

// Besides the controller events, the end of a disk change or a spin-up wakes the board to report the drive ready
void FDC::UpdateNextEvent(u64 clocks)
{
    u64 next = m_mb8877.GetEventClocks();
    int drive = GetSelectedDrive();

    if (drive >= 0 && !m_state.ready && IsSpinning())
    {
        u64 ready = MAX(m_state.ready_clocks[drive], m_state.spin_clocks);

        if (ready > clocks)
            next = MIN(next, ready);
    }

    m_scheduler->Schedule(SCHEDULER_EVENT_FDC, next);
}

// The controller is 8 bit, a word unit only carries the low byte
// Drive select and drive switch writes both end as the drive select event, the value shows which port
void FDC::TraceDrive(u8 event, u8 value)
{
    if (!IsValidPointer(m_trace_logger) || !m_trace_logger->IsEventEnabled(TRACE_FDC, event))
        return;

    int drive = GetSelectedDrive();
    GT_Trace_Entry entry = {};
    entry.type = TRACE_FDC;
    entry.event = event;
    entry.fdc.command = m_state.drive_control;
    entry.fdc.data = m_state.drive_select;
    entry.fdc.status = m_state.drive_switch;
    entry.fdc.value = value;
    entry.fdc.drive = (s8)drive;
    entry.fdc.cylinder = drive >= 0 ? m_state.cylinders[drive] : 0;
    m_trace_logger->TraceLog(entry);
}

bool FDC::DMAReadCallback(void* device, u16& value, bool word)
{
    UNUSED(word);
    FDC* fdc = (FDC*)device;
    u8 data = 0;

    if (!fdc->m_mb8877.ReadDMA(data))
        return false;

    value = data;
    return true;
}

bool FDC::DMAWriteCallback(void* device, u16 value, bool word)
{
    UNUSED(word);
    FDC* fdc = (FDC*)device;
    return fdc->m_mb8877.WriteDMA((u8)value);
}

void FDC::SaveState(std::ostream& stream, bool media)
{
    StateSerializer serializer(stream);
    Serialize(serializer, GT_SAVESTATE_VERSION);
    m_mb8877.SaveState(stream);

    for (int i = 0; i < FDC_DRIVES; i++)
        m_disks[i].SaveState(stream, media);
}

void FDC::LoadState(std::istream& stream, int version)
{
    StateSerializer serializer(stream);
    Serialize(serializer, version);
    m_mb8877.LoadState(stream, version);

    for (int i = 0; i < FDC_DRIVES; i++)
        m_disks[i].LoadState(stream, version);

    SanitizeState();
}

void FDC::Serialize(StateSerializer& serializer, int version)
{
    G_SERIALIZE(serializer, m_state.drive_control);
    G_SERIALIZE(serializer, m_state.drive_select);
    G_SERIALIZE(serializer, m_state.drive_switch);
    G_SERIALIZE(serializer, m_state.high_speed);
    G_SERIALIZE(serializer, m_state.mode_b);
    G_SERIALIZE(serializer, m_state.in_use);
    G_SERIALIZE(serializer, m_state.ready);
    G_SERIALIZE(serializer, m_state.intrq);
    G_SERIALIZE_ARRAY(serializer, m_state.cylinders, FDC_DRIVES);
    G_SERIALIZE_ARRAY(serializer, m_state.ready_clocks, FDC_DRIVES);
    G_SERIALIZE_ARRAY(serializer, m_state.disk_changed, FDC_DRIVES);

    if (version >= 26)
        G_SERIALIZE(serializer, m_state.spin_clocks);
    else
        m_state.spin_clocks = 0;
}

void FDC::SanitizeState()
{
    for (int i = 0; i < FDC_DRIVES; i++)
        m_state.cylinders[i] = (u8)MIN(m_state.cylinders[i], k_fdc_last_cylinder);

    m_state.drive_switch &= 0x01;
    m_state.mode_b = m_three_mode && m_state.mode_b;
    m_mb8877.RelocateSector(m_scheduler->GetClocks());
    UpdateIRQ();
    UpdateNextEvent(m_scheduler->GetClocks());
}
