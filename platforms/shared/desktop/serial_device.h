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

#ifndef SERIAL_DEVICE_H
#define SERIAL_DEVICE_H

#include <string>
#include <vector>
#include "geartowns.h"
#include "system/serial_cable.h"

enum Serial_Device_Error
{
    SERIAL_DEVICE_OK = 0,
    SERIAL_DEVICE_MISSING,
    SERIAL_DEVICE_BUSY,
    SERIAL_DEVICE_DENIED,
    SERIAL_DEVICE_NOT_SERIAL,
    SERIAL_DEVICE_UNSUPPORTED,
    SERIAL_DEVICE_LOST,
    SERIAL_DEVICE_FAILED
};

struct SerialDeviceInfo
{
    std::string path;
    std::string name;
};

class SerialDevice
{
public:
    typedef SerialCable::SerialCable_Format Format;

public:
    SerialDevice();
    ~SerialDevice();
    static void ListDevices(std::vector<SerialDeviceInfo>& devices);
    static bool IsSameDevice(const char* a, const char* b);
    Serial_Device_Error Open(const char* path);
    void Close();
    bool IsOpen() const;
    bool HasLines() const;
    Serial_Device_Error Configure(const Format& format);
    bool GetFormat(Format* format);
    int Read(u8* data, int size);
    int Write(const u8* data, int size);
    int GetQueued();
    bool Discard(bool input, bool output);
    bool GetInputs(u8* inputs);
    Serial_Device_Error SetOutputs(u8 outputs);
    Serial_Device_Error SetBreak(bool active);

private:
    static bool SetSpeed(int fd, u32 speed);
    static u32 GetSpeed(int fd);

private:
    int m_fd;
    void* m_native;
    bool m_open;
    bool m_lines;
};

#endif /* SERIAL_DEVICE_H */
