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

#ifndef OSD_KEYBOARD_H
#define OSD_KEYBOARD_H

#include "osd_canvas.h"

namespace OsdKeyboardColors
{
    static const u8 k_color_background = 0;
    static const u8 k_color_title = 1;
    static const u8 k_color_key = 2;
    static const u8 k_color_border = 3;
    static const u8 k_color_text = 4;
    static const u8 k_color_dim = 5;
    static const u8 k_color_remapped = 6;
    static const u8 k_color_unreachable = 7;
    static const u8 k_color_selected = 8;
    static const u8 k_color_pressed = 9;
    static const u8 k_color_hover = 10;
    static const u8 k_color_dark = 11;
    static const u8 k_color_button = 12;
    static const u8 k_color_warning = 13;
    static const u8 k_color_game = 14;
    static const u8 k_color_black = 15;
    static const u8 k_color_global = 16;

    static const u8 k_key_flag_reachable = 0x01;
    static const u8 k_key_flag_remapped = 0x02;
    static const u8 k_key_flag_pressed = 0x04;
    static const u8 k_key_flag_latched = 0x08;
}

class OsdKeyboard
{
public:
    void Init(OsdCanvas* canvas, int y, int unit_y);
    void Draw(const u8* flags, GT_Keys selected, int hover = -1, int focus = -1);
    int FindLayoutKey(int x, int y) const;
    int GetKeyboardBottom() const;
    static GT_Keys GetKey(int index);
    static int Move(int index, int dx, int dy);

private:
    void GetKeyRect(int index, int* x, int* y, int* width, int* height) const;
    void DrawKeyLabel(int x, int y, int width, const char* label, u8 color, bool small);

private:
    OsdCanvas* m_canvas;
    int m_origin_y;
    int m_unit_y;
};

#endif
