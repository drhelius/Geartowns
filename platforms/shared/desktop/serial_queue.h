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

#ifndef SERIAL_QUEUE_H
#define SERIAL_QUEUE_H

#include <string>
#include <SDL3/SDL.h>
#include "geartowns.h"
#include "serial_device.h"

#define SERIAL_QUEUE_RECORDS 0x10000
#define SERIAL_QUEUE_RESERVED 0x1000
#define SERIAL_QUEUE_RECEIVE_SIZE 0x10000
#define SERIAL_QUEUE_CHUNK 64

enum Serial_Queue_State
{
    SERIAL_QUEUE_OPENING = 0,
    SERIAL_QUEUE_OPEN,
    SERIAL_QUEUE_FAILED,
    SERIAL_QUEUE_LOST
};

struct Serial_Queue_Status
{
    Serial_Queue_State state;
    Serial_Device_Error error;
    bool has_lines;
    bool configured;
    bool format_refused;
    bool format_notice;
    SerialDevice::Format wanted;
    SerialDevice::Format applied;
    u8 inputs;
    u8 outputs;
    bool break_active;
    u32 output_waiting;
    u32 input_waiting;
    u64 sent;
    u64 received;
    u64 output_dropped;
    u64 input_dropped;
};

class SerialQueue
{
public:
    static SerialQueue* Create(const char* path);
    void Release();
    void Push(const SerialCable::SerialCable_Record& record, u64 time_ns);
    void Wake();
    void Clear();
    void ClearInput();
    u32 Receive(u8* data, u32 size, u32* waiting);
    void GetStatus(Serial_Queue_Status* status);

private:
    struct Entry
    {
        u64 time;
        SerialDevice::Format format;
        u8 kind;
        u8 value;
    };

private:
    SerialQueue(const char* path);
    ~SerialQueue();
    static int SDLCALL ThreadEntry(void* data);
    void Run();
    void SetLost();
    void DropStalled(u32 generation);
    void ReadInput();
    void PollInputs();
    u64 WriteOutput();
    u64 WriteData(const u8* data, int size, u32 generation);
    u64 WriteControl(const Entry& entry, bool late, u32 revision, u32 generation);
    Serial_Device_Error ApplyFormat(const SerialDevice::Format& format);
    void Pop(u32 count, u32 generation);

private:
    std::string m_path;
    SDL_Thread* m_thread;
    SDL_Mutex* m_mutex;
    SDL_Condition* m_condition;
    bool m_quit;
    bool m_finished;
    bool m_abandoned;
    bool m_discard;
    bool m_discard_input;
    u32 m_generation;
    Entry m_entries[SERIAL_QUEUE_RECORDS];
    u32 m_entry_head;
    u32 m_entry_count;
    Entry m_late[4];
    bool m_late_pending[4];
    u32 m_late_revision[4];
    u8 m_rx[SERIAL_QUEUE_RECEIVE_SIZE];
    u32 m_rx_head;
    u32 m_rx_count;
    Serial_Queue_Status m_status;
    SerialDevice m_device;
    u64 m_character_ns;
    u64 m_wire_end;
    u64 m_deadline;
    u64 m_stall;
    u64 m_retry;
    u64 m_next_poll;
    u64 m_control_clock;
    u64 m_control_time;
    bool m_control_known;
};

#endif /* SERIAL_QUEUE_H */
