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

#define EMU_SERIAL_IMPORT
#include "emu_serial.h"
#include <SDL3/SDL.h>
#include "config.h"
#include "emu.h"
#include "gui_notifications.h"
#include "rewind.h"
#include "serial_queue.h"
#include "system/scheduler.h"
#include "system/serial_port.h"

static const u64 k_emu_serial_busy_ms = 2000;
static const u8 k_emu_serial_ready = k_serial_cable_cts | k_serial_cable_dsr | k_serial_cable_dcd;

static SerialQueue* serial_queue = NULL;
static std::string serial_command_line;
static std::string serial_device;
static bool serial_automatic = false;
static bool serial_wanted = false;
static bool serial_restart = false;
static bool serial_opened = false;
static u64 serial_traffic = 0;
static bool serial_format_notified = false;
static bool serial_dropped_notified = false;
static Serial_Device_Error serial_error = SERIAL_DEVICE_OK;
static bool serial_busy = false;
static bool serial_rewinding = false;

static void update_port(void);
static void update_queue(bool rewind);
static void start(void);
static void stop(void);
static void fail(Serial_Device_Error error, bool lost);
static void check_automatic(void);
static void check_status(const Serial_Queue_Status& status);
static bool has_unsupported_clock(void);
static const char* get_error_text(Serial_Device_Error error);
static std::string get_short_name(const char* device);
static void format_to_text(const SerialDevice::Format& format, char* text, int size);

void emu_serial_init(void)
{
    serial_queue = NULL;
    serial_wanted = !serial_command_line.empty();
    serial_automatic = !serial_wanted && emu_host_audio_enabled && !config_serial.device.empty();
    serial_restart = false;
    serial_opened = false;
    serial_traffic = 0;
    serial_format_notified = false;
    serial_dropped_notified = false;
    serial_error = SERIAL_DEVICE_OK;
}

void emu_serial_destroy(void)
{
    stop();
}

void emu_serial_update(void)
{
    u64 now = SDL_GetTicks();
    bool rewinding = rewind_is_active();
    bool rewind = rewinding && !serial_rewinding;
    serial_rewinding = rewinding;
    serial_busy = false;
    update_port();
    update_queue(rewind);
    Serial_Queue_Status status;

    if (!emu_serial_is_attached() || !emu_serial_get_status(&status))
        return;

    serial_busy = status.break_active || (status.output_waiting > 0) ||
        ((serial_traffic != 0) && ((now - serial_traffic) < k_emu_serial_busy_ms));
}

void emu_serial_begin_frame(void)
{
    if (!emu_serial_is_attached())
        return;

    GeartownsCore* core = emu_get_core();
    SerialPort* port = core->GetSerialPort();
    u64 clocks = core->GetScheduler()->GetClocks();

    update_queue(false);
    Serial_Queue_Status status;
    serial_queue->GetStatus(&status);
    bool ready = !status.has_lines || (config_serial.lines == config_SerialLines_Ready);
    u8 inputs = ready ? k_emu_serial_ready : status.inputs;

    if (inputs != port->GetCable()->GetInputs())
        serial_traffic = SDL_GetTicks();

    port->SetCableInputs(inputs, clocks);

    u8 data[SERIAL_CABLE_RECEIVE_SIZE];
    u32 waiting = 0;
    u32 size = serial_queue->Receive(data, port->GetCable()->GetReceiveRoom(), &waiting);
    port->ReceiveCable(data, size, waiting, clocks);

    if (size > 0)
        serial_traffic = SDL_GetTicks();
}

void emu_serial_end_frame(void)
{
    if (!emu_serial_is_attached())
        return;

    GeartownsCore* core = emu_get_core();
    SerialPort* port = core->GetSerialPort();
    port->FlushCable(core->GetScheduler()->GetClocks());

    SerialCable::SerialCable_Record record;
    bool any = false;

    while (port->GetCable()->TakeRecord(&record))
    {
        u64 time = (record.clocks / GT_MACHINE_CLOCK_RATE) * SDL_NS_PER_SECOND +
            ((record.clocks % GT_MACHINE_CLOCK_RATE) * SDL_NS_PER_SECOND) / GT_MACHINE_CLOCK_RATE;
        serial_queue->Push(record, time);
        any = true;
    }

    if (any)
    {
        serial_traffic = SDL_GetTicks();
        serial_queue->Wake();
    }
}

void emu_serial_set_command_line(const char* device)
{
    serial_command_line = device;
}

void emu_serial_set_device(const char* device)
{
    config_serial.device = device;
    serial_command_line.clear();
    serial_automatic = false;
    serial_restart = true;
    serial_wanted = device[0] != 0;
    serial_error = SERIAL_DEVICE_OK;
}

void emu_serial_connect(void)
{
    serial_automatic = false;
    serial_restart = true;
    serial_wanted = emu_serial_get_device()[0] != 0;
    serial_error = SERIAL_DEVICE_OK;
}

void emu_serial_disconnect(void)
{
    serial_automatic = false;
    serial_restart = true;
    serial_wanted = false;
    serial_error = SERIAL_DEVICE_OK;
}

const char* emu_serial_get_device(void)
{
    return serial_command_line.empty() ? config_serial.device.c_str() : serial_command_line.c_str();
}

bool emu_serial_is_waiting(void)
{
    return serial_wanted || serial_automatic;
}

bool emu_serial_is_attached(void)
{
    return IsValidPointer(serial_queue) && serial_opened;
}

bool emu_serial_is_active(void)
{
    return emu_serial_is_attached();
}

bool emu_serial_is_busy(void)
{
    return serial_busy;
}

bool emu_serial_get_status(Serial_Queue_Status* status)
{
    if (!IsValidPointer(serial_queue))
        return false;

    serial_queue->GetStatus(status);
    return true;
}

void emu_serial_get_status_text(char* text, int size)
{
    Serial_Queue_Status status;

    if (emu_serial_get_status(&status))
    {
        if (status.state == SERIAL_QUEUE_OPEN)
        {
            char wanted[32] = "";
            char applied[32] = "";

            if (status.configured)
            {
                format_to_text(status.wanted, wanted, sizeof(wanted));
                format_to_text(status.applied, applied, sizeof(applied));
            }

            if (has_unsupported_clock())
                snprintf(text, size, "Connected, external clock not supported");
            else if (status.format_refused && (status.applied.baud == 0))
                snprintf(text, size, "Connected, %s not supported", wanted);
            else if (status.format_refused)
                snprintf(text, size, "Connected, %s not supported, using %s", wanted, applied);
            else
                snprintf(text, size, "Connected%s%s", wanted[0] != 0 ? ", " : "", wanted);
        }
        else
            snprintf(text, size, "Connecting");
    }
    else if (serial_error != SERIAL_DEVICE_OK)
        snprintf(text, size, "%s", get_error_text(serial_error));
    else if (emu_serial_is_waiting())
        snprintf(text, size, "Connects when the machine starts");
    else
        snprintf(text, size, "Not connected");
}

static void update_port(void)
{
    if (serial_restart)
    {
        serial_restart = false;
        stop();
    }

    if (emu_is_empty())
    {
        stop();
        return;
    }

    if (serial_automatic)
        check_automatic();

    if (!IsValidPointer(serial_queue))
    {
        if (serial_wanted)
            start();

        return;
    }

    Serial_Queue_Status status;
    serial_queue->GetStatus(&status);

    if (status.state == SERIAL_QUEUE_FAILED)
        fail(status.error, false);
    else if (status.state == SERIAL_QUEUE_LOST)
        fail(status.error, true);
    else if (status.state == SERIAL_QUEUE_OPEN)
        check_status(status);
}

static void update_queue(bool rewind)
{
    if (!emu_serial_is_attached())
        return;

    SerialCable* cable = emu_get_core()->GetSerialPort()->GetCable();

    if (cable->TakeRestart())
        serial_queue->Clear();
    else if (rewind)
    {
        serial_queue->Clear();
        cable->Resend();
    }
    else if (cable->TakeReset())
        serial_queue->ClearInput();
}

static void start(void)
{
    serial_device = emu_serial_get_device();
    serial_queue = SerialQueue::Create(serial_device.c_str());

    if (!IsValidPointer(serial_queue))
        fail(SERIAL_DEVICE_FAILED, false);
}

static void stop(void)
{
    if (!IsValidPointer(serial_queue))
        return;

    if (serial_opened)
    {
        GeartownsCore* core = emu_get_core();
        core->GetSerialPort()->DetachCable(core->GetScheduler()->GetClocks());
        Log("Serial port: disconnected from %s", serial_device.c_str());
    }

    serial_queue->Release();
    serial_queue = NULL;
    serial_opened = false;
    serial_traffic = 0;
}

static void fail(Serial_Device_Error error, bool lost)
{
    char message[256];
    std::string name = get_short_name(serial_device.c_str());
    stop();
    serial_wanted = false;
    serial_error = error;
    snprintf(message, sizeof(message), lost ? "Serial port lost %s" : "Serial port can't open %s", name.c_str());
    Log("%s: %s", message, get_error_text(error));
    gui_notify(gui_NotificationWarning, ICON_MD_CABLE, message, get_error_text(error), "serial");
}

static void check_automatic(void)
{
    serial_automatic = false;

    if (emu_mcp_is_running())
        return;

    std::vector<SerialDeviceInfo> devices;
    SerialDevice::ListDevices(devices);

    for (size_t i = 0; i < devices.size(); i++)
    {
        if (devices[i].path == config_serial.device)
        {
            serial_wanted = true;
            return;
        }
    }

    char message[256];
    snprintf(message, sizeof(message), "Serial port isn't connected to %s",
        get_short_name(config_serial.device.c_str()).c_str());
    gui_notify(gui_NotificationInfo, ICON_MD_CABLE, message, "Choose Connect in Machine > Serial Port when it's ready.",
        "serial");
}

static void check_status(const Serial_Queue_Status& status)
{
    GeartownsCore* core = emu_get_core();
    char message[256];

    if (!serial_opened)
    {
        serial_opened = true;
        serial_format_notified = false;
        serial_dropped_notified = false;
        core->GetSerialPort()->AttachCable(core->GetScheduler()->GetClocks());
        snprintf(message, sizeof(message), "Serial port connected to %s", get_short_name(serial_device.c_str()).c_str());
        Log("%s", message);
        gui_notify(gui_NotificationSuccess, ICON_MD_CABLE, message, NULL, "serial");
    }

    if (status.format_notice && status.format_refused && !serial_format_notified)
    {
        char format[32];
        format_to_text(status.wanted, format, sizeof(format));
        serial_format_notified = true;
        snprintf(message, sizeof(message), "%s can't use %s", get_short_name(serial_device.c_str()).c_str(), format);
        gui_notify(gui_NotificationWarning, ICON_MD_CABLE, message, "The program will send and receive wrong data.",
            "serial");
    }

    u64 output_dropped = status.output_dropped + core->GetSerialPort()->GetCable()->GetDropped();

    if (((output_dropped + status.input_dropped) > 0) && !serial_dropped_notified)
    {
        serial_dropped_notified = true;
        gui_notify(gui_NotificationWarning, ICON_MD_CABLE, "Serial port lost data", output_dropped > 0 ?
            "The device isn't taking it fast enough." : "The program isn't reading it fast enough.", "serial");
    }
}

static bool has_unsupported_clock(void)
{
    return (emu_get_core()->GetSerialPort()->GetState()->control &
        (k_serial_port_external_tx | k_serial_port_external_rx)) != 0;
}

static const char* get_error_text(Serial_Device_Error error)
{
    switch (error)
    {
        case SERIAL_DEVICE_MISSING:
            return "The device isn't there";
        case SERIAL_DEVICE_BUSY:
            return "The device is in use";
        case SERIAL_DEVICE_DENIED:
#if defined(__linux__)
            return "No permission to use the device. Add your user to its group, usually dialout";
#else
            return "No permission to use the device";
#endif
        case SERIAL_DEVICE_NOT_SERIAL:
            return "It isn't a serial device";
        case SERIAL_DEVICE_LOST:
            return "The device was disconnected";
        default:
            return "The device can't be opened";
    }
}

static std::string get_short_name(const char* device)
{
    static const char* const k_prefixes[] = { "/dev/cu.", "/dev/serial/by-id/", "/dev/", "\\\\.\\" };

    for (size_t i = 0; i < sizeof(k_prefixes) / sizeof(k_prefixes[0]); i++)
    {
        size_t length = strlen(k_prefixes[i]);

        if (strncmp(device, k_prefixes[i], length) == 0)
            return device + length;
    }

    return device;
}

static void format_to_text(const SerialDevice::Format& format, char* text, int size)
{
    static const char k_parities[5] = { 'N', 'O', 'E', 'M', 'S' };
    snprintf(text, size, "%u %d%c%s", format.baud, format.data_bits, k_parities[MIN((int)format.parity, 4)],
        format.stop_half_bits == 2 ? "1" : (format.stop_half_bits == 3 ? "1.5" : "2"));
}
