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
#ifndef I8251_H
#define I8251_H

#include <iostream>
#include "../common/common.h"

#define I8251_FIFO_SIZE 8

class StateSerializer;

class I8251
{
public:
    enum I8251_Step
    {
        I8251_STEP_MODE = 0,
        I8251_STEP_SYNC_1,
        I8251_STEP_SYNC_2,
        I8251_STEP_COMMAND
    };

    struct I8251_State
    {
        u8 step;
        u8 mode;
        u8 command;
        u8 tx_data[I8251_FIFO_SIZE];
        u8 tx_head;
        u8 tx_count;
        u8 tx_committed;
        u8 tx_released;
        u8 shift;
        bool shift_full;
        u64 shift_clocks;
        u8 rx_data[I8251_FIFO_SIZE];
        u8 rx_head;
        u8 rx_count;
        u8 rx_last;
        u8 errors;
        bool fifo;
    };

public:
    I8251();
    ~I8251();
    void Init(u32 clock_divisor);
    void Reset();
    void SetClock(u32 period, u32 ticks, bool transmit, u64 clocks);
    void SetInputs(u8 inputs, u64 clocks);
    void SetFIFO(bool enabled);
    void ClearTransmitFIFO();
    void ClearReceiveFIFO();
    u8 ReadStatus() const;
    u8 ReadData();
    u8 PeekData() const;
    void WriteData(u8 value, u64 clocks);
    void WriteControl(u8 value, u64 clocks);
    bool Shift(u64 clocks, u8& value);
    bool Receive(u8 value);
    bool IsTransmitReady() const;
    bool IsReceiveReady() const;
    bool IsTransmitFull() const;
    bool IsReceiveFull() const;
    bool IsSynchronous() const;
    u32 GetClockFactor() const;
    u64 GetCharacterClocks() const;
    u64 GetEventClocks() const;
    I8251_State* GetState();
    const I8251_State* GetState() const;
    void SaveState(std::ostream& stream);
    void LoadState(std::istream& stream, int version = GT_SAVESTATE_VERSION);

private:
    void LoadShift(u64 clocks);
    u8 GetDataMask() const;
    void Serialize(StateSerializer& serializer);
    void SerializeTransmitter(StateSerializer& serializer);
    void SanitizeState();

private:
    I8251_State m_state;
    u32 m_clock_period;
    u32 m_clock_ticks;
    bool m_transmit_clock;
    u8 m_inputs;
};

static const u8 k_i8251_command_transmit = 0x01;
static const u8 k_i8251_command_dtr = 0x02;
static const u8 k_i8251_command_receive = 0x04;
static const u8 k_i8251_command_break = 0x08;
static const u8 k_i8251_command_error_reset = 0x10;
static const u8 k_i8251_command_rts = 0x20;
static const u8 k_i8251_command_reset = 0x40;
static const u8 k_i8251_status_tx_ready = 0x01;
static const u8 k_i8251_status_rx_ready = 0x02;
static const u8 k_i8251_status_tx_empty = 0x04;
static const u8 k_i8251_status_parity = 0x08;
static const u8 k_i8251_status_overrun = 0x10;
static const u8 k_i8251_status_framing = 0x20;
static const u8 k_i8251_status_dsr = 0x80;
static const u8 k_i8251_input_cts = 0x01;
static const u8 k_i8251_input_dsr = 0x02;

#include "i8251_inline.h"

#endif /* I8251_H */
