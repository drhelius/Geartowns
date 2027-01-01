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
#include "serial_port.h"
#include "pic.h"
#include "pit.h"
#include "scheduler.h"
#include "../common/state_serializer.h"
#include "../common/trace_logger.h"

SerialPort::SerialPort()
{
    InitPointer(m_pic);
    InitPointer(m_pit);
    InitPointer(m_scheduler);
    m_trace_logger = TraceLogger::GetDisabled();
    m_features = 0;
    memset(&m_state, 0, sizeof(m_state));
}

SerialPort::~SerialPort()
{
}

void SerialPort::Init(PIC* pic, PIT* pit, Scheduler* scheduler)
{
    m_pic = pic;
    m_pit = pit;
    m_scheduler = scheduler;
    m_uart.Init(0);
    Reset();
}

void SerialPort::SetTraceLogger(TraceLogger* trace_logger)
{
    m_trace_logger = TraceLogger::Resolve(trace_logger);
}

void SerialPort::SetFeatures(u32 features)
{
    m_features = features;

    if (!HasFIFO())
        m_uart.SetFIFO(false);
}

void SerialPort::AttachCable(u64 clocks)
{
    m_cable.Attach();
    StartCharacter(true, clocks);
    FlushCable(clocks);
    UpdateInputs(clocks);
}

void SerialPort::DetachCable(u64 clocks)
{
    m_cable.Detach();
    UpdateInputs(clocks);
}

void SerialPort::SetCableInputs(u8 inputs, u64 clocks)
{
    if (!m_cable.IsAttached() || (inputs == m_cable.GetInputs()))
        return;

    m_cable.SetInputs(inputs);
    UpdateInputs(clocks);
}

void SerialPort::ReceiveCable(const u8* data, u32 size, u32 waiting, u64 clocks)
{
    if (!m_cable.IsAttached())
        return;

    m_cable.Receive(data, size, clocks);
    m_cable.SetBacklog(waiting, GetReceiveClocks(), GT_MACHINE_CLOCK_RATE);
    UpdateEvent();
}

void SerialPort::FlushCable(u64 clocks)
{
    if (!m_cable.IsAttached())
        return;

    FlushFormat(!m_uart.GetState()->shift_full, clocks);
    FlushLines(clocks);
}

void SerialPort::FlushFormat(bool idle, u64 clocks)
{
    if (idle && m_cable.IsAttached() && IsFormatSupported())
        m_cable.SetFormat(GetFormat(), clocks);
}

void SerialPort::FlushLines(u64 clocks)
{
    if (!m_cable.IsAttached())
        return;

    m_cable.SetLines(GetOutputs(), clocks);
    m_cable.SetBreak((m_uart.GetState()->command & k_i8251_command_break) != 0, clocks);
}

void SerialPort::BeginSpeculation()
{
    if (m_cable.IsAttached())
        m_cable.BeginSpeculation();
}

void SerialPort::EndSpeculation(u64 clocks)
{
    if (!m_cable.IsSpeculative())
        return;

    m_cable.EndSpeculation();
    FlushFormat(true, clocks);
    FlushCable(clocks);
}

SerialCable* SerialPort::GetCable()
{
    return &m_cable;
}

void SerialPort::Reset()
{
    m_uart.SetFIFO(false);
    m_uart.Reset();
    m_state.control = 0;
    m_state.lines = 0;

    if (m_cable.IsAttached())
        m_cable.Reset();

    ApplyClock(m_scheduler->GetClocks());
    UpdateInputs(m_scheduler->GetClocks());
}

bool SerialPort::Decodes(u16 port) const
{
    return (port < 0x0A0C) || HasFIFO();
}

u8 SerialPort::Read(u16 port, u64 clocks)
{
    Synchronize(clocks);

    if (port != 0x0A00)
        return Peek(port);

    u8 value = m_uart.ReadData();

    if (unlikely(m_trace_logger->IsEventEnabled(TRACE_SERIAL, TRACE_SERIAL_READ)))
        TraceEvent(TRACE_SERIAL_READ, port, value);

    UpdateIRQ();
    return value;
}

u8 SerialPort::Peek(u16 port) const
{
    if (!Decodes(port))
        return 0xFF;

    switch (port)
    {
        case 0x0A00:
            return m_uart.PeekData();
        case 0x0A02:
            return m_uart.ReadStatus();
        case 0x0A04:
            return k_serial_port_unused_inputs | GetInputs();
        case 0x0A06:
            return k_serial_port_unused_causes | GetCauses();
        case 0x0A0C:
            return m_uart.GetState()->fifo ? k_serial_port_fifo_mode : 0x00;
        case 0x0A0D:
            return (u8)~k_serial_port_no_fifo;
        case 0x0A0E:
            return GetFIFOStatus();
        default:
            return 0xFF;
    }
}

void SerialPort::Write(u16 port, u8 value, u64 clocks)
{
    Synchronize(clocks);

    if (unlikely(m_trace_logger->IsEnabled(TRACE_SERIAL)))
        WriteTraced(port, value, clocks);
    else
        ApplyWrite(port, value, clocks);

    UpdateLines();
    UpdateIRQ();
    UpdateEvent();
}

void SerialPort::ApplyWrite(u16 port, u8 value, u64 clocks)
{
    bool idle = !m_uart.GetState()->shift_full;

    if (!Decodes(port))
        return;

    switch (port)
    {
        case 0x0A00:
            if (!m_uart.GetState()->fifo && m_uart.IsTransmitFull())
                m_cable.LimitRestored(idle ? 0 : 1);

            m_uart.WriteData(value, clocks);
            break;
        case 0x0A02:
            m_uart.WriteControl(value, clocks);
            LimitRestored();
            break;
        case 0x0A08:
            m_state.control = value;
            ApplyClock(clocks);
            break;
        case 0x0A0C:
            m_uart.SetFIFO((value & k_serial_port_fifo_mode) != 0);
            LimitRestored();
            break;
        case 0x0A0E:
            if ((value & k_serial_port_clear_tx) != 0)
                m_uart.ClearTransmitFIFO();

            if ((value & k_serial_port_clear_rx) != 0)
                m_uart.ClearReceiveFIFO();

            LimitRestored();
            break;
        default:
            break;
    }

    StartCharacter(idle, clocks);

    if ((port == 0x0A02) || (port == 0x0A08))
    {
        // A device may answer as soon as it sees the lines, so it gets the format first
        if (((GetOutputs() & ~m_state.lines) != 0) || ((m_uart.GetState()->command & k_i8251_command_break) != 0))
            FlushFormat(idle, clocks);

        FlushLines(clocks);
    }
}

void SerialPort::WriteTraced(u16 port, u8 value, u64 clocks)
{
    u8 mode = m_uart.GetState()->mode;
    u8 control = m_state.control;
    bool fifo = m_uart.GetState()->fifo;

    ApplyWrite(port, value, clocks);

    if (m_trace_logger->IsEventEnabled(TRACE_SERIAL, TRACE_SERIAL_WRITE))
        TraceEvent(TRACE_SERIAL_WRITE, port, value);

    bool changed = (mode != m_uart.GetState()->mode) || (control != m_state.control) ||
        (fifo != m_uart.GetState()->fifo);

    if (changed && m_trace_logger->IsEventEnabled(TRACE_SERIAL, TRACE_SERIAL_CONFIG))
        TraceEvent(TRACE_SERIAL_CONFIG, port, value);
}

void SerialPort::UpdateClock(u64 clocks)
{
    Synchronize(clocks);
    u64 character = m_uart.GetCharacterClocks();
    ApplyClock(clocks);

    if ((m_uart.GetCharacterClocks() != 0) && (m_uart.GetCharacterClocks() != character) &&
        unlikely(m_trace_logger->IsEventEnabled(TRACE_SERIAL, TRACE_SERIAL_CONFIG)))
        TraceEvent(TRACE_SERIAL_CONFIG, 0x0052, 0);

    UpdateIRQ();
    UpdateEvent();
}

// Channel 4 gives the bit clock, and the modem connector may replace it
void SerialPort::ApplyClock(u64 clocks)
{
    u32 period = m_pit->GetSerialPeriod() * (u32)k_pit_clock_divisor;
    bool idle = !m_uart.GetState()->shift_full;
    m_uart.SetClock(period, (u32)k_pit_fast_ticks, (m_state.control & k_serial_port_external_tx) == 0, clocks);
    StartCharacter(idle, clocks);
}

void SerialPort::HandleEvent(u64 clocks)
{
    Synchronize(clocks);
}

void SerialPort::Synchronize(u64 clocks)
{
    u64 next = GetNextClocks();

    if (next > clocks)
        return;

    while (next <= clocks)
    {
        if (next == m_uart.GetEventClocks())
            HandleUART(next);
        else
            HandleCable();

        UpdateIRQ();
        next = GetNextClocks();
    }

    UpdateEvent();
}

u64 SerialPort::GetNextClocks() const
{
    return MIN(m_uart.GetEventClocks(), m_cable.GetNextEventClocks());
}

// What arrives without a clock to sample it is lost at the pace of a slow line
u64 SerialPort::GetReceiveClocks() const
{
    if ((m_pit->GetSerialPeriod() == 0) || ((m_state.control & k_serial_port_external_rx) != 0))
        return GT_MACHINE_CLOCK_RATE / 960;

    return m_uart.GetCharacterClocks();
}

void SerialPort::HandleUART(u64 clocks)
{
    u8 value = 0;

    if (!m_uart.Shift(clocks, value))
        return;

    if (m_cable.IsAttached())
    {
        m_cable.EndCharacter(value, !m_uart.IsSynchronous(), clocks);
        StartCharacter(true, clocks);
    }

    if (unlikely(m_trace_logger->IsEventEnabled(TRACE_SERIAL, TRACE_SERIAL_TRANSMIT)))
        TraceEvent(TRACE_SERIAL_TRANSMIT, 0x0A00, value);
}

void SerialPort::HandleCable()
{
    bool heard = (m_pit->GetSerialPeriod() != 0) && ((m_state.control & k_serial_port_external_rx) == 0);
    u8 value = m_cable.TakeReceived(GetReceiveClocks(), m_uart.GetState()->shift_full);

    if (heard)
        m_uart.Receive(value);

    if (unlikely(m_trace_logger->IsEventEnabled(TRACE_SERIAL, TRACE_SERIAL_RECEIVE)))
        TraceEvent(TRACE_SERIAL_RECEIVE, 0x0A00, value);
}

void SerialPort::StartCharacter(bool idle, u64 clocks)
{
    if (!idle || !m_uart.GetState()->shift_full || !m_cable.IsAttached())
        return;

    SerialCable::SerialCable_Format format = GetFormat();

    if (format.baud == 0)
        format.baud = k_serial_port_default_baud;

    m_cable.StartCharacter(format);
    FlushFormat(true, clocks);
}

void SerialPort::LimitRestored()
{
    const I8251::I8251_State* state = m_uart.GetState();
    m_cable.LimitRestored(state->tx_count + (state->shift_full ? 1 : 0));
}

void SerialPort::UpdateInputs(u64 clocks)
{
    u8 inputs = GetInputs();
    bool idle = !m_uart.GetState()->shift_full;
    m_uart.SetInputs(((inputs & k_serial_port_input_cts) != 0 ? k_i8251_input_cts : 0) |
        ((inputs & k_serial_port_input_dsr) != 0 ? k_i8251_input_dsr : 0), clocks);
    StartCharacter(idle, clocks);
    UpdateIRQ();
    UpdateEvent();
}

void SerialPort::UpdateLines()
{
    u8 lines = GetOutputs();

    if (lines == m_state.lines)
        return;

    m_state.lines = lines;

    if (unlikely(m_trace_logger->IsEventEnabled(TRACE_SERIAL, TRACE_SERIAL_MODEM)))
        TraceEvent(TRACE_SERIAL_MODEM, 0x0A02, lines);
}

void SerialPort::UpdateIRQ()
{
    bool irq = GetCauses() != 0;

    if (irq == m_state.irq)
        return;

    m_state.irq = irq;
    m_pic->SetIRQLine(k_serial_port_irq, irq);

    if (unlikely(m_trace_logger->IsEventEnabled(TRACE_SERIAL, TRACE_SERIAL_IRQ)))
        TraceEvent(TRACE_SERIAL_IRQ, 0x0A06, irq ? 1 : 0);
}

void SerialPort::UpdateEvent()
{
    m_scheduler->Schedule(SCHEDULER_EVENT_SERIAL, GetNextClocks());
}

I8251* SerialPort::GetUART()
{
    return &m_uart;
}

u8 SerialPort::GetCauses() const
{
    u8 inputs = GetInputs();
    u8 causes = 0;

    if ((((m_state.control & k_serial_port_enable_tx) != 0) && m_uart.IsTransmitReady()) ||
        (((m_state.control & k_serial_port_enable_rx) != 0) && m_uart.IsReceiveReady()))
        causes |= k_serial_port_cause_uart;

    if (((m_state.control & k_serial_port_enable_cts) != 0) && ((inputs & k_serial_port_input_cts) != 0))
        causes |= k_serial_port_cause_cts;

    if (((m_state.control & k_serial_port_enable_ci) != 0) && ((inputs & k_serial_port_input_ci) != 0))
        causes |= k_serial_port_cause_ci;

    return causes;
}

// With nothing connected CTS and DSR read on, so programs can still send
u8 SerialPort::GetInputs() const
{
    if (!m_cable.IsAttached())
        return k_serial_port_input_cts | k_serial_port_input_dsr;

    u8 cable = m_cable.GetInputs();
    u8 inputs = 0;

    if ((cable & k_serial_cable_cts) != 0)
        inputs |= k_serial_port_input_cts;

    if ((cable & k_serial_cable_dsr) != 0)
        inputs |= k_serial_port_input_dsr;

    if ((cable & k_serial_cable_dcd) != 0)
        inputs |= k_serial_port_input_cd;

    if ((cable & k_serial_cable_ri) != 0)
        inputs |= k_serial_port_input_ci;

    return inputs;
}

u8 SerialPort::GetOutputs() const
{
    u8 command = m_uart.GetState()->command;
    u8 outputs = 0;

    if (((command & k_i8251_command_dtr) != 0) || ((m_state.control & k_serial_port_force_dtr) != 0))
        outputs |= k_serial_cable_dtr;

    if ((command & k_i8251_command_rts) != 0)
        outputs |= k_serial_cable_rts;

    return outputs;
}

u8 SerialPort::GetFIFOStatus() const
{
    const I8251::I8251_State* state = m_uart.GetState();
    u8 status = 0;

    if (state->tx_count == 0)
        status |= k_serial_port_tx_empty | (state->shift_full ? 0 : k_serial_port_tx_complete);

    if (state->rx_count == 0)
        status |= k_serial_port_rx_empty;

    if (m_uart.IsTransmitFull())
        status |= k_serial_port_tx_full;

    if (m_uart.IsReceiveFull())
        status |= k_serial_port_rx_full;

    return status;
}

bool SerialPort::HasFIFO() const
{
    return (m_features & GT_MACHINE_FEATURE_SERIAL_FIFO) != 0;
}

bool SerialPort::IsFormatSupported() const
{
    return (m_uart.GetState()->step == I8251::I8251_STEP_COMMAND) && (GetFormat().baud != 0);
}

// An external clock, a stopped one and the synchronous modes have no speed to give
SerialCable::SerialCable_Format SerialPort::GetFormat() const
{
    static const u8 k_stop_half_bits[4] = { 2, 2, 3, 4 };
    u8 mode = m_uart.GetState()->mode;
    u32 divisor = m_pit->GetSerialPeriod() * m_uart.GetClockFactor();
    SerialCable::SerialCable_Format format;
    format.baud = divisor > 0 ? (k_serial_port_clock + (divisor / 2)) / divisor : 0;
    format.data_bits = 5 + ((mode >> 2) & 0x03);
    format.stop_half_bits = k_stop_half_bits[mode >> 6];

    if (m_uart.IsSynchronous() || ((m_state.control & k_serial_port_external_tx) != 0))
        format.baud = 0;

    if ((mode & 0x10) == 0)
        format.parity = SERIAL_CABLE_PARITY_NONE;
    else
        format.parity = (mode & 0x20) != 0 ? SERIAL_CABLE_PARITY_EVEN : SERIAL_CABLE_PARITY_ODD;

    return format;
}

SerialPort::SerialPort_State* SerialPort::GetState()
{
    return &m_state;
}

void SerialPort::TraceEvent(u8 event, u16 port, u8 value)
{
    const I8251::I8251_State* state = m_uart.GetState();
    GT_Trace_Entry* entry = m_trace_logger->Begin(TRACE_SERIAL, event);
    entry->serial.baud = GetFormat().baud;
    entry->serial.port = port;
    entry->serial.value = value;
    entry->serial.mode = state->mode;
    entry->serial.command = state->command;
    entry->serial.status = m_uart.ReadStatus();
    entry->serial.control = m_state.control;
    entry->serial.causes = GetCauses();
    entry->serial.inputs = GetInputs();
    entry->serial.outputs = GetOutputs();
    entry->serial.fifo = state->fifo ? 1 : 0;
}

void SerialPort::SaveState(std::ostream& stream)
{
    StateSerializer serializer(stream);
    Serialize(serializer);
    m_uart.SaveState(stream);
}

void SerialPort::LoadState(std::istream& stream)
{
    StateSerializer serializer(stream);
    Serialize(serializer);
    m_uart.LoadState(stream);
    RestoreState();
}

void SerialPort::LoadOlderState(bool fifo)
{
    memset(&m_state, 0, sizeof(m_state));
    m_uart.Init(0);
    m_uart.SetFIFO(fifo);
    RestoreState();
}

void SerialPort::RestoreState()
{
    u64 clocks = m_scheduler->GetClocks();

    if (!HasFIFO())
        m_uart.SetFIFO(false);

    m_pic->SetIRQLine(k_serial_port_irq, m_state.irq);
    ApplyClock(clocks);

    if (!m_cable.RestoreCheckpoint() && m_cable.IsAttached())
    {
        const I8251::I8251_State* state = m_uart.GetState();
        m_cable.Restart(state->tx_count + (state->shift_full ? 1 : 0));
        StartCharacter(true, clocks);
        FlushCable(clocks);
    }

    UpdateInputs(clocks);
}

void SerialPort::Serialize(StateSerializer& serializer)
{
    G_SERIALIZE(serializer, m_state.control);
    G_SERIALIZE(serializer, m_state.lines);
    G_SERIALIZE(serializer, m_state.irq);
}
