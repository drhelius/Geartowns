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

#include "serial_device.h"
#include <windows.h>
#include <algorithm>
#include <new>
#include <stdlib.h>
#include <string.h>

#define SERIAL_DEVICE_WRITE_SIZE 256

struct Serial_Device_Native
{
    HANDLE handle;
    OVERLAPPED read;
    OVERLAPPED write;
    u8 data[SERIAL_DEVICE_WRITE_SIZE];
    DWORD writing;
    u8 outputs;
};

static const BYTE k_parities[5] = { NOPARITY, ODDPARITY, EVENPARITY, MARKPARITY, SPACEPARITY };

static const char* skip_prefix(const char* path)
{
    return strncmp(path, "\\\\.\\", 4) == 0 ? path + 4 : path;
}

static bool compare_names(const SerialDeviceInfo& a, const SerialDeviceInfo& b)
{
    int first = _strnicmp(a.name.c_str(), "COM", 3) == 0 ? atoi(a.name.c_str() + 3) : 0;
    int second = _strnicmp(b.name.c_str(), "COM", 3) == 0 ? atoi(b.name.c_str() + 3) : 0;
    return first != second ? first < second : a.name < b.name;
}

static Serial_Device_Error get_error(DWORD error)
{
    switch (error)
    {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            return SERIAL_DEVICE_MISSING;
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION:
            return SERIAL_DEVICE_BUSY;
        case ERROR_INVALID_PARAMETER:
        case ERROR_INVALID_FUNCTION:
        case ERROR_NOT_SUPPORTED:
            return SERIAL_DEVICE_UNSUPPORTED;
        case ERROR_INVALID_HANDLE:
        case ERROR_BAD_COMMAND:
        case ERROR_GEN_FAILURE:
        case ERROR_DEVICE_NOT_CONNECTED:
        case ERROR_DEVICE_REMOVED:
        case ERROR_OPERATION_ABORTED:
            return SERIAL_DEVICE_LOST;
        default:
            return SERIAL_DEVICE_FAILED;
    }
}

static Serial_Device_Error get_control_error(BOOL result)
{
    if (result)
        return SERIAL_DEVICE_OK;

    return get_error(GetLastError()) == SERIAL_DEVICE_UNSUPPORTED ? SERIAL_DEVICE_UNSUPPORTED : SERIAL_DEVICE_FAILED;
}

static bool finish_write(Serial_Device_Native* native, bool wait)
{
    DWORD count = 0;

    if (native->writing == 0)
        return true;

    if (!GetOverlappedResult(native->handle, &native->write, &count, wait ? TRUE : FALSE))
    {
        if (GetLastError() == ERROR_IO_INCOMPLETE)
            return true;

        bool aborted = GetLastError() == ERROR_OPERATION_ABORTED;
        native->writing = 0;
        return aborted && wait;
    }

    bool complete = count == native->writing;
    native->writing = 0;
    return complete || wait;
}

static void destroy_native(Serial_Device_Native* native)
{
    if (native->handle != INVALID_HANDLE_VALUE)
        CloseHandle(native->handle);

    if (IsValidPointer(native->read.hEvent))
        CloseHandle(native->read.hEvent);

    if (IsValidPointer(native->write.hEvent))
        CloseHandle(native->write.hEvent);

    delete native;
}

SerialDevice::SerialDevice()
{
    m_fd = -1;
    InitPointer(m_native);
    m_open = false;
    m_lines = false;
}

SerialDevice::~SerialDevice()
{
    Close();
}

void SerialDevice::ListDevices(std::vector<SerialDeviceInfo>& devices)
{
    devices.clear();
    HKEY key;

    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &key) != ERROR_SUCCESS)
        return;

    for (DWORD i = 0; ; i++)
    {
        char name[256];
        char value[256] = { };
        DWORD name_size = sizeof(name);
        DWORD value_size = sizeof(value) - 1;
        DWORD type = 0;
        LONG result = RegEnumValueA(key, i, name, &name_size, NULL, &type, (BYTE*)value, &value_size);

        if (result == ERROR_MORE_DATA)
            continue;

        if (result != ERROR_SUCCESS)
            break;

        if ((type != REG_SZ) || (value[0] == 0))
            continue;

        SerialDeviceInfo info;
        info.path = value;
        info.name = value;
        devices.push_back(info);
    }

    RegCloseKey(key);
    std::sort(devices.begin(), devices.end(), compare_names);
}

bool SerialDevice::IsSameDevice(const char* a, const char* b)
{
    return _stricmp(skip_prefix(a), skip_prefix(b)) == 0;
}

Serial_Device_Error SerialDevice::Open(const char* path)
{
    Close();
    Serial_Device_Native* native = new (std::nothrow) Serial_Device_Native;

    if (!IsValidPointer(native))
        return SERIAL_DEVICE_FAILED;

    memset(native, 0, sizeof(*native));
    std::string name = std::string("\\\\.\\") + skip_prefix(path);
    native->handle = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED, NULL);

    if (native->handle == INVALID_HANDLE_VALUE)
    {
        Serial_Device_Error error = get_error(GetLastError());
        destroy_native(native);
        return error;
    }

    native->read.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    native->write.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    DCB settings;
    memset(&settings, 0, sizeof(settings));
    settings.DCBlength = sizeof(settings);

    if (!IsValidPointer(native->read.hEvent) || !IsValidPointer(native->write.hEvent))
    {
        destroy_native(native);
        return SERIAL_DEVICE_FAILED;
    }

    if ((GetFileType(native->handle) != FILE_TYPE_CHAR) || !GetCommState(native->handle, &settings))
    {
        destroy_native(native);
        return SERIAL_DEVICE_NOT_SERIAL;
    }

    COMMTIMEOUTS timeouts;
    memset(&timeouts, 0, sizeof(timeouts));
    timeouts.ReadIntervalTimeout = MAXDWORD;

    if (!SetCommTimeouts(native->handle, &timeouts))
    {
        destroy_native(native);
        return SERIAL_DEVICE_FAILED;
    }

    SetupComm(native->handle, 4096, 4096);
    PurgeComm(native->handle, PURGE_RXABORT | PURGE_RXCLEAR | PURGE_TXABORT | PURGE_TXCLEAR);
    DWORD lines = 0;
    m_native = native;
    m_open = true;
    m_lines = GetCommModemStatus(native->handle, &lines) != FALSE;
    return SERIAL_DEVICE_OK;
}

void SerialDevice::Close()
{
    if (!m_open)
        return;

    Serial_Device_Native* native = (Serial_Device_Native*)m_native;
    PurgeComm(native->handle, PURGE_RXABORT | PURGE_RXCLEAR | PURGE_TXABORT | PURGE_TXCLEAR);
    CancelIoEx(native->handle, NULL);
    finish_write(native, true);
    EscapeCommFunction(native->handle, CLRDTR);
    EscapeCommFunction(native->handle, CLRRTS);
    destroy_native(native);
    m_native = NULL;
    m_open = false;
    m_lines = false;
}

bool SerialDevice::IsOpen() const
{
    return m_open;
}

bool SerialDevice::HasLines() const
{
    return m_lines;
}

Serial_Device_Error SerialDevice::Configure(const Format& format)
{
    Serial_Device_Native* native = (Serial_Device_Native*)m_native;
    DCB settings;
    memset(&settings, 0, sizeof(settings));
    settings.DCBlength = sizeof(settings);

    if (!GetCommState(native->handle, &settings))
        return get_error(GetLastError());

    settings.BaudRate = format.baud;
    settings.ByteSize = format.data_bits;
    settings.Parity = k_parities[MIN((int)format.parity, 4)];
    settings.StopBits = format.stop_half_bits <= 2 ? ONESTOPBIT : (format.stop_half_bits == 3 ? ONE5STOPBITS : TWOSTOPBITS);
    settings.fBinary = TRUE;
    settings.fParity = FALSE;
    settings.fOutxCtsFlow = FALSE;
    settings.fOutxDsrFlow = FALSE;
    settings.fDsrSensitivity = FALSE;
    settings.fTXContinueOnXoff = TRUE;
    settings.fOutX = FALSE;
    settings.fInX = FALSE;
    settings.fErrorChar = FALSE;
    settings.fNull = FALSE;
    settings.fAbortOnError = FALSE;
    settings.fDtrControl = (native->outputs & k_serial_cable_dtr) != 0 ? DTR_CONTROL_ENABLE : DTR_CONTROL_DISABLE;
    settings.fRtsControl = (native->outputs & k_serial_cable_rts) != 0 ? RTS_CONTROL_ENABLE : RTS_CONTROL_DISABLE;

    if (!SetCommState(native->handle, &settings))
    {
        Serial_Device_Error error = get_error(GetLastError());
        return error == SERIAL_DEVICE_LOST ? error : SERIAL_DEVICE_UNSUPPORTED;
    }

    return SERIAL_DEVICE_OK;
}

bool SerialDevice::GetFormat(Format* format)
{
    Serial_Device_Native* native = (Serial_Device_Native*)m_native;
    DCB settings;
    memset(&settings, 0, sizeof(settings));
    settings.DCBlength = sizeof(settings);

    if (!GetCommState(native->handle, &settings))
        return false;

    format->baud = settings.BaudRate;
    format->data_bits = settings.ByteSize;
    format->stop_half_bits = settings.StopBits == ONESTOPBIT ? 2 : (settings.StopBits == ONE5STOPBITS ? 3 : 4);
    format->parity = SERIAL_CABLE_PARITY_NONE;

    for (int i = 0; i < 5; i++)
    {
        if (settings.Parity == k_parities[i])
            format->parity = i;
    }

    return format->baud != 0;
}

int SerialDevice::Read(u8* data, int size)
{
    Serial_Device_Native* native = (Serial_Device_Native*)m_native;
    DWORD errors = 0;
    DWORD count = 0;
    COMSTAT status;

    if (!finish_write(native, false) || !ClearCommError(native->handle, &errors, &status))
        return -1;

    if (status.cbInQue == 0)
        return 0;

    ResetEvent(native->read.hEvent);

    if (!ReadFile(native->handle, data, (DWORD)size, NULL, &native->read) && (GetLastError() != ERROR_IO_PENDING))
        return -1;

    return GetOverlappedResult(native->handle, &native->read, &count, TRUE) ? (int)count : -1;
}

int SerialDevice::Write(const u8* data, int size)
{
    Serial_Device_Native* native = (Serial_Device_Native*)m_native;

    if (!finish_write(native, false))
        return -1;

    if (native->writing != 0)
        return 0;

    DWORD count = (DWORD)MIN(size, SERIAL_DEVICE_WRITE_SIZE);
    memcpy(native->data, data, count);
    ResetEvent(native->write.hEvent);

    if (!WriteFile(native->handle, native->data, count, NULL, &native->write) && (GetLastError() != ERROR_IO_PENDING))
        return -1;

    native->writing = count;
    return (int)count;
}

int SerialDevice::GetQueued()
{
    Serial_Device_Native* native = (Serial_Device_Native*)m_native;
    DWORD errors = 0;
    COMSTAT status;

    if (!finish_write(native, false) || !ClearCommError(native->handle, &errors, &status))
        return -1;

    return (int)MAX(status.cbOutQue, native->writing);
}

bool SerialDevice::Discard(bool input, bool output)
{
    Serial_Device_Native* native = (Serial_Device_Native*)m_native;
    DWORD flags = (output ? PURGE_TXABORT | PURGE_TXCLEAR : 0) | (input ? PURGE_RXABORT | PURGE_RXCLEAR : 0);

    if (!PurgeComm(native->handle, flags))
        return false;

    return output ? finish_write(native, true) : true;
}

bool SerialDevice::GetInputs(u8* inputs)
{
    Serial_Device_Native* native = (Serial_Device_Native*)m_native;
    DWORD lines = 0;

    if (!m_lines || !GetCommModemStatus(native->handle, &lines))
        return false;

    *inputs = ((lines & MS_CTS_ON) != 0 ? k_serial_cable_cts : 0) | ((lines & MS_DSR_ON) != 0 ? k_serial_cable_dsr : 0) |
        ((lines & MS_RING_ON) != 0 ? k_serial_cable_ri : 0) | ((lines & MS_RLSD_ON) != 0 ? k_serial_cable_dcd : 0);
    return true;
}

Serial_Device_Error SerialDevice::SetOutputs(u8 outputs)
{
    Serial_Device_Native* native = (Serial_Device_Native*)m_native;
    native->outputs = outputs;
    bool dtr = (outputs & k_serial_cable_dtr) != 0;
    bool rts = (outputs & k_serial_cable_rts) != 0;
    Serial_Device_Error error = get_control_error(EscapeCommFunction(native->handle, dtr ? SETDTR : CLRDTR));

    if (error == SERIAL_DEVICE_OK)
        error = get_control_error(EscapeCommFunction(native->handle, rts ? SETRTS : CLRRTS));

    return error;
}

Serial_Device_Error SerialDevice::SetBreak(bool active)
{
    Serial_Device_Native* native = (Serial_Device_Native*)m_native;
    return get_control_error(active ? SetCommBreak(native->handle) : ClearCommBreak(native->handle));
}
