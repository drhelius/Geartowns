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
#include <string.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/serial/IOSerialKeys.h>
#include <IOKit/serial/ioss.h>

static std::string take_string(CFTypeRef value)
{
    char text[1024] = { };

    if (IsValidPointer(value))
    {
        if (CFGetTypeID(value) == CFStringGetTypeID())
            CFStringGetCString((CFStringRef)value, text, sizeof(text), kCFStringEncodingUTF8);

        CFRelease(value);
    }

    return text;
}

void SerialDevice::ListDevices(std::vector<SerialDeviceInfo>& devices)
{
    devices.clear();
    io_iterator_t iterator = 0;

    CFMutableDictionaryRef matching = IOServiceMatching(kIOSerialBSDServiceValue);

    if (IOServiceGetMatchingServices(MACH_PORT_NULL, matching, &iterator) != KERN_SUCCESS)
        return;

    io_object_t service = 0;

    while ((service = IOIteratorNext(iterator)) != 0)
    {
        SerialDeviceInfo info;
        info.path = take_string(IORegistryEntryCreateCFProperty(service, CFSTR(kIOCalloutDeviceKey), kCFAllocatorDefault, 0));
        std::string product = take_string(IORegistryEntrySearchCFProperty(service, kIOServicePlane,
            CFSTR("USB Product Name"), kCFAllocatorDefault, kIORegistryIterateRecursively | kIORegistryIterateParents));
        IOObjectRelease(service);

        info.name = info.path.compare(0, 8, "/dev/cu.") == 0 ? info.path.substr(8) : info.path;

        if (info.path.empty() || (info.name == "debug-console") || (info.name == "Bluetooth-Incoming-Port"))
            continue;

        if (!product.empty())
            info.name += " (" + product + ")";

        devices.push_back(info);
    }

    IOObjectRelease(iterator);
}

bool SerialDevice::SetSpeed(int fd, u32 speed)
{
    struct termios settings;

    if (tcgetattr(fd, &settings) != 0)
        return false;

    cfsetspeed(&settings, speed);

    if (tcsetattr(fd, TCSANOW, &settings) == 0)
        return true;

    speed_t custom = speed;
    return ioctl(fd, IOSSIOSPEED, &custom) == 0;
}

u32 SerialDevice::GetSpeed(int fd)
{
    struct termios settings;
    return tcgetattr(fd, &settings) == 0 ? (u32)cfgetospeed(&settings) : 0;
}
