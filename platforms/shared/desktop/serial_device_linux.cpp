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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <sys/ioctl.h>
#include <asm/termbits.h>

static bool compare_names(const SerialDeviceInfo& a, const SerialDeviceInfo& b)
{
    return a.name < b.name;
}

static std::string resolve_path(const std::string& path)
{
    char* resolved = realpath(path.c_str(), NULL);
    std::string result = IsValidPointer(resolved) ? resolved : "";
    free(resolved);
    return result;
}

static void list_folder(const char* folder, std::vector<std::string>& names)
{
    DIR* directory = opendir(folder);

    if (!IsValidPointer(directory))
        return;

    struct dirent* entry = NULL;

    while ((entry = readdir(directory)) != NULL)
    {
        if (entry->d_name[0] != '.')
            names.push_back(entry->d_name);
    }

    closedir(directory);
}

static bool is_present(const std::string& name)
{
    std::string base = "/sys/class/tty/" + name;

    if (resolve_path(base + "/device").empty())
        return false;

    FILE* file = fopen((base + "/type").c_str(), "r");

    if (!IsValidPointer(file))
        return true;

    int type = 0;
    bool present = (fscanf(file, "%d", &type) != 1) || (type != 0);
    fclose(file);
    return present;
}

void SerialDevice::ListDevices(std::vector<SerialDeviceInfo>& devices)
{
    static const char* const k_by_id = "/dev/serial/by-id/";
    devices.clear();
    std::vector<std::string> names;
    std::vector<std::string> known;
    list_folder(k_by_id, names);

    for (size_t i = 0; i < names.size(); i++)
    {
        SerialDeviceInfo info;
        info.path = k_by_id + names[i];
        std::string target = resolve_path(info.path);

        if (target.empty())
            continue;

        known.push_back(target);
        info.name = target.substr(target.rfind('/') + 1) + " (" + names[i] + ")";
        devices.push_back(info);
    }

    names.clear();
    list_folder("/sys/class/tty", names);

    for (size_t i = 0; i < names.size(); i++)
    {
        SerialDeviceInfo info;
        info.path = "/dev/" + names[i];
        info.name = names[i];

        if (is_present(names[i]) && (std::find(known.begin(), known.end(), info.path) == known.end()))
            devices.push_back(info);
    }

    std::sort(devices.begin(), devices.end(), compare_names);
}

#if defined(TCGETS2)

bool SerialDevice::SetSpeed(int fd, u32 speed)
{
    struct termios2 settings;

    if (ioctl(fd, TCGETS2, &settings) != 0)
        return false;

    settings.c_cflag &= ~(CBAUD | (CBAUD << IBSHIFT));
    settings.c_cflag |= BOTHER | (BOTHER << IBSHIFT);
    settings.c_ispeed = speed;
    settings.c_ospeed = speed;
    return ioctl(fd, TCSETS2, &settings) == 0;
}

u32 SerialDevice::GetSpeed(int fd)
{
    struct termios2 settings;
    return ioctl(fd, TCGETS2, &settings) == 0 ? settings.c_ospeed : 0;
}

#else

bool SerialDevice::SetSpeed(int fd, u32 speed)
{
    struct termios settings;

    if (ioctl(fd, TCGETS, &settings) != 0)
        return false;

    settings.c_cflag = (settings.c_cflag & ~CBAUD) | BOTHER;
    settings.c_ispeed = speed;
    settings.c_ospeed = speed;
    return ioctl(fd, TCSETS, &settings) == 0;
}

u32 SerialDevice::GetSpeed(int fd)
{
    struct termios settings;
    return ioctl(fd, TCGETS, &settings) == 0 ? settings.c_ospeed : 0;
}

#endif
