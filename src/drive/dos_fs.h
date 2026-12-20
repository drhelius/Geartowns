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

#ifndef DOS_FS_H
#define DOS_FS_H

#include <string>
#include <vector>
#include "../common/common.h"

struct DosFs_Name_Policy
{
    const char* characters;
    char tail;
    bool empty_base;
    bool plain_directories;
};

const u16 k_dos_default_date = (45 << 9) | (4 << 5) | 5;
const u16 k_dos_default_time = 12 << 11;
const char k_dos_name_characters[] = "$%'-_@~`!(){}^#&";
const DosFs_Name_Policy k_dos_fat_names = { k_dos_name_characters, '~', false, false };
const DosFs_Name_Policy k_dos_iso_names = { "_", '_', true, true };

std::string dos_fs_entry_name(const u8* short_name);
bool dos_fs_is_character(char c, const char* characters);
bool dos_fs_is_clutter(const std::string& name);
std::string dos_fs_pad(const std::string& text, size_t size);
void dos_fs_assign_names(const std::vector<std::string>& names, const std::vector<bool>& directories,
    const DosFs_Name_Policy& policy, std::vector<std::string>* short_names);
void host_time_to_dos(s64 modified, u16* date, u16* time_value);

#endif /* DOS_FS_H */
