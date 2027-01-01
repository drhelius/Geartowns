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
#include "i8251.h"
#include "../common/state_serializer.h"

I8251::I8251()
{
    m_clock_period = 1;
    m_clock_ticks = 1;
    m_transmit_clock = true;
    m_inputs = k_i8251_input_cts;
    memset(&m_state, 0, sizeof(m_state));
}

I8251::~I8251()
{
}

void I8251::Init(u32 clock_divisor)
{
    m_clock_period = clock_divisor;
    m_clock_ticks = 1;
    m_transmit_clock = true;
    m_state.fifo = false;
    Reset();
}

void I8251::Reset()
{
    bool fifo = m_state.fifo;
    memset(&m_state, 0, sizeof(m_state));
    m_state.fifo = fifo;
}

// The bit clock is given as machine clocks every so many ticks, and no clocks at all stop it
void I8251::SetClock(u32 period, u32 ticks, bool transmit, u64 clocks)
{
    m_clock_period = period;
    m_clock_ticks = ticks;
    m_transmit_clock = transmit && (period > 0);
    LoadShift(clocks);
}

// A character already waiting when CTS goes off still leaves after the current one
void I8251::SetInputs(u8 inputs, u64 clocks)
{
    u8 changed = m_inputs ^ inputs;
    m_inputs = inputs;

    if ((changed & k_i8251_input_cts) == 0)
        return;

    bool clear = (inputs & k_i8251_input_cts) != 0;
    m_state.tx_released = !clear && m_state.shift_full && (m_state.tx_count > 0) ? 1 : 0;
    LoadShift(clocks);
}

void I8251::SetFIFO(bool enabled)
{
    m_state.fifo = enabled;
}

void I8251::ClearTransmitFIFO()
{
    m_state.tx_count = 0;
    m_state.tx_committed = 0;
    m_state.tx_released = 0;
}

void I8251::ClearReceiveFIFO()
{
    m_state.rx_count = 0;
}

// A disabled transmitter reads empty even with a character waiting, which is how the system finds the port
u8 I8251::ReadStatus() const
{
    bool waiting = (m_state.tx_count > 0) && (((m_state.command & k_i8251_command_transmit) != 0) ||
        (m_state.tx_committed > 0));
    u8 status = m_state.errors;

    if ((m_inputs & k_i8251_input_dsr) != 0)
        status |= k_i8251_status_dsr;

    if (!IsTransmitFull())
        status |= k_i8251_status_tx_ready;

    if (IsReceiveReady())
        status |= k_i8251_status_rx_ready;

    if (!waiting && !m_state.shift_full)
        status |= k_i8251_status_tx_empty;

    return status;
}

u8 I8251::ReadData()
{
    u8 value = PeekData();

    if (m_state.rx_count > 0)
    {
        m_state.rx_last = value;
        m_state.rx_head = (m_state.rx_head + 1) % I8251_FIFO_SIZE;
        m_state.rx_count--;
    }

    return value;
}

u8 I8251::PeekData() const
{
    return m_state.rx_count > 0 ? m_state.rx_data[m_state.rx_head] : m_state.rx_last;
}

// Without the FIFO a write replaces the character that waits
void I8251::WriteData(u8 value, u64 clocks)
{
    if (IsTransmitFull())
    {
        if (m_state.fifo)
            return;

        ClearTransmitFIFO();
    }

    m_state.tx_data[(m_state.tx_head + m_state.tx_count) % I8251_FIFO_SIZE] = value;
    m_state.tx_count++;
    LoadShift(clocks);
}

// A mode byte follows a reset, and one or two sync characters a synchronous mode. The rest are commands
void I8251::WriteControl(u8 value, u64 clocks)
{
    switch (m_state.step)
    {
        case I8251_STEP_MODE:
            m_state.mode = value;

            if ((value & 0x03) != 0)
                m_state.step = I8251_STEP_COMMAND;
            else
                m_state.step = (value & 0x80) != 0 ? I8251_STEP_SYNC_2 : I8251_STEP_SYNC_1;

            break;
        case I8251_STEP_SYNC_1:
            m_state.step = I8251_STEP_SYNC_2;
            break;
        case I8251_STEP_SYNC_2:
            m_state.step = I8251_STEP_COMMAND;
            break;
        default:
            if ((value & k_i8251_command_reset) != 0)
            {
                Reset();
                break;
            }

            // What was written before the transmitter goes off still leaves
            if ((value & k_i8251_command_transmit) != 0)
                m_state.tx_committed = 0;
            else if ((m_state.command & k_i8251_command_transmit) != 0)
                m_state.tx_committed = m_state.tx_count;

            if ((value & k_i8251_command_error_reset) != 0)
                m_state.errors = 0;

            m_state.command = value;
            LoadShift(clocks);
            break;
    }
}

// Gives the character that has left the transmitter by the given clock
bool I8251::Shift(u64 clocks, u8& value)
{
    if (!m_state.shift_full || (clocks < m_state.shift_clocks))
        return false;

    value = m_state.shift;
    m_state.shift_full = false;
    LoadShift(m_state.shift_clocks);
    return true;
}

// Without the FIFO a character that nobody read is lost to the new one. A disabled receiver keeps working unseen
bool I8251::Receive(u8 value)
{
    if ((m_state.step != I8251_STEP_COMMAND) || IsSynchronous())
        return false;

    if (IsReceiveFull())
    {
        m_state.errors |= k_i8251_status_overrun;

        if (m_state.fifo)
            return false;

        ClearReceiveFIFO();
    }

    m_state.rx_data[(m_state.rx_head + m_state.rx_count) % I8251_FIFO_SIZE] = value & GetDataMask();
    m_state.rx_count++;
    return true;
}

void I8251::LoadShift(u64 clocks)
{
    if ((m_state.tx_count == 0) || m_state.shift_full || !m_transmit_clock)
        return;

    if (((m_state.command & k_i8251_command_transmit) == 0) && (m_state.tx_committed == 0))
        return;

    if (((m_inputs & k_i8251_input_cts) == 0) && (m_state.tx_released == 0))
        return;

    m_state.shift = m_state.tx_data[m_state.tx_head] & GetDataMask();
    m_state.shift_full = true;
    m_state.shift_clocks = clocks + GetCharacterClocks();
    m_state.tx_head = (m_state.tx_head + 1) % I8251_FIFO_SIZE;
    m_state.tx_count--;

    if (m_state.tx_committed > 0)
        m_state.tx_committed--;

    if (m_state.tx_released > 0)
        m_state.tx_released--;
}

u8 I8251::GetDataMask() const
{
    return (u8)(0xFF >> (3 - ((m_state.mode >> 2) & 0x03)));
}

u32 I8251::GetClockFactor() const
{
    static const u32 k_factors[4] = { 1, 1, 16, 64 };
    return k_factors[m_state.mode & 0x03];
}

// Start, data, parity and stop bits, counted in halves for the one and a half stop bits
u64 I8251::GetCharacterClocks() const
{
    static const u32 k_stop_bits[4] = { 2, 2, 3, 4 };

    u32 bits = 5 + ((m_state.mode >> 2) & 0x03) + ((m_state.mode >> 4) & 0x01);
    u32 half_bits = bits * 2;

    if (!IsSynchronous())
        half_bits += 2 + k_stop_bits[m_state.mode >> 6];

    return ((u64)half_bits * GetClockFactor() * m_clock_period) / (2 * m_clock_ticks);
}

void I8251::SaveState(std::ostream& stream)
{
    StateSerializer serializer(stream);
    Serialize(serializer);
}

void I8251::LoadState(std::istream& stream, int version)
{
    StateSerializer serializer(stream);

    if (version >= GT_SAVESTATE_SERIAL_VERSION)
        Serialize(serializer);
    else
        SerializeTransmitter(serializer);

    SanitizeState();
}

void I8251::Serialize(StateSerializer& serializer)
{
    G_SERIALIZE(serializer, m_state.step);
    G_SERIALIZE(serializer, m_state.mode);
    G_SERIALIZE(serializer, m_state.command);
    G_SERIALIZE_ARRAY(serializer, m_state.tx_data, I8251_FIFO_SIZE);
    G_SERIALIZE(serializer, m_state.tx_head);
    G_SERIALIZE(serializer, m_state.tx_count);
    G_SERIALIZE(serializer, m_state.tx_committed);
    G_SERIALIZE(serializer, m_state.tx_released);
    G_SERIALIZE(serializer, m_state.shift);
    G_SERIALIZE(serializer, m_state.shift_full);
    G_SERIALIZE(serializer, m_state.shift_clocks);
    G_SERIALIZE_ARRAY(serializer, m_state.rx_data, I8251_FIFO_SIZE);
    G_SERIALIZE(serializer, m_state.rx_head);
    G_SERIALIZE(serializer, m_state.rx_count);
    G_SERIALIZE(serializer, m_state.rx_last);
    G_SERIALIZE(serializer, m_state.errors);
    G_SERIALIZE(serializer, m_state.fifo);
}

// Older states only held a transmitter
void I8251::SerializeTransmitter(StateSerializer& serializer)
{
    bool holding_full = false;
    memset(&m_state, 0, sizeof(m_state));
    G_SERIALIZE(serializer, m_state.step);
    G_SERIALIZE(serializer, m_state.mode);
    G_SERIALIZE(serializer, m_state.command);
    G_SERIALIZE(serializer, m_state.tx_data[0]);
    G_SERIALIZE(serializer, holding_full);
    G_SERIALIZE(serializer, m_state.shift);
    G_SERIALIZE(serializer, m_state.shift_full);
    G_SERIALIZE(serializer, m_state.shift_clocks);
    m_state.tx_count = holding_full ? 1 : 0;
}

void I8251::SanitizeState()
{
    if (m_state.step > I8251_STEP_COMMAND)
        m_state.step = I8251_STEP_MODE;

    u8 size = I8251_FIFO_SIZE;
    m_state.tx_head %= I8251_FIFO_SIZE;
    m_state.tx_count = MIN(m_state.tx_count, size);
    m_state.tx_committed = MIN(m_state.tx_committed, m_state.tx_count);
    m_state.tx_released = MIN(m_state.tx_released, m_state.tx_count);
    m_state.rx_head %= I8251_FIFO_SIZE;
    m_state.rx_count = MIN(m_state.rx_count, size);
    m_state.errors &= k_i8251_status_parity | k_i8251_status_overrun | k_i8251_status_framing;
}
