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

#include "serial_queue.h"
#include <new>

static const u64 k_serial_queue_ahead_ns = 30 * SDL_NS_PER_MS;
static const u64 k_serial_queue_margin_ns = 2 * SDL_NS_PER_MS;
static const u64 k_serial_queue_deadline_ns = 500 * SDL_NS_PER_MS;
static const u64 k_serial_queue_poll_ns = 5 * SDL_NS_PER_MS;
static const u64 k_serial_queue_idle_ns = 2 * SDL_NS_PER_MS;
static const u64 k_serial_queue_control_ns = SDL_NS_PER_SECOND;
static const int k_serial_queue_close_ms = 1000;

SerialQueue* SerialQueue::Create(const char* path)
{
    SerialQueue* queue = new (std::nothrow) SerialQueue(path);

    if (!IsValidPointer(queue))
        return NULL;

    if (IsValidPointer(queue->m_mutex) && IsValidPointer(queue->m_condition))
        queue->m_thread = SDL_CreateThread(ThreadEntry, "Serial Port", queue);

    if (!IsValidPointer(queue->m_thread))
    {
        Log("Serial port: unable to start the thread: %s", SDL_GetError());
        delete queue;
        return NULL;
    }

    return queue;
}

SerialQueue::SerialQueue(const char* path)
{
    m_path = path;
    InitPointer(m_thread);
    m_mutex = SDL_CreateMutex();
    m_condition = SDL_CreateCondition();
    m_quit = false;
    m_finished = false;
    m_abandoned = false;
    m_discard = false;
    m_discard_input = false;
    m_generation = 0;
    m_entry_head = 0;
    m_entry_count = 0;
    memset(m_late_pending, 0, sizeof(m_late_pending));
    memset(m_late_revision, 0, sizeof(m_late_revision));
    m_rx_head = 0;
    m_rx_count = 0;
    memset(&m_status, 0, sizeof(m_status));
    m_character_ns = SDL_NS_PER_SECOND / 960;
    m_wire_end = 0;
    m_deadline = 0;
    m_stall = 0;
    m_retry = 0;
    m_next_poll = 0;
    m_control_clock = 0;
    m_control_time = 0;
    m_control_known = false;
}

SerialQueue::~SerialQueue()
{
    if (IsValidPointer(m_condition))
        SDL_DestroyCondition(m_condition);

    if (IsValidPointer(m_mutex))
        SDL_DestroyMutex(m_mutex);
}

void SerialQueue::Release()
{
    SDL_Thread* thread = m_thread;
    u64 limit = SDL_GetTicks() + k_serial_queue_close_ms;

    SDL_LockMutex(m_mutex);
    m_quit = true;
    SDL_BroadcastCondition(m_condition);

    while (!m_finished && (SDL_GetTicks() < limit))
        SDL_WaitConditionTimeout(m_condition, m_mutex, 50);

    bool finished = m_finished;
    m_abandoned = !finished;
    SDL_UnlockMutex(m_mutex);

    if (finished)
    {
        SDL_WaitThread(thread, NULL);
        delete this;
    }
    else
    {
        Log("Serial port: the device didn't close in time");
        SDL_DetachThread(thread);
    }
}

void SerialQueue::Push(const SerialCable::SerialCable_Record& record, u64 time_ns)
{
    Entry entry;
    entry.time = time_ns;
    entry.format = record.format;
    entry.kind = record.kind;
    entry.value = record.value;

    SDL_LockMutex(m_mutex);
    bool late = false;

    for (int i = 0; i < 4; i++)
        late = late || m_late_pending[i];

    if (m_status.state == SERIAL_QUEUE_LOST)
        m_status.output_dropped += record.kind == SERIAL_CABLE_DATA ? 1 : 0;
    else if (record.kind == SERIAL_CABLE_DATA)
    {
        if (late || (m_entry_count >= (SERIAL_QUEUE_RECORDS - SERIAL_QUEUE_RESERVED)))
            m_status.output_dropped++;
        else
            m_entries[(m_entry_head + m_entry_count++) % SERIAL_QUEUE_RECORDS] = entry;
    }
    else if (late || (m_entry_count >= SERIAL_QUEUE_RECORDS))
    {
        m_late[record.kind & 0x03] = entry;
        m_late_pending[record.kind & 0x03] = true;
        m_late_revision[record.kind & 0x03]++;
    }
    else
        m_entries[(m_entry_head + m_entry_count++) % SERIAL_QUEUE_RECORDS] = entry;

    SDL_UnlockMutex(m_mutex);
}

void SerialQueue::Wake()
{
    SDL_LockMutex(m_mutex);
    SDL_SignalCondition(m_condition);
    SDL_UnlockMutex(m_mutex);
}

void SerialQueue::Clear()
{
    SDL_LockMutex(m_mutex);
    m_generation++;
    m_entry_head = 0;
    m_entry_count = 0;
    memset(m_late_pending, 0, sizeof(m_late_pending));
    m_rx_head = 0;
    m_rx_count = 0;
    m_discard = true;
    SDL_SignalCondition(m_condition);
    SDL_UnlockMutex(m_mutex);
}

void SerialQueue::ClearInput()
{
    SDL_LockMutex(m_mutex);
    m_rx_head = 0;
    m_rx_count = 0;
    m_discard_input = true;
    SDL_UnlockMutex(m_mutex);
}

u32 SerialQueue::Receive(u8* data, u32 size, u32* waiting)
{
    SDL_LockMutex(m_mutex);
    u32 count = MIN(size, m_rx_count);

    for (u32 i = 0; i < count; i++)
        data[i] = m_rx[(m_rx_head + i) % SERIAL_QUEUE_RECEIVE_SIZE];

    m_rx_head = (m_rx_head + count) % SERIAL_QUEUE_RECEIVE_SIZE;
    m_rx_count -= count;
    *waiting = m_rx_count;
    SDL_UnlockMutex(m_mutex);
    return count;
}

void SerialQueue::GetStatus(Serial_Queue_Status* status)
{
    SDL_LockMutex(m_mutex);
    *status = m_status;
    status->output_waiting = m_entry_count;
    status->input_waiting = m_rx_count;
    SDL_UnlockMutex(m_mutex);
}

int SDLCALL SerialQueue::ThreadEntry(void* data)
{
    ((SerialQueue*)data)->Run();
    return 0;
}

void SerialQueue::Run()
{
    Serial_Device_Error error = m_device.Open(m_path.c_str());
    u8 inputs = 0;
    bool has_lines = (error == SERIAL_DEVICE_OK) && m_device.HasLines();

    if (has_lines)
        m_device.GetInputs(&inputs);

    SDL_LockMutex(m_mutex);
    m_status.error = error;
    m_status.has_lines = has_lines;
    m_status.inputs = inputs;
    m_status.state = error == SERIAL_DEVICE_OK ? SERIAL_QUEUE_OPEN : SERIAL_QUEUE_FAILED;

    while (!m_quit && (m_status.state == SERIAL_QUEUE_OPEN))
    {
        bool discard = m_discard;
        bool discard_input = m_discard_input;
        m_discard = false;
        m_discard_input = false;
        SDL_UnlockMutex(m_mutex);

        if (discard)
        {
            if (!m_device.Discard(true, true))
                SetLost();

            m_wire_end = 0;
            m_deadline = 0;
            m_stall = 0;
            m_retry = 0;
            m_control_known = false;
        }
        else if (discard_input && !m_device.Discard(true, false))
            SetLost();

        ReadInput();
        PollInputs();
        u64 wait = WriteOutput();

        if ((wait > 0) && (wait < SDL_NS_PER_MS))
            SDL_DelayNS(wait);

        SDL_LockMutex(m_mutex);

        if ((wait >= SDL_NS_PER_MS) && !m_quit && !m_discard && (m_status.state == SERIAL_QUEUE_OPEN))
            SDL_WaitConditionTimeout(m_condition, m_mutex, (Sint32)(MIN(wait, k_serial_queue_idle_ns) / SDL_NS_PER_MS));
    }

    SDL_UnlockMutex(m_mutex);
    m_device.Close();
    SDL_LockMutex(m_mutex);
    m_finished = true;
    bool abandoned = m_abandoned;
    SDL_BroadcastCondition(m_condition);
    SDL_UnlockMutex(m_mutex);

    if (abandoned)
        delete this;
}

void SerialQueue::SetLost()
{
    SDL_LockMutex(m_mutex);
    m_status.state = SERIAL_QUEUE_LOST;
    m_status.error = SERIAL_DEVICE_LOST;
    m_status.inputs = 0;
    SDL_UnlockMutex(m_mutex);
}

void SerialQueue::ReadInput()
{
    u8 data[1024];
    int count = 0;
    int total = 0;

    while ((total < SERIAL_QUEUE_RECEIVE_SIZE) && ((count = m_device.Read(data, sizeof(data))) > 0))
    {
        total += count;
        SDL_LockMutex(m_mutex);

        for (int i = 0; !m_discard && !m_discard_input && (i < count); i++)
        {
            if (m_rx_count < SERIAL_QUEUE_RECEIVE_SIZE)
                m_rx[(m_rx_head + m_rx_count++) % SERIAL_QUEUE_RECEIVE_SIZE] = data[i];
            else
                m_status.input_dropped++;
        }

        m_status.received += count;
        m_status.format_notice = m_status.format_notice || m_status.format_refused;
        SDL_UnlockMutex(m_mutex);
    }

    if (count < 0)
        SetLost();
}

void SerialQueue::PollInputs()
{
    u64 now = SDL_GetTicksNS();
    u8 inputs = 0;

    if (!m_device.HasLines() || (now < m_next_poll))
        return;

    m_next_poll = now + k_serial_queue_poll_ns;

    if (!m_device.GetInputs(&inputs))
        return;

    SDL_LockMutex(m_mutex);
    m_status.inputs = inputs;
    SDL_UnlockMutex(m_mutex);
}

u64 SerialQueue::WriteOutput()
{
    u8 data[SERIAL_QUEUE_CHUNK];
    int size = 0;
    Entry control;
    bool has_control = false;
    bool late = false;
    u32 revision = 0;

    SDL_LockMutex(m_mutex);
    u32 generation = m_generation;

    if ((m_status.state != SERIAL_QUEUE_OPEN) || m_discard || m_discard_input || m_quit)
    {
        SDL_UnlockMutex(m_mutex);
        return 0;
    }

    while ((size < SERIAL_QUEUE_CHUNK) && ((u32)size < m_entry_count))
    {
        const Entry& entry = m_entries[(m_entry_head + size) % SERIAL_QUEUE_RECORDS];

        if (entry.kind != SERIAL_CABLE_DATA)
            break;

        data[size++] = entry.value;
    }

    if ((size == 0) && (m_entry_count > 0))
    {
        control = m_entries[m_entry_head];
        has_control = true;
    }

    for (int i = 0; (i < 4) && (m_entry_count == 0) && !has_control; i++)
    {
        if (m_late_pending[i])
        {
            control = m_late[i];
            revision = m_late_revision[i];
            has_control = true;
            late = true;
        }
    }

    SDL_UnlockMutex(m_mutex);

    if (size > 0)
        return WriteData(data, size, generation);

    return has_control ? WriteControl(control, late, revision, generation) : k_serial_queue_idle_ns;
}

u64 SerialQueue::WriteData(const u8* data, int size, u32 generation)
{
    u64 now = SDL_GetTicksNS();
    u64 ahead = m_wire_end > now ? m_wire_end - now : 0;
    u64 allowed = ahead < k_serial_queue_ahead_ns ? (k_serial_queue_ahead_ns - ahead) / m_character_ns : 0;

    if ((allowed == 0) && (ahead < m_character_ns))
        allowed = 1;

    if (allowed == 0)
        return SDL_NS_PER_MS;

    int written = m_device.Write(data, (int)MIN((u64)size, allowed));

    if (written < 0)
    {
        SetLost();
        return 0;
    }

    if (written == 0)
    {
        if (m_stall == 0)
            m_stall = MAX(m_wire_end, now);
        else if ((now > m_stall) && ((now - m_stall) > k_serial_queue_deadline_ns))
            DropStalled(generation);

        return k_serial_queue_idle_ns;
    }

    m_wire_end = MAX(m_wire_end, now) + (u64)written * m_character_ns;
    m_deadline = 0;
    m_stall = 0;

    SDL_LockMutex(m_mutex);
    m_status.sent += written;
    m_status.format_notice = m_status.format_notice || m_status.format_refused;
    Pop(written, generation);
    SDL_UnlockMutex(m_mutex);
    return 0;
}

void SerialQueue::DropStalled(u32 generation)
{
    m_stall = SDL_GetTicksNS();
    SDL_LockMutex(m_mutex);
    u32 count = 0;
    bool control = false;

    while ((count < m_entry_count) && (m_entries[(m_entry_head + count) % SERIAL_QUEUE_RECORDS].kind == SERIAL_CABLE_DATA))
        count++;

    control = count < m_entry_count;

    for (int i = 0; i < 4; i++)
        control = control || m_late_pending[i];

    if (control && (generation == m_generation))
    {
        m_status.output_dropped += count;
        Pop(count, generation);
        m_stall = 0;
    }

    SDL_UnlockMutex(m_mutex);
}

u64 SerialQueue::WriteControl(const Entry& entry, bool late, u32 revision, u32 generation)
{
    u64 now = SDL_GetTicksNS();

    if (m_control_known && (entry.time > m_control_clock))
    {
        u64 due = m_control_time + MIN(entry.time - m_control_clock, k_serial_queue_control_ns);

        if (now < due)
            return due - now;
    }

    if (m_deadline == 0)
        m_deadline = MAX(m_wire_end, now) + k_serial_queue_deadline_ns;

    u64 idle_time = m_wire_end == 0 ? 0 : m_wire_end + m_character_ns + k_serial_queue_margin_ns;
    int queued = m_device.GetQueued();
    bool idle = (now >= idle_time) && (queued == 0);

    if (queued < 0)
    {
        SetLost();
        return 0;
    }

    if (!idle && (now < m_deadline))
        return SDL_NS_PER_MS;

    Serial_Device_Error error = SERIAL_DEVICE_OK;
    u32 dropped = 0;
    Serial_Device_Error result = SERIAL_DEVICE_OK;

    if (entry.kind == SERIAL_CABLE_FORMAT)
    {
        if (!idle)
        {
            dropped = queued;

            if (!m_device.Discard(false, true))
                error = SERIAL_DEVICE_LOST;
        }

        if (error == SERIAL_DEVICE_OK)
            error = ApplyFormat(entry.format);
    }
    else if (entry.kind == SERIAL_CABLE_LINES)
        result = m_device.SetOutputs(entry.value);
    else
        result = m_device.SetBreak(entry.value != 0);

    if (result == SERIAL_DEVICE_FAILED)
    {
        if (m_retry == 0)
            m_retry = now + k_serial_queue_deadline_ns;

        if (now < m_retry)
            return SDL_NS_PER_MS;

        error = SERIAL_DEVICE_LOST;
    }

    if (error == SERIAL_DEVICE_LOST)
    {
        SetLost();
        return 0;
    }

    m_retry = 0;
    m_wire_end = 0;
    m_control_known = true;

    if (idle || (entry.kind == SERIAL_CABLE_FORMAT))
        m_deadline = 0;

    m_control_clock = entry.time;
    m_control_time = now;

    SDL_LockMutex(m_mutex);
    m_status.output_dropped += dropped;

    if ((result == SERIAL_DEVICE_OK) && (entry.kind == SERIAL_CABLE_LINES))
        m_status.outputs = entry.value;
    else if ((result == SERIAL_DEVICE_OK) && (entry.kind == SERIAL_CABLE_BREAK))
        m_status.break_active = entry.value != 0;

    if (!late)
        Pop(1, generation);
    else if ((generation == m_generation) && (revision == m_late_revision[entry.kind & 0x03]))
        m_late_pending[entry.kind & 0x03] = false;

    SDL_UnlockMutex(m_mutex);
    return 0;
}

Serial_Device_Error SerialQueue::ApplyFormat(const SerialDevice::Format& format)
{
    SerialDevice::Format applied;
    memset(&applied, 0, sizeof(applied));
    Serial_Device_Error error = m_device.Configure(format);

    if (error == SERIAL_DEVICE_LOST)
        return error;

    bool known = m_device.GetFormat(&applied);
    bool refused = error != SERIAL_DEVICE_OK;

    if (!refused && known && m_device.HasLines())
    {
        u32 difference = applied.baud > format.baud ? applied.baud - format.baud : format.baud - applied.baud;
        refused = ((u64)difference * 100 > (u64)format.baud * 3) || (applied.data_bits != format.data_bits) ||
            (applied.parity != format.parity) || (applied.stop_half_bits != format.stop_half_bits);
    }

    const SerialDevice::Format& used = known ? applied : format;
    u32 half_bits = 2 * (1 + used.data_bits + (used.parity != SERIAL_CABLE_PARITY_NONE ? 1 : 0)) + used.stop_half_bits;
    m_character_ns = MAX(((u64)half_bits * SDL_NS_PER_SECOND) / (2 * (u64)used.baud), (u64)1);

    if (!known)
        memset(&applied, 0, sizeof(applied));

    SDL_LockMutex(m_mutex);
    m_status.configured = true;
    m_status.format_refused = refused;
    m_status.wanted = format;
    m_status.applied = applied;
    SDL_UnlockMutex(m_mutex);
    return SERIAL_DEVICE_OK;
}

void SerialQueue::Pop(u32 count, u32 generation)
{
    if (generation != m_generation)
        return;

    m_entry_head = (m_entry_head + count) % SERIAL_QUEUE_RECORDS;
    m_entry_count -= count;
}
