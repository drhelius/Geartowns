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

#include "serial_cable.h"

static const u8 k_unsent_format = 0x01;
static const u8 k_unsent_lines = 0x02;
static const u8 k_unsent_break = 0x04;
static const u8 k_unsent_all = 0x07;

SerialCable::SerialCable()
{
    memset(&m_state, 0, sizeof(m_state));
    memset(&m_checkpoint, 0, sizeof(m_checkpoint));
    memset(m_rx, 0, sizeof(m_rx));
    memset(m_records, 0, sizeof(m_records));
    m_record_head = 0;
    m_record_count = 0;
    m_dropped = 0;
    m_inputs = 0;
    m_attached = false;
    m_speculative = false;
    m_restart = false;
    m_reset = false;
}

void SerialCable::Attach()
{
    m_attached = true;
    m_inputs = 0;
    m_dropped = 0;
    m_speculative = false;
    Restart(0);
    m_restart = false;
    m_reset = false;
}

void SerialCable::Detach()
{
    m_attached = false;
    m_inputs = 0;
    m_speculative = false;
    Restart(0);
    m_restart = false;
}

bool SerialCable::IsAttached() const
{
    return m_attached;
}

void SerialCable::Reset()
{
    m_state.rx_count = 0;
    m_state.rx_next = 0;
    m_state.rx_hurry = false;
    m_state.restored = 0;
    m_reset = m_attached;
}

void SerialCable::Restart(u32 restored)
{
    memset(&m_state, 0, sizeof(m_state));
    m_state.restored = restored;
    m_state.unsent = k_unsent_all;
    m_record_head = 0;
    m_record_count = 0;
    m_restart = true;
}

void SerialCable::Resend()
{
    m_state.unsent = k_unsent_all;
}

bool SerialCable::TakeReset()
{
    bool reset = m_reset;
    m_reset = false;
    return reset;
}

bool SerialCable::TakeRestart()
{
    bool restart = m_restart;
    m_restart = false;
    return restart;
}

void SerialCable::BeginSpeculation()
{
    m_checkpoint = m_state;
    m_speculative = true;
}

void SerialCable::EndSpeculation()
{
    m_speculative = false;
    Resend();
}

bool SerialCable::RestoreCheckpoint()
{
    if (!m_speculative)
        return false;

    m_state = m_checkpoint;
    m_speculative = false;
    return true;
}

bool SerialCable::IsSpeculative() const
{
    return m_speculative;
}

void SerialCable::SetInputs(u8 inputs)
{
    m_inputs = inputs;
}

u8 SerialCable::GetInputs() const
{
    return m_inputs;
}

u32 SerialCable::GetReceiveRoom() const
{
    return SERIAL_CABLE_RECEIVE_SIZE - m_state.rx_count;
}

void SerialCable::Receive(const u8* data, u32 size, u64 clocks)
{
    size = MIN(size, GetReceiveRoom());

    if (size == 0)
        return;

    if (m_state.rx_count == 0)
        m_state.rx_next = MAX(m_state.rx_next, clocks);

    for (u32 i = 0; i < size; i++)
        m_rx[(m_state.rx_head + m_state.rx_count + i) % SERIAL_CABLE_RECEIVE_SIZE] = data[i];

    m_state.rx_count += size;
}

void SerialCable::SetBacklog(u32 waiting, u64 character_clocks, u64 second_clocks)
{
    u64 backlog = (u64)(m_state.rx_count + waiting) * character_clocks;

    if (backlog > (second_clocks / 15))
        m_state.rx_hurry = true;
    else if (backlog < (second_clocks / 30))
        m_state.rx_hurry = false;
}

u64 SerialCable::GetNextEventClocks() const
{
    return m_state.rx_count > 0 ? m_state.rx_next : GT_NO_EVENT;
}

u8 SerialCable::TakeReceived(u64 character_clocks, bool transmitting)
{
    u8 value = m_rx[m_state.rx_head];

    if (m_state.rx_hurry && !transmitting)
        character_clocks -= character_clocks / 50;

    m_state.rx_head = (m_state.rx_head + 1) % SERIAL_CABLE_RECEIVE_SIZE;
    m_state.rx_count--;
    m_state.rx_next += MAX(character_clocks, (u64)1);
    return value;
}

void SerialCable::LimitRestored(u32 count)
{
    m_state.restored = MIN(m_state.restored, count);
}

void SerialCable::StartCharacter(const SerialCable_Format& format)
{
    m_state.active_format = format;
}

void SerialCable::EndCharacter(u8 value, bool sent, u64 clocks)
{
    if (m_state.restored > 0)
    {
        m_state.restored--;
        return;
    }

    if (!sent || m_state.sent_break)
        return;

    SetFormat(m_state.active_format, clocks);

    if (!AddRecord(SERIAL_CABLE_DATA, value, clocks))
        m_dropped++;
}

void SerialCable::SetFormat(const SerialCable_Format& format, u64 clocks)
{
    if (((m_state.unsent & k_unsent_format) == 0) && IsSameFormat(format, m_state.sent_format))
        return;

    m_state.sent_format = format;
    m_state.unsent |= k_unsent_format;

    if (AddRecord(SERIAL_CABLE_FORMAT, 0, clocks))
        m_state.unsent &= ~k_unsent_format;
}

void SerialCable::SetLines(u8 lines, u64 clocks)
{
    lines &= k_serial_cable_dtr | k_serial_cable_rts;

    if (((m_state.unsent & k_unsent_lines) == 0) && (lines == m_state.sent_lines))
        return;

    m_state.sent_lines = lines;
    m_state.unsent |= k_unsent_lines;

    if (AddRecord(SERIAL_CABLE_LINES, lines, clocks))
        m_state.unsent &= ~k_unsent_lines;
}

void SerialCable::SetBreak(bool active, u64 clocks)
{
    if (((m_state.unsent & k_unsent_break) == 0) && (active == m_state.sent_break))
        return;

    m_state.sent_break = active;
    m_state.unsent |= k_unsent_break;

    if (AddRecord(SERIAL_CABLE_BREAK, active ? 1 : 0, clocks))
        m_state.unsent &= ~k_unsent_break;
}

bool SerialCable::TakeRecord(SerialCable_Record* record)
{
    if (m_record_count == 0)
        return false;

    *record = m_records[m_record_head];
    m_record_head = (m_record_head + 1) % SERIAL_CABLE_RECORDS;
    m_record_count--;
    return true;
}

u32 SerialCable::GetDropped() const
{
    return m_dropped;
}

bool SerialCable::IsSameFormat(const SerialCable_Format& a, const SerialCable_Format& b) const
{
    return (a.baud == b.baud) && (a.data_bits == b.data_bits) && (a.parity == b.parity) &&
        (a.stop_half_bits == b.stop_half_bits);
}

bool SerialCable::AddRecord(u8 kind, u8 value, u64 clocks)
{
    if (m_speculative)
        return true;

    if (m_record_count >= SERIAL_CABLE_RECORDS)
        return false;

    SerialCable_Record* record = &m_records[(m_record_head + m_record_count) % SERIAL_CABLE_RECORDS];
    record->clocks = clocks;
    record->format = m_state.sent_format;
    record->kind = kind;
    record->value = value;
    m_record_count++;
    return true;
}
