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
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <algorithm>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>

static const tcflag_t k_data_bits[4] = { CS5, CS6, CS7, CS8 };

static Serial_Device_Error get_error(int error)
{
    switch (error)
    {
        case ENOENT:
        case ENOTDIR:
        case ENXIO:
        case ENODEV:
            return SERIAL_DEVICE_MISSING;
        case EBUSY:
        case EWOULDBLOCK:
            return SERIAL_DEVICE_BUSY;
        case EACCES:
        case EPERM:
            return SERIAL_DEVICE_DENIED;
        case ENOTTY:
            return SERIAL_DEVICE_NOT_SERIAL;
        default:
            return SERIAL_DEVICE_FAILED;
    }
}

static bool is_lost(int error)
{
    return (error == EIO) || (error == ENXIO) || (error == ENODEV) || (error == EBADF);
}

static Serial_Device_Error get_control_error(int result)
{
    if (result == 0)
        return SERIAL_DEVICE_OK;

    bool unsupported = (errno == ENOTTY) || (errno == EINVAL) || (errno == EOPNOTSUPP);
    return unsupported ? SERIAL_DEVICE_UNSUPPORTED : SERIAL_DEVICE_FAILED;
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

bool SerialDevice::IsSameDevice(const char* a, const char* b)
{
    struct stat first;
    struct stat second;

    if (strcmp(a, b) == 0)
        return true;

    return (stat(a, &first) == 0) && (stat(b, &second) == 0) && S_ISCHR(first.st_mode) && S_ISCHR(second.st_mode) &&
        (first.st_rdev == second.st_rdev);
}

Serial_Device_Error SerialDevice::Open(const char* path)
{
    Close();
    struct stat info;

    if (stat(path, &info) != 0)
        return get_error(errno);

    if (!S_ISCHR(info.st_mode))
        return SERIAL_DEVICE_NOT_SERIAL;

    int fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);

    if (fd < 0)
        return get_error(errno);

    Serial_Device_Error error = SERIAL_DEVICE_OK;
    struct termios settings;

    if (!isatty(fd))
        error = SERIAL_DEVICE_NOT_SERIAL;
    else if (flock(fd, LOCK_EX | LOCK_NB) != 0 && (errno == EWOULDBLOCK))
        error = SERIAL_DEVICE_BUSY;
    else if ((ioctl(fd, TIOCEXCL) != 0) || (tcgetattr(fd, &settings) != 0))
        error = get_error(errno);
    else
    {
        cfmakeraw(&settings);
        settings.c_iflag &= ~(IXON | IXOFF | IXANY);
        settings.c_cflag |= CREAD | CLOCAL | HUPCL;
#if defined(CRTSCTS)
        settings.c_cflag &= ~CRTSCTS;
#endif
        settings.c_cc[VMIN] = 1;
        settings.c_cc[VTIME] = 0;

        if (tcsetattr(fd, TCSANOW, &settings) != 0)
            error = get_error(errno);
    }

    if (error != SERIAL_DEVICE_OK)
    {
        close(fd);
        return error;
    }

    int lines = 0;
    m_fd = fd;
    m_open = true;
    m_lines = ioctl(fd, TIOCMGET, &lines) == 0;
    tcflush(fd, TCIOFLUSH);
    return SERIAL_DEVICE_OK;
}

void SerialDevice::Close()
{
    if (!m_open)
        return;

    tcflush(m_fd, TCIOFLUSH);
    ioctl(m_fd, TIOCNXCL);
    close(m_fd);
    m_fd = -1;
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
    struct termios settings;

    if (tcgetattr(m_fd, &settings) != 0)
        return is_lost(errno) ? SERIAL_DEVICE_LOST : SERIAL_DEVICE_FAILED;

    settings.c_cflag &= ~(CSIZE | CSTOPB | PARENB | PARODD);
    settings.c_cflag |= k_data_bits[(format.data_bits - 5) & 0x03];

    if (format.stop_half_bits > 2)
        settings.c_cflag |= CSTOPB;

    if (format.parity != SERIAL_CABLE_PARITY_NONE)
        settings.c_cflag |= PARENB;

    if ((format.parity == SERIAL_CABLE_PARITY_ODD) || (format.parity == SERIAL_CABLE_PARITY_MARK))
        settings.c_cflag |= PARODD;

    bool stick = (format.parity == SERIAL_CABLE_PARITY_MARK) || (format.parity == SERIAL_CABLE_PARITY_SPACE);

#if defined(CMSPAR)
    settings.c_cflag &= ~CMSPAR;

    if (stick)
        settings.c_cflag |= CMSPAR;
#else
    if (stick)
        return SERIAL_DEVICE_UNSUPPORTED;
#endif

    if (tcsetattr(m_fd, TCSANOW, &settings) != 0)
    {
        cfsetispeed(&settings, B9600);
        cfsetospeed(&settings, B9600);

        if (tcsetattr(m_fd, TCSANOW, &settings) != 0)
            return is_lost(errno) ? SERIAL_DEVICE_LOST : SERIAL_DEVICE_UNSUPPORTED;
    }

    if (!SetSpeed(m_fd, format.baud))
        return is_lost(errno) ? SERIAL_DEVICE_LOST : SERIAL_DEVICE_UNSUPPORTED;

    return SERIAL_DEVICE_OK;
}

bool SerialDevice::GetFormat(Format* format)
{
    struct termios settings;

    if (tcgetattr(m_fd, &settings) != 0)
        return false;

    format->baud = GetSpeed(m_fd);
    format->data_bits = 8;

    for (int i = 0; i < 4; i++)
    {
        if ((settings.c_cflag & CSIZE) == k_data_bits[i])
            format->data_bits = 5 + i;
    }

    format->stop_half_bits = (settings.c_cflag & CSTOPB) == 0 ? 2 : (format->data_bits == 5 ? 3 : 4);
    bool odd = (settings.c_cflag & PARODD) != 0;
    format->parity = (settings.c_cflag & PARENB) == 0 ? SERIAL_CABLE_PARITY_NONE :
        (odd ? SERIAL_CABLE_PARITY_ODD : SERIAL_CABLE_PARITY_EVEN);

#if defined(CMSPAR)
    if ((settings.c_cflag & (PARENB | CMSPAR)) == (PARENB | CMSPAR))
        format->parity = odd ? SERIAL_CABLE_PARITY_MARK : SERIAL_CABLE_PARITY_SPACE;
#endif

    return format->baud != 0;
}

int SerialDevice::Read(u8* data, int size)
{
    ssize_t count = read(m_fd, data, size);

    if (count > 0)
        return (int)count;

    return (count < 0) && ((errno == EAGAIN) || (errno == EINTR)) ? 0 : -1;
}

int SerialDevice::Write(const u8* data, int size)
{
    ssize_t count = write(m_fd, data, size);

    if (count >= 0)
        return (int)count;

    return (errno == EAGAIN) || (errno == EINTR) ? 0 : -1;
}

int SerialDevice::GetQueued()
{
    int queued = 0;
    return ioctl(m_fd, TIOCOUTQ, &queued) == 0 ? queued : 0;
}

bool SerialDevice::Discard(bool input, bool output)
{
    return tcflush(m_fd, input && output ? TCIOFLUSH : (input ? TCIFLUSH : TCOFLUSH)) == 0;
}

bool SerialDevice::GetInputs(u8* inputs)
{
    int lines = 0;

    if (!m_lines || (ioctl(m_fd, TIOCMGET, &lines) != 0))
        return false;

    *inputs = ((lines & TIOCM_CTS) != 0 ? k_serial_cable_cts : 0) | ((lines & TIOCM_DSR) != 0 ? k_serial_cable_dsr : 0) |
        ((lines & TIOCM_RI) != 0 ? k_serial_cable_ri : 0) | ((lines & TIOCM_CAR) != 0 ? k_serial_cable_dcd : 0);
    return true;
}

Serial_Device_Error SerialDevice::SetOutputs(u8 outputs)
{
    int on = ((outputs & k_serial_cable_dtr) != 0 ? TIOCM_DTR : 0) | ((outputs & k_serial_cable_rts) != 0 ? TIOCM_RTS : 0);
    int off = (TIOCM_DTR | TIOCM_RTS) & ~on;

    if (!m_lines)
        return SERIAL_DEVICE_OK;

    Serial_Device_Error error = on != 0 ? get_control_error(ioctl(m_fd, TIOCMBIS, &on)) : SERIAL_DEVICE_OK;

    if ((error == SERIAL_DEVICE_OK) && (off != 0))
        error = get_control_error(ioctl(m_fd, TIOCMBIC, &off));

    return error;
}

Serial_Device_Error SerialDevice::SetBreak(bool active)
{
    return get_control_error(ioctl(m_fd, active ? TIOCSBRK : TIOCCBRK));
}

#if !defined(__APPLE__) && !defined(__linux__)

void SerialDevice::ListDevices(std::vector<SerialDeviceInfo>& devices)
{
    static const char* const k_prefixes[] = { "cuaU", "cuau", "cua0", "dtyU", "dty0" };
    devices.clear();
    DIR* directory = opendir("/dev");

    if (!IsValidPointer(directory))
        return;

    struct dirent* entry = NULL;

    while ((entry = readdir(directory)) != NULL)
    {
        const char* name = entry->d_name;

        if (strchr(name, '.') != NULL)
            continue;

        for (size_t i = 0; i < sizeof(k_prefixes) / sizeof(k_prefixes[0]); i++)
        {
            if (strncmp(name, k_prefixes[i], strlen(k_prefixes[i])) != 0)
                continue;

            SerialDeviceInfo info;
            info.path = std::string("/dev/") + name;
            info.name = name;
            devices.push_back(info);
            break;
        }
    }

    closedir(directory);

    for (size_t i = 1; i < devices.size(); i++)
    {
        for (size_t j = i; (j > 0) && (devices[j].name < devices[j - 1].name); j--)
            std::swap(devices[j], devices[j - 1]);
    }
}

bool SerialDevice::SetSpeed(int fd, u32 speed)
{
    struct termios settings;
    return (tcgetattr(fd, &settings) == 0) && (cfsetspeed(&settings, speed) == 0) &&
        (tcsetattr(fd, TCSANOW, &settings) == 0);
}

u32 SerialDevice::GetSpeed(int fd)
{
    struct termios settings;
    return tcgetattr(fd, &settings) == 0 ? (u32)cfgetospeed(&settings) : 0;
}

#endif
