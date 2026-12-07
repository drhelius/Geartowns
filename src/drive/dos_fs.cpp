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

#include <time.h>
#include <algorithm>
#include <map>
#include <set>
#include "dos_fs.h"

static const char* const k_dos_fs_clutter[] =
{
    "thumbs.db", "desktop.ini", "__macosx", "$recycle.bin", "system volume information"
};

static const char* const k_dos_fs_devices[] =
{
    "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "LPT1", "LPT2", "LPT3", "CLOCK$"
};

static void split_name(const std::string& name, std::string* base, std::string* extension)
{
    size_t dot = name.find_last_of('.');

    if ((dot == std::string::npos) || (dot == 0))
    {
        *base = name;
        extension->clear();
        return;
    }

    *base = name.substr(0, dot);
    *extension = name.substr(dot + 1);
}

// One underscore a character, not a byte, for anything DOS can't hold
static std::string clean_part(const std::string& text, const DosFs_Name_Policy& policy)
{
    std::string result;

    for (size_t i = 0; i < text.size(); i++)
    {
        u8 byte = (u8)text[i];

        if ((byte == ' ') || (byte == '.') || ((byte & 0xC0) == 0x80))
            continue;

        char c = to_upper_ascii(text[i]);
        result += dos_fs_is_character(c, policy.characters) ? c : '_';
    }

    return result;
}

static bool is_clean_part(const std::string& text, size_t max_size, const DosFs_Name_Policy& policy)
{
    if (text.size() > max_size)
        return false;

    for (size_t i = 0; i < text.size(); i++)
    {
        if (!dos_fs_is_character(to_upper_ascii(text[i]), policy.characters))
            return false;
    }

    return true;
}

static bool is_clean_name(const std::string& name, bool directory, const DosFs_Name_Policy& policy)
{
    std::string base;
    std::string extension;

    if (directory && policy.plain_directories)
        base = name;
    else
        split_name(name, &base, &extension);

    if (base.empty() || !is_clean_part(base, 8, policy) || !is_clean_part(extension, 3, policy))
        return false;

    std::string device = to_upper_ascii(base);

    for (size_t i = 0; i < sizeof(k_dos_fs_devices) / sizeof(k_dos_fs_devices[0]); i++)
    {
        if (device == k_dos_fs_devices[i])
            return false;
    }

    return true;
}

std::string dos_fs_entry_name(const u8* short_name)
{
    std::string base((const char*)short_name, 8);
    std::string extension((const char*)short_name + 8, 3);
    base.erase(base.find_last_not_of(' ') + 1);
    extension.erase(extension.find_last_not_of(' ') + 1);
    return extension.empty() ? base : base + "." + extension;
}

bool dos_fs_is_character(char c, const char* characters)
{
    return ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || ((c != 0) && (strchr(characters, c) != NULL));
}

bool dos_fs_is_clutter(const std::string& name)
{
    if (name.empty() || (name[0] == '.'))
        return true;

    std::string lower = to_lower_ascii(name);

    for (size_t i = 0; i < sizeof(k_dos_fs_clutter) / sizeof(k_dos_fs_clutter[0]); i++)
    {
        if (lower == k_dos_fs_clutter[i])
            return true;
    }

    return false;
}

std::string dos_fs_pad(const std::string& text, size_t size)
{
    std::string result = text.substr(0, size);
    result.resize(size, ' ');
    return result;
}

void dos_fs_assign_names(const std::vector<std::string>& names, const std::vector<bool>& directories,
    const DosFs_Name_Policy& policy, std::vector<std::string>* short_names)
{
    std::vector<std::pair<std::pair<bool, std::string>, std::pair<std::string, size_t> > > order;
    short_names->assign(names.size(), std::string());

    for (size_t i = 0; i < names.size(); i++)
        order.push_back(std::make_pair(std::make_pair(!is_clean_name(names[i], directories[i], policy),
            to_upper_ascii(names[i])), std::make_pair(names[i], i)));

    std::sort(order.begin(), order.end());
    std::set<std::string> taken;
    std::map<std::string, u32> tails;

    for (size_t i = 0; i < order.size(); i++)
    {
        size_t index = order[i].second.second;
        std::string base;
        std::string extension;

        if (directories[index] && policy.plain_directories)
            base = names[index];
        else
            split_name(names[index], &base, &extension);

        std::string short_base = clean_part(base, policy);
        std::string short_extension = clean_part(extension, policy).substr(0, 3);

        if (short_base.empty() && policy.empty_base)
            short_base = "_";

        std::string candidate = dos_fs_pad(short_base, 8) + dos_fs_pad(short_extension, 3);

        if (!is_clean_name(names[index], directories[index], policy) || (taken.count(candidate) != 0))
        {
            std::string key = short_base + "." + short_extension;
            u32& tail = tails[key];

            do
            {
                char number[16];
                snprintf(number, sizeof(number), "%c%u", policy.tail, ++tail);
                size_t room = 8 - strlen(number);
                candidate = dos_fs_pad(short_base.substr(0, room) + number, 8) + dos_fs_pad(short_extension, 3);
            }
            while (taken.count(candidate) != 0);
        }

        taken.insert(candidate);
        (*short_names)[index] = candidate;
    }
}

void host_time_to_dos(s64 modified, u16* date, u16* time_value)
{
    struct tm local;
    *date = k_dos_default_date;
    *time_value = k_dos_default_time;

    if ((modified == 0) || !get_host_time((time_t)modified, false, &local))
        return;

    int year = CLAMP(local.tm_year + 1900, 1980, 2107);
    *date = (u16)(((year - 1980) << 9) | ((local.tm_mon + 1) << 5) | local.tm_mday);
    *time_value = (u16)((local.tm_hour << 11) | (local.tm_min << 5) | (local.tm_sec / 2));
}
