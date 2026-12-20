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

#include <string>
#include "osd_keyboard.h"
#include "key_mapper_layout.h"

using namespace OsdKeyboardColors;

void OsdKeyboard::Init(OsdCanvas* canvas, int y, int unit_y)
{
    m_canvas = canvas;
    m_origin_y = y;
    m_unit_y = unit_y;
    m_canvas->SetColor(k_color_background, 22, 26, 38);
    m_canvas->SetColor(k_color_title, 10, 12, 20);
    m_canvas->SetColor(k_color_key, 84, 90, 108);
    m_canvas->SetColor(k_color_border, 8, 8, 12);
    m_canvas->SetColor(k_color_text, 236, 236, 240);
    m_canvas->SetColor(k_color_dim, 140, 146, 162);
    m_canvas->SetColor(k_color_remapped, 40, 92, 196);
    m_canvas->SetColor(k_color_unreachable, 178, 44, 44);
    m_canvas->SetColor(k_color_selected, 228, 196, 40);
    m_canvas->SetColor(k_color_pressed, 52, 168, 76);
    m_canvas->SetColor(k_color_hover, 255, 255, 255);
    m_canvas->SetColor(k_color_dark, 16, 16, 16);
    m_canvas->SetColor(k_color_button, 62, 68, 88);
    m_canvas->SetColor(k_color_warning, 250, 196, 72);
    m_canvas->SetColor(k_color_game, 30, 132, 140);
    m_canvas->SetColor(k_color_black, 0, 0, 0);
    m_canvas->SetColor(k_color_global, 116, 72, 168);
}

GT_Keys OsdKeyboard::GetKey(int index)
{
    return index >= 0 && index < k_key_mapper_key_count ? k_key_mapper_layout[index].key : GT_KEY_NONE;
}

int OsdKeyboard::Move(int index, int dx, int dy)
{
    const GT_Key_Mapper_Key& from = k_key_mapper_layout[index];
    int x = 2 * from.x + from.width;
    int y = 2 * from.y + from.height;
    int best = index;
    int distance = 0x7FFFFFFF;

    for (int i = 0; i < k_key_mapper_key_count; i++)
    {
        const GT_Key_Mapper_Key& to = k_key_mapper_layout[i];
        int delta_x = 2 * to.x + to.width - x;
        int delta_y = 2 * to.y + to.height - y;
        int score;

        if (dx)
        {
            if ((abs(delta_y) >= from.height + to.height) || (i == index))
                continue;

            score = delta_x * dx;
            if (score <= 0)
                score += 512;
            score += abs(delta_y);
        }
        else
        {
            if (delta_y * dy < from.height + to.height)
                continue;

            int gap = MAX(0, abs(delta_x) - to.width);
            score = abs(delta_y) * 4 + gap * 3 + abs(delta_x);
        }

        if (score < distance)
        {
            distance = score;
            best = i;
        }
    }

    return best;
}

int OsdKeyboard::FindLayoutKey(int x, int y) const
{
    for (int i = 0; i < k_key_mapper_key_count; i++)
    {
        int kx, ky, kw, kh;
        GetKeyRect(i, &kx, &ky, &kw, &kh);

        if ((x >= kx) && (x < kx + kw) && (y >= ky) && (y < ky + kh))
            return i;
    }

    return -1;
}

void OsdKeyboard::GetKeyRect(int index, int* x, int* y, int* width, int* height) const
{
    const GT_Key_Mapper_Key& key = k_key_mapper_layout[index];
    int x0 = k_key_mapper_origin_x + ((key.x * k_key_mapper_unit_x) / k_key_mapper_grid);
    int x1 = k_key_mapper_origin_x + (((key.x + key.width) * k_key_mapper_unit_x) / k_key_mapper_grid);
    int y0 = m_origin_y + ((key.y * m_unit_y) / k_key_mapper_grid);
    int y1 = m_origin_y + (((key.y + key.height) * m_unit_y) / k_key_mapper_grid);
    *x = x0;
    *y = y0;
    *width = x1 - x0 - 2;
    *height = y1 - y0 - 2;
}

int OsdKeyboard::GetKeyboardBottom() const
{
    int bottom = m_origin_y;

    for (int i = 0; i < k_key_mapper_key_count; i++)
    {
        int x, y, width, height;
        GetKeyRect(i, &x, &y, &width, &height);
        bottom = MAX(bottom, y + height);
    }

    return bottom;
}

void OsdKeyboard::Draw(const u8* key_flags, GT_Keys selection, int hover, int focus)
{
    for (int i = 0; i < k_key_mapper_key_count; i++)
    {
        const GT_Key_Mapper_Key& key = k_key_mapper_layout[i];
        int x, y, width, height;
        GetKeyRect(i, &x, &y, &width, &height);

        bool selected = key.key == selection || i == focus;
        u8 flags = key_flags[key.key];
        u8 fill = k_color_key;
        u8 text = k_color_text;
        u8 frame = k_color_border;

        if ((flags & k_key_flag_pressed) != 0)
            fill = k_color_pressed;
        else if (flags & k_key_flag_latched)
            fill = k_color_remapped;
        else if (selected)
        {
            fill = k_color_selected;
            text = k_color_dark;
        }
        else if ((flags & k_key_flag_reachable) == 0)
            fill = k_color_unreachable;
        else if ((flags & k_key_flag_remapped) != 0)
            fill = k_color_remapped;

        if (i == hover)
            frame = k_color_hover;

        m_canvas->FillRect(x, y, width, height, fill);
        m_canvas->FrameRect(x, y, width, height, frame);

        if (flags & k_key_flag_latched)
            m_canvas->FrameRect(x + 2, y + 2, width - 4, height - 4, k_color_text);

        if (selected && (flags & (k_key_flag_latched | k_key_flag_pressed)))
            m_canvas->FrameRect(x, y, width, height, k_color_selected);

        std::string label = key.label;
        size_t split = label.find('\n');
        std::string first = label.substr(0, split);
        std::string second = split == std::string::npos ? "" : label.substr(split + 1);
        int lines = second.empty() ? 1 : 2;
        bool small = (OsdCanvas::GetTextWidth(first.c_str()) > width - 4) ||
            (OsdCanvas::GetTextWidth(second.c_str()) > width - 4) || (((lines * 8) + ((lines - 1) * 2)) > height - 4);
        int line_height = small ? 6 : 8;
        int top = y + ((height - ((lines * line_height) + ((lines - 1) * 2))) / 2);

        DrawKeyLabel(x, top, width, first.c_str(), text, small);

        if (lines == 2)
            DrawKeyLabel(x, top + line_height + 2, width, second.c_str(), text, small);
    }
}

void OsdKeyboard::DrawKeyLabel(int x, int y, int width, const char* label, u8 color, bool small)
{
    if (small)
        m_canvas->DrawSmallText(x + ((width - OsdCanvas::GetSmallTextWidth(label)) / 2), y, label, color);
    else
        m_canvas->DrawText(x + ((width - OsdCanvas::GetTextWidth(label) + 1) / 2), y, label, color, false);
}
