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

#ifndef VIRTUAL_KEYBOARD_H
#define VIRTUAL_KEYBOARD_H

#include "osd_keyboard.h"
#include "../input/gamepad_keys.h"

class KeyMap;

class VirtualKeyboard
{
public:
    static const int Width = 640;
    static const int Height = 210;
    static const int ScreenHeight = 480;

    VirtualKeyboard();
    void Init(KeyMap* key_map);
    void Toggle(int pad);
    void Close();
    bool IsOpen() const;
    void SetTop(bool top);
    bool IsTop() const;
    int GetPad() const;
    bool IsPadCaptured(int pad) const;
    void ReleaseAll();
    void SetPointer(int x, int y, bool left, bool right, bool cursor);
    void MovePointer(int dx, int dy, bool left, bool right);
    void UpdateGamepad(int pad, const GT_Host_Gamepad_State& state, float elapsed_ms);
    void SetOpacity(int opacity);
    bool Render();
    const OsdCanvas& GetCanvas() const;

private:
    void SetKey(GT_Keys key, u8 source, bool down);
    void Press(GT_Keys key, u8 source);
    void Release(u8 source);
    void Latch(GT_Keys key);
    int FindButton(int x, int y) const;

private:
    KeyMap* m_key_map;
    OsdCanvas m_canvas;
    OsdKeyboard m_keyboard;
    bool m_top;
    bool m_dirty;
    bool m_hold;
    int m_opacity;
    int m_selected;
    bool m_show_selection;
    u8 m_keys[GT_KEY_COUNT];
    int m_pad;
    u32 m_wait_release;
    u32 m_buttons;
    int m_direction;
    float m_repeat_ms;
    int m_pointer_x;
    int m_pointer_y;
    bool m_cursor;
    bool m_left;
    bool m_right;
};

#endif
