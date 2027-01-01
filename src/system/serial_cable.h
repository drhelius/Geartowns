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

#ifndef SERIAL_CABLE_H
#define SERIAL_CABLE_H

#include "../common/common.h"

#define SERIAL_CABLE_RECEIVE_SIZE 1024
#define SERIAL_CABLE_RECORDS 4096

enum SerialCable_Record_Kind
{
    SERIAL_CABLE_DATA = 0,
    SERIAL_CABLE_FORMAT,
    SERIAL_CABLE_LINES,
    SERIAL_CABLE_BREAK
};

enum SerialCable_Parity
{
    SERIAL_CABLE_PARITY_NONE = 0,
    SERIAL_CABLE_PARITY_ODD,
    SERIAL_CABLE_PARITY_EVEN,
    SERIAL_CABLE_PARITY_MARK,
    SERIAL_CABLE_PARITY_SPACE
};

class SerialCable
{
public:
    struct SerialCable_Format
    {
        u32 baud;
        u8 data_bits;
        u8 parity;
        u8 stop_half_bits;
    };

    struct SerialCable_Record
    {
        u64 clocks;
        SerialCable_Format format;
        u8 kind;
        u8 value;
    };

    struct SerialCable_State
    {
        u32 rx_head;
        u32 rx_count;
        u64 rx_next;
        bool rx_hurry;
        u32 restored;
        SerialCable_Format active_format;
        SerialCable_Format sent_format;
        u8 sent_lines;
        bool sent_break;
        u8 unsent;
    };

public:
    SerialCable();
    void Attach();
    void Detach();
    bool IsAttached() const;
    void Reset();
    void Restart(u32 restored);
    void Resend();
    bool TakeRestart();
    bool TakeReset();
    void BeginSpeculation();
    void EndSpeculation();
    bool RestoreCheckpoint();
    bool IsSpeculative() const;
    void SetInputs(u8 inputs);
    u8 GetInputs() const;
    u32 GetReceiveRoom() const;
    void Receive(const u8* data, u32 size, u64 clocks);
    void SetBacklog(u32 waiting, u64 character_clocks, u64 second_clocks);
    u64 GetNextEventClocks() const;
    u8 TakeReceived(u64 character_clocks, bool transmitting);
    void LimitRestored(u32 count);
    void StartCharacter(const SerialCable_Format& format);
    void EndCharacter(u8 value, bool sent, u64 clocks);
    void SetFormat(const SerialCable_Format& format, u64 clocks);
    void SetLines(u8 lines, u64 clocks);
    void SetBreak(bool active, u64 clocks);
    bool TakeRecord(SerialCable_Record* record);
    u32 GetDropped() const;

private:
    bool IsSameFormat(const SerialCable_Format& a, const SerialCable_Format& b) const;
    bool AddRecord(u8 kind, u8 value, u64 clocks);

private:
    SerialCable_State m_state;
    SerialCable_State m_checkpoint;
    u8 m_rx[SERIAL_CABLE_RECEIVE_SIZE];
    SerialCable_Record m_records[SERIAL_CABLE_RECORDS];
    u32 m_record_head;
    u32 m_record_count;
    u32 m_dropped;
    u8 m_inputs;
    bool m_attached;
    bool m_speculative;
    bool m_restart;
    bool m_reset;
};

static const u8 k_serial_cable_dtr = 0x01;
static const u8 k_serial_cable_rts = 0x02;
static const u8 k_serial_cable_cts = 0x10;
static const u8 k_serial_cable_dsr = 0x20;
static const u8 k_serial_cable_ri = 0x40;
static const u8 k_serial_cable_dcd = 0x80;

#endif /* SERIAL_CABLE_H */
