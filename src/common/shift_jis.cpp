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

#include "common.h"
#include "shift_jis.h"

bool shift_jis_to_utf8(const char* text, std::string& result)
{
    const u8* data = (const u8*)text;
    result.clear();

    for (size_t i = 0; data[i] != 0; i++)
    {
        u8 lead = data[i];

        if (lead < 0x80)
        {
            utf8_append(result, lead);
            continue;
        }

        if ((lead >= 0xA1) && (lead <= 0xDF))
        {
            utf8_append(result, 0xFF61 + (lead - 0xA1));
            continue;
        }

        u8 trail = data[i + 1];

        if ((lead < 0x81) || ((lead > 0x9F) && (lead < 0xE0)) || (lead > 0xFC) || (trail < 0x40) || (trail > 0xFC))
            return false;

        u16 codepoint = k_shift_jis_table[((lead < 0xE0 ? lead - 0x81 : lead - 0xC1) * 189) + (trail - 0x40)];

        if (codepoint == 0)
            return false;

        utf8_append(result, codepoint);
        i++;
    }

    return true;
}
