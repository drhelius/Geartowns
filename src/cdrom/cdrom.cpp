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
#include "cdrom.h"
#include "../common/trace_logger.h"
#include "cdrom_audio.h"
#include "cdrom_media.h"
#include "../audio/audio.h"
#include "../system/scheduler.h"
#include "../system/pic.h"
#include "../system/upd71071.h"
#include "../common/state_serializer.h"

CdRom::CdRom(CdRomMedia* cdrom_media, CdRomAudio* cdrom_audio)
{
    InitPointer(m_pic);
    InitPointer(m_scheduler);
    InitPointer(m_dma);
    InitPointer(m_audio);
    InitPointer(m_trace_logger);
    InitPointer(m_read_context);
    InitPointer(m_read_callback);
    m_cdrom_media = cdrom_media;
    m_cdrom_audio = cdrom_audio;
    memset(&m_state, 0, sizeof(m_state));
    m_access_count = 0;
    m_read_speed = 0;
    m_double_speed = false;
    m_sector_clocks = k_cdrom_sector_clocks;
    m_seek_scale = 1.0;
    m_features = 0;
}

CdRom::~CdRom()
{
}

void CdRom::Init(PIC* pic, Scheduler* scheduler, UPD71071* dma, Audio* audio)
{
    m_pic = pic;
    m_scheduler = scheduler;
    m_dma = dma;
    m_audio = audio;

    GT_DMA_Endpoint endpoint = { this, DMAReadCallback, NULL, DMAEndCallback };
    m_dma->SetEndpoint(k_cdrom_dma_channel, endpoint);

    Reset();
}

void CdRom::Reset()
{
    ResetController();
    m_state.dei = false;
    m_state.enable_sirq = false;
    m_state.enable_dei = false;
    m_state.disc_changed = false;
    m_state.drive_state = 0x00;
    m_state.cdda_start_clocks = 0;
    m_state.cdda_end_clocks = 0;
    m_state.cdda_end_remaining = 0;
    m_state.idle_clocks = 0;
    m_state.drive_command = 0;
    m_state.active_command = 0;
    memset(m_state.active_params, 0, sizeof(m_state.active_params));
    UpdateIRQ();
}

// Swapping discs drops a read from the old disc and latches the change for the next status
void CdRom::NotifyMediaChanged()
{
    m_state.disc_changed = true;
    m_state.drive_state = 0x00;
    StopCDDA(m_cdrom_media->IsReady() ? TRACE_CDDA_STOP_INSERT : TRACE_CDDA_STOP_EJECT);
    InvalidateBuffer();

    bool reading = (m_state.transfer != CDROM_TRANSFER_NONE) || (m_state.event == CDROM_EVENT_SECTOR) ||
        (m_state.event == CDROM_EVENT_LOST_DATA);

    if (!reading)
    {
        UpdateNextEvent();
        return;
    }

    AbortTransfer();
    m_state.event = CDROM_EVENT_NONE;
    m_state.dry = true;
    UpdateNextEvent();
}

u8 CdRom::Read(u16 port, u64 clocks)
{
    Synchronize(clocks);

    switch (port)
    {
        case 0x04C2:
            return ReadStatus();
        case 0x04C4:
            return ReadData();
        default:
            return Peek(port);
    }
}

void CdRom::Write(u16 port, u8 value, u64 clocks)
{
    Synchronize(clocks);

    switch (port)
    {
        case 0x04C0:
            WriteControl(value);
            break;
        case 0x04C2:
            WriteCommand(value, clocks);
            break;
        case 0x04C4:
            WriteParameter(value, clocks);
            break;
        case 0x04C6:
            WriteTransferControl(value);
            break;
        default:
            break;
    }
}

u8 CdRom::Peek(u16 port) const
{
    switch (port)
    {
        case 0x04C0:
        {
            u8 value = m_state.dry ? 0x01 : 0x00;
            value |= (m_state.status_count != 0) ? 0x02 : 0x00;
            value |= (m_state.transfer == CDROM_TRANSFER_DMA) ? 0x10 : 0x00;
            value |= (m_state.transfer == CDROM_TRANSFER_CPU) ? 0x20 : 0x00;
            value |= m_state.dei ? 0x40 : 0x00;
            value |= m_state.sirq ? 0x80 : 0x00;
            return value;
        }
        case 0x04C2:
            return (m_state.status_count != 0) ? m_state.status[m_state.status_head] : 0xFF;
        case 0x04C4:
            return (m_state.transfer == CDROM_TRANSFER_CPU) ? m_state.sector[m_state.sector_position] : 0x00;
        case 0x04C6:
            return 0x00;
        case 0x04CC:
            // No subcode byte is ever ready because subcode is not streamed
        case 0x04CD:
            return 0x00;
        default:
            return 0xFF;
    }
}

bool CdRom::DMAReadCallback(void* device, u16& value, bool word)
{
    CdRom* cdrom = (CdRom*)device;
    return cdrom->DMARead(value, word);
}

void CdRom::DMAEndCallback(void* device, bool terminal_count)
{
    UNUSED(terminal_count);
    CdRom* cdrom = (CdRom*)device;
    cdrom->DMAEnd();
}

// SRST restarts the sub-MPU interface and stops CD-DA, measured on a Marty
// DEI stays because the DMA side sets it
void CdRom::ResetController()
{
    if (m_state.done_clocks != 0)
        EndCDDACommand();

    if (m_cdrom_audio->IsPlaying() || m_cdrom_audio->IsPaused())
    {
        StopCDDA();
        m_state.drive_state = k_cdrom_state_ready;
    }

    AbortTransfer();
    InvalidateBuffer();
    m_state.command = 0;
    m_state.command_received = false;
    memset(m_state.params, 0, sizeof(m_state.params));
    m_state.param_count = 0;
    m_state.status_head = 0;
    m_state.status_count = 0;
    m_state.sirq = false;
    m_state.sirq_irq = false;
    m_state.dry = true;
    m_state.change_padding = false;
    m_state.event = CDROM_EVENT_NONE;
    m_state.event_clocks = 0;
    m_state.execute_clocks = 0;
    m_state.read_done = false;
    m_state.read_done_sirq = false;
    m_state.toc_entry = 0;
    m_state.read_lba = 0;
    m_state.read_end_lba = 0;
    m_state.sector_position = 0;
    m_state.sector_end = 0;
    UpdateNextEvent();
}

// The two low bits load both masks on every write
// The acknowledge and reset bits only act when set
void CdRom::WriteControl(u8 value)
{
    if ((value & 0x80) != 0)
    {
        m_state.sirq = false;
        m_state.sirq_irq = false;
    }

    if ((value & 0x40) != 0)
        m_state.dei = false;

    if ((value & 0x04) != 0)
        ResetController();

    m_state.enable_sirq = (value & 0x02) != 0;
    m_state.enable_dei = (value & 0x01) != 0;

    if (unlikely(IsValidPointer(m_trace_logger) && m_trace_logger->IsEventEnabled(TRACE_CDROM, TRACE_CDROM_CONTROL)))
        TraceEvent(TRACE_CDROM_CONTROL, value);

    UpdateIRQ();
}

void CdRom::WriteCommand(u8 value, u64 clocks)
{
    // Command written before the previous SIRQ is acknowledged inherit its STATUS and IRQ requests
    // Fractal Engine Demo issues 00h this way and still waits for the status and the IRQ
    if (m_state.sirq)
        value |= m_state.command & (k_cdrom_flag_irq | k_cdrom_flag_status);

    m_state.command = value;
    m_state.command_received = true;
    CheckCommand(clocks);
}

// Extra parameters slide the eight byte window and the oldest one is lost
void CdRom::WriteParameter(u8 value, u64 clocks)
{
    if (m_state.param_count == CDROM_PARAM_COUNT)
    {
        memmove(m_state.params, m_state.params + 1, CDROM_PARAM_COUNT - 1);
        m_state.param_count = CDROM_PARAM_COUNT - 1;
    }

    m_state.params[m_state.param_count++] = value;
    CheckCommand(clocks);
}

// DMA wins when both transfer bits are written
void CdRom::WriteTransferControl(u8 value)
{
    if ((value & 0x18) == 0)
        return;

    if (m_state.transfer != CDROM_TRANSFER_READY)
    {
        Debug("CDROM: transfer start %02X without a sector ready", value);
        return;
    }

    // A sector that starts draining can no longer be lost
    if (m_state.event == CDROM_EVENT_LOST_DATA)
    {
        m_state.event = CDROM_EVENT_NONE;
        UpdateNextEvent();
    }

    if (unlikely(IsValidPointer(m_trace_logger) && m_trace_logger->IsEventEnabled(TRACE_CDROM, TRACE_CDROM_TRANSFER)))
        TraceEvent(TRACE_CDROM_TRANSFER, value);

    if ((value & 0x10) != 0)
    {
        m_state.transfer = CDROM_TRANSFER_DMA;
        m_dma->SetRequest(k_cdrom_dma_channel, true);
    }
    else
        m_state.transfer = CDROM_TRANSFER_CPU;
}

u8 CdRom::ReadStatus()
{
    if (m_state.status_count == 0)
        return 0xFF;

    u8 value = m_state.status[m_state.status_head];
    m_state.status_head = (m_state.status_head + 1) & (CDROM_STATUS_QUEUE_SIZE - 1);
    m_state.status_count--;

    // Commands that asked for an IRQ raise it again for each packet left, but a read done waits for its transfer
    if ((m_state.status_count != 0) && ((m_state.status_head & 0x03) == 0) &&
        ((m_state.active_command & k_cdrom_flag_irq) != 0) && !m_state.read_done_sirq)
        RaiseSIRQ(true);

    return value;
}

u8 CdRom::ReadData()
{
    if (m_state.transfer != CDROM_TRANSFER_CPU)
    {
        Debug("CDROM: data read without a CPU transfer");
        return 0x00;
    }

    u8 value = m_state.sector[m_state.sector_position++];

    if (m_state.sector_position >= m_state.sector_end)
        FinishSector();

    return value;
}

bool CdRom::DMARead(u16& value, bool word)
{
    if (m_state.transfer != CDROM_TRANSFER_DMA)
        return false;

    value = m_state.sector[m_state.sector_position++];

    if (word && (m_state.sector_position < m_state.sector_end))
        value |= (u16)(m_state.sector[m_state.sector_position++] << 8);

    if (m_state.sector_position >= m_state.sector_end)
        FinishSector();

    return true;
}

// A count that runs out before the sector ends drops the rest of it
void CdRom::DMAEnd()
{
    if (m_state.transfer == CDROM_TRANSFER_DMA)
        FinishSector();
}

// The sub-MPU takes the command once it has all eight parameters
// Puzznic sends a TOC read without parameters
// Only command and parameter writes check it because Awesome acknowledges 04C0h constantly
void CdRom::CheckCommand(u64 clocks)
{
    if (!m_state.command_received)
        return;

    if ((m_state.param_count < CDROM_PARAM_COUNT) &&
        ((m_state.command & k_cdrom_command_mask) != CDROM_COMMAND_TOC_READ))
        return;

    // The Towns BIOS reads only the media change and would take the unread padding packet as its next reply
    if (m_state.change_padding && (m_state.status_count >= 4))
        m_state.status_count -= 4;

    m_state.change_padding = false;
    m_state.active_command = m_state.command;
    memcpy(m_state.active_params, m_state.params, CDROM_PARAM_COUNT);
    m_state.command_received = false;
    m_state.param_count = 0;
    m_state.dry = false;

    // The sub-MPU answers 80h, 81h, 85h and 87h 1.5 ms later and the rest 2 ms later, measured on a Marty
    // Fractal Engine Demo acknowledges SIRQ right after the command, and Lemmings 2 misses an answer that comes in 50 us
    u8 code = m_state.command & k_cdrom_command_mask;
    bool state = (code == CDROM_COMMAND_GET_STATE) || (code == CDROM_COMMAND_CDDA_SET) ||
        (code == CDROM_COMMAND_CDDA_PAUSE) || (code == CDROM_COMMAND_CDDA_RESUME);
    u64 execute = clocks + (state ? k_cdrom_state_command_clocks : k_cdrom_command_clocks);

    // Nothing new is taken while a stop or a pause runs, or before a play's sound starts, measured on a Marty
    if (m_state.done_clocks != 0)
        execute = MAX(execute, m_state.done_clocks);

    if ((m_cdrom_audio->IsPlaying() || m_cdrom_audio->IsPaused()) && (execute < m_state.cdda_start_clocks))
        execute = m_state.cdda_start_clocks;

    // 80h leaves a read running and waits for a seek to end, measured on a Marty
    if (code != CDROM_COMMAND_GET_STATE)
        CancelDriveActivity();
    else if (m_state.event == CDROM_EVENT_SEEK_DONE)
        execute = MAX(execute, m_state.event_clocks);

    m_state.execute_clocks = execute;
    UpdateNextEvent();
}

// A command due with the end of a stop or a pause runs first and takes that end with it
void CdRom::RunEvents(u64 clocks)
{
    // CD-DA state must be current before the drive answers about it
    m_audio->Synchronize(clocks);

    for (;;)
    {
        u64 drive = (m_state.event != CDROM_EVENT_NONE) ? m_state.event_clocks : GT_NO_EVENT;
        u64 command = (m_state.execute_clocks != 0) ? m_state.execute_clocks : GT_NO_EVENT;
        u64 end = (m_state.cdda_end_clocks != 0) ? m_state.cdda_end_clocks : GT_NO_EVENT;

        if ((end <= clocks) && (end <= drive) && (end <= command))
            EndCDDA();
        else if ((command <= clocks) && ((command < drive) ||
            ((command == drive) && (m_state.event == CDROM_EVENT_CDDA_DONE))))
        {
            m_state.execute_clocks = 0;
            ExecuteCommand(clocks);
        }
        else if (drive <= clocks)
            RunDriveEvent(clocks);
        else
            break;
    }

    UpdateIRQ();
    UpdateNextEvent();
}

void CdRom::RunDriveEvent(u64 clocks)
{
    CdRom_Event event = m_state.event;
    m_state.event = CDROM_EVENT_NONE;

    switch (event)
    {
        case CDROM_EVENT_SEEK_DONE:
            SeekDone();
            break;
        case CDROM_EVENT_SECTOR:
            SectorReady(clocks);
            break;
        case CDROM_EVENT_LOST_DATA:
            LostData();
            break;
        case CDROM_EVENT_CDDA_DONE:
            if (m_state.done_clocks != 0)
                PushDoneStatus(EndCDDACommand());
            break;
        case CDROM_EVENT_READ_DONE:
            if (m_state.transfer != CDROM_TRANSFER_CPU)
                ReadDone(clocks);
            break;
        case CDROM_EVENT_READ_ERROR:
            ReadError();
            break;
        case CDROM_EVENT_TOC_ENTRY:
            if (TOCEntry())
                ScheduleEvent(CDROM_EVENT_TOC_ENTRY, clocks + k_cdrom_toc_entry_clocks);
            break;
        default:
            break;
    }
}

void CdRom::CancelDriveActivity()
{
    if ((m_state.event != CDROM_EVENT_NONE) && (m_state.event != CDROM_EVENT_CDDA_DONE))
        m_state.event = CDROM_EVENT_NONE;
}

void CdRom::SetTraceLogger(TraceLogger* trace_logger)
{
    m_trace_logger = trace_logger;
    m_cdrom_audio->SetTraceLogger(trace_logger);
}

void CdRom::SetReadCallback(void* context, GT_Read_Callback callback)
{
    m_read_context = context;
    m_read_callback = callback;
}

void CdRom::ExecuteCommand(u64 clocks)
{
    if (unlikely(IsValidPointer(m_trace_logger) && m_trace_logger->IsEventEnabled(TRACE_CDROM, TRACE_CDROM_COMMAND)))
        TraceEvent(TRACE_CDROM_COMMAND, 0);

    u8 code = m_state.active_command & k_cdrom_command_mask;

    // A new command other than 80h takes over from a read that was still running
    if (code != CDROM_COMMAND_GET_STATE)
        AbortTransfer();

    m_state.dry = true;
    u8 done = 0x00;

    // The drive holds its position one turn after a read
    if ((m_state.drive_state == k_cdrom_state_data) && (m_state.idle_clocks != 0) && (clocks >= m_state.idle_clocks))
    {
        m_state.drive_state = k_cdrom_state_ready;
        m_state.idle_clocks = 0;
    }

    // A command that waited for a stop or a pause answers before the packet that ends it, as a Marty orders them
    // A seek, read, play or TOC that waited for a stop drops its 11h
    if ((m_state.done_clocks != 0) && (clocks >= m_state.done_clocks))
    {
        done = EndCDDACommand();

        if ((done == 0x11) && (code <= CDROM_COMMAND_TOC_READ))
            done = 0x00;
    }

    switch (code)
    {
        case CDROM_COMMAND_SEEK:
            CommandSeek(clocks);
            break;
        case CDROM_COMMAND_MODE2_READ:
        case CDROM_COMMAND_MODE1_READ:
        case CDROM_COMMAND_RAW_READ:
            CommandRead(clocks);
            break;
        case CDROM_COMMAND_CDDA_PLAY:
            CommandCDDAPlay(clocks);
            break;
        case CDROM_COMMAND_TOC_READ:
            CommandTOCRead(clocks);
            break;
        case CDROM_COMMAND_SUBQ_READ:
            CommandSubQRead();
            break;
        case CDROM_COMMAND_UNKNOWN_1F:
            CommandUnknown1F();
            break;
        case CDROM_COMMAND_GET_STATE:
            CommandGetState();
            break;
        case CDROM_COMMAND_CDDA_SET:
            CommandCDDASet();
            break;
        case CDROM_COMMAND_CDDA_STOP:
            CommandCDDAStop(clocks);
            break;
        case CDROM_COMMAND_CDDA_PAUSE:
            CommandCDDAPause(clocks);
            break;
        case CDROM_COMMAND_CDDA_RESUME:
            CommandCDDAResume(clocks);
            break;
        case CDROM_COMMAND_UNKNOWN_9F:
            CommandUnknown9F();
            break;
        case CDROM_COMMAND_UNKNOWN_86:
            if (((m_state.active_command & k_cdrom_flag_status) != 0) && !PushErrorStatus())
                PushStatus(0x00, GetStatusSecondByte());
            break;
        default:
            Debug("CDROM: unsupported command %02X", m_state.active_command);

            if ((m_state.active_command & k_cdrom_flag_status) != 0)
            {
                PushRefusal();

                if ((m_state.active_command & k_cdrom_flag_irq) != 0)
                    RaiseSIRQ(true);
            }
            break;
    }

    if (done != 0x00)
        PushDoneStatus(done);
}

// DRY stays set while the head moves
// The 2F ROM waits for 00h and then for 04h
void CdRom::CommandSeek(u64 clocks)
{
    u32 start = 0;
    u32 end = 0;
    u32 head = m_cdrom_media->GetCurrentSector();
    u32 lba = head;

    ClearStatus();
    InvalidateBuffer();
    m_access_count++;
    m_state.drive_command = m_state.active_command;

    if (GetRange(start, end) && (start >= k_cdrom_lead_in) && ((start - k_cdrom_lead_in) < m_cdrom_media->GetSectorCount()))
        lba = start - k_cdrom_lead_in;

    if (((m_state.active_command & k_cdrom_flag_status) != 0) && !PushErrorStatus())
    {
        PushStatus(0x00, GetStatusSecondByte());

        if ((m_state.active_command & k_cdrom_flag_irq) != 0)
            RaiseSIRQ(true);
    }

    u64 seek = GetSeekClocks(head, lba);

    if (m_state.drive_state == k_cdrom_state_stopped)
        seek = MAX(seek, k_cdrom_spin_up_clocks);

    u64 done = clocks + ((seek > k_cdrom_command_clocks) ? seek - k_cdrom_command_clocks : 0);

    m_cdrom_media->SetCurrentSector(lba);
    m_state.prefetch_clocks = GetPassClocks(lba, done);
    m_state.prefetch_lba = lba;
    m_state.drive_state = k_cdrom_state_ready;
    m_state.idle_clocks = 0;
    ScheduleEvent(CDROM_EVENT_SEEK_DONE, done);
}

void CdRom::CommandRead(u64 clocks)
{
    u32 start = 0;
    u32 end = 0;
    u8 state = GetStatusSecondByte();

    if (IsValidPointer(m_read_callback))
        m_read_callback(m_read_context);

    // The pickup leaves CD-DA to read data
    StopCDDA();
    DropStatus(0x07);
    m_state.drive_command = m_state.active_command;
    m_state.read_done = false;
    m_state.read_done_sirq = false;
    m_state.idle_clocks = 0;

    // Without a disc the read itself fails instead of reporting not ready
    if (!m_cdrom_media->IsReady())
    {
        PushStatus(0x21, 0x09);
        return;
    }

    // The range is inclusive and absolute
    // 00:02:00 is the first sector
    if (!GetRange(start, end) || (start > end))
    {
        Debug("CDROM: invalid read range %02X:%02X:%02X-%02X:%02X:%02X", m_state.active_params[0],
            m_state.active_params[1], m_state.active_params[2], m_state.active_params[3], m_state.active_params[4],
            m_state.active_params[5]);
        PushRefusal();
        return;
    }

    // The acceptance comes with or without STATUS
    // The 2F ROM checks it before Data Ready
    PushStatus(0x00, state);

    if (m_state.enable_sirq)
        RaiseSIRQ(true);

    // A start in the lead-in is taken and never answered, and one past the disc fails 2.65 s later, measured on a Marty
    if (start < k_cdrom_lead_in)
    {
        m_state.drive_state = k_cdrom_state_data;
        return;
    }

    if ((start - k_cdrom_lead_in) >= m_cdrom_media->GetSectorCount())
    {
        m_state.drive_state = k_cdrom_state_data;
        ScheduleEvent(CDROM_EVENT_READ_ERROR, clocks + k_cdrom_leadout_error_clocks);
        return;
    }

    m_state.read_lba = start - k_cdrom_lead_in;
    m_state.read_end_lba = end - k_cdrom_lead_in;
    ScheduleEvent(CDROM_EVENT_SECTOR, StartBuffer(clocks));
    m_state.drive_state = k_cdrom_state_data;
}

// P6 = 1 loops the range
// The end is exclusive
// The pickup reaches the start as it does for a read, and the sound begins as that sector passes under it
// Each loop jumps back the same way, and a range without repeat ends with 07h
// A start in a data track never plays, measured on a Marty
void CdRom::CommandCDDAPlay(u64 clocks)
{
    u32 start = 0;
    u32 end = 0;
    u8 state = GetStatusSecondByte();
    bool range = GetRange(start, end);

    // Chase HQ loops unless old responses are dropped when playback starts
    ClearStatus();
    InvalidateBuffer();
    m_state.cdda_end_clocks = 0;
    m_state.cdda_end_remaining = 0;

    s32 track = range ? m_cdrom_media->FindTrackFromLBA((start >= k_cdrom_lead_in) ? start - k_cdrom_lead_in : 0) : -1;
    bool data = (track >= 0) && (m_cdrom_media->GetTracks()[track].type != GT_CDROM_AUDIO_TRACK);

    if (data)
    {
        StopCDDA();
        m_state.drive_state = k_cdrom_state_ready;
    }
    else if (m_cdrom_media->IsReady() && range)
    {
        u32 lba = (start >= k_cdrom_lead_in) ? start - k_cdrom_lead_in : 0;
        u32 last = MIN((end >= k_cdrom_lead_in) ? end - k_cdrom_lead_in : 0, m_cdrom_media->GetSectorCount());
        bool repeat = m_state.active_params[6] == 0x01;
        u64 spin = (m_state.drive_state == k_cdrom_state_stopped) ? k_cdrom_cdda_spin_up_clocks : 0;
        u64 first = GetFirstSectorClocks(m_cdrom_media->GetCurrentSector(), lba, clocks, spin);
        u64 sound = first - m_sector_clocks;
        u64 loop = 0;

        m_state.prefetch_lba = lba;
        m_state.prefetch_clocks = first;
        m_state.cdda_start_clocks = sound;
        m_state.drive_state = 0x00;

        u64 range_end = sound + ((u64)((last > lba) ? last - lba : 0) * k_cdrom_sector_clocks);

        if (repeat && (last > lba))
            loop = GetFirstSectorClocks(last, lba, range_end, 0) - m_sector_clocks - range_end;

        m_cdrom_audio->Play(lba, last, repeat, sound - clocks, loop);

        if (!repeat && (last > lba))
            m_state.cdda_end_clocks = range_end;
    }

    if ((m_state.active_command & k_cdrom_flag_status) == 0)
        return;

    // A Marty answers with the state it found, measured; Beast II and Chase H.Q. play again unless it says playing
    if (!PushErrorStatus())
    {
        if (!range)
            PushRefusal();
        else
            PushStatus(0x00, ((m_features & GT_MACHINE_FEATURE_CD_PLAY_FOUND) != 0) ? state : GetStatusSecondByte());
    }

    RaiseSIRQ((m_state.active_command & k_cdrom_flag_irq) != 0);
}

// Shadow of the Beast 2 reads the TOC of a spinning disc without STATUS and expects every entry right away
// A stopped disc spins up first, 2.89 s, and the entries come one pair every three subcode frames, measured on a Marty
void CdRom::CommandTOCRead(u64 clocks)
{
    ClearStatus();
    m_state.drive_command = m_state.active_command;

    if ((m_state.active_command & k_cdrom_flag_status) != 0)
    {
        if (PushErrorStatus())
            return;

        PushStatus(0x00, GetStatusSecondByte());
    }

    if (!m_cdrom_media->IsReady())
    {
        if ((m_state.active_command & k_cdrom_flag_irq) != 0)
            RaiseSIRQ(true);

        return;
    }

    m_state.toc_entry = 0;

    if (m_state.drive_state != k_cdrom_state_stopped)
    {
        bool more = true;

        while (more)
            more = TOCEntry();

        return;
    }

    ScheduleEvent(CDROM_EVENT_TOC_ENTRY, clocks + k_cdrom_toc_spin_up_clocks);

    if ((m_state.active_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

// The A0h-A2h points carry the first track's control/ADR byte, 41h for data and 01h for audio plus the disc flags
// Shadow of the Beast skips 41h entries when it looks up its music tracks
bool CdRom::TOCEntry()
{
    const std::vector<CdRomImage::Track>& tracks = m_cdrom_media->GetTracks();
    u8 track_count = (u8)tracks.size();
    u8 entry = m_state.toc_entry;
    u8 index = (entry < 3) ? 0 : entry - 3;
    GT_CdRomMSF msf = m_cdrom_media->GetCdRomLength();

    if (index >= track_count)
        return false;

    u8 control = tracks[index].control_flags | ((tracks[index].type == GT_CDROM_AUDIO_TRACK) ? 0 : k_cdrom_control_data);
    u8 adr = (u8)((control << 4) | 0x01);

    m_state.drive_state = k_cdrom_state_ready;

    if (entry == 0)
    {
        PushStatus(0x16, adr, 0xA0, 0x00);
        PushStatus(0x17, 0x01, 0x00, 0x00);
    }
    else if (entry == 1)
    {
        PushStatus(0x16, adr, 0xA1, 0x00);
        PushStatus(0x17, dec_to_bcd(track_count), 0x00, 0x00);
    }
    else if (entry == 2)
    {
        PushStatus(0x16, adr, 0xA2, 0x00);
        PushStatus(0x17, dec_to_bcd(msf.minutes), dec_to_bcd(msf.seconds), dec_to_bcd(msf.frames));
    }
    else
    {
        LbaToMsf(tracks[index].start_lba + k_cdrom_lead_in, &msf);
        PushStatus(0x16, adr, dec_to_bcd(index + 1), 0x00);
        PushStatus(0x17, dec_to_bcd(msf.minutes), dec_to_bcd(msf.seconds), dec_to_bcd(msf.frames));
    }

    m_state.toc_entry++;

    if ((m_state.drive_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);

    return m_state.toc_entry < (3 + track_count);
}

// One snapshot of the CD-DA cursor
// Without play, or with P0 other than 01h, the drive refuses it even without STATUS, measured on a Marty
void CdRom::CommandSubQRead()
{
    bool refused = !m_cdrom_audio->IsPlaying() || (m_state.active_params[0] != 0x01);

    if (((m_state.active_command & k_cdrom_flag_status) == 0) && !refused)
        return;

    if (PushErrorStatus())
    {
        if ((m_state.active_command & k_cdrom_flag_irq) != 0)
            RaiseSIRQ(true);

        return;
    }

    if (refused)
        PushRefusal();
    else
    {
        const std::vector<CdRomImage::Track>& tracks = m_cdrom_media->GetTracks();
        u32 lba = m_cdrom_audio->GetCurrentLBA();
        size_t track = 0;

        // Pregaps belong to the track that follows them
        for (size_t i = 1; i < tracks.size(); i++)
        {
            u32 first_lba = tracks[i].has_lead_in ? tracks[i].lead_in_lba : tracks[i].start_lba;

            if (lba >= first_lba)
                track = i;
        }

        u32 track_lba = tracks[track].start_lba;
        u8 control = tracks[track].control_flags | ((tracks[track].type == GT_CDROM_AUDIO_TRACK) ? 0 : k_cdrom_control_data);
        GT_CdRomMSF relative;
        GT_CdRomMSF absolute;
        LbaToMsf((lba >= track_lba) ? lba - track_lba : track_lba - lba, &relative);
        LbaToMsf(lba + k_cdrom_lead_in, &absolute);

        PushStatus(0x00, GetStatusSecondByte());
        PushStatus(0x18, (u8)((control << 4) | 0x01), dec_to_bcd((u8)(track + 1)), (lba >= track_lba) ? 0x01 : 0x00);
        PushStatus(0x19, dec_to_bcd(relative.minutes), dec_to_bcd(relative.seconds), dec_to_bcd(relative.frames));
        PushStatus(0x19, 0x00, dec_to_bcd(absolute.minutes), dec_to_bcd(absolute.seconds));
        PushStatus(0x20, dec_to_bcd(absolute.frames), 0x00, 0x00);
    }

    if ((m_state.active_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

// Partially identified query
// With P0 = 3 the MX's drive answers with the disc type, and a Marty only with the state
void CdRom::CommandUnknown1F()
{
    if ((m_state.active_command & k_cdrom_flag_status) == 0)
        return;

    if ((m_features & GT_MACHINE_FEATURE_CD_DOUBLE_SPEED) == 0)
    {
        if (!PushErrorStatus())
            PushStatus(0x00, GetStatusSecondByte());
    }
    else if (m_state.active_params[0] == 0x03)
    {
        if (!m_cdrom_media->IsReady())
        {
            PushStatus(0x00, 0x09);
            return;
        }

        if (m_state.disc_changed)
        {
            m_state.disc_changed = false;
            PushStatus(0x21, 0x08);
        }

        const std::vector<CdRomImage::Track>& tracks = m_cdrom_media->GetTracks();
        u8 disc_type = 0x21;

        for (size_t i = 0; i < tracks.size(); i++)
        {
            if (tracks[i].type != GT_CDROM_AUDIO_TRACK)
            {
                disc_type = 0x41;
                break;
            }
        }

        PushStatus(0x00, GetStatusSecondByte());
        PushStatus(0x18, disc_type);
        PushStatus(0x19, 0x00);
        PushStatus(0x19, 0x00);
        PushStatus(0x20, 0x00);
    }
    else if (PushErrorStatus())
        return;
    else
        PushStatus(0x00, GetStatusSecondByte());

    if ((m_state.active_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

void CdRom::CommandGetState()
{
    if ((m_state.active_command & k_cdrom_flag_status) == 0)
        return;

    if (!m_cdrom_media->IsReady())
        PushStatus(0x00, 0x09);
    else if (m_state.disc_changed)
    {
        m_state.disc_changed = false;
        PushStatus(0x21, 0x08);

        // The Linux 2.0.33 driver takes a media change alone as neither success nor error
        if (m_state.status_count == 4)
        {
            PushStatus(0x00, 0x00);
            m_state.change_padding = true;
        }
    }
    else
        PushStatus(0x00, GetStatusSecondByte());

    if ((m_state.active_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

// The BIOS sends A1h with 07 FF of unknown meaning
// Chase HQ expects no answer to C1h
void CdRom::CommandCDDASet()
{
    if ((m_state.active_command & k_cdrom_flag_status) == 0)
        return;

    if (!PushErrorStatus())
        PushStatus(0x00, GetStatusSecondByte());

    if ((m_state.active_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

// The stop answers without looking at STATUS
// The disc runs down for 850 ms before 11h, and the next access spins it up, measured on a Marty
void CdRom::CommandCDDAStop(u64 clocks)
{
    u8 state = GetStatusSecondByte();

    ClearStatus();
    InvalidateBuffer();
    StopCDDA();

    // A stopped disc still takes 150 ms
    if (!PushErrorStatus())
    {
        bool stopped = m_state.drive_state == k_cdrom_state_stopped;
        PushStatus(0x00, state);
        m_state.done_status = 0x11;
        m_state.done_clocks = clocks + (stopped ? k_cdrom_stopped_stop_clocks : k_cdrom_stop_clocks);
        ScheduleEvent(CDROM_EVENT_CDDA_DONE, m_state.done_clocks);
    }

    if ((m_state.active_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

// Chase HQ needs the pause to take effect without STATUS
// 12h comes 77 ms later, and without play nothing follows the answer, measured on a Marty
void CdRom::CommandCDDAPause(u64 clocks)
{
    u8 state = GetStatusSecondByte();
    bool playing = m_cdrom_audio->IsPlaying();

    // A read or the turn held after it ends with 12h: Windows 95's CD driver and Viewpoint's IO.SYS wait for it
    bool reading = (m_state.drive_state == k_cdrom_state_data);

    if (reading)
        m_state.drive_state = k_cdrom_state_ready;

    if (playing)
    {
        m_cdrom_audio->Pause();

        if (m_state.cdda_end_clocks != 0)
        {
            m_state.cdda_end_remaining = (m_state.cdda_end_clocks > clocks) ? m_state.cdda_end_clocks - clocks : 1;
            m_state.cdda_end_clocks = 0;
        }
    }

    if ((m_state.active_command & k_cdrom_flag_status) == 0)
        return;

    if (!PushErrorStatus())
    {
        PushStatus(0x00, state);

        if (playing || reading)
        {
            m_state.done_status = 0x12;
            m_state.done_clocks = clocks + k_cdrom_cdda_pause_clocks;
            ScheduleEvent(CDROM_EVENT_CDDA_DONE, m_state.done_clocks);
        }
    }

    if ((m_state.active_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

// A single packet, measured on a Marty, and the BIOS reads no more
// Without a pause the drive refuses it
void CdRom::CommandCDDAResume(u64 clocks)
{
    u8 state = GetStatusSecondByte();
    bool paused = m_cdrom_audio->IsPaused();

    if (paused)
    {
        m_cdrom_audio->Resume();

        if (m_state.cdda_end_remaining != 0)
        {
            m_state.cdda_end_clocks = clocks + m_state.cdda_end_remaining;
            m_state.cdda_end_remaining = 0;
        }
    }

    if ((m_state.active_command & k_cdrom_flag_status) == 0)
        return;

    if (!PushErrorStatus())
    {
        if (paused)
            PushStatus(0x00, state);
        else
            PushRefusal();
    }

    if ((m_state.active_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

// The Windows 95 driver sends 5F FC 5F FC and expects two packets
// Anything else gets an error, and a Marty's drive refuses it
void CdRom::CommandUnknown9F()
{
    const u8* params = m_state.active_params;

    if ((m_features & GT_MACHINE_FEATURE_CD_DOUBLE_SPEED) == 0)
    {
        if ((m_state.active_command & k_cdrom_flag_status) != 0)
            PushRefusal();
    }
    else if ((params[1] == 0x5F) && (params[2] == 0xFC) && (params[3] == 0x5F) && (params[4] == 0xFC))
    {
        PushStatus(0x00, 0x00);
        PushStatus(0x1F, 0x5F, 0xFC, 0x01);
    }
    else
        PushStatus(0x21, 0x00);
}

// The drive holds the position it reached, measured on a Marty
void CdRom::SeekDone()
{
    if ((m_state.drive_command & k_cdrom_flag_status) == 0)
        return;

    PushStatus(0x04, k_cdrom_state_ready);

    if ((m_state.drive_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

void CdRom::SectorReady(u64 clocks)
{
    if (m_state.read_lba > m_state.read_end_lba)
    {
        ReadDone(clocks);
        return;
    }

    if (!LoadSector(clocks))
        return;

    m_state.transfer = CDROM_TRANSFER_READY;

    if (unlikely(IsValidPointer(m_trace_logger) &&
        m_trace_logger->IsEventEnabled(TRACE_CDROM, TRACE_CDROM_SECTOR_READY)))
        TraceEvent(TRACE_CDROM_SECTOR_READY, 0);

    PushStatus(0x22, k_cdrom_state_data);

    // Shadow of the Beast waits for Data Ready without asking for STATUS
    RaiseSIRQ(((m_state.drive_command & k_cdrom_flag_status) != 0) &&
        ((m_state.drive_command & k_cdrom_flag_irq) != 0));

    // The last sector of a read waits until it is drained or another command replaces it
    // Read done follows it 0.8 ms later even when it isn't drained, measured on a Marty
    if (m_state.read_lba != m_state.read_end_lba)
        ScheduleEvent(CDROM_EVENT_LOST_DATA, clocks + k_cdrom_lost_data_clocks);
    else
        ScheduleEvent(CDROM_EVENT_READ_DONE, clocks + k_cdrom_read_done_clocks);
}

// Shadow of the Beast 2 abandons a read by leaving its sector undrained
void CdRom::LostData()
{
    Debug("CDROM: sector %u not transferred in time", m_state.read_lba);

    if (unlikely(IsValidPointer(m_trace_logger) && m_trace_logger->IsEventEnabled(TRACE_CDROM, TRACE_CDROM_LOST_DATA)))
        TraceEvent(TRACE_CDROM_LOST_DATA, 0);

    InvalidateBuffer();
    m_state.transfer = CDROM_TRANSFER_NONE;
    m_state.dry = true;
    m_state.dei = false;
    m_state.sirq = false;
    m_state.sirq_irq = false;
    ClearStatus();
    PushStatus(0x21, 0x0F);

    if (((m_state.drive_command & k_cdrom_flag_status) != 0) && ((m_state.drive_command & k_cdrom_flag_irq) != 0) &&
        m_state.enable_sirq)
        RaiseSIRQ(true);
}

// Before the last sector is drained its SIRQ waits for the transfer to end: Fractal Engine Demo and Panzer Division
// acknowledge each IRQ as it comes and would lose this one
void CdRom::ReadDone(u64 clocks)
{
    m_state.dry = true;
    m_state.read_done = true;
    m_state.idle_clocks = clocks + GetTurnClocks(m_state.read_end_lba);
    PushStatus(0x06, k_cdrom_state_data);

    if ((m_state.drive_command & k_cdrom_flag_status) != 0)
    {
        if (m_state.transfer != CDROM_TRANSFER_NONE)
            m_state.read_done_sirq = true;
        else
            RaiseSIRQ((m_state.drive_command & k_cdrom_flag_irq) != 0);
    }
    else
    {
        m_state.sirq = false;
        m_state.sirq_irq = false;
    }
}

// A sector the disc can't give fails with 80h once the drive gives up, measured on a Marty
void CdRom::ReadError()
{
    InvalidateBuffer();
    m_state.transfer = CDROM_TRANSFER_NONE;
    m_state.dry = true;
    m_state.drive_state = k_cdrom_state_ready;
    PushStatus(0x21, k_cdrom_error_unreadable);

    if ((m_state.drive_command & k_cdrom_flag_status) != 0)
        RaiseSIRQ((m_state.drive_command & k_cdrom_flag_irq) != 0);
}

// A range without repeat ends with 07h and the drive holding its position, measured on a Marty
void CdRom::EndCDDA()
{
    m_state.cdda_end_clocks = 0;
    m_state.drive_state = k_cdrom_state_ready;
    PushStatus(0x07, k_cdrom_state_ready);

    if ((m_state.active_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

void CdRom::StopCDDA(u8 cause)
{
    m_cdrom_audio->Stop(cause);
    m_state.cdda_end_clocks = 0;
    m_state.cdda_end_remaining = 0;
}

// The BIOS then polls the state until one has a bit of 0Dh, which the stopped state 05h has
u8 CdRom::EndCDDACommand()
{
    m_state.done_clocks = 0;

    if (m_state.done_status == 0x11)
        m_state.drive_state = k_cdrom_state_stopped;

    return m_state.done_status;
}

void CdRom::PushDoneStatus(u8 code)
{
    PushStatus(code, (code == 0x11) ? k_cdrom_state_stopped : 0x01);

    if ((m_state.active_command & k_cdrom_flag_irq) != 0)
        RaiseSIRQ(true);
}

// Mode 1 hands out the 2048 user bytes, Mode 2 the 2336 after the header and RAW the 2340 after the sync
// A sector that can't be read fails after two more turns, measured on a Marty
bool CdRom::LoadSector(u64 clocks)
{
    u8 command = m_state.drive_command & k_cdrom_command_mask;
    u32 lba = m_state.read_lba;
    u8 error = 0x00;
    m_access_count++;

    if (m_cdrom_media->IsAudioSector(lba))
        error = 0x05;
    else if (command == CDROM_COMMAND_MODE1_READ)
    {
        m_state.sector_position = 0;
        m_state.sector_end = 2048;

        if (!m_cdrom_media->ReadSector(lba, m_state.sector))
            error = 0x04;
    }
    else
    {
        m_state.sector_position = (command == CDROM_COMMAND_RAW_READ) ? 12 : 16;
        m_state.sector_end = CDROM_SECTOR_SIZE;

        if (!m_cdrom_media->ReadRawSector2352(lba, m_state.sector))
            error = 0x04;
    }

    if (error == 0x00)
        return true;

    Debug("CDROM: unable to read sector %u, error %02X", lba, error);

    InvalidateBuffer();
    ScheduleEvent(CDROM_EVENT_READ_ERROR, clocks + (k_cdrom_read_retry_turns * GetTurnClocks(lba)));
    return false;
}

// A sector never comes before the pickup reads it
// Only a DMA sets DEI when it ends
void CdRom::FinishSector()
{
    if (unlikely(IsValidPointer(m_trace_logger) && m_trace_logger->IsEventEnabled(TRACE_CDROM, TRACE_CDROM_SECTOR_END)))
        TraceEvent(TRACE_CDROM_SECTOR_END, 0);

    if (m_state.transfer == CDROM_TRANSFER_DMA)
    {
        m_dma->SetRequest(k_cdrom_dma_channel, false);
        m_state.dei = true;
    }

    if (m_state.read_done_sirq)
    {
        m_state.read_done_sirq = false;
        RaiseSIRQ((m_state.drive_command & k_cdrom_flag_irq) != 0);
    }

    u64 clocks = m_scheduler->GetClocks();
    m_state.transfer = CDROM_TRANSFER_NONE;
    m_state.read_lba++;
    ReleaseBuffer(m_state.read_lba, clocks);

    u64 next = clocks + k_cdrom_notify_clocks;

    if (m_state.read_lba <= m_state.read_end_lba)
        next = MAX(next, GetArrivalClocks(m_state.read_lba, clocks));

    // A command other than 80h received meanwhile ends the read when it runs
    bool replaced = (m_state.execute_clocks != 0) &&
        ((m_state.active_command & k_cdrom_command_mask) != CDROM_COMMAND_GET_STATE);

    if (!replaced && !m_state.read_done)
        ScheduleEvent(CDROM_EVENT_SECTOR, next);

    UpdateIRQ();
}

// The drive's 8 KiB buffer holds 3 whole sectors and never answers a new command, measured on a Marty
// The later models' CD cache does, with 4 sectors of 2048 bytes or 3 raw ones
// Any other read gets its first sector on its next pass, at least 98 ms after the command and 55 ms after a seek
u64 CdRom::StartBuffer(u64 clocks)
{
    u32 lba = m_state.read_lba;
    bool cooked = (m_state.drive_command & k_cdrom_command_mask) == CDROM_COMMAND_MODE1_READ;
    u8 capacity = (u8)(k_cdrom_buffer_size / (m_double_speed ? (cooked ? 2048 : 2340) : CDROM_SECTOR_SIZE));

    if (m_double_speed)
    {
        UpdateBuffer(clocks);

        if (m_state.buffer_valid && (m_state.buffer_capacity == capacity) && (lba >= m_state.buffer_lba) &&
            (lba <= m_state.prefetch_lba))
        {
            ReleaseBuffer(lba, clocks);
            return MAX(clocks + k_cdrom_notify_clocks, GetArrivalClocks(lba, clocks));
        }
    }

    u64 spin = (m_state.drive_state == k_cdrom_state_stopped) ? k_cdrom_spin_up_clocks : 0;
    u64 first = GetFirstSectorClocks(m_cdrom_media->GetCurrentSector(), lba, clocks, spin);

    m_state.buffer_valid = true;
    m_state.buffer_capacity = capacity;
    m_state.buffer_lba = lba;
    m_state.prefetch_lba = lba;
    m_state.prefetch_clocks = first;
    return first;
}

// The pickup keeps filling the buffer one sector per period and stops when it is full
void CdRom::UpdateBuffer(u64 clocks)
{
    if (!m_state.buffer_valid)
        return;

    u32 count = m_cdrom_media->GetSectorCount();

    while ((m_state.prefetch_clocks <= clocks) && (m_state.prefetch_lba < count) &&
        ((m_state.prefetch_lba - m_state.buffer_lba) < m_state.buffer_capacity))
    {
        m_state.prefetch_lba++;
        m_state.prefetch_clocks += m_sector_clocks;
    }
}

// Sectors before lba leave the buffer
// A full buffer had stopped the pickup, which needs another period to read again
void CdRom::ReleaseBuffer(u32 lba, u64 clocks)
{
    UpdateBuffer(clocks);

    if (!m_state.buffer_valid || (lba <= m_state.buffer_lba))
        return;

    if ((m_state.prefetch_lba - m_state.buffer_lba) >= m_state.buffer_capacity)
        m_state.prefetch_clocks = MAX(m_state.prefetch_clocks, clocks + m_sector_clocks);

    m_state.buffer_lba = lba;
}

u64 CdRom::GetArrivalClocks(u32 lba, u64 clocks) const
{
    if (lba < m_state.prefetch_lba)
        return clocks;

    return m_state.prefetch_clocks + ((u64)(lba - m_state.prefetch_lba) * m_sector_clocks);
}

// The head moves while a stopped disc spins up
u64 CdRom::GetFirstSectorClocks(u32 from, u32 lba, u64 clocks, u64 spin) const
{
    u64 seek = GetSeekClocks(from, lba);
    u64 access = (u64)((double)k_cdrom_access_clocks * m_seek_scale);
    u64 settle = seek + (u64)((double)k_cdrom_seek_read_clocks * m_seek_scale);
    return GetPassClocks(lba, clocks + MAX(MAX(access, settle), spin));
}

u64 CdRom::GetPassClocks(u32 lba, u64 earliest) const
{
    s64 turn = (s64)GetTurnClocks(lba);
    s64 pass = (s64)m_state.prefetch_clocks + (((s64)lba - (s64)m_state.prefetch_lba) * (s64)m_sector_clocks);
    s64 target = (s64)earliest;

    if (pass < target)
        pass += ((target - pass + turn - 1) / turn) * turn;
    else
        pass -= ((pass - target) / turn) * turn;

    return (u64)pass;
}

u64 CdRom::GetTurnClocks(u32 lba) const
{
    double sectors = (2.0 * k_cdrom_pi * GetRadius(lba) * 75.0) / k_cdrom_disc_speed;
    return (u64)(sectors * (double)m_sector_clocks);
}

u64 CdRom::GetSeekClocks(u32 from, u32 to) const
{
    double tracks = fabs(GetRadius(to) - GetRadius(from)) / k_cdrom_track_pitch;
    double ms = k_cdrom_seek_near_ms;

    if (tracks >= k_cdrom_seek_near_tracks)
        ms = k_cdrom_seek_base_ms + (k_cdrom_seek_track_ms * sqrt(tracks));

    return (u64)(((ms * GT_MACHINE_CLOCK_RATE) / 1000.0) * m_seek_scale);
}

double CdRom::GetRadius(u32 lba) const
{
    double area = (k_cdrom_disc_speed * k_cdrom_track_pitch * (double)lba) / (75.0 * k_cdrom_pi);
    return sqrt((k_cdrom_disc_radius * k_cdrom_disc_radius) + area);
}

void CdRom::InvalidateBuffer()
{
    m_state.buffer_valid = false;
}

void CdRom::SetReadSpeed(int speed)
{
    m_read_speed = CLAMP(speed, 0, 8);
    UpdateReadSpeed();
}

void CdRom::SetDoubleSpeed(bool enabled)
{
    if (m_double_speed == enabled)
        return;

    m_double_speed = enabled;
    UpdateReadSpeed();
}

void CdRom::SetFeatures(u32 features)
{
    m_features = features;
}

int CdRom::GetReadSpeed() const
{
    return m_read_speed > 0 ? m_read_speed : (m_double_speed ? 2 : 1);
}

// Faster drives read at the full multiple but seek only by its square root, as drives of the time did roughly
void CdRom::UpdateReadSpeed()
{
    int speed = GetReadSpeed();
    m_sector_clocks = k_cdrom_sector_clocks / (u64)speed;
    m_seek_scale = 1.0 / sqrt((double)speed);
}

void CdRom::AbortTransfer()
{
    if (m_state.transfer == CDROM_TRANSFER_DMA)
        m_dma->SetRequest(k_cdrom_dma_channel, false);

    m_state.transfer = CDROM_TRANSFER_NONE;
    m_state.read_done_sirq = false;
}

// A missing disc is reported as a successful status saying not ready
// A pending media change is reported once
bool CdRom::PushErrorStatus()
{
    if (!m_cdrom_media->IsReady())
    {
        PushStatus(0x00, 0x09);
        return true;
    }

    if (m_state.disc_changed)
    {
        m_state.disc_changed = false;
        PushStatus(0x21, 0x08);
        return true;
    }

    return false;
}

// Commands and parameters the drive can't take answer 01h with the state, measured on a Marty
void CdRom::PushRefusal()
{
    PushStatus(0x01, GetStatusSecondByte());
}

// Packets never wrap because they are four bytes and the queue size is a multiple of four
void CdRom::PushStatus(u8 status0, u8 status1, u8 status2, u8 status3)
{
    if (m_state.status_count + 4 > CDROM_STATUS_QUEUE_SIZE)
    {
        Debug("CDROM: status queue full, dropping %02X %02X", status0, status1);
        return;
    }

    u16 tail = (m_state.status_head + m_state.status_count) & (CDROM_STATUS_QUEUE_SIZE - 1);
    m_state.status[tail + 0] = status0;
    m_state.status[tail + 1] = status1;
    m_state.status[tail + 2] = status2;
    m_state.status[tail + 3] = status3;
    m_state.status_count += 4;

    if (unlikely(IsValidPointer(m_trace_logger) && m_trace_logger->IsEventEnabled(TRACE_CDROM, TRACE_CDROM_STATUS)))
        TraceEvent(TRACE_CDROM_STATUS, 0);
}

// A packet the CPU already started keeps its remaining bytes
void CdRom::ClearStatus()
{
    m_state.status_count = MIN(m_state.status_count, (u16)((4 - (m_state.status_head & 0x03)) & 0x03));
}

// Unread whole packets with that first byte leave the queue
void CdRom::DropStatus(u8 code)
{
    u16 mask = CDROM_STATUS_QUEUE_SIZE - 1;
    u16 kept = MIN(m_state.status_count, (u16)((4 - (m_state.status_head & 0x03)) & 0x03));
    u16 read = (m_state.status_head + kept) & mask;
    u16 write = read;

    for (u16 i = kept; (i + 4) <= m_state.status_count; i += 4)
    {
        if (m_state.status[read] != code)
        {
            if (write != read)
                memcpy(&m_state.status[write], &m_state.status[read], 4);

            write = (write + 4) & mask;
            kept += 4;
        }

        read = (read + 4) & mask;
    }

    m_state.status_count = kept;
}

u8 CdRom::GetStatusSecondByte()
{
    if (!m_cdrom_media->IsReady())
        return 0x09;

    if (m_cdrom_audio->IsPaused())
        return 0x01;

    if (m_cdrom_audio->IsPlaying())
        return 0x03;

    return m_state.drive_state;
}

// Absolute frames of the BCD start in P0-P2 and the BCD end in P3-P5
bool CdRom::GetRange(u32& start, u32& end) const
{
    const u8* params = m_state.active_params;

    for (int i = 0; i < 6; i++)
    {
        if (!IsValidBcd(params[i]))
            return false;
    }

    GT_CdRomMSF start_msf = { bcd_to_dec(params[0]), bcd_to_dec(params[1]), bcd_to_dec(params[2]) };
    GT_CdRomMSF end_msf = { bcd_to_dec(params[3]), bcd_to_dec(params[4]), bcd_to_dec(params[5]) };

    if ((start_msf.seconds >= 60) || (start_msf.frames >= 75) || (end_msf.seconds >= 60) || (end_msf.frames >= 75))
        return false;

    start = MsfToLba(&start_msf);
    end = MsfToLba(&end_msf);
    return true;
}

// SIRQ only latches with a packet to read
// Once eligible for the IRQ line it stays so until acknowledged
void CdRom::RaiseSIRQ(bool irq)
{
    if (m_state.status_count == 0)
        return;

    m_state.sirq_irq = (m_state.sirq && m_state.sirq_irq) || irq;
    m_state.sirq = true;
    UpdateIRQ();
}

void CdRom::UpdateIRQ()
{
    bool status_irq = m_state.sirq && m_state.sirq_irq && m_state.enable_sirq;
    bool dma_irq = m_state.dei && m_state.enable_dei;

    if (unlikely((status_irq || dma_irq) && IsValidPointer(m_trace_logger) &&
        m_trace_logger->IsEventEnabled(TRACE_CDROM, TRACE_CDROM_IRQ) &&
        IS_NOT_SET_BIT(m_pic->GetSlave()->GetState()->input_levels, k_cdrom_irq - 8)))
        TraceEvent(TRACE_CDROM_IRQ, (status_irq ? 0x01 : 0x00) | (dma_irq ? 0x02 : 0x00));

    m_pic->SetIRQLine(k_cdrom_irq, status_irq || dma_irq);
}

// Status packets are pushed one at a time, so the last four queued bytes are the packet just pushed
void CdRom::TraceEvent(u8 event, u8 value)
{
    GT_Trace_Entry entry = {};
    entry.type = TRACE_CDROM;
    entry.event = event;
    entry.cdrom.lba = m_state.read_lba;
    entry.cdrom.end_lba = m_state.read_end_lba;
    entry.cdrom.size = (u16)(m_state.sector_end - m_state.sector_position);
    entry.cdrom.command = m_state.active_command;
    entry.cdrom.value = value;
    entry.cdrom.flags = (m_state.enable_sirq ? 0x01 : 0x00) | (m_state.enable_dei ? 0x02 : 0x00) |
        (m_state.sirq ? 0x04 : 0x00) | (m_state.dei ? 0x08 : 0x00) |
        (m_state.transfer == CDROM_TRANSFER_DMA ? 0x10 : 0x00);

    if (event == TRACE_CDROM_COMMAND)
        memcpy(entry.cdrom.bytes, m_state.active_params, CDROM_PARAM_COUNT);
    else if (event == TRACE_CDROM_STATUS)
    {
        u16 tail = (m_state.status_head + m_state.status_count - 4) & (CDROM_STATUS_QUEUE_SIZE - 1);
        memcpy(entry.cdrom.bytes, &m_state.status[tail], 4);
    }

    m_trace_logger->TraceLog(entry);
}

void CdRom::ScheduleEvent(CdRom_Event event, u64 clocks)
{
    m_state.event = event;
    m_state.event_clocks = clocks;
    UpdateNextEvent();
}

void CdRom::UpdateNextEvent()
{
    m_scheduler->Schedule(SCHEDULER_EVENT_CDROM, GetNextClocks());
}

void CdRom::SaveState(std::ostream& stream)
{
    m_state.head_lba = m_cdrom_media->GetCurrentSector();
    StateSerializer serializer(stream);
    Serialize(serializer, GT_SAVESTATE_VERSION);
}

void CdRom::LoadState(std::istream& stream, int version)
{
    StateSerializer serializer(stream);
    Serialize(serializer, version);
    SanitizeState();
    m_cdrom_media->SetCurrentSector(m_state.head_lba);
}

void CdRom::Serialize(StateSerializer& serializer, int version)
{
    G_SERIALIZE(serializer, m_state.command);
    G_SERIALIZE(serializer, m_state.command_received);
    G_SERIALIZE_ARRAY(serializer, m_state.params, CDROM_PARAM_COUNT);
    G_SERIALIZE(serializer, m_state.param_count);
    G_SERIALIZE(serializer, m_state.active_command);
    G_SERIALIZE_ARRAY(serializer, m_state.active_params, CDROM_PARAM_COUNT);
    G_SERIALIZE_ARRAY(serializer, m_state.status, CDROM_STATUS_QUEUE_SIZE);
    G_SERIALIZE(serializer, m_state.status_head);
    G_SERIALIZE(serializer, m_state.status_count);
    G_SERIALIZE(serializer, m_state.sirq);
    G_SERIALIZE(serializer, m_state.sirq_irq);
    G_SERIALIZE(serializer, m_state.dei);
    G_SERIALIZE(serializer, m_state.enable_sirq);
    G_SERIALIZE(serializer, m_state.enable_dei);
    G_SERIALIZE(serializer, m_state.dry);
    G_SERIALIZE(serializer, m_state.disc_changed);
    G_SERIALIZE(serializer, m_state.event);
    G_SERIALIZE(serializer, m_state.event_clocks);
    G_SERIALIZE(serializer, m_state.transfer);
    G_SERIALIZE(serializer, m_state.read_lba);
    G_SERIALIZE(serializer, m_state.read_end_lba);
    G_SERIALIZE(serializer, m_state.head_lba);
    G_SERIALIZE(serializer, m_state.buffer_valid);
    G_SERIALIZE(serializer, m_state.buffer_capacity);
    G_SERIALIZE(serializer, m_state.buffer_lba);
    G_SERIALIZE(serializer, m_state.prefetch_lba);
    G_SERIALIZE(serializer, m_state.prefetch_clocks);
    G_SERIALIZE(serializer, m_state.sector_position);
    G_SERIALIZE(serializer, m_state.sector_end);
    G_SERIALIZE_ARRAY(serializer, m_state.sector, CDROM_SECTOR_SIZE);

    if (version >= 33)
        G_SERIALIZE(serializer, m_state.drive_state);
    else
    {
        bool cdda_stopped = false;
        G_SERIALIZE(serializer, cdda_stopped);
        m_state.drive_state = cdda_stopped ? k_cdrom_state_stopped : 0x00;
    }

    G_SERIALIZE(serializer, m_state.change_padding);

    if (version >= 33)
    {
        G_SERIALIZE(serializer, m_state.done_status);
        G_SERIALIZE(serializer, m_state.done_clocks);
        G_SERIALIZE(serializer, m_state.cdda_start_clocks);
    }
    else
    {
        m_state.done_status = 0x11;
        m_state.done_clocks = (m_state.event == CDROM_EVENT_CDDA_DONE) ? m_state.event_clocks : 0;
        m_state.cdda_start_clocks = 0;
    }

    if (version >= 34)
    {
        G_SERIALIZE(serializer, m_state.execute_clocks);
        G_SERIALIZE(serializer, m_state.cdda_end_clocks);
        G_SERIALIZE(serializer, m_state.cdda_end_remaining);
        G_SERIALIZE(serializer, m_state.idle_clocks);
        G_SERIALIZE(serializer, m_state.drive_command);
        G_SERIALIZE(serializer, m_state.read_done);
        G_SERIALIZE(serializer, m_state.read_done_sirq);
        G_SERIALIZE(serializer, m_state.toc_entry);
    }
    else
    {
        m_state.execute_clocks = 0;
        m_state.cdda_end_clocks = 0;
        m_state.cdda_end_remaining = 0;
        m_state.idle_clocks = 0;
        m_state.drive_command = m_state.active_command;
        m_state.read_done = false;
        m_state.read_done_sirq = false;
        m_state.toc_entry = 0;
    }
}

void CdRom::SanitizeState()
{
    m_state.param_count = MIN(m_state.param_count, CDROM_PARAM_COUNT);
    m_state.status_head &= CDROM_STATUS_QUEUE_SIZE - 1;
    m_state.status_count = MIN(m_state.status_count, CDROM_STATUS_QUEUE_SIZE);

    if (((m_state.status_head + m_state.status_count) & 0x03) != 0)
    {
        m_state.status_head = 0;
        m_state.status_count = 0;
    }

    m_state.sector_end = MIN(m_state.sector_end, CDROM_SECTOR_SIZE);
    m_state.sector_position = MIN(m_state.sector_position, m_state.sector_end);

    if (m_state.event > CDROM_EVENT_TOC_ENTRY)
        m_state.event = CDROM_EVENT_NONE;

    // Older states kept the pending command in the drive's event
    if (m_state.event == CDROM_EVENT_EXECUTE)
    {
        m_state.execute_clocks = MAX(m_state.event_clocks, (u64)1);
        m_state.event = CDROM_EVENT_NONE;
    }

    if ((m_state.done_status != 0x11) && (m_state.done_status != 0x12))
        m_state.done_clocks = 0;

    if (m_state.transfer > CDROM_TRANSFER_CPU)
        m_state.transfer = CDROM_TRANSFER_NONE;

    if (m_state.transfer != CDROM_TRANSFER_NONE)
        m_state.sector_position = (u16)MIN((u32)m_state.sector_position, (u32)CDROM_SECTOR_SIZE - 1);

    if ((m_state.buffer_capacity == 0) || (m_state.buffer_capacity > (k_cdrom_buffer_size / 2048)) ||
        (m_state.prefetch_lba < m_state.buffer_lba) ||
        ((m_state.prefetch_lba - m_state.buffer_lba) > m_state.buffer_capacity))
        m_state.buffer_valid = false;

    UpdateIRQ();
    UpdateNextEvent();
}
