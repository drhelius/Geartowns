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

#include "virtual_keyboard.h"
#include "../input/key_map.h"

using namespace OsdKeyboardColors;

static const u8 k_pointer = 1;
static const u8 k_gamepad = 2;
static const u8 k_shortcut = 4;
static const u8 k_latched = 8;

static const int k_stick_press = 16384;
static const int k_stick_release = 12000;

static const int k_button_x[] = { 526, 578, 604 };
static const int k_button_width[] = { 48, 24, 24 };
static const int k_button_y = 51;
static const int k_button_height = 20;

static int get_direction(const GT_Host_Gamepad_State& state, int previous)
{
    for (int i = GT_GAMEPAD_INPUT_DPAD_UP; i <= GT_GAMEPAD_INPUT_DPAD_RIGHT; i++)
    {
        if (state.buttons & (1U << i))
            return i;
    }

    int x = state.axes[GT_GAMEPAD_AXIS_LEFT_X];
    int y = state.axes[GT_GAMEPAD_AXIS_LEFT_Y];
    int horizontal = x < 0 ? GT_GAMEPAD_INPUT_DPAD_LEFT : GT_GAMEPAD_INPUT_DPAD_RIGHT;
    int vertical = y < 0 ? GT_GAMEPAD_INPUT_DPAD_UP : GT_GAMEPAD_INPUT_DPAD_DOWN;

    if ((previous == horizontal && abs(x) > k_stick_release) || (previous == vertical && abs(y) > k_stick_release))
        return previous;

    if (MAX(abs(x), abs(y)) <= k_stick_press)
        return 0;

    return abs(x) > abs(y) ? horizontal : vertical;
}

VirtualKeyboard::VirtualKeyboard()
{
    InitPointer(m_key_map);
    m_top = false;
    m_dirty = true;
    m_hold = false;
    m_cursor = false;
    m_opacity = 0;
    m_selected = 0;
    m_show_selection = true;
    m_pad = -1;
    m_wait_release = 0;
    m_pointer_x = Width / 2;
    m_pointer_y = Height / 2;
    memset(m_keys, 0, sizeof(m_keys));
    ReleaseAll();
}

void VirtualKeyboard::Init(KeyMap* key_map)
{
    m_key_map = key_map;
    m_canvas.Init(Width, Height);
    m_keyboard.Init(&m_canvas, 7, 22);
    m_opacity = 0;
    SetOpacity(85);
}

void VirtualKeyboard::Toggle(int pad)
{
    if (IsOpen())
    {
        Close();
        return;
    }

    if (m_key_map->IsBlocked() || pad < 0 || pad >= GT_MAX_GAMEPADS)
        return;

    m_pad = pad;
    ReleaseAll();
    m_dirty = true;
}

void VirtualKeyboard::Close()
{
    if (!IsOpen())
        return;

    ReleaseAll();
    m_pad = -1;
}

bool VirtualKeyboard::IsOpen() const
{
    return m_pad >= 0;
}

void VirtualKeyboard::SetTop(bool top)
{
    if (m_top == top)
        return;

    m_top = top;
    m_dirty = true;
}

bool VirtualKeyboard::IsTop() const
{
    return m_top;
}

int VirtualKeyboard::GetPad() const
{
    return m_pad;
}

bool VirtualKeyboard::IsPadCaptured(int pad) const
{
    return pad >= 0 && pad < GT_MAX_GAMEPADS && (pad == m_pad || (m_wait_release & (1U << pad)));
}

void VirtualKeyboard::ReleaseAll()
{
    for (int i = 1; i < GT_KEY_COUNT; i++)
    {
        if (m_keys[i] && i != GT_KEY_CTRL && i != GT_KEY_SHIFT)
            SetKey((GT_Keys)i, m_keys[i], false);
    }

    SetKey(GT_KEY_CTRL, m_keys[GT_KEY_CTRL], false);
    SetKey(GT_KEY_SHIFT, m_keys[GT_KEY_SHIFT], false);

    if (IsOpen())
        m_wait_release |= 1U << m_pad;

    m_dirty = m_dirty || m_hold || m_cursor;
    m_hold = false;
    m_cursor = false;
    m_left = true;
    m_right = true;
    m_buttons = 0;
    m_direction = 0;
    m_repeat_ms = 0.0f;
}

void VirtualKeyboard::SetKey(GT_Keys key, u8 source, bool down)
{
    u8 previous = m_keys[key];
    m_keys[key] = down ? previous | source : previous & ~source;

    if (previous == m_keys[key])
        return;

    m_dirty = true;

    if (!previous || !m_keys[key])
        m_key_map->SetVirtualKey(key, down);
}

void VirtualKeyboard::Press(GT_Keys key, u8 source)
{
    if (m_hold || (m_keys[key] & k_latched))
        Latch(key);
    else
        SetKey(key, source, true);
}

void VirtualKeyboard::Release(u8 source)
{
    for (int i = 1; i < GT_KEY_COUNT; i++)
    {
        if (m_keys[i] & source)
            SetKey((GT_Keys)i, source, false);
    }
}

void VirtualKeyboard::Latch(GT_Keys key)
{
    SetKey(key, k_latched, !(m_keys[key] & k_latched));
    m_hold = false;
}

int VirtualKeyboard::FindButton(int x, int y) const
{
    if (y >= k_button_y && y < k_button_y + k_button_height)
    {
        for (int i = 0; i < 3; i++)
        {
            if (x >= k_button_x[i] && x < k_button_x[i] + k_button_width[i])
                return i;
        }
    }

    return -1;
}

void VirtualKeyboard::SetPointer(int x, int y, bool left, bool right, bool cursor)
{
    if (!IsOpen())
        return;

    bool moved = x != m_pointer_x || y != m_pointer_y;
    bool pressed = (left && !m_left) || (right && !m_right);

    if (moved || pressed)
    {
        int button = FindButton(x, y);
        int index = m_keyboard.FindLayoutKey(x, y);
        bool over_key = index >= 0;
        if (cursor || m_cursor || pressed || over_key != m_show_selection || (over_key && index != m_selected) ||
            button != FindButton(m_pointer_x, m_pointer_y))
            m_dirty = true;

        m_pointer_x = x;
        m_pointer_y = y;
        m_cursor = cursor;
        m_show_selection = over_key;

        if (over_key)
        {
            m_selected = index;
            if (left && !m_left)
                Press(OsdKeyboard::GetKey(index), k_pointer);
            else if (right && !m_right)
                Latch(OsdKeyboard::GetKey(index));
        }
        else if (left && !m_left)
        {
            switch (button)
            {
                case 0: m_hold = !m_hold; break;
                case 1: SetTop(!m_top); break;
                case 2: Close(); break;
            }
        }
    }

    if (!left && m_left)
        Release(k_pointer);

    m_left = left;
    m_right = right;
}

void VirtualKeyboard::MovePointer(int dx, int dy, bool left, bool right)
{
    int x = dx || dy ? CLAMP(m_pointer_x + dx, 0, Width - 1) : m_pointer_x;
    int y = dx || dy ? CLAMP(m_pointer_y + dy, 0, Height - 1) : m_pointer_y;
    SetPointer(x, y, left, right, true);
}

void VirtualKeyboard::UpdateGamepad(int pad, const GT_Host_Gamepad_State& state, float elapsed_ms)
{
    if (!IsPadCaptured(pad))
        return;

    u32 buttons = state.buttons;
    if (m_wait_release & (1U << pad))
    {
        if (!buttons && abs(state.axes[GT_GAMEPAD_AXIS_LEFT_X]) <= k_stick_release &&
            abs(state.axes[GT_GAMEPAD_AXIS_LEFT_Y]) <= k_stick_release)
            m_wait_release &= ~(1U << pad);
        return;
    }

    u32 pressed = buttons & ~m_buttons;
    u32 released = m_buttons & ~buttons;
    m_buttons = buttons;

    if (pressed & (1U << GT_GAMEPAD_INPUT_B))
    {
        Close();
        return;
    }

    if (pressed)
    {
        m_cursor = false;
        m_show_selection = true;
        m_dirty = true;
    }

    if (pressed & (1U << GT_GAMEPAD_INPUT_R1))
        SetTop(!m_top);

    int direction = get_direction(state, m_direction);
    if (direction)
        m_repeat_ms -= elapsed_ms;

    if (direction && (direction != m_direction || m_repeat_ms <= 0.0f))
    {
        int dx = (direction == GT_GAMEPAD_INPUT_DPAD_RIGHT) - (direction == GT_GAMEPAD_INPUT_DPAD_LEFT);
        int dy = (direction == GT_GAMEPAD_INPUT_DPAD_DOWN) - (direction == GT_GAMEPAD_INPUT_DPAD_UP);
        m_selected = OsdKeyboard::Move(m_selected, dx, dy);
        m_cursor = false;
        m_show_selection = true;
        m_repeat_ms = direction != m_direction ? 330.0f : 85.0f;
        m_dirty = true;
    }
    m_direction = direction;

    if (pressed & (1U << GT_GAMEPAD_INPUT_L1))
        SetKey(GT_KEY_SHIFT, k_shortcut, true);

    GT_Keys key = OsdKeyboard::GetKey(m_selected);
    if (pressed & (1U << GT_GAMEPAD_INPUT_X))
        Latch(key);
    if (pressed & (1U << GT_GAMEPAD_INPUT_A))
        Press(key, k_gamepad);
    if (released & (1U << GT_GAMEPAD_INPUT_A))
        Release(k_gamepad);

    const int shortcuts[] = { GT_GAMEPAD_INPUT_Y, GT_GAMEPAD_INPUT_BACK, GT_GAMEPAD_INPUT_START };
    const GT_Keys keys[] = { GT_KEY_BACKSPACE, GT_KEY_SPACE, GT_KEY_RETURN };
    for (int i = 0; i < 3; i++)
    {
        if ((pressed | released) & (1U << shortcuts[i]))
            SetKey(keys[i], k_shortcut, (buttons & (1U << shortcuts[i])) != 0);
    }

    if (released & (1U << GT_GAMEPAD_INPUT_L1))
        SetKey(GT_KEY_SHIFT, k_shortcut, false);
}

void VirtualKeyboard::SetOpacity(int opacity)
{
    opacity = CLAMP(opacity, 50, 100);
    if (opacity == m_opacity)
        return;

    m_opacity = opacity;
    int panel = opacity == 100 ? 100 : opacity - 20;
    m_canvas.SetAlpha(k_color_background, (u8)(panel * 255 / 100));
    m_canvas.SetAlpha(k_color_key, (u8)(opacity * 255 / 100));
    m_dirty = true;
}

bool VirtualKeyboard::Render()
{
    if (!IsOpen() || !m_dirty)
        return false;

    m_dirty = false;
    u8 flags[GT_KEY_COUNT];
    for (int i = 0; i < GT_KEY_COUNT; i++)
    {
        flags[i] = k_key_flag_reachable;
        if (m_keys[i] & k_latched)
            flags[i] |= k_key_flag_latched;
        else if (m_keys[i])
            flags[i] |= k_key_flag_pressed;
    }

    m_canvas.Clear(k_color_background);
    m_keyboard.Draw(flags, GT_KEY_NONE, -1, m_show_selection ? m_selected : -1);
    const char* labels[] = { "Hold", m_top ? "\x19" : "\x18", "X" };
    int hover = FindButton(m_pointer_x, m_pointer_y);

    for (int i = 0; i < 3; i++)
    {
        bool active = i == 0 && m_hold;
        int x = k_button_x[i];
        int width = k_button_width[i];
        m_canvas.FillRect(x, k_button_y, width, k_button_height, active ? k_color_selected : k_color_button);
        m_canvas.FrameRect(x, k_button_y, width, k_button_height, hover == i ? k_color_hover : k_color_border);
        m_canvas.DrawText(x + (width - OsdCanvas::GetTextWidth(labels[i])) / 2, k_button_y + 6, labels[i],
            active ? k_color_dark : k_color_text, false);
    }

    if (m_cursor)
        m_canvas.DrawCursor(m_pointer_x, m_pointer_y, k_color_hover, k_color_black);

    return true;
}

const OsdCanvas& VirtualKeyboard::GetCanvas() const
{
    return m_canvas;
}
