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
#ifndef SERIAL_PORT_H
#define SERIAL_PORT_H

#include <iostream>
#include "../common/common.h"
#include "i8251.h"
#include "serial_cable.h"

class PIC;
class PIT;
class Scheduler;
class StateSerializer;
class TraceLogger;

// The RS-232C port: an 8251 clocked by timer channel 4, with FIFOs on the later models
class SerialPort
{
public:
    struct SerialPort_State
    {
        u8 control;
        u8 lines;
        bool irq;
    };

public:
    SerialPort();
    ~SerialPort();
    void Init(PIC* pic, PIT* pit, Scheduler* scheduler);
    void SetTraceLogger(TraceLogger* trace_logger);
    void SetFeatures(u32 features);
    void AttachCable(u64 clocks);
    void DetachCable(u64 clocks);
    void SetCableInputs(u8 inputs, u64 clocks);
    void ReceiveCable(const u8* data, u32 size, u32 waiting, u64 clocks);
    void FlushCable(u64 clocks);
    void BeginSpeculation();
    void EndSpeculation(u64 clocks);
    SerialCable* GetCable();
    void Reset();
    bool Decodes(u16 port) const;
    u8 Read(u16 port, u64 clocks);
    u8 Peek(u16 port) const;
    void Write(u16 port, u8 value, u64 clocks);
    void UpdateClock(u64 clocks);
    void HandleEvent(u64 clocks);
    I8251* GetUART();
    u8 GetCauses() const;
    u8 GetInputs() const;
    u8 GetOutputs() const;
    u8 GetFIFOStatus() const;
    bool HasFIFO() const;
    bool IsFormatSupported() const;
    SerialCable::SerialCable_Format GetFormat() const;
    SerialPort_State* GetState();
    void SaveState(std::ostream& stream);
    void LoadState(std::istream& stream);
    void LoadOlderState(bool fifo);

private:
    void Synchronize(u64 clocks);
    u64 GetNextClocks() const;
    u64 GetReceiveClocks() const;
    void HandleUART(u64 clocks);
    void HandleCable();
    void StartCharacter(bool idle, u64 clocks);
    void FlushFormat(bool idle, u64 clocks);
    void FlushLines(u64 clocks);
    void LimitRestored();
    void ApplyClock(u64 clocks);
    void UpdateInputs(u64 clocks);
    void UpdateLines();
    void UpdateIRQ();
    void UpdateEvent();
    void RestoreState();
    NO_INLINE void WriteTraced(u16 port, u8 value, u64 clocks);
    void ApplyWrite(u16 port, u8 value, u64 clocks);
    NO_INLINE void TraceEvent(u8 event, u16 port, u8 value);
    void Serialize(StateSerializer& serializer);

private:
    SerialPort_State m_state;
    I8251 m_uart;
    SerialCable m_cable;
    PIC* m_pic;
    PIT* m_pit;
    Scheduler* m_scheduler;
    TraceLogger* m_trace_logger;
    u32 m_features;
};

static const int k_serial_port_irq = 2;
static const u32 k_serial_port_clock = 1228800;
static const u32 k_serial_port_default_baud = 9600;
static const u8 k_serial_port_enable_tx = 0x01;
static const u8 k_serial_port_enable_rx = 0x02;
static const u8 k_serial_port_enable_sync = 0x04;
static const u8 k_serial_port_enable_cts = 0x08;
static const u8 k_serial_port_enable_ci = 0x10;
static const u8 k_serial_port_force_dtr = 0x20;
static const u8 k_serial_port_external_rx = 0x40;
static const u8 k_serial_port_external_tx = 0x80;
static const u8 k_serial_port_cause_uart = 0x01;
static const u8 k_serial_port_cause_cts = 0x02;
static const u8 k_serial_port_cause_ci = 0x04;
static const u8 k_serial_port_input_ci = 0x01;
static const u8 k_serial_port_input_cts = 0x02;
static const u8 k_serial_port_input_cd = 0x04;
static const u8 k_serial_port_input_dsr = 0x08;
static const u8 k_serial_port_unused_inputs = 0xF0;
static const u8 k_serial_port_unused_causes = 0xF8;
static const u8 k_serial_port_fifo_mode = 0x80;
static const u8 k_serial_port_no_fifo = 0x80;
static const u8 k_serial_port_clear_tx = 0x10;
static const u8 k_serial_port_clear_rx = 0x02;
static const u8 k_serial_port_rx_empty = 0x04;
static const u8 k_serial_port_rx_full = 0x08;
static const u8 k_serial_port_tx_empty = 0x20;
static const u8 k_serial_port_tx_full = 0x40;
static const u8 k_serial_port_tx_complete = 0x80;

#endif /* SERIAL_PORT_H */
